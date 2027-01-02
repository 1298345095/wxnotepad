"""Drive real Windows integration dialog; mutations are isolated-VM opt-in only."""

import argparse
import ctypes
import json
import os
import sys
import winreg
from pathlib import Path

from localization_native import Dialogs
from support.app_package import menu_id, read_settings
from support.observed_app import Process

BM_GETCHECK = 0x00F0
WM_GETTEXTLENGTH = 0x000E
WM_GETTEXT = 0x000D

CONTEXT = "Add wxnotepad to Windows Explorer's context menu."
APPLICATION = "Enable Taskbar Jump List."
REPLACEMENT = "Replace Windows Notepad via registry."


def main():
    parser = argparse.ArgumentParser(__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("evidence", type=Path)
    parser.add_argument("--unique-evidence", action="store_true")
    parser.add_argument("--language", type=int, choices=(1033, 2052, 1028), default=1033)
    parser.add_argument(
        "mode", choices=("cancel", "readonly", "register", "rename", "remove", "replace", "restore", "stale", "denied")
    )
    args = parser.parse_args()
    global CONTEXT, APPLICATION, REPLACEMENT
    title, menu, CONTEXT, APPLICATION, REPLACEMENT, apply, success = {
        1033: (
            "System Integration",
            "System Integration...",
            CONTEXT,
            APPLICATION,
            REPLACEMENT,
            "Apply",
            "read back successfully",
        ),
        2052: (
            "系统集成",
            "系统集成(S)...",
            "将 wxnotepad 添加到 Windows 资源管理器右键菜单。",
            "启用任务栏跳转列表。",
            "通过注册表替代 Windows 记事本。",
            "应用(A)",
            "成功读取验证",
        ),
        1028: (
            "系統整合",
            "系統整合(S)...",
            "將 wxnotepad 加入 Windows 檔案總管快顯功能表。",
            "啟用工作列捷徑清單。",
            "透過登錄取代 Windows 記事本。",
            "套用(A)",
            "成功讀回驗證",
        ),
    }[args.language]
    cancel = {1033: "Cancel", 2052: "取消", 1028: "取消"}[args.language]
    context_field, name_field = {
        1033: ("Context menu text:", "Application name:"),
        2052: ("右键菜单文字：", "应用程序名称："),
        1028: ("快顯功能表文字：", "應用程式名稱："),
    }[args.language]
    assert sys.platform == "win32"
    assert os.environ.get("WXNOTEPAD_INTEGRATION_TEST_VM") == "1", "Explicit isolated VM required"
    if args.unique_evidence:
        args.evidence = args.evidence / str(os.getpid())
    args.evidence.mkdir(parents=True, exist_ok=False)
    config = args.evidence / "wxnotepad.ini"
    config.write_text("[Settings]\nWarnLineEndings=0\n[Flags]\nShellUseSystemMRU=0\n", encoding="utf-16")
    with config.open("a", encoding="utf-16-le") as stream:
        stream.write(chr(10).join(("[Settings2]", f"UILanguage={args.language}", "")))
    env = dict(os.environ, WXNOTEPAD_OBSERVE_ROOT=str(args.evidence / "shell-children"))
    app = Process(args.executable.resolve(), args.evidence / "app", env, arguments=("--config", str(config), "/n"))
    native = Dialogs(args.evidence)
    native.user.IsWindowEnabled.argtypes = [ctypes.c_void_p]
    try:
        app.begin("menu", str(menu_id(app.state, menu)))
        window = native.wait(app.process, title)

        def by_text(text):
            found = [child for child in native.children(window) if native.title(child).replace("&", "") == text]
            assert len(found) == 1, (text, native.texts(window))
            return found[0]

        def selected(text):
            return native.user.SendMessageW(by_text(text), BM_GETCHECK, 0, 0) == 1

        def set_check(text, value):
            if selected(text) != value:
                assert native.user.IsWindowEnabled(by_text(text))
                native.click(window, text)

        def snapshot():
            return {
                "texts": native.texts(window),
                "choices": {text: selected(text) for text in (CONTEXT, APPLICATION, REPLACEMENT)},
            }

        def field_value(name):
            entries = []
            for child in native.children(window):
                kind = ctypes.create_unicode_buffer(256)
                native.user.GetClassNameW(child, kind, len(kind))
                if kind.value.lower() == "edit":
                    entries.append(child)
            found = [child for child, label in zip(entries, native.accessible_names(window)) if label == name]
            assert len(found) == 1, (name, native.accessible_names(window))
            # GetWindowText reads cached caption data across processes; WM_GETTEXT reads the real edit buffer.
            length = native.user.SendMessageW(found[0], WM_GETTEXTLENGTH, 0, 0)
            text = ctypes.create_unicode_buffer(length + 1)
            native.user.SendMessageW(found[0], WM_GETTEXT, len(text), ctypes.cast(text, ctypes.c_void_p).value)
            return text.value

        before = snapshot()
        (args.evidence / "before.json").write_text(json.dumps(before, ensure_ascii=False, indent=2), encoding="utf-8")
        old_name = field_value(name_field)
        if args.mode == "denied":
            registry_path = "Software" + chr(92) + "Classes" + chr(92) + "Applications" + chr(92) + "wxnotepad.exe"
            with winreg.OpenKey(
                winreg.HKEY_LOCAL_MACHINE, registry_path, access=winreg.KEY_READ | winreg.KEY_WOW64_64KEY
            ) as key:
                prior_machine_name = winreg.QueryValueEx(key, "FriendlyAppName")
            assert not selected(APPLICATION), "Prepare a stale application command and deny command writes"
            set_check(APPLICATION, True)
            native.set_input(window, name_field, "This failed change must not be stored")
            native.click(window, apply)
            assert any("Could not apply system integration settings:" in text for text in native.texts(window))
            assert not selected(APPLICATION), "Failed registration must show actual old command state"
            with winreg.OpenKey(
                winreg.HKEY_LOCAL_MACHINE, registry_path, access=winreg.KEY_READ | winreg.KEY_WOW64_64KEY
            ) as key:
                actual_machine_name = winreg.QueryValueEx(key, "FriendlyAppName")
            with winreg.OpenKey(winreg.HKEY_CLASSES_ROOT, "Applications" + chr(92) + "wxnotepad.exe") as key:
                actual_effective_name = winreg.QueryValueEx(key, "FriendlyAppName")
            actual_ui_name = field_value(name_field)
            (args.evidence / "denied-readback.json").write_text(
                json.dumps(
                    {
                        "prior_ui_name": old_name,
                        "prior_machine_name": prior_machine_name,
                        "actual_machine_name": actual_machine_name,
                        "actual_effective_name": actual_effective_name,
                        "actual_ui_name": actual_ui_name,
                    },
                    ensure_ascii=False,
                    indent=2,
                ),
                encoding="utf-8",
            )
            assert actual_ui_name == actual_effective_name[0], "Failure dialog reflects actual effective registration"
            assert actual_machine_name == prior_machine_name, "Failed registration preserves actual OS friendly name"
            assert actual_ui_name == old_name, "Failed registration preserves prior friendly name"
        elif args.mode == "readonly":
            assert all(not native.user.IsWindowEnabled(by_text(text)) for text in (CONTEXT, APPLICATION, REPLACEMENT))
            assert any(
                {1033: "Run as Administrator", 2052: "以管理员身份运行", 1028: "以系統管理員身分執行"}[args.language]
                in text
                for text in before["texts"]
            ), before
        elif args.mode == "stale":
            assert not selected(CONTEXT)
            assert any(
                {1033: "another executable", 2052: "其他可执行文件", 1028: "其他執行檔"}[args.language] in text
                for text in before["texts"]
            ), before
        elif args.mode == "cancel":
            if native.user.IsWindowEnabled(by_text(CONTEXT)):
                set_check(CONTEXT, not selected(CONTEXT))
                set_check(APPLICATION, not selected(APPLICATION))
                set_check(REPLACEMENT, not selected(REPLACEMENT))
        else:
            assert native.user.IsWindowEnabled(by_text(CONTEXT)), "Elevated native app required"
            if args.mode in ("register", "rename", "remove"):
                set_check(CONTEXT, args.mode != "remove")
                set_check(APPLICATION, args.mode != "remove")
                if args.mode != "remove":
                    native.set_input(
                        window,
                        context_field,
                        "Unicode editor renamed" if args.mode == "rename" else "Unicode editor",
                    )
                    native.set_input(
                        window,
                        name_field,
                        "wxnotepad test renamed" if args.mode == "rename" else "wxnotepad test",
                    )
            else:
                set_check(REPLACEMENT, args.mode == "replace")
            native.click(window, apply)
            after = snapshot()
            assert any(success in text for text in after["texts"]), after
            (args.evidence / "after.json").write_text(json.dumps(after, ensure_ascii=False, indent=2), encoding="utf-8")
        native.click(window, cancel)
        app.finish()
        app.begin("menu", str(menu_id(app.state, menu)))
        window = native.wait(app.process, title)
        reopened = snapshot()
        (args.evidence / "reopened.json").write_text(
            json.dumps(reopened, ensure_ascii=False, indent=2), encoding="utf-8"
        )
        if args.mode == "cancel":
            assert reopened == before, (before, reopened)
        elif args.mode in ("register", "rename", "remove"):
            assert selected(CONTEXT) == (args.mode != "remove") and selected(APPLICATION) == (args.mode != "remove")
        elif args.mode in ("replace", "restore"):
            assert selected(REPLACEMENT) == (args.mode == "replace")
        native.click(window, cancel)
        app.finish()
        if args.mode in ("register", "rename"):
            assert read_settings(config).getboolean("Flags", "ShellUseSystemMRU")
        app.send("close")
        assert app.process.wait(10) == 0
    finally:
        app.stop()
    print("PASS: real packaged Windows integration dialog", args.mode)


if __name__ == "__main__":
    main()
