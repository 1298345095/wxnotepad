"""Original scheme identities/default/detection through the actual shown application."""

import argparse
import faulthandler
import os
import shutil
import tempfile
import time
from pathlib import Path

from localization_package import Process, menu_id, menus


def progress(context, stage):
    print(f"SCHEME mono={time.monotonic():.6f} {context} stage={stage}", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    args = parser.parse_args()
    source = args.executable.resolve()
    with tempfile.TemporaryDirectory(prefix="wxnotepad-scheme-process-") as name:
        folder = Path(name)
        reports = os.environ.get("WXNOTEPAD_DISPLAY_LOG_DIR")
        observations = Path(reports) / folder.name if reports else folder
        observations.mkdir(parents=True, exist_ok=True)
        progress(f"workspace={folder} observations={observations}", "prepare")
        executable = folder / source.name
        shutil.copy2(source, executable)
        if (source.parent / "locale").exists():
            shutil.copytree(source.parent / "locale", folder / "locale")
        environment = dict(os.environ, PATH=str(source.parent) + os.pathsep + os.environ["PATH"])
        config = folder / "Notepad4.ini"
        unknown = folder / "input.unknown"
        cpp = folder / "input.cpp"
        unknown.write_bytes(b"data\n")
        cpp.write_bytes(b"int value;\n")
        run = 0
        for identity, language in (
            (32, "Python"),
            (54, "JSON"),
            (5, "Resource Script"),
            (197, "2nd Text File"),
            (196, "ANSI Art"),
        ):
            for automatic in (0, 1):
                for save in (0, 1):
                    config.write_text(
                        f"[Settings]\nSaveSettings={save}\nWarnLineEndings=0\n"
                        "UnrelatedSetting=keep\n[Settings2]\nUILanguage=1033\n"
                        f"[Styles]\nDefaultScheme={identity}\nAutoSelect={automatic}\n"
                        "FavoriteSchemes=999 67 1\nUnrelatedStyle=保留\n",
                        encoding="utf-16",
                    )
                    for restart in range(2):
                        run += 1
                        context = f"identity={identity} automatic={automatic} save={save} restart={restart} run={run}"
                        progress(context, "startup-begin")
                        app = Process(executable, observations / f"run-{run}", environment, unknown)
                        progress(context, f"startup-ready pid={app.process.pid}")
                        try:
                            assert language in app.state["document_status"], (identity, app.state)
                            assert menus(app.state)[menu_id(app.state, "Automatic")]["checked"] == "1"
                            if identity == 54:
                                assert (app.state["tab_width"], app.state["use_tabs"]) == ("2", "0"), app.state
                            if restart == 0:
                                progress(context, "scheme-begin")
                                app.scheme("C/C++")
                                progress(context, "scheme-complete")
                                assert app.state["scheme_override"] == "C/C++"
                                assert "C/C++ (override)" in app.state["document_status"], app.state
                                renamed = folder / "saved.unknown"
                                progress(context, "save-begin")
                                app.send("save", str(renamed))
                                progress(context, "save-complete")
                                assert renamed.read_bytes() == unknown.read_bytes() == b"data\n"
                                progress(context, "revert-begin")
                                app.choose(menu_id(app.state, "Revert"))
                                progress(context, "revert-complete")
                                assert "C/C++ (override)" in app.state["document_status"], app.state
                                assert app.state["dirty"] == "0" and app.state["length"] == "5", app.state
                                progress(context, "open-begin")
                                app.send("open", str(cpp))
                                progress(context, "open-complete")
                                expected = "C/C++" if automatic else language
                                assert expected in app.state["document_status"], (automatic, app.state)
                                assert menus(app.state)[menu_id(app.state, "Automatic")]["checked"] == "1"
                                progress(context, "new-begin")
                                app.choose(menu_id(app.state, "New"))
                                progress(context, "new-complete")
                                assert language in app.state["document_status"] and app.state["length"] == "0"
                                assert app.state["dirty"] == "0" and app.state["document_path"] == ""
                                progress(context, "save-settings-begin")
                                app.choose(menu_id(app.state, "Save Settings Now"))
                                progress(context, "save-settings-complete")
                            progress(context, "close-begin")
                            app.close()
                            progress(context, "close-complete")
                        finally:
                            progress(context, "stop-begin")
                            app.stop()
                            progress(context, "stop-complete")
                        saved = config.read_text(encoding="utf-16")
                        assert f"DefaultScheme={identity}" in saved, saved
                        assert ("AutoSelect=0" in saved) == (automatic == 0), saved
                        assert "FavoriteSchemes=999 67 1" in saved and "UnrelatedStyle=保留" in saved, saved
                        assert "UnrelatedSetting=keep" in saved and ("SaveSettings=0" in saved) == (save == 0), saved
                        progress(context, "settings-verified")
        assert unknown.read_bytes() == b"data\n" and cpp.read_bytes() == b"int value;\n"
    print("PASS: original stable IDs/default/favorites, New/Open/Save/Reload, menu checks and settings restart")


if __name__ == "__main__":
    faulthandler.dump_traceback_later(80)
    try:
        main()
    finally:
        faulthandler.cancel_dump_traceback_later()
