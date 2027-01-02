"""Public startup current-format switches preserve independent source decoding."""

import argparse
import subprocess
import sys
import tempfile
from pathlib import Path

from localization_native import Dialogs
from startup_options_process import native_ansi_page, start, summary
from support.app_package import bundle_application, environment, menu_id, settings


def current(executable, root):
    settings(executable.parent / "wxnotepad.ini", 1033, "WordWrap=0\n")
    source = root / "source 中文.txt"
    disk = b"caf\xe9\r\nsecond\n"
    source.write_bytes(disk)
    app = start(
        executable,
        root / "current",
        environment(executable, root / "children"),
        arguments=("-e", "windows-1252", "-w", str(source)),
        cwd=root,
    )
    try:
        assert app.state["encoding"] == "UTF-16LE" and app.state["bom"] == "1", summary(app.state)
        assert app.state["length"] == "14" and app.state["dirty"] == "0", summary(app.state)
        assert app.state["title"].startswith("*"), summary(app.state)
        assert app.state["can_undo"] == "0", summary(app.state)
        destination = root / "saved.txt"
        app.send("save", str(destination))
        assert destination.read_bytes() == b"\xff\xfe" + "café\r\nsecond\n".encode("utf-16-le")
        assert source.read_bytes() == disk
        app.close()
    finally:
        app.stop()
    for index, (disk, source_encoding, option, encoding, bom, saved) in enumerate(
        (
            (
                b"\xfe\xff" + "中文😀\r\n".encode("utf-16-be"),
                "utf16be",
                "-utf8",
                "UTF-8",
                "0",
                "中文😀\r\n".encode(),
            ),
            (
                b"\xef\xbb\xbf" + "中文😀\r\n".encode(),
                "utf8",
                "-w",
                "UTF-16LE",
                "1",
                b"\xff\xfe" + "中文😀\r\n".encode("utf-16-le"),
            ),
        )
    ):
        source.write_bytes(disk)
        app = start(
            executable,
            root / f"bom-source-{index}",
            environment(executable, root / "children"),
            arguments=(option, "-e", source_encoding, str(source)),
            cwd=root,
        )
        try:
            assert app.state["encoding"] == encoding and app.state["bom"] == bom, summary(app.state)
            assert app.state["length"] == "12" and app.state["dirty"] == "0", summary(app.state)
            assert app.state["can_undo"] == "0", summary(app.state)
            destination = root / f"bom-saved-{index}.txt"
            app.send("save", str(destination))
            assert destination.read_bytes() == saved
            assert source.read_bytes() == disk
            app.close()
        finally:
            app.stop()
    print("PASS: CP1252 source decoded independently of requested UTF-16LE BOM current format", flush=True)


def aliases(executable, root):
    settings(executable.parent / "wxnotepad.ini", 1033, "WordWrap=0\n")
    source = root / "aliases.txt"
    disk = b"caf\xe9\r\nsecond\n"
    source.write_bytes(disk)
    # Spellings are from pinned ParseCommandLineEncoding/ParseCommandLineOption,
    # not the candidate parser. Encoded literals use Python's independent codecs.
    cases = (
        ("utf8", "UTF-8", False, "utf-8", b""),
        ("UTF-8", "UTF-8", False, "utf-8", b""),
        ("uTf8-", "UTF-8", False, "utf-8", b""),
        ("utf8bom", "UTF-8", True, "utf-8", b"\xef\xbb\xbf"),
        ("utf-8-bom", "UTF-8", True, "utf-8", b"\xef\xbb\xbf"),
        ("utf8SIG", "UTF-8", True, "utf-8", b"\xef\xbb\xbf"),
        ("utf-8-sig", "UTF-8", True, "utf-8", b"\xef\xbb\xbf"),
        ("UTF8Signature", "UTF-8", True, "utf-8", b"\xef\xbb\xbf"),
        ("utf-8-signature", "UTF-8", True, "utf-8", b"\xef\xbb\xbf"),
        ("Unicode", "UTF-16LE", True, "utf-16-le", b"\xff\xfe"),
        ("Unicode-", "UTF-16LE", True, "utf-16-le", b"\xff\xfe"),
        ("UnicodeBOM", "UTF-16LE", True, "utf-16-le", b"\xff\xfe"),
        ("Unicode-sig", "UTF-16LE", True, "utf-16-le", b"\xff\xfe"),
        ("UnicodeLESignature", "UTF-16LE", True, "utf-16-le", b"\xff\xfe"),
        ("Unicode-LE-BOM", "UTF-16LE", True, "utf-16-le", b"\xff\xfe"),
        ("UTF16", "UTF-16LE", True, "utf-16-le", b"\xff\xfe"),
        ("UTF-16-LE", "UTF-16LE", True, "utf-16-le", b"\xff\xfe"),
        ("UTF16LE-", "UTF-16LE", True, "utf-16-le", b"\xff\xfe"),
        ("UTF16-LE-SIG", "UTF-16LE", True, "utf-16-le", b"\xff\xfe"),
        ("UTF-16LESignature", "UTF-16LE", True, "utf-16-le", b"\xff\xfe"),
        ("UnicodeBE", "UTF-16BE", True, "utf-16-be", b"\xfe\xff"),
        ("Unicode-BE-BOM", "UTF-16BE", True, "utf-16-be", b"\xfe\xff"),
        ("UnicodeBESIG", "UTF-16BE", True, "utf-16-be", b"\xfe\xff"),
        ("UTF16BE", "UTF-16BE", True, "utf-16-be", b"\xfe\xff"),
        ("UTF-16-BE-signature", "UTF-16BE", True, "utf-16-be", b"\xfe\xff"),
        ("UTF16-BE-", "UTF-16BE", True, "utf-16-be", b"\xfe\xff"),
    )
    prefixes = ("/", "-", "--") if sys.platform == "win32" else ("-", "--")
    for index, (alias, encoding, bom, codec, mark) in enumerate(cases):
        app = start(
            executable,
            root / f"alias-{index}",
            environment(executable, root / "children"),
            arguments=(prefixes[index % len(prefixes)] + alias, "-e", "windows-1252", str(source)),
            cwd=root,
        )
        try:
            assert app.state["encoding"] == encoding and app.state["bom"] == str(int(bom)), (alias, summary(app.state))
            assert app.state["length"] == "14" and app.state["dirty"] == "0", (alias, summary(app.state))
            assert app.state["can_undo"] == "0", (alias, summary(app.state))
            destination = root / f"alias-saved-{index}.txt"
            app.send("save", str(destination))
            assert destination.read_bytes() == mark + "café\r\nsecond\n".encode(codec), alias
            assert source.read_bytes() == disk
            app.close()
        finally:
            app.stop()
    print(
        "PASS: original Unicode/UTF aliases, hyphens, BOM suffixes, endianness and source/current independence",
        flush=True,
    )


def ansi(executable, root):
    settings(executable.parent / "wxnotepad.ini", 1033, "WordWrap=0\n")
    source = root / "ansi.txt"
    text = "中文😀café\r\n"
    disk = text.encode("utf-8")
    source.write_bytes(disk)
    page = native_ansi_page()
    if sys.platform == "win32":
        # Independent Win32 converter establishes the platform's original
        # best-fit/default-character result, including a surrogate pair.
        import ctypes

        kernel = ctypes.WinDLL("kernel32", use_last_error=True)
        kernel.WideCharToMultiByte.argtypes = [
            ctypes.c_uint,
            ctypes.c_uint,
            ctypes.c_wchar_p,
            ctypes.c_int,
            ctypes.c_void_p,
            ctypes.c_int,
            ctypes.c_void_p,
            ctypes.c_void_p,
        ]
        units = len(text.encode("utf-16-le")) // 2
        length = kernel.WideCharToMultiByte(page, 0, text, units, None, 0, None, None)
        assert length
        buffer = ctypes.create_string_buffer(length)
        assert kernel.WideCharToMultiByte(page, 0, text, units, buffer, length, None, None) == length
        expected = buffer.raw
        displayed = expected.decode("utf-8" if page == 65001 else f"cp{page}")
    else:
        expected = disk
        displayed = text
    prefixes = ("/", "-", "--") if sys.platform == "win32" else ("-", "--", "-")
    for index, alias in enumerate(("a", "ANSI", "mBcS")):
        app = start(
            executable,
            root / f"ansi-{index}",
            environment(executable, root / "children"),
            arguments=("-e", "utf8", prefixes[index] + alias, str(source)),
            cwd=root,
        )
        try:
            status = [value for key, value in app.state.items() if key.startswith("status.") and key.endswith(".text")]
            assert any(value.startswith("ANSI (") for value in status), (alias, summary(app.state))
            assert app.state["length"] == str(len(displayed.encode("utf-8"))), summary(app.state)
            assert app.state["bom"] == "0" and app.state["can_undo"] == "0", summary(app.state)
            assert app.state["title"].startswith("*"), summary(app.state)
            destination = root / f"ansi-saved-{index}.txt"
            app.send("save", str(destination))
            assert destination.read_bytes() == expected
            assert source.read_bytes() == disk, "Startup never writes the source"
            app.close()
        finally:
            app.stop()
    print("PASS: ANSI/MBCS native current identity, real character conversion and exact native saved bytes", flush=True)


def empty(executable, root):
    settings(executable.parent / "wxnotepad.ini", 1033, "WordWrap=0\n")
    source = root / "empty.txt"
    source.write_bytes(b"")
    for index, arguments in enumerate((("-e", "windows-1252", "-w"), ("-w", str(source)))):
        app = start(
            executable,
            root / f"empty-{index}",
            environment(executable, root / "children"),
            arguments=arguments,
            cwd=root,
        )
        try:
            assert app.state["encoding"] == "UTF-16LE" and app.state["bom"] == "1", summary(app.state)
            assert app.state["length"] == "0" and app.state["dirty"] == "0", summary(app.state)
            assert app.state["can_undo"] == app.state["can_redo"] == "0", summary(app.state)
            assert app.state["title"].startswith("*") == bool(index), summary(app.state)
            destination = root / f"empty-saved-{index}.txt"
            app.send("save", str(destination))
            assert destination.read_bytes() == b"\xff\xfe"
            assert source.read_bytes() == b""
            app.close()
        finally:
            app.stop()
    print("PASS: existing empty file versus new document retain original BOM/modified/history rules", flush=True)


def eol(executable, root):
    settings(executable.parent / "wxnotepad.ini", 1033, "WordWrap=0\n")
    source = root / "eol.txt"
    disk = b"caf\xe9\r\nnext\r\n"
    source.write_bytes(disk)
    app = start(
        executable,
        root / "eol",
        environment(executable, root / "children"),
        arguments=("-lf", "-g", "2,2", "-utf8bom", "-e", "windows-1252", str(source)),
        cwd=root,
    )
    try:
        assert app.state["encoding"] == "UTF-8" and app.state["bom"] == "1", summary(app.state)
        assert app.state["length"] == "11" and app.state["eol_mode"] == "2", summary(app.state)
        assert app.state["caret_position"] == "7" and app.state["dirty"] == "1", summary(app.state)
        assert app.state["can_undo"] == "1" and app.state["can_redo"] == "0", summary(app.state)
        assert source.read_bytes() == disk
        app.choose(menu_id(app.state, "Undo"))
        assert app.state["length"] == "13" and app.state["dirty"] == "0", summary(app.state)
        assert app.state["eol_mode"] == "2" and app.state["bom"] == "1", summary(app.state)
        assert app.state["can_undo"] == "0" and app.state["can_redo"] == "1", summary(app.state)
        undone = root / "undone.txt"
        app.send("save", str(undone))
        assert undone.read_bytes() == b"\xef\xbb\xbf" + "café\r\nnext\r\n".encode()
        app.choose(menu_id(app.state, "Redo"))
        assert app.state["length"] == "11" and app.state["dirty"] == "1", summary(app.state)
        destination = root / "eol-saved.txt"
        app.send("save", str(destination))
        assert destination.read_bytes() == b"\xef\xbb\xbf" + "café\nnext\n".encode()
        assert source.read_bytes() == disk
        app.close()
    finally:
        app.stop()
    cases = (
        (("-cr",), "a\rb\r", "1"),
        (("--LF",), "a\nb\n", "2"),
        (("-cr-lf",), "a\r\nb\r\n", "0"),
        (("-utf8bom", "-w", "-utf16be", "-cr", "-lf", "-CR-LF"), "a\r\nb\r\n", "0"),
    )
    source.write_bytes(b"a\r\nb\n")
    for index, (options, text, mode) in enumerate(cases):
        app = start(
            executable,
            root / f"eol-{index}",
            environment(executable, root / "children"),
            arguments=(*options, str(source)),
            cwd=root,
        )
        try:
            assert app.state["eol_mode"] == mode and app.state["dirty"] == "1", summary(app.state)
            assert app.state["can_undo"] == "1", summary(app.state)
            destination = root / f"eol-saved-{index}.txt"
            app.send("save", str(destination))
            assert destination.read_bytes() == (b"\xfe\xff" + text.encode("utf-16-be") if index == 3 else text.encode())
            assert source.read_bytes() == b"a\r\nb\n"
            app.close()
        finally:
            app.stop()
    app = start(
        executable,
        root / "eol-new",
        environment(executable, root / "children"),
        arguments=("-w", "-lf"),
        cwd=root,
    )
    try:
        assert app.state["length"] == app.state["dirty"] == app.state["can_undo"] == "0", summary(app.state)
        assert app.state["encoding"] == "UTF-16LE" and app.state["bom"] == "1", summary(app.state)
        assert app.state["eol_mode"] == "2" and not app.state["title"].startswith("*"), summary(app.state)
        app.close()
    finally:
        app.stop()
    print(
        "PASS: original EOL conversion, jump/format ordering, repeated flags, Undo/Redo and exact saved bytes",
        flush=True,
    )


def help_formats(executable, root):
    dialogs = Dialogs(root / "dialogs")
    for code, preference, title, usage in (
        ("en", 1033, "Command Line Help", "Usage: wxnotepad [options] [file]"),
        ("zh_CN", 2052, "命令行帮助", "用法：wxnotepad [选项] [文件]"),
        ("zh_TW", 1028, "命令列說明", "用法：wxnotepad [選項] [檔案]"),
    ):
        settings(executable.parent / "wxnotepad.ini", preference)
        with (root / f"help-{code}.log").open("wb") as log:
            process = subprocess.Popen(
                [str(executable), "-?"],
                cwd=root,
                env=environment(executable, root / "children", code),
                stdout=log,
                stderr=log,
            )
            try:
                window = dialogs.wait(process, title, message=usage)
                text = "\n".join(dialogs.texts(window))
                for option in (
                    "-a",
                    "-ansi",
                    "-mbcs",
                    "-w",
                    "-unicode",
                    "-utf16",
                    "-utf8",
                    "-cr",
                    "-lf",
                    "-crlf",
                    "-cr-lf",
                ):
                    assert option in text, (code, option, text)
                assert "-utf-16-be-signature" in text, (code, text)
                dialogs.answer(process, "ok", window=window)
                assert process.wait(timeout=10) == 0
            finally:
                if process.poll() is None:
                    process.terminate()
                    process.wait(timeout=10)
    print("PASS: delivered format switches documented in all three interface languages", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--cmake-dir", type=Path, required=True)
    parser.add_argument("--scenario", choices=("current", "aliases", "ansi", "empty", "eol", "help"), default="current")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="wxnotepad-startup-format-") as name:
        root = Path(name).resolve()
        executable = bundle_application(args.executable.resolve(), args.cmake_dir.resolve(), root / "bundle")
        {"current": current, "aliases": aliases, "ansi": ansi, "empty": empty, "eol": eol, "help": help_formats}[
            args.scenario
        ](executable, root)


if __name__ == "__main__":
    main()
