"""Original script identities/settings/Restart through actual packaged processes."""

import argparse
import json
import tempfile
from pathlib import Path

from language_process_helpers import LanguageScene, language_settings
from localization_package import Process, bundle_application, environment, menu_id

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("executable", type=Path)
parser.add_argument("--gdi", action="store_true")
parser.add_argument("--cmake-dir", required=True, type=Path)
parser.add_argument("--evidence", required=True, type=Path)
args = parser.parse_args()
args.evidence.mkdir(parents=True, exist_ok=True)
# Pinned SciLexer.h identities and the original stlSwift/Zig comment styles.
PINNED_LEXERS = {"swift": "218", "zig": "139"}
PINNED_COMMENT_STYLES = {"swift": "1", "zig": "1"}
ORIGINAL_COMMENT_FOREGROUND_BGR = str(0x608060)
# Original Styles.cpp::Style_AutoDetect selects C/C++ for // comments.
PINNED_CONTENT_LEXER = "3"
with tempfile.TemporaryDirectory(prefix="swift-zig-") as name:
    root = Path(name)
    executable = bundle_application(
        args.executable.resolve(), args.cmake_dir.resolve(), root / "bundle", args.evidence / root.name / "bundle"
    )
    config = executable.parent / "Notepad4.ini"
    restart = automatic = toggle_comment = undo = redo = None
    captions = {
        "en": ["Swift Source", "Zig Source"],
        "zh_CN": ["Swift 源代码", "Zig 源代码"],
        "zh_TW": ["Swift 原始碼", "Zig 原始碼"],
    }
    for code, preference in [("en", 1033), ("zh_CN", 2052), ("zh_TW", 1028)]:
        for index, (suffix, section, identity) in enumerate([("swift", "Swift Source", 75), ("zig", "Zig Source", 82)]):
            scene = LanguageScene(executable, root, args.evidence / root.name, code, suffix)
            extra = (
                "Default=font:$(Code); size:15\n"
                f"[File Extensions]\n{section}={suffix}; batch304{suffix}\n"
                "[Fortran Source]\nComment=fore:#123456\nRetained304=undelivered\n"
            )
            language_settings(config, preference, section, identity, "75,82,2,41", extra=extra, gdi=args.gdi, save=True)
            path = root / f"{code}-document-界.{suffix}"
            original = b"\xef\xbb\xbf" + "// preserved 界\r\n".encode()
            path.write_bytes(original)
            with scene.start(path) as app:
                if code == "en":
                    restart = menu_id(app.state, "Restart")
                    automatic = menu_id(app.state, "Automatic")
                    toggle_comment = menu_id(app.state, "Toggle Line Comment")
                    undo = menu_id(app.state, "Undo")
                    redo = menu_id(app.state, "Redo")
                caption = captions[code][index]
                chosen = menu_id(app.state, caption)
                assert caption in app.state["document_status"], app.state
                assert app.state["tab_width"] == "6" and app.state["indent_width"] == "2", app.state
                custom = root / f"{code}-custom.batch304{suffix}"
                custom.write_bytes(original)
                app.send("open", str(custom))
                assert app.state["lexer"] == PINNED_LEXERS[suffix], app.state
                app.send("save")
                assert custom.read_bytes() == original
                app.send("open", str(path))
                app.choose(chosen)
                before = dict(app.state)
                assert before["font_size_fractional"] == "1500", before
                assert before["lexer"] == PINNED_LEXERS[suffix], before
                assert before["style_at_caret"] == PINNED_COMMENT_STYLES[suffix], before
                assert before["style_foreground_at_caret"] == ORIGINAL_COMMENT_FOREGROUND_BGR, before
                scene.restart(
                    restart,
                    automatic,
                    caption,
                    before,
                    original,
                    fields=(
                        "lexer",
                        "font_name",
                        "font_size_fractional",
                        "style_at_caret",
                        "style_foreground_at_caret",
                        "style_background_at_caret",
                        "can_undo",
                        "can_redo",
                    ),
                )
                assert f"DefaultScheme={identity}" in config.read_text(encoding="utf-16")
                assert "FavoriteSchemes=75,82,2,41" in config.read_text(encoding="utf-16")
                assert "[Fortran Source]" in config.read_text(encoding="utf-16")
                assert "Retained304=undelivered" in config.read_text(encoding="utf-16")
                with scene.reopen(caption, PINNED_LEXERS[suffix], PINNED_COMMENT_STYLES[suffix]) as reopened:
                    reopened.choose(toggle_comment)
                    assert reopened.state["can_undo"] == "1", reopened.state
                    edited = original[:3] + "preserved 界".encode() + bytes([13, 10])
                    reopened.send("save")
                    assert path.read_bytes() == edited
                    reopened.choose(undo)
                    reopened.send("save")
                    assert path.read_bytes() == original
                    reopened.choose(redo)
                    reopened.send("save")
                    assert path.read_bytes() == edited
                    reopened.choose(undo)
                    reopened.send("save")
                    assert path.read_bytes() == original
                # Keep the original comment input and check its original content detection.
                unknown = root / "unknown.extension"
                unknown.write_bytes(original)
                fallback = Process(
                    executable,
                    root / f"default-{scene.name}",
                    environment(executable, scene.children, code),
                    unknown,
                )
                try:
                    assert fallback.state["lexer"] == PINNED_CONTENT_LEXER, fallback.state
                    content_detection = dict(fallback.state)
                    assert unknown.read_bytes() == original
                    # The configured default applies only when all detection stages miss.
                    neutral = root / "neutral.extension"
                    neutral.write_bytes("unclassified 界\r\n".encode("utf-8-sig"))
                    fallback.send("open", str(neutral))
                    assert caption in fallback.state["document_status"], fallback.state
                    fallback.close()
                finally:
                    fallback.stop()
                fallback = fallback.state
                (args.evidence / root.name / f"{code}-{suffix}.json").write_text(
                    json.dumps(
                        {
                            "parent": before,
                            "reopened": reopened.state,
                            "content_detection": content_detection,
                            "default": fallback,
                        },
                        ensure_ascii=False,
                        indent=2,
                    ),
                    encoding="utf-8",
                )
            print(f"PASS: packaged {code} {section} menu/settings/default identity and independent Restart", flush=True)
