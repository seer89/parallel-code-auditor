#include "metrics.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <set>
#include <string>
#include <vector>

#ifdef _OPENMP
#include <omp.h>
#endif

namespace fs = std::filesystem;

namespace {

std::string json_escape(const std::string& s) {
    static const char hex_digits[] = "0123456789abcdef";
    std::string out;
    out.reserve(s.size() + 8);
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    out += "\\u00";
                    out.push_back(hex_digits[(c >> 4) & 0xF]);
                    out.push_back(hex_digits[c & 0xF]);
                } else {
                    out.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    return out;
}

bool is_ignored_dir(const std::string& name) {
    static const std::set<std::string> ignored = {
        ".git", "node_modules", "build", "dist", "target", ".venv", "venv", "__pycache__"
    };
    return ignored.count(name) > 0;
}

bool is_supported_ext(const fs::path& p) {
    static const std::set<std::string> exts = {
        ".c", ".cpp", ".cc", ".cxx", ".h", ".hpp", ".java", ".py", ".js", ".ts"
    };
    std::string ext = p.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return exts.count(ext) > 0;
}

std::vector<std::string> discover_files(const fs::path& root) {
    std::vector<std::string> files;
    std::error_code ec;

    if (fs::is_regular_file(root, ec)) {
        if (!ec && is_supported_ext(root)) {
            files.push_back(root.string());
        }
        return files;
    }

    fs::recursive_directory_iterator it(
        root, fs::directory_options::skip_permission_denied, ec
    );
    fs::recursive_directory_iterator end;

    for (; it != end; it.increment(ec)) {
        if (ec) {
            ec.clear();
            continue;
        }
        if (it->is_directory(ec)) {
            if (is_ignored_dir(it->path().filename().string())) {
                it.disable_recursion_pending();
            }
            continue;
        }
        if (it->is_regular_file(ec) && is_supported_ext(it->path())) {
            files.push_back(it->path().string());
        }
    }
    return files;
}

bool parse_positive_int(const std::string& value, int& out) {
    try {
        std::size_t pos = 0;
        int parsed = std::stoi(value, &pos);
        if (pos != value.size() || parsed < 1) {
            return false;
        }
        out = parsed;
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

void print_usage(std::ostream& os) {
    os << "Usage: auditor --dir <path> [--threads N] [--schedule static|dynamic] [--top N] [--out report.json]\n";
}

bool parse_args(int argc, char** argv, AuditConfig& cfg, bool& show_help) {
    show_help = false;
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--help" || arg == "-h") {
            show_help = true;
            return true;
        }
        if (arg == "--dir") {
            if (i + 1 >= argc) {
                std::cerr << "Error: --dir requires a path argument.\n";
                return false;
            }
            cfg.target_dir = argv[++i];
        } else if (arg == "--threads") {
            if (i + 1 >= argc || !parse_positive_int(argv[++i], cfg.threads)) {
                std::cerr << "Error: --threads requires a positive integer.\n";
                return false;
            }
        } else if (arg == "--top") {
            if (i + 1 >= argc || !parse_positive_int(argv[++i], cfg.top_n)) {
                std::cerr << "Error: --top requires a positive integer.\n";
                return false;
            }
        } else if (arg == "--out") {
            if (i + 1 >= argc) {
                std::cerr << "Error: --out requires a file path argument.\n";
                return false;
            }
            cfg.json_out = argv[++i];
        } else if (arg == "--schedule") {
            if (i + 1 >= argc) {
                std::cerr << "Error: --schedule requires 'static' or 'dynamic'.\n";
                return false;
            }
            std::string mode = argv[++i];
            if (mode == "static") {
                cfg.schedule = ScheduleMode::Static;
            } else if (mode == "dynamic") {
                cfg.schedule = ScheduleMode::Dynamic;
            } else {
                std::cerr << "Error: unknown schedule mode '" << mode << "' (expected 'static' or 'dynamic').\n";
                return false;
            }
        } else {
            std::cerr << "Error: unknown argument '" << arg << "'.\n";
            return false;
        }
    }
    return true;
}

bool write_json(const std::string& path,
                const AuditConfig& cfg,
                double wall_ms,
                const std::vector<FileMetrics>& results) {
    std::ofstream out(path);
    if (!out.is_open()) {
        return false;
    }
    out << "{\n";
    out << "  \"target_dir\": \"" << json_escape(cfg.target_dir) << "\",\n";
    out << "  \"threads\": " << cfg.threads << ",\n";
    out << "  \"schedule\": \"" << (cfg.schedule == ScheduleMode::Static ? "static" : "dynamic") << "\",\n";
    out << "  \"files_scanned\": " << results.size() << ",\n";
    out << "  \"wall_time_ms\": " << std::fixed << std::setprecision(2) << wall_ms << ",\n";
    out << "  \"files\": [\n";

    for (std::size_t i = 0; i < results.size(); ++i) {
        const auto& r = results[i];
        out << "    {\"path\": \"" << json_escape(r.path) << "\""
            << ", \"loc\": " << r.loc
            << ", \"code_lines\": " << r.code_lines
            << ", \"comment_lines\": " << r.comment_lines
            << ", \"max_nesting\": " << r.max_nesting
            << ", \"cyclomatic_est\": " << r.cyclomatic_est
            << ", \"max_fn_len\": " << r.max_fn_len
            << ", \"todo\": " << r.todo_count
            << ", \"fixme\": " << r.fixme_count
            << ", \"hack\": " << r.hack_count
            << ", \"risk_score\": " << std::setprecision(2) << r.risk_score << "}";
        if (i + 1 < results.size()) out << ",";
        out << "\n";
    }
    out << "  ]\n}\n";
    return out.good();
}

} // namespace

int main(int argc, char** argv) {
    AuditConfig cfg;
    bool show_help = false;
    if (!parse_args(argc, argv, cfg, show_help)) {
        print_usage(std::cerr);
        return 1;
    }
    if (show_help) {
        print_usage(std::cout);
        return 0;
    }
    if (cfg.target_dir.empty() || !fs::exists(cfg.target_dir)) {
        print_usage(std::cerr);
        return 1;
    }

    auto t0 = std::chrono::steady_clock::now();
    std::vector<std::string> files = discover_files(cfg.target_dir);

    int bucket_count = cfg.threads;
#ifdef _OPENMP
    omp_set_num_threads(cfg.threads);
    bucket_count = std::max(cfg.threads, omp_get_max_threads());
#endif
    std::vector<std::vector<FileMetrics>> thread_locals(static_cast<std::size_t>(bucket_count));

    if (cfg.schedule == ScheduleMode::Static) {
        #pragma omp parallel for schedule(static) num_threads(cfg.threads)
        for (long long i = 0; i < static_cast<long long>(files.size()); ++i) {
            int tid = 0;
#ifdef _OPENMP
            tid = omp_get_thread_num();
#endif
            FileMetrics m = analyze_file_lexical(files[static_cast<std::size_t>(i)]);
            m.risk_score = compute_risk_score(m);
            thread_locals[static_cast<std::size_t>(tid)].push_back(std::move(m));
        }
    } else {
        #pragma omp parallel for schedule(dynamic) num_threads(cfg.threads)
        for (long long i = 0; i < static_cast<long long>(files.size()); ++i) {
            int tid = 0;
#ifdef _OPENMP
            tid = omp_get_thread_num();
#endif
            FileMetrics m = analyze_file_lexical(files[static_cast<std::size_t>(i)]);
            m.risk_score = compute_risk_score(m);
            thread_locals[static_cast<std::size_t>(tid)].push_back(std::move(m));
        }
    }

    std::vector<FileMetrics> all_results;
    all_results.reserve(files.size());
    for (auto& bucket : thread_locals) {
        all_results.insert(
            all_results.end(),
            std::make_move_iterator(bucket.begin()),
            std::make_move_iterator(bucket.end())
        );
    }

    std::sort(all_results.begin(), all_results.end(), [](const FileMetrics& a, const FileMetrics& b) {
        if (a.risk_score != b.risk_score) return a.risk_score > b.risk_score;
        return a.path < b.path;
    });

    auto t1 = std::chrono::steady_clock::now();
    double wall_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();

    std::cout << "\nScanned " << all_results.size() << " files in "
              << std::fixed << std::setprecision(2) << wall_ms << " ms "
              << "(threads=" << cfg.threads
              << ", schedule=" << (cfg.schedule == ScheduleMode::Static ? "static" : "dynamic") << ")\n\n";

    std::cout << std::left << std::setw(8) << "Risk"
              << std::setw(8) << "LOC"
              << std::setw(8) << "Nest"
              << std::setw(8) << "Cyclo"
              << std::setw(8) << "Tags"
              << "File\n";
    std::cout << std::string(78, '-') << "\n";

    int limit = std::min<int>(cfg.top_n, static_cast<int>(all_results.size()));
    for (int i = 0; i < limit; ++i) {
        const auto& r = all_results[static_cast<std::size_t>(i)];
        auto tags = r.todo_count + r.fixme_count + r.hack_count;
        std::cout << std::left << std::setw(8) << std::setprecision(1) << r.risk_score
                  << std::setw(8) << r.loc
                  << std::setw(8) << r.max_nesting
                  << std::setw(8) << r.cyclomatic_est
                  << std::setw(8) << tags
                  << r.path << "\n";
    }

    if (!write_json(cfg.json_out, cfg, wall_ms, all_results)) {
        std::cerr << "\nError: failed to write JSON report to: " << cfg.json_out << "\n";
        return 1;
    }
    std::cout << "\nJSON report saved to: " << cfg.json_out << "\n";
    return 0;
}
