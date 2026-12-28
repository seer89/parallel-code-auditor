#pragma once

#include <cstddef>
#include <string>
#include <vector>

struct FileMetrics {
    std::string path;
    std::size_t loc = 0;
    std::size_t code_lines = 0;
    std::size_t comment_lines = 0;
    int max_nesting = 0;
    int cyclomatic_est = 1;
    int max_fn_len = 0;
    std::size_t todo_count = 0;
    std::size_t fixme_count = 0;
    std::size_t hack_count = 0;
    double elapsed_ms = 0.0;
    double risk_score = 0.0;
};

enum class ScheduleMode {
    Static,
    Dynamic
};

struct AuditConfig {
    std::string target_dir;
    std::string json_out = "report.json";
    int threads = 4;
    int top_n = 15;
    ScheduleMode schedule = ScheduleMode::Dynamic;
};

FileMetrics analyze_file_lexical(const std::string& file_path);
double compute_risk_score(const FileMetrics& m);
