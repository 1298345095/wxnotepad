"""Verify the deployed language catalogs and find preferences in translated menus."""

from pathlib import Path

from support.app_package import bundle_application, menu_id, menus


def bundle_localized_application(source, cmake, folder, reports=None):
    executable = bundle_application(source, cmake, folder, reports)
    package = executable.parent
    for code in ("zh_CN", "zh_TW"):
        for domain in ("wxnotepad", "wxstd"):
            relative = Path("locale") / code / "LC_MESSAGES" / (domain + ".mo")
            assert (package / relative).read_bytes() == (source.parent / relative).read_bytes(), relative
    assert not (package / "locale/en").exists(), "Source English needs no MO"
    return executable


def language_id(state, preference):
    if preference != 1024:
        return menu_id(state, {1033: "English", 2052: "中文(简体)", 1028: "中文(繁體)"}[preference])
    english = menus(state)[menu_id(state, "English")]["path"]
    system_path = english.rsplit("/", 1)[0] + "/0"
    return next(identity for identity, item in menus(state).items() if item["path"] == system_path)
