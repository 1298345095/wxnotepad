"""Verify recent history through independent application processes and saved INI bytes."""

import configparser
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

from english_settings import english_settings
from support.observed_app import Application


def main():
    source = Path(sys.argv[1]).resolve()
    probe_source = Path(sys.argv[2]).resolve()
    with tempfile.TemporaryDirectory(prefix="wxnotepad-recent-process-", dir=source.parent) as name:
        folder = Path(name)
        executable = folder / source.name
        shutil.copy2(source, executable)
        probe = folder / probe_source.name
        shutil.copy2(probe_source, probe)
        environment = dict(os.environ, PATH=str(source.parent) + os.pathsep + os.environ["PATH"])
        seed = folder / "wxnotepad.ini-default"
        seed.write_text(
            english_settings(
                "[Settings]\nSaveRecentFiles=65\nSaveSettings=0\nUnrelatedSetting=keep\n[Styles]\nUnrelatedStyle=keep\n"
            ),
            encoding="utf-16",
        )
        first = folder / "first.txt"
        first.write_bytes(b"first")
        app = Application(executable, folder, environment, first)
        try:
            app.close()
            saved = (folder / "wxnotepad.ini").read_text(encoding="utf-16")
            assert "[Recent Files]" in saved and "first.txt" in saved, saved
            assert (
                "SaveRecentFiles=65" in saved and "UnrelatedSetting=keep" in saved and "UnrelatedStyle=keep" in saved
            ), saved
            if os.name != "nt" or source.drive.lower() != Path(os.environ["WINDIR"]).drive.lower():
                assert any(line in saved for line in ('01="first.txt"', '01=".\\first.txt"', '01="./first.txt"')), saved
        finally:
            app.stop()

        def history():
            document = configparser.ConfigParser(interpolation=None)
            document.read(folder / "wxnotepad.ini", encoding="utf-16")
            return [
                Path(value.removeprefix('"').removesuffix('"').replace("\\", os.sep)).name
                for value in document["Recent Files"].values()
            ]

        def restart(paths):
            result = subprocess.run(
                [str(probe), "--history", *(str(path) for path in paths)],
                env=environment,
                stdout=subprocess.PIPE,
                stderr=subprocess.STDOUT,
                text=True,
            )
            assert result.returncode == 0, result.stdout

        restart([first])
        if os.name != "nt":
            actual = folder / "real"
            (actual / "child").mkdir(parents=True)
            alias = folder / "alias"
            alias.symlink_to(actual / "child", target_is_directory=True)
            selected = actual / "same.txt"
            selected.write_bytes(b"selected")
            (folder / "same.txt").write_bytes(b"wrong")
            app = Application(executable, folder, environment, alias / ".." / "same.txt")
            try:
                assert app.state["length"] == "8", app.state
                app.close()
                restart([selected, first])
            finally:
                app.stop()

            # POSIX keeps this final space as part of the filename. The literal
            # bytes distinguish it from the otherwise identical unspaced path.
            spaced = folder / "report "
            spaced.write_bytes(b"trailing-space document")
            (folder / "report").write_bytes(b"different unspaced document")
            ini = folder / "wxnotepad.ini"
            ini.write_text(
                english_settings("[Settings]\nSaveSettings=0\nSaveRecentFiles=65\n[Recent Files]\n01=report \n"),
                encoding="utf-16",
            )
            restart([spaced])
            app = Application(executable, folder, environment, first)
            try:
                app.close()
                restart([first, spaced])
                assert '02="report "' in ini.read_text(encoding="utf-16"), repr(ini.read_bytes())
                assert spaced.read_bytes() == b"trailing-space document"
                assert (folder / "report").read_bytes() == b"different unspaced document"
            finally:
                app.stop()
            ini.write_text(
                english_settings("[Settings]\nSaveSettings=0\nSaveRecentFiles=65\n[Recent Files]\n01=first.txt\n"),
                encoding="utf-16",
            )
            app = Application(executable, folder, environment, spaced)
            try:
                assert app.state["length"] == "23", app.state
                app.close()
                restart([spaced, first])
                assert '01="report "' in ini.read_text(encoding="utf-16"), repr(ini.read_bytes())
            finally:
                app.stop()
            ini.write_text(
                english_settings("[Settings]\nSaveSettings=0\nSaveRecentFiles=65\n[Recent Files]\n01=first.txt\n"),
                encoding="utf-16",
            )
            print("PASS: literal POSIX trailing-space filenames survive legacy INI load, merge-save and restart")
        second, third = folder / "second.txt", folder / "third.txt"
        second.write_bytes(b"second")
        third.write_bytes(b"third")
        observe_a, observe_b = folder / "a", folder / "b"
        observe_a.mkdir()
        observe_b.mkdir()
        first_process = Application(executable, observe_a, environment, second)
        second_process = Application(executable, observe_b, environment, third)
        try:
            first_process.close()
            second_process.close()
            assert history() == ["third.txt", "first.txt", "second.txt"], history()
            restart([third, first, second])
        finally:
            first_process.stop()
            second_process.stop()
        print("PASS: restart and sequential closes preserve each process's additions with original MergeSave order")
        ini = folder / "wxnotepad.ini"
        ini.write_text(
            english_settings(f"[Settings]\nSaveSettings=0\nUnrelatedSetting=keep\n[Recent Files]\n01={first}\n"),
            encoding="utf-16",
        )
        restart([])
        app = Application(executable, folder, environment, third)
        try:
            app.close()
            assert history() == ["first.txt"], history()
            restart([])
        finally:
            app.stop()
        print("PASS: remember defaults Off, ignores stored history and retains previous persisted section")
        fixtures = [folder / f"capacity-{index:02}.txt" for index in range(45)]
        for path in fixtures:
            path.write_bytes(b"capacity")
        entries = "".join(f"{index + 1:02}={path}\n" for index, path in enumerate(fixtures))
        ini.write_text(
            english_settings(
                "[Settings]\nSaveRecentFiles=81\n[Settings2]\nPortableMyDocs=0\n[Recent Files]\n" + entries
            ),
            encoding="utf-16",
        )
        restart(fixtures[:40])
        app = Application(executable, folder, environment, fixtures[40])
        try:
            app.close()
            expected = [fixtures[40], *fixtures[:39]]
            assert history() == [path.name for path in expected], history()
            restart(expected)
            assert "SaveRecentFiles=81" in ini.read_text(encoding="utf-16")
        finally:
            app.stop()
        app = Application(executable, folder, environment)
        try:
            app.named_menu("Settings", "Remember Recent Files")
            app.close()
            assert "SaveRecentFiles=80" in ini.read_text(encoding="utf-16")
            assert history() == [path.name for path in expected], history()
            restart([])
        finally:
            app.stop()
        app = Application(executable, folder, environment)
        try:
            app.named_menu("Settings", "Remember Recent Files")
            app.close()
            assert "SaveRecentFiles=81" in ini.read_text(encoding="utf-16")
            restart(expected)
        finally:
            app.stop()
        print("PASS: native Remember Recent Files menu changes only encoded remember bit and retains capacity/history")
        ini.write_text(english_settings("[Settings]\nSaveRecentFiles=3\n[Recent Files]\n" + entries), encoding="utf-16")
        restart(fixtures[:32])
        print("PASS: encoded capacity40 loads/evicts forty entries; encoded3 uses original minimum32")
        upper = folder / "FIRST.TXT"
        if os.name != "nt":
            upper.write_bytes(b"distinct case")
        ini.write_text(
            english_settings(
                f"[Settings]\nSaveRecentFiles=65\n[Settings2]\nRelativeFileMRU=0\n[Recent Files]\n01={upper}\n"
            ),
            encoding="utf-16",
        )
        app = Application(executable, folder, environment, first)
        try:
            app.close()
            restart([upper] if os.name == "nt" else [first, upper])
        finally:
            app.stop()
        print("PASS: Windows ordinal case dedup retains stored spelling; case-sensitive hosts retain distinct paths")
        if os.name == "nt":
            import ctypes
            import uuid
            from ctypes import wintypes

            shell = ctypes.WinDLL("shell32")
            ole = ctypes.WinDLL("ole32")
            token = (ctypes.c_ubyte * 16).from_buffer_copy(uuid.UUID("fdd39ad0-238f-46af-adb4-6c85480369c7").bytes_le)
            documents = ctypes.c_void_p()
            shell.SHGetKnownFolderPath.argtypes = [
                ctypes.c_void_p,
                wintypes.DWORD,
                wintypes.HANDLE,
                ctypes.POINTER(ctypes.c_void_p),
            ]
            ole.CoTaskMemFree.argtypes = [ctypes.c_void_p]
            assert shell.SHGetKnownFolderPath(ctypes.byref(token), 0, None, ctypes.byref(documents)) == 0
            try:
                documents_path = Path(ctypes.wstring_at(documents))
            finally:
                ole.CoTaskMemFree(documents)
            with tempfile.TemporaryDirectory(prefix="wxnotepad-recent-", dir=documents_path) as documents_name:
                document = Path(documents_name) / "portable.txt"
                document.write_bytes(b"portable Documents")
                ini.write_text(english_settings("[Settings]\nSaveRecentFiles=65\n"), encoding="utf-16")
                app = Application(executable, folder, environment, document)
                try:
                    app.close()
                    assert "%CSIDL:MYDOCUMENTS%" in ini.read_text(encoding="utf-16")
                    restart([document])
                finally:
                    app.stop()
            environment["WXNOTEPAD_RECENT_FIXTURE"] = str(folder)
            ini.write_text(
                english_settings(
                    "[Settings]\nSaveRecentFiles=65\n[Recent Files]\n01=%WXNOTEPAD_RECENT_FIXTURE%\\first.txt\n"
                ),
                encoding="utf-16",
            )
            restart([first])
            print("PASS: portable Documents token and environment expansion resolve through native restart chooser")
        environment["WXNOTEPAD_RECENT_LABEL"] = "expanded"
        with tempfile.TemporaryDirectory(prefix="wxnotepad-literal-history-") as literal_folder:
            token = "%WXNOTEPAD_RECENT_LABEL%" if os.name == "nt" else "$WXNOTEPAD_RECENT_LABEL"
            literal = Path(literal_folder).resolve() / f"item-{token}.txt"
            literal.write_bytes(b"literal name")
            (literal.parent / "item-expanded.txt").write_bytes(b"second file")
            ini.write_text(english_settings("[Settings]\nSaveRecentFiles=65\n"), encoding="utf-16")
            app = Application(executable, folder, environment, literal)
            try:
                app.close()
                restart([literal])
                literal.unlink()
                restart([literal])
            finally:
                app.stop()
        print("PASS: recent file with a literal environment variable name survives restart")
    print("PASS: remembered recent history saves independently of SaveSettings")


if __name__ == "__main__":
    main()
