# Parallel Code Quality & Technical Debt Auditor (`auditor`)

A fast, parallel C++17 static code analyzer powered by OpenMP with an accompanying Python/Tkinter desktop GUI (`gui-report.py`). It scans source repositories, computes lexical complexity and technical-debt metrics per file, ranks the highest-risk files, exports structured JSON reports, and benchmarks multi-thread scaling across 1, 2, 4, and 8 threads.

## Features

- **Parallel C++17 / OpenMP Engine**: Configurable thread count and loop scheduling (`static` or `dynamic`), with automatic single-threaded fallback when compiled without OpenMP.
- **Desktop GUI (`gui-report.py`)**:
  - Live **4-Module Parallel Pipeline** status view (Scanner & Engine → Lexical Analyzer → Risk & Reporter → Scaling Bench)
  - Interactive **Ranked Files** table with column sorting, live path filtering, and per-file `TODO` / `FIXME` / `HACK` and comment-ratio breakdown
  - Built-in **Thread Scaling (1/2/4/8)** benchmark sweep comparing `static` vs. `dynamic` schedules with wall time, speedup ($S = T_1 / T_p$), and efficiency ($E = S / p$)
  - Load and inspect existing JSON audit reports
- **Multi-Language Lexical Scanning**: Supports `.c`, `.cpp`, `.cc`, `.cxx`, `.h`, `.hpp`, `.java`, `.py`, `.js`, and `.ts` files.
- **Smart Directory Traversal**: Recursively scans a directory (or analyzes a single file) while skipping `.git`, `node_modules`, `build`, `dist`, `target`, `.venv`, `venv`, and `__pycache__`.
- **Per-File Metrics**:
  - Total lines of code (`loc`), non-empty code lines (`code_lines`), and comment lines (`comment_lines`)
  - Maximum brace nesting depth (`max_nesting`)
  - Estimated cyclomatic complexity (`cyclomatic_est`) based on decision tokens (`if`, `for`, `while`, `case`, `&&`, `||`) outside comments and string literals
  - Longest top-level function length (`max_fn_len`)
  - Technical-debt comment tags (`TODO`, `FIXME`, `HACK`), matched case-insensitively on word boundaries inside comments
  - Composite `risk_score`

## Project Structure

```text
.
├── include/
│   └── metrics.hpp    # Data structures (FileMetrics, AuditConfig) and API declarations
├── src/
│   ├── analyzer.cpp   # Lexical analyzer and risk score calculation
│   └── main.cpp       # CLI parsing, file discovery, OpenMP runner, and JSON reporter
├── gui-report.py      # Tkinter desktop GUI for running audits and 1/2/4/8 scaling sweeps
└── makefile           # Build rules for g++ / GNU Make
```

## Building

### Linux / macOS / MSYS2 (MinGW `g++`)

Requires a C++17-compatible `g++` with OpenMP support:

```bash
make
```

This builds `auditor` (or `auditor.exe` on Windows). To remove build outputs:

```bash
make clean
```

### Windows (MSVC)

From a Visual Studio x64 Developer Command Prompt:

```bat
cl /O2 /std:c++17 /EHsc /openmp /W4 /Iinclude src\main.cpp src\analyzer.cpp /Fe:auditor.exe
```

## Usage

### Command-Line Interface (`auditor`)

```bash
./auditor --dir <path> [--threads N] [--schedule static|dynamic] [--top N] [--out report.json]
```

#### CLI Options

| Option | Description | Default |
| --- | --- | --- |
| `--dir <path>` | Target directory or single source file to analyze (required) | — |
| `--threads N` | Number of OpenMP worker threads (positive integer) | `4` |
| `--schedule <mode>` | OpenMP loop scheduling mode: `static` or `dynamic` | `dynamic` |
| `--top N` | Number of highest-risk files to print in the terminal table | `15` |
| `--out <path>` | Destination file path for the JSON report | `report.json` |
| `-h`, `--help` | Print usage information and exit | — |

#### Example

```bash
./auditor --dir . --threads 4 --schedule dynamic --top 10 --out report.json
```

Sample console output:

```text
Scanned 4 files in 5.80 ms (threads=4, schedule=dynamic)

Risk    LOC     Nest    Cyclo   Tags    File
------------------------------------------------------------------------------
165.8   238     6       64      0       ./src/analyzer.cpp
136.0   309     5       54      0       ./src/main.cpp
...

JSON report saved to: report.json
```

### Desktop GUI (`gui-report.py`)

Requires Python 3 with Tkinter (standard library) and the compiled `auditor` / `auditor.exe` binary in the project directory:

```bash
python gui-report.py
```

From the GUI you can:
1. Choose a target directory, thread count (`1`, `2`, `4`, `8`), and schedule (`dynamic` or `static`).
2. Click **Run 4-Stage Audit** to execute `auditor` and browse ranked file metrics.
3. Click **Sweep 1/2/4/8** to benchmark both `static` and `dynamic` schedules across 1, 2, 4, and 8 threads and inspect speedup and parallel efficiency in the **Thread Scaling (1/2/4/8)** tab.
4. Click **Load JSON...** to inspect any previously generated report.

## Risk Score Formula

Each file's `risk_score` is calculated as:

```text
debt_tags           = todo + (fixme * 2) + (hack * 2)
comment_ratio       = comment_lines / max(1, code_lines)
low_comment_penalty = 10.0 if comment_ratio < 0.05 else 0.0

risk_score = (max_nesting * 4.0)
           + (cyclomatic_est * 1.5)
           + (max_fn_len * 0.25)
           + (debt_tags * 5.0)
           + low_comment_penalty
```

Files are sorted in descending order of `risk_score` (with file path as a deterministic tie-breaker).

## JSON Report Format

```json
{
  "target_dir": ".",
  "threads": 4,
  "schedule": "dynamic",
  "files_scanned": 4,
  "wall_time_ms": 5.80,
  "files": [
    {
      "path": "./src/analyzer.cpp",
      "loc": 238,
      "code_lines": 210,
      "comment_lines": 2,
      "max_nesting": 6,
      "cyclomatic_est": 64,
      "max_fn_len": 143,
      "todo": 0,
      "fixme": 0,
      "hack": 0,
      "risk_score": 165.75
    }
  ]
}
```
