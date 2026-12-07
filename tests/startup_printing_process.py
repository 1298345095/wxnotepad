"""VM-only real /z /p capture; verify its PDF with verify_startup_print_pdf.py."""

import argparse
import configparser
import ctypes
import hashlib
import json
import os
import subprocess
import sys
import time
from contextlib import ExitStack
from ctypes import wintypes
from pathlib import Path

from reference_capture.capture_printing import Native

VIRTUAL_PRINTER = "Microsoft Print to PDF"
NAMED_VIRTUAL_PRINTER = "wxnotepad381 测试 打印机"
EM_SETSEL = 0x00B1
EM_REPLACESEL = 0x00C2
BM_CLICK = 0x00F5
UNKNOWN_PRINTER = "WXNOTEPAD_381_PRINTER_DOES_NOT_EXIST"


def default_printer():
    spooler = ctypes.WinDLL("winspool.drv", use_last_error=True)
    get_default = spooler.GetDefaultPrinterW
    get_default.argtypes = [wintypes.LPWSTR, ctypes.POINTER(wintypes.DWORD)]
    get_default.restype = wintypes.BOOL
    length = wintypes.DWORD()
    get_default(None, ctypes.byref(length))
    assert length.value, "the interactive user must have a default virtual printer"
    name = ctypes.create_unicode_buffer(length.value)
    assert get_default(name, ctypes.byref(length)), ctypes.WinError(ctypes.get_last_error())
    return name.value


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def print_error(executable, root, case, language=1033):
    from localization_native import Dialogs

    assert sys.platform == "win32" and os.environ.get("WXNOTEPAD_STARTUP_PRINT_TEST_VM") == "1"
    root.mkdir(parents=True, exist_ok=False)
    source = root / ("MISSING 文件測試.txt" if case == "file-missing" else "A.txt")
    if case != "file-missing":
        source.write_bytes(b"The missing-printer request must never print this file.\r\n")
    config = root / "Notepad4.ini"
    config.write_text(f"[Settings2]\nUILanguage={language}\n", encoding="utf-8")
    arguments = [str(executable), "--config", str(config), "/z", "notepad.exe", "/pt", str(source)]
    expected = "Use /pt <file> <printer> with two or four arguments."
    expected_title = "Command Line Error"
    if case == "pt-unknown":
        arguments.append(UNKNOWN_PRINTER)
        expected = f'The printer "{UNKNOWN_PRINTER}" is not available.'
        expected_title = "Print"
    elif case == "file-missing":
        arguments = [str(executable), "--config", str(config), "/z", "notepad.exe", "/p", str(source)]
        expected = "Choose an existing file to open."
        expected_title = "Could not open file"
    elif case == "read-failure":
        arguments = [str(executable), "--config", str(config), "/z", "notepad.exe", "/p", str(source)]
        expected = "Could not open the file for reading."
        expected_title = "Could not open file"
    elif case == "p-missing":
        arguments = [str(executable), "--config", str(config), "/z", "notepad.exe", "/p"]
        expected = 'Option "/p" requires a parameter.'
    elif case == "pt-three-empty":
        arguments += [UNKNOWN_PRINTER, ""]
    elif case == "pt-five":
        arguments += [UNKNOWN_PRINTER, "metadata-one", "metadata-two", "extra"]
    if language != 1033:
        labels = {
            2052: {"Command Line Error": "命令行错误", "Print": "打印", "Could not open file": "无法打开文件"},
            1028: {"Command Line Error": "命令列錯誤", "Print": "列印", "Could not open file": "無法開啟檔案"},
        }
        expected_title = labels[language][expected_title]
        messages = {
            2052: {
                "pt-missing": "请使用 /pt <文件> <打印机>，共两个或四个参数。",
                "pt-unknown": f"打印机“{UNKNOWN_PRINTER}”不可用。",
                "file-missing": "选择要打开的现有文件。",
                "read-failure": "无法打开文件以读取。",
                "p-missing": "选项“/p”需要参数。",
            },
            1028: {
                "pt-missing": "請使用 /pt <檔案> <印表機>，共兩個或四個參數。",
                "pt-unknown": f"印表機「{UNKNOWN_PRINTER}」無法使用。",
                "file-missing": "選擇要開啟的現有檔案。",
                "read-failure": "無法開啟檔案進行讀取。",
                "p-missing": "選項「/p」需要參數。",
            },
        }
        expected = messages[language]["pt-missing" if case in ("pt-three-empty", "pt-five") else case]
    result = {
        "case": case,
        "language": language,
        "expected_cases": [case],
        "arguments": arguments,
        "source_before": digest(source) if source.exists() else None,
        "executable_sha256": digest(executable),
        "completed_case_count": 0,
    }
    process = None
    try:
        with ExitStack() as locks, (root / "application.log").open("xb") as log:
            if case == "read-failure":
                from observed_shutdown_process import obstruct_publication

                locks.enter_context(obstruct_publication(source, "exclusive-reader"))
            process = subprocess.Popen(arguments, cwd=root, stdout=log, stderr=subprocess.STDOUT)
            result["pid"] = process.pid
            native = Dialogs(root)
            dialog = Native(process).dialog()
            result["feedback_title"] = native.title(dialog)
            result["feedback"] = native.texts(dialog)
            if result["feedback_title"] == "Create file?":
                native.answer(process, "cancel", window=dialog)
            else:
                native.answer(process, "ok", window=dialog)
            result["exit_code"] = process.wait(timeout=10)
            assert expected in result["feedback"] and result["feedback_title"] == expected_title, result
            assert result["exit_code"] == 2, "invalid /pt requests end the request"
            result["completed_case_count"] = 1
    finally:
        result["source_after"] = digest(source) if source.exists() else None
        result["forced_cleanup"] = process is not None and process.poll() is None
        result["processes_started"] = int(process is not None)
        result["processes_ended"] = int(process is not None and process.poll() is not None)
        if result["forced_cleanup"]:
            process.terminate()
            process.wait(timeout=10)
        result["output_files"] = [str(path) for path in root.rglob("*.pdf")]
        if result["source_before"] != result["source_after"]:
            result["completed_case_count"] = 0
        (root / "capture.json").write_text(json.dumps(result, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
        assert result["source_before"] == result["source_after"]
        assert not result["output_files"]
    print("PASS:", case, "reports its exact feedback and exits failure")


def capture(executable, root, printer="", case="default"):
    isolated = case in ("isolated", "isolated-sfi")
    four_operands = case in ("named-four", "named-four-opaque")
    empty = case == "empty"
    profile = case == "source-profile"
    assert sys.platform == "win32" and os.environ.get("WXNOTEPAD_STARTUP_PRINT_TEST_VM") == "1", (
        "real printing requires the explicitly isolated Windows VM"
    )
    assert default_printer() == VIRTUAL_PRINTER, "only the default virtual PDF printer may receive a job"
    assert not printer or printer == NAMED_VIRTUAL_PRINTER, "only the owned virtual queue may receive a named job"
    root.mkdir(parents=True, exist_ok=False)
    name = (
        "profile encoding.txt"
        if profile
        else "existing empty.txt"
        if empty
        else "请求 文件測試.txt"
        if printer
        else "A.txt"
    )
    source = root / name
    suffix = "café source-encoding sentinel" if profile else "alpha page-order sentinel"
    body = "\r\n".join(f"A381-LINE-{line:04d} {suffix}" for line in range(1, 241))
    source.write_bytes(b"" if empty else body.encode("cp1252" if profile else "utf-8"))
    config = root / "Notepad4.ini"
    config.write_text(
        (
            "[Settings]\nPrintHeader=2\nPrintFooter=0\nPrintZoom=125\nPrintColorMode=2\n"
            "PrintMarginLeft=1000\nPrintMarginTop=2000\nPrintMarginRight=3000\nPrintMarginBottom=2000\n"
            if profile
            else "[Settings]\nPrintHeader=3\nPrintFooter=1\nPrintZoom=100\n"
        )
        + "[Settings2]\nUILanguage=1033\n"
        + ("ReuseWindow=1\nSingleFileInstance=1\n" if isolated else "ReuseWindow=0\nSingleFileInstance=0\n"),
        encoding="utf-8",
    )
    output = root / "output.pdf"
    arguments = [str(executable)]
    if case != "isolated-sfi":
        arguments.append("/r" if isolated else "/n")
    arguments += ["--config", str(config)]
    if profile:
        arguments += ["/e", "1252"]
    arguments += ["/z", "notepad.exe"]
    arguments += ["/pt", str(source), printer] if printer else ["/p", str(source)]
    if four_operands:
        assert printer, "compatibility metadata belongs to the named /pt form"
        arguments += (
            ["Microsoft Print to PDF", "opaque compatibility metadata"] if case == "named-four-opaque" else ["", ""]
        )
    result = {
        "case": case,
        "expected_cases": [case],
        "expected_print_queue": printer or VIRTUAL_PRINTER,
        "arguments": arguments,
        "executable_sha256": digest(executable),
        "source_before": digest(source),
        "completed_case_count": 0,
    }
    process = None
    old_process = None
    old_log = None
    old_arguments = []
    try:
        if isolated:
            from resource_process import command, wait_state
            from resources import native_edit

            observed = root / "old-editor"
            observed.mkdir()
            old_arguments = [str(executable), "/n", "--config", str(config), "--observe", str(observed), str(source)]
            old_log = (root / "old-editor.log").open("xb")
            old_process = subprocess.Popen(old_arguments, cwd=root, stdout=old_log, stderr=subprocess.STDOUT)
            result["old_pid"] = old_process.pid
            initial = wait_state(observed, old_process, lambda state: state["sequence"] == "0")
            native_edit(old_process, initial)
            wait_state(
                observed,
                old_process,
                lambda state: state["dirty"] == "1" and int(state["length"]) == source.stat().st_size + 1,
            )
            command(observed, "1\nmenu\nEdit\tSelect All\n")
            before = wait_state(observed, old_process, lambda state: state["sequence"] == "1")
            protected = (
                "document_path",
                "length",
                "dirty",
                "encoding",
                "bom",
                "selection_start",
                "selection_end",
                "caret_position",
                "can_undo",
                "can_redo",
            )
            result["old_before"] = {key: before[key] for key in protected}
            assert before["can_undo"] == "1" and before["dirty"] == "1", before
        with (root / "application.log").open("xb") as log:
            process = subprocess.Popen(arguments, cwd=root, stdout=log, stderr=subprocess.STDOUT)
            result["pid"] = process.pid
            native = Native(process)
            if isolated:
                from localization_native import Dialogs

                old_native = Native(old_process)
                dialog = None
                deadline = time.monotonic() + 12
                while time.monotonic() < deadline:
                    old_dialogs = [
                        window
                        for window in old_native.windows()
                        if old_native.class_name(window) == "#32770" and old_native.user.IsWindowVisible(window)
                    ]
                    if old_dialogs:
                        result["unexpected_old_feedback"] = Dialogs(root).texts(old_dialogs[0])
                        Dialogs(root).answer(old_process, "cancel", window=old_dialogs[0])
                        result["exit_code"] = process.wait(timeout=10)
                        raise AssertionError("startup printing reached the existing editor's save question")
                    if process.poll() is not None:
                        result["exit_code"] = process.returncode
                        raise AssertionError("the printing sender exited without its own output dialog or job")
                    dialogs = [
                        window
                        for window in native.windows()
                        if native.class_name(window) == "#32770" and native.user.IsWindowVisible(window)
                    ]
                    if dialogs:
                        assert len(dialogs) == 1
                        dialog = dialogs[0]
                        break
                    time.sleep(0.03)
                assert dialog, "the independent print process must reach its PDF output dialog"
            else:
                dialog = native.dialog()
            result["dialog_title"] = native.text(dialog)
            result["dialog_controls"] = native.controls(dialog)
            if native.text(dialog) == "Command Line Error":
                from localization_native import Dialogs

                result["rejection_feedback"] = Dialogs(root).texts(dialog)
                buttons = [
                    child
                    for child in native.windows(dialog)
                    if native.class_name(child) == "Button"
                    and native.user.IsWindowVisible(child)
                    and native.user.IsWindowEnabled(child)
                    and native.text(child) == "OK"
                ]
                assert len(buttons) == 1, "the actual command-line rejection has one visible OK button"
                assert native.post(buttons[0], BM_CLICK, 0, 0), ctypes.WinError(ctypes.get_last_error())
                result["exit_code"] = process.wait(timeout=10)
                raise AssertionError("the actual application rejected the startup print request")
            fields = [
                child
                for child in native.windows(dialog)
                if native.class_name(child) == "Edit"
                and native.user.GetDlgCtrlID(child) == 1001
                and native.user.IsWindowVisible(child)
                and native.user.IsWindowEnabled(child)
            ]
            assert len(fields) == 1, "default printing must enter the real PDF output filename dialog"
            filename = ctypes.create_unicode_buffer(str(output))
            native.send(fields[0], EM_SETSEL, 0, -1)
            native.send(fields[0], EM_REPLACESEL, 1, ctypes.addressof(filename))
            assert native.text(fields[0]) == str(output), "the owned filename edit accepted the output path"
            button = native.item(dialog, 1)
            assert button and native.user.IsWindowEnabled(button), "the actual PDF Save button is enabled"
            assert native.post(button, BM_CLICK, 0, 0), ctypes.WinError(ctypes.get_last_error())
            result["exit_code"] = process.wait(timeout=15)
            assert result["exit_code"] == 0, "successful startup printing exits naturally"
            result["windows_after_exit"] = native.windows()
            assert not result["windows_after_exit"], "the printing process leaves no editor window"
            deadline = time.monotonic() + 10
            while True:
                try:
                    result["output_sha256"] = digest(output)
                    result["output_bytes"] = output.stat().st_size
                    assert result["output_bytes"] > 0, "the real printer produced a nonempty PDF"
                    result["completed_case_count"] = 1
                    break
                except FileNotFoundError, PermissionError:
                    if time.monotonic() >= deadline:
                        raise
                    time.sleep(0.05)
            if isolated:
                result["completed_case_count"] = 0
                command(observed, "2\nsnapshot\n\n")
                after = wait_state(observed, old_process, lambda state: state["sequence"] == "2")
                result["old_after"] = {key: after[key] for key in protected}
                assert result["old_before"] == result["old_after"], result
                for sequence, action, length, dirty in (
                    (3, "Undo", source.stat().st_size, "0"),
                    (4, "Redo", source.stat().st_size + 1, "1"),
                    (5, "Undo", source.stat().st_size, "0"),
                ):
                    command(observed, f"{sequence}\nmenu\nEdit\t{action}\n")
                    state = wait_state(observed, old_process, lambda state: state["sequence"] == str(sequence))
                    assert int(state["length"]) == length and state["dirty"] == dirty, state
                command(observed, "6\nclose\n\n")
                assert old_process.wait(timeout=10) == 0
                result["completed_case_count"] = 1
    finally:
        result["source_after"] = digest(source)
        result["output_exists"] = output.exists()
        result["forced_cleanup"] = process is not None and process.poll() is None
        result["processes_started"] = int(process is not None)
        result["processes_ended"] = int(process is not None and process.poll() is not None)
        if result["source_before"] != result["source_after"]:
            result["completed_case_count"] = 0
        if result["forced_cleanup"]:
            process.terminate()
            process.wait(timeout=10)
        children = []
        if process is not None:
            children.append(
                {
                    "role": "print",
                    "arguments": arguments,
                    "pid": process.pid,
                    "exit_code": process.returncode,
                    "forced_cleanup": result["forced_cleanup"],
                }
            )
        if old_process is not None:
            old_forced = old_process.poll() is None
            if old_forced:
                old_process.terminate()
                old_process.wait(timeout=10)
            children.append(
                {
                    "role": "existing",
                    "arguments": old_arguments,
                    "pid": old_process.pid,
                    "exit_code": old_process.returncode,
                    "forced_cleanup": old_forced,
                }
            )
        if old_log is not None:
            old_log.close()
        result["children"] = children
        result["processes_started"] = len(children)
        result["processes_ended"] = sum(child["exit_code"] is not None for child in children)
        (root / "capture.json").write_text(json.dumps(result, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
        assert result["source_before"] == result["source_after"], "startup printing must preserve source file bytes"
    print("PASS: /z /p produced a real PDF, preserved source bytes and exited without a remaining window")


def reverse_capture(executable, root):
    from localization_native import Dialogs
    from resource_process import command, wait_state

    assert sys.platform == "win32" and os.environ.get("WXNOTEPAD_STARTUP_PRINT_TEST_VM") == "1"
    assert default_printer() == VIRTUAL_PRINTER
    root.mkdir(parents=True, exist_ok=False)
    source = root / "请求 文件測試.txt"
    ordinary = root / "普通打开 B.txt"
    source.write_bytes(b"Reverse isolation keeps print target A loaded.\r\n")
    ordinary.write_bytes(b"Ordinary opening must create its own B window.\r\n")
    config = root / "Notepad4.ini"
    config.write_text(
        "[Settings]\nSaveSettings=1\n[Settings2]\nUILanguage=1033\nReuseWindow=1\nSingleFileInstance=1\n",
        encoding="utf-8",
    )
    observed = root / "print-editor"
    observed.mkdir()
    opened = root / "ordinary-editor"
    opened.mkdir()
    result = {
        "case": "not-receiver",
        "expected_cases": ["not-receiver"],
        "completed_case_count": 0,
        "sources_before": {str(path): digest(path) for path in (source, ordinary)},
        "expected_new_jobs": 0,
    }
    children = []

    def start(role, arguments):
        log = (root / f"{role}.log").open("xb")
        process = subprocess.Popen(arguments, cwd=root, stdout=log, stderr=subprocess.STDOUT)
        children.append((role, arguments, process, log))
        return process

    try:
        arguments = [
            str(executable),
            "/n",
            "--config",
            str(config),
            "--observe",
            str(observed),
            "/z",
            "notepad.exe",
            "/pt",
            str(source),
            NAMED_VIRTUAL_PRINTER,
        ]
        process = start("print", arguments)
        result["pid"] = process.pid
        result["arguments"] = arguments
        native = Native(process)
        save = native.dialog()
        result["output_dialog"] = native.controls(save)
        fields = [
            child
            for child in native.windows(save)
            if native.class_name(child) == "Edit"
            and native.user.GetDlgCtrlID(child) == 1001
            and native.user.IsWindowVisible(child)
            and native.user.IsWindowEnabled(child)
        ]
        assert len(fields) == 1, "the real PDF filename dialog is open"
        cancel = [
            child
            for child in native.windows(save)
            if native.class_name(child) == "Button"
            and native.user.GetDlgCtrlID(child) == 2
            and native.user.IsWindowVisible(child)
            and native.user.IsWindowEnabled(child)
        ]
        assert len(cancel) == 1, "the actual PDF Cancel button is enabled"
        assert native.post(cancel[0], BM_CLICK, 0, 0), ctypes.WinError(ctypes.get_last_error())
        error = native.dialog(exclude=(save,))
        dialogs = Dialogs(root)
        result["cancel_feedback_title"] = dialogs.title(error)
        result["cancel_feedback"] = dialogs.texts(error)
        dialogs.click(error, "OK", posted=True)
        assert result["cancel_feedback_title"] == "Print", result
        assert f'Could not print "{source.name}".' in result["cancel_feedback"], result
        assert process.poll() is None, "printer output cancellation preserves the loaded window"
        before = wait_state(observed, process, lambda state: state["sequence"] == "0")
        protected = (
            "document_path",
            "length",
            "dirty",
            "encoding",
            "bom",
            "selection_start",
            "selection_end",
            "can_undo",
            "can_redo",
        )
        result["print_before_open"] = {key: before[key] for key in protected}
        assert Path(before["document_path"]).samefile(source), before
        result["alive_after_cancel"] = True
        opening_arguments = [str(executable), "/r", "--config", str(config), "--observe", str(opened), str(ordinary)]
        opening = start("ordinary-open", opening_arguments)
        try:
            state = wait_state(opened, opening, lambda state: state["sequence"] == "0")
        except AssertionError:
            result["ordinary_open_exit_code"] = opening.poll()
            command(observed, "1\nsnapshot\n\n")
            snapshot = wait_state(observed, process, lambda state: state["sequence"] == "1")
            result["print_after_open"] = {key: snapshot[key] for key in protected}
            raise
        result["ordinary_open_state"] = state
        assert Path(state["document_path"]).samefile(ordinary) and state["dirty"] == "0", state
        assert opening.pid != process.pid
        command(observed, "1\nsnapshot\n\n")
        snapshot = wait_state(observed, process, lambda state: state["sequence"] == "1")
        result["print_after_open"] = {key: snapshot[key] for key in protected}
        assert result["print_before_open"] == result["print_after_open"], result
        command(opened, "1\nclose\n\n")
        assert opening.wait(timeout=10) == 0
        result["print_closed_by_test_after_cancel"] = True
        command(observed, "2\nclose\n\n")
        assert process.wait(timeout=10) == 0
        saved = config.read_bytes()
        text = saved.decode("utf-16") if saved.startswith((b"\xff\xfe", b"\xfe\xff")) else saved.decode("utf-8-sig")
        persisted = configparser.ConfigParser(interpolation=None)
        persisted.read_string(text)
        result["persisted_routing"] = {
            key: persisted.get("Settings2", key) for key in ("ReuseWindow", "SingleFileInstance")
        }
        assert result["persisted_routing"] == {"ReuseWindow": "1", "SingleFileInstance": "1"}, result
        result["completed_case_count"] = 1
    finally:
        result["children"] = []
        for role, arguments, process, log in children:
            forced = process.poll() is None
            if forced:
                process.terminate()
                process.wait(timeout=10)
            result["children"].append(
                {
                    "role": role,
                    "arguments": arguments,
                    "pid": process.pid,
                    "exit_code": process.returncode,
                    "forced_cleanup": forced,
                }
            )
            log.close()
        result["sources_after"] = {str(path): digest(path) for path in (source, ordinary)}
        result["processes_started"] = len(children)
        result["processes_ended"] = sum(item["exit_code"] is not None for item in result["children"])
        result["output_files"] = [str(path) for path in root.rglob("*.pdf")]
        if result["sources_before"] != result["sources_after"]:
            result["completed_case_count"] = 0
        (root / "capture.json").write_text(json.dumps(result, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
        assert result["sources_before"] == result["sources_after"]
        assert not result["output_files"], "cancelled output must not create a PDF"
    print("PASS: a cancelled startup print window does not receive ordinary open requests")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("executable", type=Path)
    parser.add_argument("output", type=Path, help="fresh owned evidence directory")
    parser.add_argument(
        "--case",
        choices=(
            "default",
            "named",
            "named-four",
            "named-four-opaque",
            "empty",
            "source-profile",
            "isolated-sfi",
            "isolated",
            "not-receiver",
            "pt-missing",
            "pt-unknown",
            "file-missing",
            "read-failure",
            "p-missing",
            "pt-three-empty",
            "pt-five",
        ),
        default="default",
    )
    parser.add_argument("--printer", default=NAMED_VIRTUAL_PRINTER)
    parser.add_argument(
        "--language", type=int, choices=(1033, 2052, 1028), default=1033, help="UI language for rejection cases"
    )
    parser.add_argument("--unique-evidence", action="store_true")
    args = parser.parse_args()
    output = args.output.resolve()
    if args.unique_evidence:
        output /= f"{os.getpid()}-{time.monotonic_ns()}"
    if args.case in (
        "default",
        "named",
        "named-four",
        "named-four-opaque",
        "empty",
        "source-profile",
        "isolated",
        "isolated-sfi",
    ):
        capture(args.executable.resolve(), output, "" if args.case == "default" else args.printer, args.case)
    elif args.case == "not-receiver":
        reverse_capture(args.executable.resolve(), output)
    else:
        print_error(args.executable.resolve(), output, args.case, args.language)


if __name__ == "__main__":
    main()
