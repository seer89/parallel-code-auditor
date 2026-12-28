import json
import os
import subprocess
import threading
import time
import tkinter as tk
from pathlib import Path
from tkinter import filedialog, messagebox, ttk


STAGES = [
    ("stage1", "1. Scanner & Engine", "OpenMP dynamic/static queue"),
    ("stage2", "2. Lexical Analyzer", "LOC, nesting, cyclo, tags"),
    ("stage3", "3. Risk & Reporter", "Weighted score + JSON"),
    ("stage4", "4. Scaling Bench", "1/2/4/8 threads speedup"),
]


class AuditorGUI(tk.Tk):
    def __init__(self) -> None:
        super().__init__()
        self.title("Parallel Code Quality & Technical Debt Auditor")
        self.geometry("1140x760")
        self.minsize(960, 620)

        self.report_data = []
        self.bench_rows = []
        self.sort_state = {}
        self.stage_vars = {}

        self._build_ui()

    def _build_ui(self) -> None:
        pad = {"padx": 8, "pady": 6}

        # Top controls bar
        ctrl = ttk.LabelFrame(self, text="Parallel Audit Input")
        ctrl.pack(fill="x", padx=10, pady=(10, 6))

        ttk.Label(ctrl, text="Target Folder:").grid(row=0, column=0, sticky="w", **pad)
        self.dir_var = tk.StringVar(value=os.getcwd())
        ttk.Entry(ctrl, textvariable=self.dir_var, width=54).grid(
            row=0, column=1, columnspan=3, sticky="we", **pad
        )
        ttk.Button(ctrl, text="Browse...", command=self._browse_dir).grid(row=0, column=4, **pad)

        ttk.Label(ctrl, text="Threads:").grid(row=1, column=0, sticky="w", **pad)
        self.threads_var = tk.StringVar(value="4")
        ttk.Combobox(
            ctrl, textvariable=self.threads_var, values=["1", "2", "4", "8"], width=8, state="readonly"
        ).grid(row=1, column=1, sticky="w", **pad)

        ttk.Label(ctrl, text="Schedule:").grid(row=1, column=2, sticky="e", **pad)
        self.sched_var = tk.StringVar(value="dynamic")
        ttk.Combobox(
            ctrl, textvariable=self.sched_var, values=["dynamic", "static"], width=10, state="readonly"
        ).grid(row=1, column=3, sticky="w", **pad)

        btn_frame = ttk.Frame(ctrl)
        btn_frame.grid(row=1, column=4, sticky="e", **pad)
        self.run_btn = ttk.Button(btn_frame, text="Run 4-Stage Audit", command=self._start_audit)
        self.run_btn.pack(side="left", padx=(0, 6))
        self.sweep_btn = ttk.Button(btn_frame, text="Sweep 1/2/4/8", command=self._start_sweep)
        self.sweep_btn.pack(side="left", padx=(0, 6))
        ttk.Button(btn_frame, text="Load JSON...", command=self._load_json_dialog).pack(side="left")

        ctrl.columnconfigure(1, weight=1)

        # 4-part parallel pipeline visualizer
        pipe = ttk.LabelFrame(self, text="4-Module Parallel Pipeline")
        pipe.pack(fill="x", padx=10, pady=4)

        for idx, (key, title, subtitle) in enumerate(STAGES):
            card = ttk.Frame(pipe, relief="groove", borderwidth=1)
            card.grid(row=0, column=idx, sticky="nsew", padx=6, pady=6)
            pipe.columnconfigure(idx, weight=1)

            ttk.Label(card, text=title, font=("TkDefaultFont", 9, "bold")).pack(anchor="w", padx=8, pady=(6, 0))
            ttk.Label(card, text=subtitle, foreground="#555555").pack(anchor="w", padx=8)

            status_var = tk.StringVar(value="Idle")
            self.stage_vars[key] = status_var
            ttk.Label(card, textvariable=status_var, foreground="#0b57d0").pack(anchor="w", padx=8, pady=(4, 6))

        # Summary & filter bar
        mid = ttk.Frame(self)
        mid.pack(fill="x", padx=10, pady=4)

        self.summary_var = tk.StringVar(value="Ready. Enter a folder and click 'Run 4-Stage Audit' or 'Sweep 1/2/4/8'.")
        ttk.Label(mid, textvariable=self.summary_var).pack(side="left")

        ttk.Label(mid, text="Filter path:").pack(side="right", padx=(6, 0))
        self.filter_var = tk.StringVar()
        self.filter_var.trace_add("write", lambda *_: self._refresh_table())
        ttk.Entry(mid, textvariable=self.filter_var, width=24).pack(side="right")

        # Tabs for File Debt Table and Scaling Benchmarks
        tabs = ttk.Notebook(self)
        tabs.pack(fill="both", expand=True, padx=10, pady=(4, 6))

        files_tab = ttk.Frame(tabs)
        bench_tab = ttk.Frame(tabs)
        tabs.add(files_tab, text="Ranked Files")
        tabs.add(bench_tab, text="Thread Scaling (1/2/4/8)")

        columns = ("risk", "loc", "code", "comments", "nesting", "cyclo", "fn_len", "tags", "path")
        headings = {
            "risk": "Risk",
            "loc": "LOC",
            "code": "Code",
            "comments": "Comments",
            "nesting": "Max Nest",
            "cyclo": "Cyclo Est",
            "fn_len": "Max Fn",
            "tags": "Debt Tags",
            "path": "File Path",
        }
        widths = {
            "risk": 70,
            "loc": 65,
            "code": 65,
            "comments": 75,
            "nesting": 75,
            "cyclo": 75,
            "fn_len": 65,
            "tags": 75,
            "path": 500,
        }

        self.tree = ttk.Treeview(files_tab, columns=columns, show="headings")
        for col in columns:
            self.tree.heading(col, text=headings[col], command=lambda c=col: self._sort_by(c))
            anchor = "w" if col == "path" else "e"
            self.tree.column(col, width=widths[col], anchor=anchor)

        y_scroll = ttk.Scrollbar(files_tab, orient="vertical", command=self.tree.yview)
        x_scroll = ttk.Scrollbar(files_tab, orient="horizontal", command=self.tree.xview)
        self.tree.configure(yscrollcommand=y_scroll.set, xscrollcommand=x_scroll.set)

        self.tree.grid(row=0, column=0, sticky="nsew")
        y_scroll.grid(row=0, column=1, sticky="ns")
        x_scroll.grid(row=1, column=0, sticky="ew")
        files_tab.rowconfigure(0, weight=1)
        files_tab.columnconfigure(0, weight=1)
        self.tree.bind("<<TreeviewSelect>>", self._show_details)

        bench_cols = ("schedule", "threads", "files", "wall_ms", "speedup", "efficiency")
        self.bench_tree = ttk.Treeview(bench_tab, columns=bench_cols, show="headings")
        bench_headers = {
            "schedule": "Schedule",
            "threads": "Threads (p)",
            "files": "Files",
            "wall_ms": "Wall Time (ms)",
            "speedup": "Speedup (S=T1/Tp)",
            "efficiency": "Efficiency (E=S/p)",
        }
        for col in bench_cols:
            self.bench_tree.heading(col, text=bench_headers[col])
            self.bench_tree.column(col, width=160, anchor="center")

        by_scroll = ttk.Scrollbar(bench_tab, orient="vertical", command=self.bench_tree.yview)
        self.bench_tree.configure(yscrollcommand=by_scroll.set)
        self.bench_tree.grid(row=0, column=0, sticky="nsew")
        by_scroll.grid(row=0, column=1, sticky="ns")
        bench_tab.rowconfigure(0, weight=1)
        bench_tab.columnconfigure(0, weight=1)

        # Details panel
        details_frame = ttk.LabelFrame(self, text="Selected File Breakdown")
        details_frame.pack(fill="x", padx=10, pady=(0, 10))
        self.details_var = tk.StringVar(value="Select any row above to inspect TODO / FIXME / HACK counts and comment ratio.")
        ttk.Label(details_frame, textvariable=self.details_var, justify="left").pack(anchor="w", padx=8, pady=6)

    def _set_controls_enabled(self, enabled: bool) -> None:
        state = "normal" if enabled else "disabled"
        self.run_btn.config(state=state)
        self.sweep_btn.config(state=state)

    def _set_stages(self, s1: str, s2: str, s3: str, s4: str) -> None:
        self.stage_vars["stage1"].set(s1)
        self.stage_vars["stage2"].set(s2)
        self.stage_vars["stage3"].set(s3)
        self.stage_vars["stage4"].set(s4)

    def _browse_dir(self) -> None:
        chosen = filedialog.askdirectory(initialdir=self.dir_var.get() or os.getcwd())
        if chosen:
            self.dir_var.set(chosen)

    def _find_auditor_binary(self) -> str:
        here = Path(__file__).resolve().parent
        for name in ("auditor.exe", "auditor"):
            candidate = here / name
            if candidate.exists():
                return str(candidate)
        return "auditor.exe" if os.name == "nt" else "./auditor"

    def _start_audit(self) -> None:
        target = self.dir_var.get().strip()
        if not target or not os.path.isdir(target):
            messagebox.showerror("Invalid Directory", "Please choose an existing target directory.")
            return

        binary = self._find_auditor_binary()
        threads = self.threads_var.get()
        sched = self.sched_var.get()
        out_json = str(Path(__file__).resolve().parent / "report.json")
        cmd = [binary, "--dir", target, "--threads", threads, "--schedule", sched, "--top", "50", "--out", out_json]

        self._set_controls_enabled(False)
        self._set_stages("Running...", "Queued", "Queued", "Idle")
        self.summary_var.set(f"Running {Path(binary).name} ({threads} threads, {sched})...")
        threading.Thread(target=self._run_worker, args=(cmd, out_json, threads, sched), daemon=True).start()

    def _run_worker(self, cmd: list[str], out_json: str, threads: str, sched: str) -> None:
        t0 = time.perf_counter()
        try:
            self.after(0, lambda: self._set_stages(f"Active ({threads}t)", "Scanning...", "Waiting", "Idle"))
            proc = subprocess.run(cmd, capture_output=True, text=True, check=False)
            dt_ms = (time.perf_counter() - t0) * 1000.0
            if proc.returncode != 0:
                msg = proc.stderr.strip() or proc.stdout.strip() or f"Exit code {proc.returncode}"
                self.after(0, lambda: self._on_error(msg))
                return
            self.after(0, lambda: self._set_stages("Done", "Done", "Writing JSON", "Idle"))
            self.after(0, lambda: self._load_json(out_json, fallback_ms=dt_ms, sched=sched, threads=int(threads)))
        except Exception as exc:
            self.after(0, lambda: self._on_error(str(exc)))

    def _start_sweep(self) -> None:
        target = self.dir_var.get().strip()
        if not target or not os.path.isdir(target):
            messagebox.showerror("Invalid Directory", "Please choose an existing target directory.")
            return

        binary = self._find_auditor_binary()
        self._set_controls_enabled(False)
        self.bench_rows.clear()
        for item in self.bench_tree.get_children():
            self.bench_tree.delete(item)
        threading.Thread(target=self._sweep_worker, args=(binary, target), daemon=True).start()

    def _sweep_worker(self, binary: str, target: str) -> None:
        out_dir = Path(__file__).resolve().parent
        results = []
        try:
            for sched in ("static", "dynamic"):
                t1_ms = None
                for threads in (1, 2, 4, 8):
                    out_json = str(out_dir / f"bench_{sched}_{threads}.json")
                    self.after(
                        0,
                        lambda s=sched, t=threads: self._set_stages(
                            f"Active ({t}t)", "Scanning...", "JSON out", f"{s} t={t}"
                        ),
                    )
                    cmd = [binary, "--dir", target, "--threads", str(threads), "--schedule", sched, "--top", "10", "--out", out_json]
                    proc = subprocess.run(cmd, capture_output=True, text=True, check=False)
                    if proc.returncode != 0:
                        msg = proc.stderr.strip() or proc.stdout.strip() or f"Exit code {proc.returncode}"
                        self.after(0, lambda: self._on_error(msg))
                        return
                    with open(out_json, "r", encoding="utf-8") as f:
                        payload = json.load(f)
                    wall_ms = float(payload.get("wall_time_ms", 0.0))
                    files_scanned = int(payload.get("files_scanned", len(payload.get("files", []))))
                    if threads == 1:
                        t1_ms = max(wall_ms, 0.001)
                    speedup = (t1_ms / max(wall_ms, 0.001)) if t1_ms else 1.0
                    efficiency = speedup / threads
                    results.append((sched, threads, files_scanned, wall_ms, speedup, efficiency, out_json))

            self.after(0, lambda: self._on_sweep_done(results))
        except Exception as exc:
            self.after(0, lambda: self._on_error(str(exc)))

    def _on_sweep_done(self, results: list) -> None:
        self._set_controls_enabled(True)
        self._set_stages("Done", "Done", "Done", "4/4 sweep complete")
        for sched, threads, files_scanned, wall_ms, speedup, efficiency, _ in results:
            self.bench_tree.insert(
                "",
                "end",
                values=(sched, threads, files_scanned, f"{wall_ms:.2f}", f"{speedup:.2f}x", f"{efficiency * 100:.1f}%"),
            )
        if results:
            self._load_json(results[-1][6])
        self.summary_var.set("Sweep complete across 1, 2, 4, and 8 threads (static vs. dynamic).")

    def _on_error(self, msg: str) -> None:
        self._set_controls_enabled(True)
        self._set_stages("Error", "Error", "Error", "Error")
        self.summary_var.set("Audit failed.")
        messagebox.showerror("Auditor Error", msg)

    def _load_json_dialog(self) -> None:
        path = filedialog.askopenfilename(filetypes=[("JSON Reports", "*.json"), ("All Files", "*.*")])
        if path:
            self._load_json(path)

    def _load_json(self, path: str, fallback_ms=None, sched=None, threads=None) -> None:
        self._set_controls_enabled(True)
        try:
            with open(path, "r", encoding="utf-8") as f:
                payload = json.load(f)
        except Exception as exc:
            messagebox.showerror("JSON Load Error", f"Failed to read {path}:\n{exc}")
            return

        self.report_data = payload.get("files", [])
        files_scanned = payload.get("files_scanned", len(self.report_data))
        wall_ms = payload.get("wall_time_ms", fallback_ms if fallback_ms is not None else 0.0)
        threads_val = payload.get("threads", threads if threads is not None else "?")
        sched_val = payload.get("schedule", sched if sched is not None else "?")

        self._set_stages(
            f"{files_scanned} files",
            f"{len(self.report_data)} scored",
            Path(path).name,
            f"{wall_ms:.1f} ms",
        )
        self.summary_var.set(
            f"Scanned {files_scanned} files in {wall_ms:.2f} ms | threads={threads_val} | schedule={sched_val}"
        )
        self._refresh_table()

    def _row_values(self, r: dict) -> tuple:
        tags = r.get("todo", 0) + r.get("fixme", 0) + r.get("hack", 0)
        return (
            f"{r.get('risk_score', 0.0):.2f}",
            r.get("loc", 0),
            r.get("code_lines", 0),
            r.get("comment_lines", 0),
            r.get("max_nesting", 0),
            r.get("cyclomatic_est", 0),
            r.get("max_fn_len", 0),
            tags,
            r.get("path", ""),
        )

    def _refresh_table(self) -> None:
        query = self.filter_var.get().strip().lower()
        for item in self.tree.get_children():
            self.tree.delete(item)

        for r in self.report_data:
            path = r.get("path", "")
            if query and query not in path.lower():
                continue
            self.tree.insert("", "end", values=self._row_values(r))

    def _sort_by(self, col: str) -> None:
        reverse = self.sort_state.get(col, False)
        self.sort_state[col] = not reverse

        key_map = {
            "risk": lambda r: r.get("risk_score", 0.0),
            "loc": lambda r: r.get("loc", 0),
            "code": lambda r: r.get("code_lines", 0),
            "comments": lambda r: r.get("comment_lines", 0),
            "nesting": lambda r: r.get("max_nesting", 0),
            "cyclo": lambda r: r.get("cyclomatic_est", 0),
            "fn_len": lambda r: r.get("max_fn_len", 0),
            "tags": lambda r: r.get("todo", 0) + r.get("fixme", 0) + r.get("hack", 0),
            "path": lambda r: r.get("path", "").lower(),
        }
        self.report_data.sort(key=key_map[col], reverse=reverse)
        self._refresh_table()

    def _show_details(self, _event=None) -> None:
        sel = self.tree.selection()
        if not sel:
            return
        vals = self.tree.item(sel[0], "values")
        if not vals:
            return
        selected_path = vals[8]
        match = next((r for r in self.report_data if r.get("path", "") == selected_path), None)
        if not match:
            return

        code_lines = max(1, match.get("code_lines", 0))
        ratio = (match.get("comment_lines", 0) / code_lines) * 100.0
        self.details_var.set(
            f"File: {selected_path}\n"
            f"TODO: {match.get('todo', 0)}   |   FIXME: {match.get('fixme', 0)}   |   HACK: {match.get('hack', 0)}   |   "
            f"Comment-to-Code Ratio: {ratio:.1f}%"
        )


if __name__ == "__main__":
    app = AuditorGUI()
    app.mainloop()