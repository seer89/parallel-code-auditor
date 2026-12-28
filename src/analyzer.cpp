#include "metrics.hpp"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <string>

namespace {

bool is_word_char(char c) {
    unsigned char uc = static_cast<unsigned char>(c);
    return std::isalnum(uc) != 0 || uc == '_';
}

bool contains_tag_ci(const std::string& text, const std::string& tag) {
    if (tag.empty() || text.size() < tag.size()) return false;
    auto it = text.begin();
    while (it != text.end()) {
        it = std::search(
            it, text.end(),
            tag.begin(), tag.end(),
            [](char a, char b) {
                return std::tolower(static_cast<unsigned char>(a)) ==
                       std::tolower(static_cast<unsigned char>(b));
            }
        );
        if (it == text.end()) return false;
        bool left_ok = (it == text.begin()) || !is_word_char(*(it - 1));
        auto after = it + static_cast<std::ptrdiff_t>(tag.size());
        bool right_ok = (after == text.end()) || !is_word_char(*after);
        if (left_ok && right_ok) return true;
        ++it;
    }
    return false;
}

bool is_python_file(const std::string& file_path) {
    std::string ext = std::filesystem::path(file_path).extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return ext == ".py";
}

bool looks_like_fn_header(const std::string& line) {
    if (line.find('(') == std::string::npos) return false;
    if (line.find(';') != std::string::npos) return false;
    const char* keywords[] = {"if ", "if(", "for ", "for(", "while ", "while(", "switch ", "switch("};
    for (const char* kw : keywords) {
        if (line.find(kw) != std::string::npos) return false;
    }
    return true;
}

std::size_t count_decision_tokens(const std::string& s) {
    std::size_t count = 0;
    const std::string tokens[] = {"if", "for", "while", "case", "&&", "||"};
    for (const auto& tok : tokens) {
        std::size_t pos = 0;
        while ((pos = s.find(tok, pos)) != std::string::npos) {
            bool word_ok = true;
            if (std::isalpha(static_cast<unsigned char>(tok[0]))) {
                if (pos > 0 && (is_word_char(s[pos - 1]) || s[pos - 1] == '#')) {
                    word_ok = false;
                }
                std::size_t end = pos + tok.size();
                if (end < s.size() && is_word_char(s[end])) {
                    word_ok = false;
                }
            }
            if (word_ok) ++count;
            pos += tok.size();
        }
    }
    return count;
}

} // namespace

FileMetrics analyze_file_lexical(const std::string& file_path) {
    using clock = std::chrono::steady_clock;
    auto start = clock::now();

    FileMetrics m;
    m.path = file_path;

    std::ifstream in(file_path);
    if (!in.is_open()) {
        return m;
    }

    const bool is_python = is_python_file(file_path);

    std::string line;
    std::string prev_code_line;
    bool in_block_comment = false;
    int brace_depth = 0;
    int fn_start_depth = -1;
    int fn_start_line = 0;
    std::size_t decisions = 0;
    std::size_t line_no = 0;

    while (std::getline(in, line)) {
        ++line_no;
        ++m.loc;

        std::string code_part;
        std::string comment_part;
        bool line_has_comment = in_block_comment;
        bool in_string = false;
        char quote_char = '\0';

        for (std::size_t i = 0; i < line.size(); ++i) {
            char c = line[i];
            char next = (i + 1 < line.size()) ? line[i + 1] : '\0';

            if (in_block_comment) {
                line_has_comment = true;
                if (c == '*' && next == '/') {
                    in_block_comment = false;
                    ++i;
                } else {
                    comment_part.push_back(c);
                }
                continue;
            }

            if (in_string) {
                if (c == '\\' && i + 1 < line.size()) {
                    ++i;
                } else if (c == quote_char) {
                    in_string = false;
                    code_part.push_back(c);
                }
                continue;
            }

            if (is_python) {
                if (c == '#') {
                    line_has_comment = true;
                    comment_part.append(line, i + 1, std::string::npos);
                    break;
                }
            } else {
                if (c == '/' && next == '/') {
                    line_has_comment = true;
                    comment_part.append(line, i + 2, std::string::npos);
                    break;
                }
                if (c == '/' && next == '*') {
                    in_block_comment = true;
                    line_has_comment = true;
                    ++i;
                    continue;
                }
            }

            if (c == '"' || c == '\'') {
                // Ignore C++14 digit separators such as 1'000'000
                if (!is_python && c == '\'' && i > 0 && next != '\0' &&
                    std::isalnum(static_cast<unsigned char>(line[i - 1])) &&
                    std::isalnum(static_cast<unsigned char>(next))) {
                    code_part.push_back(c);
                    continue;
                }
                in_string = true;
                quote_char = c;
                code_part.push_back(c);
                continue;
            }

            code_part.push_back(c);

            if (c == '{') {
                if (fn_start_depth == -1 && brace_depth == 0) {
                    bool header_on_line = looks_like_fn_header(code_part);
                    bool only_brace_on_line = std::all_of(
                        code_part.begin(), code_part.end() - 1,
                        [](unsigned char ch) { return std::isspace(ch) != 0; }
                    );
                    if (header_on_line || (only_brace_on_line && looks_like_fn_header(prev_code_line))) {
                        fn_start_depth = brace_depth;
                        fn_start_line = static_cast<int>(line_no);
                    }
                }
                ++brace_depth;
                if (brace_depth > m.max_nesting) {
                    m.max_nesting = brace_depth;
                }
            } else if (c == '}') {
                --brace_depth;
                if (brace_depth < 0) brace_depth = 0;
                if (fn_start_depth != -1 && brace_depth == fn_start_depth) {
                    int span = static_cast<int>(line_no) - fn_start_line + 1;
                    if (span > m.max_fn_len) m.max_fn_len = span;
                    fn_start_depth = -1;
                }
            }
        }

        if (line_has_comment) {
            ++m.comment_lines;
            if (contains_tag_ci(comment_part, "TODO")) ++m.todo_count;
            if (contains_tag_ci(comment_part, "FIXME")) ++m.fixme_count;
            if (contains_tag_ci(comment_part, "HACK")) ++m.hack_count;
        }

        bool non_ws = std::any_of(code_part.begin(), code_part.end(), [](unsigned char ch) {
            return !std::isspace(ch);
        });
        if (non_ws) {
            ++m.code_lines;
            decisions += count_decision_tokens(code_part);
            prev_code_line = code_part;
        }
    }

    m.cyclomatic_est = 1 + static_cast<int>(decisions);
    auto end = clock::now();
    m.elapsed_ms = std::chrono::duration<double, std::milli>(end - start).count();
    return m;
}

double compute_risk_score(const FileMetrics& m) {
    double debt_tags = static_cast<double>(m.todo_count + m.fixme_count * 2 + m.hack_count * 2);
    double comment_ratio = static_cast<double>(m.comment_lines) /
                           static_cast<double>(std::max<std::size_t>(1, m.code_lines));
    double low_comment_penalty = (comment_ratio < 0.05) ? 10.0 : 0.0;

    return m.max_nesting * 4.0 +
           m.cyclomatic_est * 1.5 +
           m.max_fn_len * 0.25 +
           debt_tags * 5.0 +
           low_comment_penalty;
}
