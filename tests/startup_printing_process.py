"""VM-only real /z /p capture; verify its PDF with verify_startup_print_pdf.py."""

import argparse
import ctypes
import hashlib
import json
import os
import subprocess
import sys
import time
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


def print_error(executable, root, case):
    from localization_native import Dialogs

    assert sys.platform == "win32" and os.environ.get("WXNOTEPAD_STARTUP_PRINT_TEST_VM") == "1"
    root.mkdir(parents=True, exist_ok=False)
    source = root / "A.txt"
    source.write_bytes(b"The missing-printer request must never print this file.\r\n")
    config = root / "Notepad4.ini"
    config.write_text("[Settings2]\nUILanguage=1033\n", encoding="utf-8")
    arguments = [str(executable), "--config", str(config), "/z", "notepad.exe", "/pt", str(source)]
    expected = "Use /pt <file> <printer> with two or four arguments."
    expected_title = "Command Line Error"
    if case == "pt-unknown":
        arguments.append(UNKNOWN_PRINTER)
        expected = f'The printer "{UNKNOWN_PRINTER}" is not available.'
        expected_title = "Print"
    result = {
        "case": case,
        "expected_cases": [case],
        "arguments": arguments,
        "source_before": digest(source),
        "executable_sha256": digest(executable),
        "completed_case_count": 0,
    }
    process = None
    try:
        with (root / "application.log").open("xb") as log:
            process = subprocess.Popen(arguments, cwd=root, stdout=log, stderr=subprocess.STDOUT)
            result["pid"] = process.pid
            native = Dialogs(root)
            dialog = Native(process).dialog()
            result["feedback_title"] = native.title(dialog)
            result["feedback"] = native.texts(dialog)
            native.click(dialog, "OK", posted=True)
            result["exit_code"] = process.wait(timeout=10)
            assert expected in result["feedback"] and result["feedback_title"] == expected_title, result
            assert result["exit_code"] == 2, "invalid /pt requests end the request"
            result["completed_case_count"] = 1
    finally:
        result["source_after"] = digest(source)
        result["forced_cleanup"] = process is not None and process.poll() is None
        result["processes_started"] = int(process is not None)
        result["processes_ended"] = int(process is not None and process.poll() is not None)
        if result["forced_cleanup"]:
            process.terminate()
            process.wait(timeout=10)
        (root / "capture.json").write_text(json.dumps(result, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
        assert result["source_before"] == result["source_after"]
    print("PASS:", case, "reports its exact feedback and exits failure")


def capture(executable, root, printer="", four_operands=False):
    assert sys.platform == "win32" and os.environ.get("WXNOTEPAD_STARTUP_PRINT_TEST_VM") == "1", (
        "real printing requires the explicitly isolated Windows VM"
    )
    assert default_printer() == VIRTUAL_PRINTER, "only the default virtual PDF printer may receive a job"
    assert not printer or printer == NAMED_VIRTUAL_PRINTER, "only the owned virtual queue may receive a named job"
    root.mkdir(parents=True, exist_ok=False)
    source = root / ("请求 文件測試.txt" if printer else "A.txt")
    source.write_bytes(
        "\r\n".join(f"A381-LINE-{line:04d} alpha page-order sentinel" for line in range(1, 241)).encode()
    )
    config = root / "Notepad4.ini"
    config.write_text(
        "[Settings]\nPrintHeader=3\nPrintFooter=1\nPrintZoom=100\n"
        "[Settings2]\nUILanguage=1033\nReuseWindow=0\nSingleFileInstance=0\n",
        encoding="utf-8",
    )
    output = root / "output.pdf"
    arguments = [str(executable), "/n", "--config", str(config), "/z", "notepad.exe"]
    arguments += ["/pt", str(source), printer] if printer else ["/p", str(source)]
    if four_operands:
        assert printer, "compatibility metadata belongs to the named /pt form"
        arguments += ["", ""]
    case = "named-four" if four_operands else "named" if printer else "default"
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
    try:
        with (root / "application.log").open("xb") as log:
            process = subprocess.Popen(arguments, cwd=root, stdout=log, stderr=subprocess.STDOUT)
            result["pid"] = process.pid
            native = Native(process)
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
        (root / "capture.json").write_text(json.dumps(result, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
        assert result["source_before"] == result["source_after"], "startup printing must preserve source file bytes"
    print("PASS: /z /p produced a real PDF, preserved source bytes and exited without a remaining window")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("executable", type=Path)
    parser.add_argument("output", type=Path, help="fresh owned evidence directory")
    parser.add_argument(
        "--case", choices=("default", "named", "named-four", "pt-missing", "pt-unknown"), default="default"
    )
    parser.add_argument("--printer", default=NAMED_VIRTUAL_PRINTER)
    parser.add_argument("--unique-evidence", action="store_true")
    args = parser.parse_args()
    output = args.output.resolve()
    if args.unique_evidence:
        output /= f"{os.getpid()}-{time.monotonic_ns()}"
    if args.case in ("default", "named", "named-four"):
        capture(
            args.executable.resolve(),
            output,
            args.printer if args.case != "default" else "",
            args.case == "named-four",
        )
    else:
        print_error(args.executable.resolve(), output, args.case)


if __name__ == "__main__":
    main()
