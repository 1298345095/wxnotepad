"""Run the repository's canonical formatter, structural rules, or native analyzer."""

import argparse
import json
import os
import re
import subprocess
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
REPORTS = ROOT / ".ci/reports"
CHECKS = "-*,clang-analyzer-*,bugprone-*,performance-*,portability-*"
BLOCKING_CHECKS = "clang-analyzer-core.*,clang-analyzer-unix.*"
CPP_SUFFIXES = (".c", ".cc", ".cpp", ".cxx", ".h", ".hpp")
NON_UI_LAYERS = ("diagnostics", "document", "search", "settings", "syntax", "text")
FEATURE_LAYERS = ("diagnostics", "document", "editor", "search", "syntax", "text")
FORBIDDEN_UI_WX_HEADERS = ("wx/dialog.h", "wx/filedlg.h", "wx/frame.h", "wx/msgdlg.h", "wx/wx.h")
FORBIDDEN_FEATURE_SETTINGS_HEADERS = ("settings/settings_store.h", "settings/ini_document.h")
SCINTILLA_INTERNAL_ALLOWED_PREFIXES = ("src/editor/", "src/document/encoding/")
SCINTILLA_INTERNAL_ALLOWED_FILES = ("src/app/editor_print_job.cpp",)
INCLUDE_RE = re.compile(r'^\s*#\s*include\s*[<"]([^>"]+)[>"]', re.MULTILINE)
USES_RE = re.compile(r"^\s*(?:-\s*)?uses:\s*([^\s#]+)")
PINNED_ACTION_RE = re.compile(r"^[^@]+@[0-9a-f]{40}$")
MARKDOWN_LINK_RE = re.compile(r"!?\[[^\]]*\]\(([^)\s]+)\)")
LINE_COMMENT_RE = re.compile(r"//[^\n]*")
BLOCK_COMMENT_RE = re.compile(r"/\*.*?\*/", re.DOTALL)
CHECKED_MARKDOWN_PATHS = ("AGENTS.md", "GLOSSARY.md", "README.md", "docs/adr")


def _strip_cpp_comments(text):
    return LINE_COMMENT_RE.sub("", BLOCK_COMMENT_RE.sub("", text))


def _tracked_files(root, *paths):
    output = subprocess.check_output(["git", "ls-files", "-z", "--", *paths], cwd=root)
    return [name.decode("utf-8") for name in output.split(b"\0") if name]


def check_rules(root=None):
    base = ROOT if root is None else Path(root).resolve()
    violations = []

    cpp_files = [name for name in _tracked_files(base, "src", "tests") if Path(name).suffix in CPP_SUFFIXES]
    for relative in cpp_files:
        text = (base / relative).read_text(encoding="utf-8", errors="surrogateescape")
        if "\ufffd" in text:
            violations.append(
                f"{relative}: literal U+FFFD found; use C++ Unicode escapes (\\uFFFD or \\xEF\\xBF\\xBD) "
                "so SonarCloud's source reader does not report decoding errors"
            )
        code = _strip_cpp_comments(text)
        if relative.startswith("tests/"):
            if re.search(r'\bwxStopWatch\b|#\s*include\s*[<"]wx/stopwatch\.h[>"]', code):
                violations.append(
                    f"{relative}: uses wxStopWatch; use TestClock::StopWatch from tests/steady_stopwatch.h "
                    "(Unix wxStopWatch uses UTC)"
                )
            if "chrono::current_zone" in code:
                violations.append(
                    f"{relative}: uses chrono::current_zone; retain native CRT local-time conversion "
                    "(std::mktime / tm_isdst) so process-local TZ and DST behavior match the application"
                )
        elif relative.startswith("src/"):
            parts = relative.split("/")
            layer = parts[1] if len(parts) > 2 else ""
            includes = INCLUDE_RE.findall(code)
            if layer and layer != "app":
                for header in includes:
                    if header.startswith("app/"):
                        violations.append(
                            f"{relative}: includes {header}; keep src/app/ UI shell dependencies inside "
                            "src/app/ and inject callbacks or value types instead"
                        )
            if layer in NON_UI_LAYERS:
                for header in includes:
                    if header in FORBIDDEN_UI_WX_HEADERS or header == "editor/editor_core.h":
                        violations.append(
                            f"{relative}: includes {header}; keep native dialogs/widgets in src/app/ "
                            "and EditorControl::Core inside src/editor/"
                        )
            if layer in FEATURE_LAYERS:
                for header in includes:
                    if header in FORBIDDEN_FEATURE_SETTINGS_HEADERS:
                        violations.append(
                            f"{relative}: includes {header}; feature modules must not read INI files "
                            "via SettingsStore/IniDocument; pass focused preference values instead"
                        )
            if (
                "Scintilla::Internal" in code
                and not relative.startswith(SCINTILLA_INTERNAL_ALLOWED_PREFIXES)
                and relative not in SCINTILLA_INTERNAL_ALLOWED_FILES
            ):
                violations.append(
                    f"{relative}: references Scintilla::Internal outside src/editor/ "
                    "(allowed only in src/editor/, src/document/encoding/, and src/app/editor_print_job.cpp)"
                )

    workflow_files = [
        name
        for name in _tracked_files(base, ".github/workflows", ".github/actions")
        if name.endswith((".yml", ".yaml"))
    ]
    for relative in workflow_files:
        for line_number, line in enumerate((base / relative).read_text(encoding="utf-8").splitlines(), 1):
            match = USES_RE.match(line)
            if not match:
                continue
            reference = match.group(1)
            if not reference.startswith("./") and not PINNED_ACTION_RE.match(reference):
                violations.append(
                    f"{relative}:{line_number}: unpinned action {reference!r}; "
                    "pin external GitHub Actions to a full 40-character commit SHA (e.g. owner/action@<sha> # vN)"
                )

    markdown_files = [name for name in _tracked_files(base, *CHECKED_MARKDOWN_PATHS) if name.endswith(".md")]
    for relative in markdown_files:
        doc_path = base / relative
        for line_number, line in enumerate(doc_path.read_text(encoding="utf-8").splitlines(), 1):
            for raw_target in MARKDOWN_LINK_RE.findall(line):
                target = raw_target.split("#", 1)[0]
                if not target or "://" in target or target.startswith(("mailto:", "#")):
                    continue
                if not (doc_path.parent / target).resolve().exists():
                    violations.append(
                        f"{relative}:{line_number}: broken local link {raw_target!r}; "
                        "update or remove the reference to the missing path"
                    )

    if violations:
        raise SystemExit("Structural rule violations:\n" + "\n".join(f"  - {item}" for item in violations))
    print(
        f"Structural rules passed: {len(cpp_files)} C/C++ files, "
        f"{len(workflow_files)} workflow/action files, {len(markdown_files)} root/domain docs"
    )


def format_sources(executable):
    version = subprocess.check_output([executable, "--version"], text=True)
    if "version 23.1.2" not in version:
        raise SystemExit("Use canonical clang-format 23.1.2: " + version.strip())
    names = subprocess.check_output(["git", "ls-files", "-z", "--", "src", "tests"], cwd=ROOT).split(b"\0")
    files = [
        name.decode("utf-8")
        for name in names
        if Path(name.decode("utf-8")).suffix in (".c", ".cc", ".cpp", ".cxx", ".h", ".hpp")
    ]
    if not files:
        raise SystemExit("No tracked C/C++ files were selected")
    subprocess.run([executable, "--dry-run", "--Werror", *files], cwd=ROOT, check=True)
    print(f"Canonical format passed: {len(files)} tracked files")


def tidy_sources(executable, build, jobs, shard_index=1, shard_count=1):
    REPORTS.mkdir(parents=True, exist_ok=True)
    records = json.loads((build / "compile_commands.json").read_text(encoding="utf-8"))
    files = sorted(
        {
            Path(item["file"]).resolve()
            for item in records
            if Path(item["file"]).suffix in (".c", ".cc", ".cpp", ".cxx")
            and (
                Path(item["file"]).resolve().is_relative_to(ROOT / "src")
                or Path(item["file"]).resolve().is_relative_to(ROOT / "tests")
            )
        },
        key=lambda path: path.relative_to(ROOT).as_posix(),
    )
    if not files:
        raise SystemExit("No maintained translation units were selected")
    selected = files[shard_index - 1 :: shard_count]
    directory = REPORTS / "tidy"
    directory.mkdir(exist_ok=True)
    header_filter = re.escape(str(ROOT / "src")) + "|" + re.escape(str(ROOT / "tests"))
    print(f"Native clang-tidy workers: {jobs}", flush=True)
    print(
        f"Native clang-tidy shard {shard_index}/{shard_count}: {len(selected)}/{len(files)} translation units",
        flush=True,
    )

    def analyze(path):
        relative = path.relative_to(ROOT).as_posix()
        log = directory / (relative.replace("/", "__") + ".log")
        fixes = log.with_suffix(".yaml")
        command = [
            executable,
            "-p",
            str(build),
            f"--checks={CHECKS}",
            f"--warnings-as-errors={BLOCKING_CHECKS}",
            f"--header-filter={header_filter}",
            f"--export-fixes={fixes}",
            str(path),
        ]
        started = time.monotonic()
        with log.open("w", encoding="utf-8") as output:
            result = subprocess.run(command, cwd=ROOT, stdout=output, stderr=subprocess.STDOUT)
        seconds = round(time.monotonic() - started, 3)
        print(f"{relative}: exit {result.returncode}, elapsed {seconds:.3f}s", flush=True)
        return {
            "file": relative,
            "exit_code": result.returncode,
            "log": log.relative_to(ROOT).as_posix(),
            "seconds": seconds,
        }

    started = time.monotonic()
    with ThreadPoolExecutor(max_workers=jobs) as workers:
        results = list(workers.map(analyze, selected))
    (REPORTS / "tidy-summary.json").write_text(json.dumps(results, indent=2) + "\n", encoding="utf-8")
    summary = {
        "shard_index": shard_index,
        "shard_count": shard_count,
        "all_count": len(files),
        "selected_count": len(selected),
        "workers": jobs,
        "seconds": round(time.monotonic() - started, 3),
    }
    (REPORTS / "tidy-run.json").write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
    print(
        f"Analyzed {len(results)}/{len(files)} maintained translation units in shard {shard_index}/{shard_count}; "
        "full diagnostics and fix records retained."
    )
    if any(item["exit_code"] for item in results):
        raise SystemExit("clang-tidy compiler/analyzer errors; inspect the retained logs")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    commands.add_parser("format").add_argument("--executable", default="clang-format")
    commands.add_parser("rules")
    tidy = commands.add_parser("tidy")
    tidy.add_argument("--executable", default="clang-tidy-21")
    tidy.add_argument("--build-dir", type=Path, default=ROOT / ".ci/build/cmake")
    tidy.add_argument("--jobs", type=int, default=os.cpu_count() or 1)
    tidy.add_argument("--shard-index", type=int, default=1, help="One-based index of the translation-unit shard")
    tidy.add_argument("--shard-count", type=int, default=1, help="Total number of translation-unit shards")
    arguments = parser.parse_args()
    if arguments.command == "format":
        format_sources(arguments.executable)
    elif arguments.command == "rules":
        check_rules()
    else:
        if arguments.jobs < 1:
            parser.error("--jobs must be positive")
        if arguments.shard_count < 1:
            parser.error("--shard-count must be positive")
        if not 1 <= arguments.shard_index <= arguments.shard_count:
            parser.error("--shard-index must be between 1 and --shard-count")
        tidy_sources(
            arguments.executable,
            arguments.build_dir.resolve(),
            arguments.jobs,
            arguments.shard_index,
            arguments.shard_count,
        )


if __name__ == "__main__":
    main()
