"""Original UseInlineIME import/save and real Tools Restart through packaged windows."""

import argparse
import os
import shutil
import tempfile
from pathlib import Path

from support.app_package import menu_id, menus, read_settings
from support.observed_app import Process, wait_child

TEXT = {
    "en": (1033, "Use &Inline Mode IME", "Save Settings Now", "Restart"),
    "zh_CN": (2052, "使用内嵌模式输入法(&I)", "立即保存设置(N)", "重新启动(T)"),
    "zh_TW": (1028, "使用內嵌模式輸入法(&I)", "立即儲存設定(N)", "重新啟動(R)"),
}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--language", choices=TEXT, default="en")
    args = parser.parse_args()
    source = args.executable.resolve()
    language, caption, save_now, restart = TEXT[args.language]
    with tempfile.TemporaryDirectory(prefix="wxnotepad-ime-settings-") as name:
        folder = Path(name).resolve()
        executable = folder / source.name
        shutil.copy2(source, executable)
        shutil.copytree(source.parent / "locale", folder / "locale")
        children = folder / "children"
        children.mkdir()
        environment = dict(
            os.environ,
            PATH=str(source.parent) + os.pathsep + os.environ["PATH"],
            WXNOTEPAD_OBSERVE_ROOT=str(children),
        )
        config = folder / "wxnotepad.ini"
        sequence = 0

        def seed(save, enabled):
            option = "" if enabled is None else f"UseInlineIME={enabled}\n"
            config.write_text(
                f"[Settings]\nSaveSettings={save}\n{option}Unrelated=keep\n; retained comment\n"
                f"[Settings2]\nUILanguage={language}\n[Other]\nUseInlineIME=unrelated\n",
                encoding="utf-16",
                newline="\r\n",
            )

        def check(app, enabled):
            matches = [(key, item) for key, item in menus(app.state).items() if item["label"] == caption]
            assert len(matches) == 1, ("original localized IME command", caption, matches)
            identity, item = matches[0]
            assert item["checked"] == str(int(enabled)) and item["enabled"] == "1", (
                "imported/persisted IME preference reaches the real native menu",
                enabled,
                item,
            )
            return identity

        def start(enabled):
            nonlocal sequence
            sequence += 1
            app = Process(executable, folder / f"run-{sequence}", environment)
            try:
                check(app, enabled)
            except BaseException:
                app.stop()
                raise
            return app

        def toggle(app, enabled):
            before = config.read_bytes()
            app.choose(check(app, not enabled))
            check(app, enabled)
            assert config.read_bytes() == before, "mode toggle defers persistence to the ordinary save policy"

        def persisted(enabled, save):
            stored = read_settings(config)
            assert stored.getboolean("Settings", "UseInlineIME", fallback=True) == enabled
            assert stored.getboolean("Settings", "SaveSettings", fallback=True) == save
            assert stored["Settings"]["Unrelated"] == "keep"
            assert stored["Other"]["UseInlineIME"] == "unrelated"
            assert "; retained comment" in config.read_text(encoding="utf-16")

        # First tracer: a literal original Windowed setting must reach the live menu.
        seed(0, 0)
        before = config.read_bytes()
        app = start(False)
        try:
            toggle(app, True)
            app.close()
        finally:
            app.stop()
        assert config.read_bytes() == before, "disabled exit saving preserves the original configuration bytes"
        app = start(False)
        try:
            toggle(app, True)
            app.choose(menu_id(app.state, save_now))
            persisted(True, False)
            toggle(app, False)
            app.close()
        finally:
            app.stop()
        persisted(True, False)

        for save in (0, 1):
            seed(save, 0)
            app = start(False)
            child = None
            try:
                toggle(app, True)
                previous = {path.name for path in children.iterdir()}
                app.begin("menu", str(menu_id(app.state, restart)))
                child = wait_child(children, previous)
                assert child.process.pid != app.process.pid, "Tools Restart creates an independent native process"
                assert app.process.wait(timeout=15) == 0
                check(child, bool(save))
                child.close()
            finally:
                app.stop()
                if child:
                    child.stop()
            persisted(bool(save), bool(save))

        seed(1, None)
        app = start(True)
        try:
            toggle(app, False)
            app.close()
        finally:
            app.stop()
        persisted(False, True)
        app = start(False)
        try:
            app.close()
        finally:
            app.stop()
    print(f"PASS: {args.language} original IME default/import, explicit/disabled/exit saves and real Tools Restart")


if __name__ == "__main__":
    main()
