"""Actual shown-app CSS/SQL startup, localized menus, native edit, save and restart."""

import argparse
import os
import shutil
import tempfile
from pathlib import Path

from resource_process import native_edit, wait_state
from support.app_package import menu_id, menus
from support.observed_app import Process

LANGUAGES = {
    "en": (
        1033,
        "Automatic",
        "CSS Style Sheet",
        ["CSS Style Sheet", "SCSS Style Sheet", "Less Style Sheet", "HSS Style Sheet", "SQL Query"],
    ),
    "zh_CN": (2052, "自动(A)", "CSS 样式表(H)", ["CSS 样式表", "SCSS 样式表", "Less 样式表", "HSS 样式表", "SQL 查询"]),
    "zh_TW": (1028, "自動(A)", "CSS 樣式表(H)", ["CSS 樣式表", "SCSS 樣式表", "Less 樣式表", "HSS 樣式表", "SQL 查詢"]),
}

QUICK_CAPTIONS = {
    "en": ["CSS Style Sheet", "SCSS Style Sheet", "Less Style Sheet", "HSS Style Sheet"],
    "zh_CN": ["CSS 样式表(H)", "SCSS 样式表(S)", "Less 样式表(L)", "HSS 样式表(H)"],
    "zh_TW": ["CSS 樣式表(H)", "SCSS 樣式表(S)", "Less 樣式表(L)", "HSS 樣式表(H)"],
}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--language", choices=LANGUAGES, default="en")
    args = parser.parse_args()
    source = args.executable.resolve()
    language, automatic, family, titles = LANGUAGES[args.language]
    with tempfile.TemporaryDirectory(prefix="wxnotepad-css-sql-") as directory:
        folder = Path(directory)
        executable = folder / source.name
        shutil.copy2(source, executable)
        shutil.copytree(source.parent / "locale", folder / "locale")
        environment = dict(os.environ, PATH=str(source.parent) + os.pathsep + os.environ["PATH"])
        config = folder / "wxnotepad.ini"
        config.write_text(
            "[Settings]\nSaveSettings=0\nWordWrap=0\nDetectIndentation=0\nWarnLineEndings=0\n"
            f"[Settings2]\nUILanguage={language}\n[Unrelated]\nRetained=保留\n",
            encoding="utf-16",
        )
        for variant, (extension, name) in enumerate(zip(["css", "scss", "less", "hss", "sql"], titles)):
            path = folder / ("case." + extension)
            original = (
                "/* 界 */\r\na { color: red; }\n" if extension != "sql" else "-- 界\r\nSELECT COUNT(*) FROM sample;\n"
            ).encode("utf-8")
            path.write_bytes(original)
            for restart in range(2):
                app = Process(executable, folder / f"{extension}-{restart}", environment, path)
                try:
                    assert int(app.state["length"]) == len(original) + restart, app.state
                    choices = menus(app.state)
                    family_ids = [
                        identity for identity, item in choices.items() if item["label"].replace("&", "") == family
                    ]
                    assert family_ids, (family, choices)
                    family_id = min(family_ids, key=lambda identity: choices[identity]["path"].count("/"))
                    family_path = choices[family_id]["path"]
                    children = [
                        item["label"].replace("&", "")
                        for item in choices.values()
                        if item["path"].rsplit("/", 1)[0] == family_path
                    ]
                    assert children == QUICK_CAPTIONS[args.language], children
                    if variant < 4:
                        identity = next(
                            identity
                            for identity, item in choices.items()
                            if item["path"] == family_path + f"/{variant}"
                        )
                        assert choices[identity]["enabled"] == "1" and choices[identity]["checked"] == "0", choices[
                            identity
                        ]
                        app.choose(identity)
                        assert menus(app.state)[identity]["checked"] == "1"
                    else:
                        assert app.state["scheme_override"] == "", app.state
                        app.scheme(name)
                        assert app.state["scheme_override"] == name, app.state
                    assert app.state["dirty"] == "0" and app.state["encoding"] == "UTF-8" and app.state["bom"] == "0"
                    app.choose(menu_id(app.state, automatic))
                    if variant < 4:
                        assert menus(app.state)[identity]["checked"] == "0"
                    assert app.state["scheme_override"] == "", app.state
                    if restart == 0:
                        native_edit(app.process, app.state)
                        app.state = wait_state(app.folder, app.process, lambda state: state["dirty"] == "1")
                        app.send("save")
                        assert path.read_bytes() == b"X" + original, path.read_bytes()
                    else:
                        assert path.read_bytes() == b"X" + original
                    app.close()
                finally:
                    app.stop()
        saved_config = config.read_text(encoding="utf-16")
        assert "[Unrelated]\nRetained=保留\n" in saved_config and "SaveSettings=0" in saved_config, saved_config
    print(f"PASS: {args.language} actual-app CSS dialect/SQL startup, menus, Automatic, native edit/save and restart")


if __name__ == "__main__":
    main()
