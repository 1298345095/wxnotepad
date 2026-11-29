"""Original script identities/settings/Restart through actual packaged processes."""

import argparse
import json
import tempfile
from pathlib import Path

from language_process_helpers import LanguageScene, language_settings
from localization_package import bundle_application, menu_id

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("executable", type=Path)
parser.add_argument("--cmake-dir", required=True, type=Path)
parser.add_argument("--evidence", required=True, type=Path)
args = parser.parse_args()
args.evidence.mkdir(parents=True, exist_ok=True)
with tempfile.TemporaryDirectory(prefix="script-languages-") as name:
    root = Path(name)
    executable = bundle_application(
        args.executable.resolve(), args.cmake_dir.resolve(), root / "bundle", args.evidence / root.name / "bundle"
    )
    config = executable.parent / "Notepad4.ini"
    restart = automatic = None
    captions = {
        "en": ["Batch File", "PowerShell Script", "AutoHotkey Script"],
        "zh_CN": ["批处理文件", "PowerShell 脚本", "AutoHotkey 脚本"],
        "zh_TW": ["批次檔案", "PowerShell 指令碼", "AutoHotkey 指令碼"],
    }
    for code, preference in [("en", 1033), ("zh_CN", 2052), ("zh_TW", 1028)]:
        for index, (suffix, section, identity) in enumerate(
            [("cmd", "Batch File", 36), ("psm1", "PowerShell Script", 38), ("scriptlet", "AutoHotkey Script", 95)]
        ):
            scene = LanguageScene(executable, root, args.evidence / root.name, code, suffix)
            language_settings(config, preference, section, identity, "95,36,38,2")
            path = root / f"{code}-document-界.{suffix}"
            original = b"\xef\xbb\xbf" + 'echo "preserved 界"\r\n'.encode()
            path.write_bytes(original)
            with scene.start(path) as app:
                if code == "en":
                    restart = menu_id(app.state, "Restart")
                    automatic = menu_id(app.state, "Automatic")
                caption = captions[code][index]
                chosen = menu_id(app.state, caption)
                assert caption in app.state["document_status"], app.state
                assert app.state["tab_width"] == "6" and app.state["indent_width"] == "2", app.state
                app.choose(chosen)
                before = dict(app.state)
                scene.restart(restart, automatic, caption, before, original)
                assert f"DefaultScheme={identity}" in config.read_text(encoding="utf-16")
                assert "FavoriteSchemes=95,36,38,2" in config.read_text(encoding="utf-16")
                fallback = scene.fallback(caption, original)
                (args.evidence / root.name / f"{code}-{suffix}.json").write_text(
                    json.dumps({"parent": before, "default": fallback}, ensure_ascii=False, indent=2),
                    encoding="utf-8",
                )
            print(f"PASS: packaged {code} {section} menu/settings/default identity and independent Restart", flush=True)
