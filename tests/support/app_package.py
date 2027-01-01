"""Bundle the real application and prepare its settings, environment and menu observations."""

import configparser
import importlib.util
import os
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
from tools.common.cmake_cache import read_cmake_cache as read_cmake_cache  # noqa: E402 -- Initialize root, then re-export for callers.


def bundle_application(source, cmake, folder, reports=None):
    """Feed actual build outputs through the distribution's real artifact bundler."""
    spec = importlib.util.spec_from_file_location("wxnotepad_ci", ROOT / ".github/scripts/ci.py")
    ci = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(ci)
    return ci.bundle(cmake, source, folder, report_dir=reports)


def settings(path, language, extra="", save=False):
    language_line = "" if language is None else f"UILanguage={language}\n"
    text = (
        f"[Settings]\nSaveSettings={int(save)}\nWarnLineEndings=0\nUnrelatedSetting=keep\n"
        + extra
        + "\n[Settings2]\n"
        + language_line
        + "UnrelatedLanguage=preserved\n"
    )
    path.write_text(text, encoding="utf-16", newline="\r\n")
    return path.read_bytes()


def read_settings(path):
    config = configparser.ConfigParser(interpolation=None)
    config.read(path, encoding="utf-16")
    return config


def menus(state):
    result = {}
    for key, value in state.items():
        if key.startswith("menu."):
            _, identity, field = key.split(".", 2)
            result.setdefault(int(identity), {})[field] = value
    return result


def menu_id(state, caption):
    found = [
        identity
        for identity, item in menus(state).items()
        if item["label"].split("\t", 1)[0].replace("&", "") == caption
    ]
    assert len(found) == 1, (caption, found)
    return found[0]


def environment(package, root, preferred="en"):
    result = dict(os.environ, WXLANGUAGE=preferred, WXNOTEPAD_OBSERVE_ROOT=str(root))
    # The process must find resources in the delivered package, independently of
    # the build tree, working directory and document directory.
    if sys.platform != "win32":
        result["LD_LIBRARY_PATH"] = str(package.parent / "lib")
        result["GIO_LAUNCH_DESKTOP"] = str(package.parent / "libexec/gio-launch-desktop")
        result["LC_ALL"] = "C.UTF-8"
        result.pop("NO_AT_BRIDGE", None)
    return result
