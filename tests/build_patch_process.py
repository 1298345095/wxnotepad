"""Shown-app INI/Make/Diff localization, original defaults, exact save and restart."""

import argparse
import os
import shutil
import tempfile
import time
from pathlib import Path

from localization_package import Process, menu_id, menus
from resource_process import native_edit, wait_state

LANGUAGES = {
    "en": (1033, "Automatic", ["Ini Config File", "Makefile", "Diff File"]),
    "zh_CN": (2052, "自动(A)", ["Ini 配置文件", "Makefile", "Diff 文件"]),
    "zh_TW": (1028, "自動(A)", ["Ini 設定檔案", "Makefile", "Diff 檔案"]),
}


def progress(context, stage):
    print(f"BUILD-PATCH mono={time.monotonic():.6f} {context} stage={stage}", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--language", choices=LANGUAGES, default="en")
    parser.add_argument("--gdi", action="store_true")
    args = parser.parse_args()
    source = args.executable.resolve()
    language, automatic, titles = LANGUAGES[args.language]
    with tempfile.TemporaryDirectory(prefix="wxnotepad-build-patch-") as directory:
        folder = Path(directory)
        reports = os.environ.get("WXNOTEPAD_DISPLAY_LOG_DIR")
        observations = Path(reports) / folder.name if reports else folder
        observations.mkdir(parents=True, exist_ok=True)
        progress(f"language={args.language} workspace={folder} observations={observations}", "prepare")
        executable = folder / source.name
        shutil.copy2(source, executable)
        shutil.copytree(source.parent / "locale", folder / "locale")
        environment = dict(os.environ, PATH=str(source.parent) + os.pathsep + os.environ["PATH"])
        config = folder / "Notepad4.ini"
        for extension, identity, title, text in zip(
            ["ini", "mak", "diff"],
            [48, 45, 50],
            titles,
            [
                "; 界\r\n[section]\nkey=value\n",
                "all:\r\n\tcommand 界\n",
                "--- a/界\r\n+++ b/界\n@@ -1 +1 @@\n-old\n+new\n",
            ],
        ):
            config.write_text(
                "[Settings]\nSaveSettings=0\nWordWrap=0\nDetectIndentation=0\nWarnLineEndings=0\n"
                "TabWidth=7\nIndentWidth=3\nTabsAsSpaces=1\n"
                f"RenderingTechnology={0 if args.gdi else 1}\n"
                f"[Settings2]\nUILanguage={language}\n[Styles]\nDefaultScheme={identity}\n"
                "FavoriteSchemes=50 48 45\nAutoSelect=1\n[Unrelated]\nRetained=保留\n",
                encoding="utf-16",
            )
            path = folder / ("case." + extension)
            original = text.encode("utf-8")
            path.write_bytes(original)
            for restart in range(2):
                context = f"language={args.language} extension={extension} identity={identity} restart={restart}"
                progress(context, "startup-begin")
                app = Process(executable, observations / f"{extension}-{restart}", environment, path)
                progress(context, f"startup-ready pid={app.process.pid}")
                try:
                    assert int(app.state["length"]) == len(original) + restart, app.state
                    if os.name == "nt":
                        assert menus(app.state)[menu_id(app.state, "Direct2D")]["checked"] == str(int(not args.gdi))
                    assert (app.state["tab_width"], app.state["use_tabs"]) == (
                        ("4", "1") if extension == "mak" else ("7", "0")
                    ), app.state
                    progress(context, "scheme-begin")
                    app.scheme(title)
                    progress(context, "scheme-complete")
                    assert app.state["scheme_override"] == title, app.state
                    assert app.state["dirty"] == "0" and app.state["encoding"] == "UTF-8"
                    progress(context, "automatic-begin")
                    app.choose(menu_id(app.state, automatic))
                    progress(context, "automatic-complete")
                    assert app.state["scheme_override"] == "", app.state
                    if restart == 0:
                        progress(context, "native-edit-begin")
                        native_edit(app.process, app.state)
                        app.state = wait_state(app.folder, app.process, lambda state: state["dirty"] == "1")
                        progress(context, "native-edit-complete")
                        progress(context, "save-begin")
                        app.send("save")
                        progress(context, "save-complete")
                    assert path.read_bytes() == b"X" + original
                    progress(context, "close-begin")
                    app.close()
                    progress(context, "close-complete")
                finally:
                    progress(context, "stop-begin")
                    app.stop()
                    progress(context, "stop-complete")
            # Original DefaultScheme identities also survive an unknown extension
            # with automatic classification disabled, in a fresh actual process.
            config.write_text(
                config.read_text(encoding="utf-16").replace("AutoSelect=1", "AutoSelect=0"), encoding="utf-16"
            )
            unknown = folder / "case.unknown"
            unknown.write_bytes(original)
            context = f"language={args.language} extension={extension} identity={identity} restart=default"
            progress(context, "startup-begin")
            app = Process(executable, observations / f"{extension}-default", environment, unknown)
            progress(context, f"startup-ready pid={app.process.pid}")
            try:
                assert title in app.state["document_status"], app.state
                assert config.read_text(encoding="utf-16").find(f"DefaultScheme={identity}") >= 0
                progress(context, "close-begin")
                app.close()
                progress(context, "close-complete")
            finally:
                progress(context, "stop-begin")
                app.stop()
                progress(context, "stop-complete")
            saved = config.read_text(encoding="utf-16")
            assert "[Unrelated]\nRetained=保留\n" in saved and "FavoriteSchemes=50 48 45" in saved, saved
            progress(context, "settings-verified")
    print(f"PASS: {args.language} INI/Make/Diff actual-app menus, original identities/defaults/tabs, save and restart")


if __name__ == "__main__":
    main()
