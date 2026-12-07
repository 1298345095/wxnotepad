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
EM_SETSEL = 0x00B1
EM_REPLACESEL = 0x00C2
BM_CLICK = 0x00F5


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


def missing_printer(executable, root):
    from localization_native import Dialogs

    assert sys.platform == "win32" and os.environ.get("WXNOTEPAD_STARTUP_PRINT_TEST_VM") == "1"
    root.mkdir(parents=True, exist_ok=False)
    source = root / "A.txt"
    source.write_bytes(b"The missing-printer request must never print this file.\r\n")
    config = root / "Notepad4.ini"
    config.write_text("[Settings2]\nUILanguage=1033\n", encoding="utf-8")
    arguments = [str(executable), "--config", str(config), "/z", "notepad.exe", "/pt", str(source)]
    result = {"arguments": arguments, "source_before": digest(source), "executable_sha256": digest(executable)}
    process = None
    try:
        with (root / "application.log").open("xb") as log:
            process = subprocess.Popen(arguments, cwd=root, stdout=log, stderr=subprocess.STDOUT)
            result["pid"] = process.pid
            native = Dialogs(root)
            dialog = native.wait(process, "Command Line Error")
            result["feedback"] = native.texts(dialog)
            native.click(dialog, "OK", posted=True)
            result["exit_code"] = process.wait(timeout=10)
            assert "Use /pt <file> <printer> with exactly two arguments." in result["feedback"], result
            assert result["exit_code"] == 2, "invalid /pt arguments end the request"
    finally:
        result["source_after"] = digest(source)
        result["forced_cleanup"] = process is not None and process.poll() is None
        if result["forced_cleanup"]:
            process.terminate()
            process.wait(timeout=10)
        (root / "capture.json").write_text(json.dumps(result, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
        assert result["source_before"] == result["source_after"]
    print("PASS: /pt without its printer reports the exact argument contract and exits failure")


def capture(executable, root):
    assert sys.platform == "win32" and os.environ.get("WXNOTEPAD_STARTUP_PRINT_TEST_VM") == "1", (
        "real printing requires the explicitly isolated Windows VM"
    )
    assert default_printer() == VIRTUAL_PRINTER, "only the default virtual PDF printer may receive a job"
    root.mkdir(parents=True, exist_ok=False)
    source = root / "A.txt"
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
    arguments = [str(executable), "/n", "--config", str(config), "/z", "notepad.exe", "/p", str(source)]
    result = {"arguments": arguments, "executable_sha256": digest(executable), "source_before": digest(source)}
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
                raise AssertionError("the actual application rejected /z /p instead of printing the requested file")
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
                    break
                except FileNotFoundError, PermissionError:
                    if time.monotonic() >= deadline:
                        raise
                    time.sleep(0.05)
    finally:
        result["source_after"] = digest(source)
        result["output_exists"] = output.exists()
        result["forced_cleanup"] = process is not None and process.poll() is None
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
    parser.add_argument("--case", choices=("default", "pt-missing"), default="default")
    parser.add_argument("--unique-evidence", action="store_true")
    args = parser.parse_args()
    run = capture if args.case == "default" else missing_printer
    output = args.output.resolve()
    if args.unique_evidence:
        output /= f"{os.getpid()}-{time.monotonic_ns()}"
    run(args.executable.resolve(), output)


if __name__ == "__main__":
    main()
