"""LaTeX input method import, native menu state and persistence across real processes."""

import argparse
import os
import shutil
import tempfile
from pathlib import Path

from support.app_package import menu_id, menus, read_settings
from support.observed_app import Process

TEXT = {
    "en": (1033, "Enable LaTe&X Input Method", "Save Settings Now", "Save Settings On Exit"),
    "zh_CN": (2052, "启用 LaTeX 输入法(&X)", "立即保存设置(N)", "退出时保存设置(X)"),
    "zh_TW": (1028, "開啟 LaTeX 輸入法(&L)", "立即儲存設定(N)", "離開時儲存設定(X)"),
}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--language", choices=TEXT, default="en")
    args = parser.parse_args()
    source = args.executable.resolve()
    language, caption, save_now, save_on_exit = TEXT[args.language]
    with tempfile.TemporaryDirectory(prefix="wxnotepad-latex-settings-") as name:
        folder = Path(name)
        executable = folder / source.name
        shutil.copy2(source, executable)
        if (source.parent / "locale").exists():
            shutil.copytree(source.parent / "locale", folder / "locale")
        environment = dict(os.environ, PATH=str(source.parent) + os.pathsep + os.environ["PATH"])
        config = folder / "wxnotepad.ini"
        run = 0

        def seed(save, enabled):
            option = "" if enabled is None else f"LaTeXInputMethod={enabled}\n"
            config.write_text(
                f"[Settings]\nSaveSettings={save}\n{option}Unrelated=keep\n; original comment\n"
                f"[Settings2]\nUILanguage={language}\n[Styles]\nUnrelatedStyle=保留\n",
                encoding="utf-16",
                newline="\r\n",
            )

        def start(enabled):
            nonlocal run
            run += 1
            app = Process(executable, folder / f"run-{run}", environment)
            try:
                items = menus(app.state)
                found = [identity for identity, item in items.items() if item["label"] == caption]
                assert len(found) == 1, ("Settings exposes the original Enable LaTeX Input Method command", caption)
                identity = found[0]
                assert items[identity]["checked"] == str(int(enabled)) and items[identity]["enabled"] == "1", items[
                    identity
                ]
                assert items[identity]["path"] == "5/6", "original position after Auto Completion Ignore Case"
            except BaseException:
                app.stop()
                raise
            return app, identity

        def toggle(app, identity, enabled):
            before_text = tuple(
                app.state[key] for key in ("length", "dirty", "caret_position", "selection_start", "selection_end")
            )
            before_config = config.read_bytes()
            app.choose(identity)
            assert menus(app.state)[identity]["checked"] == str(int(enabled))
            assert (
                tuple(
                    app.state[key] for key in ("length", "dirty", "caret_position", "selection_start", "selection_end")
                )
                == before_text
            )
            assert config.read_bytes() == before_config, "the toggle follows the normal deferred settings lifecycle"

        def persisted(enabled, save):
            stored = read_settings(config)
            assert stored.getboolean("Settings", "LaTeXInputMethod", fallback=False) == enabled
            assert stored.getboolean("Settings", "SaveSettings", fallback=True) == save
            assert stored["Settings"]["Unrelated"] == "keep" and stored["Styles"]["UnrelatedStyle"] == "保留"
            assert "; original comment" in config.read_text(encoding="utf-16")

        seed(0, 1)
        before = config.read_bytes()
        app, identity = start(True)
        try:
            assert config.read_bytes() == before, "observing the menu does not write settings"
            toggle(app, identity, False)
            app.choose(menu_id(app.state, save_now))
            persisted(False, False)
            toggle(app, identity, True)
            app.close()
        finally:
            app.stop()
        persisted(False, False)
        app, _ = start(False)
        try:
            app.close()
        finally:
            app.stop()

        for save, initial, changed_save in ((0, None, None), (1, 0, None), (0, 0, 1), (1, 1, 0)):
            seed(save, initial)
            app, identity = start(bool(initial))
            expected_save = save if changed_save is None else changed_save
            try:
                if changed_save is not None:
                    app.choose(menu_id(app.state, save_on_exit))
                    assert menus(app.state)[menu_id(app.state, save_on_exit)]["checked"] == str(expected_save)
                toggle(app, identity, not initial)
                app.close()
            finally:
                app.stop()
            expected = not initial if expected_save else bool(initial)
            persisted(expected, bool(expected_save))
            app, _ = start(expected)
            try:
                app.close()
            finally:
                app.stop()
    print(f"PASS: {args.language} original LaTeX menu, import/default, explicit/exit saves and restarted live state")


if __name__ == "__main__":
    main()
