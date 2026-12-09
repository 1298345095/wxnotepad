"""Live native color modes and modal drafts through a private real D-Bus portal."""

import argparse
import json
import os
import subprocess
import sys
import tempfile
import time
from pathlib import Path

from localization_layout import capture_and_check
from localization_package import menu_id
from style_theme_process import DOCUMENT_FIELDS, ThemeAcceptance, checked, close, record, theme_id


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--cmake-dir", type=Path)
    parser.add_argument("--prebuilt-package", action="store_true")
    parser.add_argument("--evidence", type=Path, required=True)
    parser.add_argument("--private-portal-bus", action="store_true", help=argparse.SUPPRESS)
    args = parser.parse_args()
    if not args.private_portal_bus:
        # Always own the bus before publishing the well-known portal name,
        # including when this test is invoked directly outside the CI wrapper.
        result = subprocess.run(
            ["dbus-run-session", "--", sys.executable, __file__, "--private-portal-bus", *sys.argv[1:]], check=False
        )
        raise SystemExit(result.returncode)

    args.evidence.mkdir(parents=True, exist_ok=True)
    evidence = Path(tempfile.mkdtemp(prefix="session-", dir=args.evidence))
    case_context = None
    os.environ["WXNOTEPAD_PRIVATE_PORTAL"] = "1"
    service_log = (evidence / "service.log").open("wb")
    service = subprocess.Popen(
        [sys.executable, str(Path(__file__).with_name("color_mode_portal_service.py")), str(evidence)],
        stdout=service_log,
        stderr=service_log,
    )
    app = None

    def control(value):
        subprocess.run(
            [
                "gdbus",
                "call",
                "--session",
                "--dest",
                "org.freedesktop.portal.Desktop",
                "--object-path",
                "/org/freedesktop/portal/desktop",
                "--method",
                "org.wxnotepad.PortalProbe.Set",
                str(value),
            ],
            check=True,
            capture_output=True,
            text=True,
            timeout=10,
        )

    try:
        deadline = time.monotonic() + 10
        while not (evidence / "ready").exists():
            assert service.poll() is None, "Portal service exited"
            assert time.monotonic() < deadline, "Portal readiness timeout"
            time.sleep(0.03)
        for method, parameters in [
            ("Read", ["org.freedesktop.appearance", "color-scheme"]),
            ("ReadOne", ["org.freedesktop.appearance", "color-scheme"]),
            ("ReadAll", ["['org.freedesktop.appearance']"]),
        ]:
            result = subprocess.run(
                [
                    "gdbus",
                    "call",
                    "--session",
                    "--dest",
                    "org.freedesktop.portal.Desktop",
                    "--object-path",
                    "/org/freedesktop/portal/desktop",
                    "--method",
                    "org.freedesktop.portal.Settings." + method,
                    *parameters,
                ],
                check=True,
                capture_output=True,
                text=True,
                timeout=10,
            )
            (evidence / (method + ".txt")).write_text(result.stdout, encoding="utf-8")
        case_context = tempfile.TemporaryDirectory(prefix="wxnotepad-color-portal-")
        case = Path(case_context.name)
        fixture_args = argparse.Namespace(**vars(args))
        fixture_args.evidence = evidence
        fixture = ThemeAcceptance(fixture_args, case)
        fixture.config.write_text(
            "[Settings]\nSaveSettings=0\nFileWatchingMode=0\n[Settings2]\nUILanguage=1033\n"
            "[wxnotepad]\nColorMode=0\n[Global Styles]\nDefault Code Style=font:$(Code); size:13\n",
            encoding="utf-16",
        )
        dark = fixture.config.with_name("Notepad4 DarkTheme.ini")
        dark.write_text(
            "[Global Styles]\nDefault Code Style=font:$(Code); size:14; fore:#D4D4D4; back:#1E1E1E\n", encoding="utf-16"
        )
        document = case / "portal-live.cpp"
        original = b"\xef\xbb\xbfint main() {\r\n  // portal live\r\n}\r\n"
        document.write_bytes(original)
        app = fixture.launch(startup=document, arguments=("--startup-caret", "2,5"))
        baseline = dict(app.state)
        files = {p: p.read_bytes() for p in (fixture.config, dark)}

        def verify(name, mode, effective_dark, expected_size=None):
            expected_size = expected_size or ("1400" if effective_dark else "1300")
            deadline = time.monotonic() + 10
            while True:
                app.send("snapshot")
                if (
                    app.state["native_dark"] == str(int(effective_dark))
                    and app.state["style_background_at_caret"] == str(0x1E1E1E if effective_dark else 0xFFFFFF)
                    and app.state["font_size_fractional"] == expected_size
                ):
                    break
                assert time.monotonic() < deadline, (name, app.state)
                time.sleep(0.03)
            checked(app, "en", mode)
            assert app.state["font_size_fractional"] == expected_size, (name, app.state)
            for field in (*DOCUMENT_FIELDS, "editor_handle", "can_undo", "can_redo", "fold_headers"):
                assert app.state[field] == baseline[field], (name, field, baseline[field], app.state[field])
            for path, content in files.items():
                assert path.read_bytes() == content, ("Unexpected profile write", name, str(path))
            assert document.read_bytes() == original
            record(fixture, name, app)
            print("PASS:", name, flush=True)

        verify("initial-system-light", None, False)
        control(1)
        verify("live-system-dark", None, True)
        control(2)
        verify("live-system-light", None, False)
        app.choose(theme_id(app.state, "en", True))
        verify("explicit-dark-on-light-system", True, True)
        control(1)
        verify("explicit-dark-after-system-dark", True, True)
        control(2)
        verify("explicit-dark-after-system-light", True, True)
        app.choose(theme_id(app.state, "en", None))
        verify("system-restores-true-light", None, False)
        app.choose(theme_id(app.state, "en", False))
        control(1)
        verify("explicit-light-after-system-dark", False, False)
        app.choose(theme_id(app.state, "en", None))
        verify("system-restores-true-dark", None, True)
        control(2)
        verify("system-light-before-dialogs", None, False)

        def entry(window, name):
            return next(
                child
                for child in fixture.dialogs.children(window)
                if child.get_role() in (fixture.dialogs.atspi.Role.TEXT, fixture.dialogs.atspi.Role.ENTRY)
                and child.get_name() == name
            )

        def entry_receipt(control):
            control.clear_cache()
            text = control.get_text_iface()
            states = control.get_state_set()
            return {
                "text": fixture.dialogs.atspi.Text.get_text(control, 0, -1),
                "focused": states.contains(fixture.dialogs.atspi.StateType.FOCUSED),
                "caret": text.get_caret_offset(),
                "name": control.get_name(),
            }

        def screenshot(name):
            # Reuse the existing native capture on the owned private display. This
            # includes the nested compositor for Wayland and needs no ImageMagick.
            windows = fixture.dialogs.windows(app.process)
            assert windows, "The owned app has a native capture window"
            capture_and_check(fixture.dialogs, app, windows[-1], evidence / (name + ".png"), system_dialog=True)

        def focus_draft(name, target, expected_text):
            started = time.monotonic()
            deadline = started + 10
            assert target.get_component_iface().grab_focus(), "Focus editable native control"
            assert target.get_text_iface().set_caret_offset(3)
            initial = receipt = entry_receipt(target)
            try:
                # GTK accepts the request before physical focus is delivered.
                # Observe completion once; do not reissue focus after a signal.
                while not receipt["focused"] and time.monotonic() < deadline:
                    time.sleep(0.01)
                    receipt = entry_receipt(target)
                assert receipt["focused"], receipt
                assert receipt["text"] == expected_text and receipt["caret"] == 3, receipt
                return receipt
            finally:
                (evidence / (name + "-focus-ready.json")).write_text(
                    json.dumps({"initial": initial, "ready": receipt, "elapsed": time.monotonic() - started}, indent=2),
                    encoding="utf-8",
                )

        def dialog_signal(name, window, target, expected_text, modal=False):
            before = focus_draft(name, target, expected_text)
            assert before["focused"], before
            screenshot(name + "-before-light")
            control(1)
            if modal:
                # The observer deliberately holds dispatching_ during a modal menu
                # command. Native text/focus and captured pixels remain public oracles.
                time.sleep(0.5)
            else:
                verify(name + "-system-dark", None, True)
            screenshot(name + "-after-dark")
            after = entry_receipt(target)
            (evidence / (name + "-draft-focus.json")).write_text(
                json.dumps({"before": before, "after": after}, indent=2), encoding="utf-8"
            )
            assert before == after and after["text"] == expected_text, (before, after)
            control(2)
            if modal:
                time.sleep(0.5)
            else:
                verify(name + "-system-light", None, False)
            screenshot(name + "-after-light")
            assert entry_receipt(target) == before

        app.choose(menu_id(app.state, "Find..."))
        find = fixture.dialogs.wait(app.process, "Find")
        fixture.dialogs.set_input(find, "Find what", "portal draft needle")
        dialog_signal("find", find, entry(find, "Find what"), "portal draft needle")
        fixture.dialogs.click(find, "Close")
        app.begin("menu", str(menu_id(app.state, "Customize Schemes...")))
        style = fixture.dialogs.wait(app.process, "Customize Schemes - Default Theme")
        fixture.dialogs.set_input(style, "Style settings", "cpp; portal-draft-extension")
        dialog_signal("customize", style, entry(style, "Style settings"), "cpp; portal-draft-extension", modal=True)
        fixture.dialogs.cancel(style)
        app.finish()
        verify("customize-cancel-retains-profile", None, False)
        # Close with a different live scheme than the dialog's opening profile.
        for outcome in ("cancel-dark", "apply-dark"):
            app.begin("menu", str(menu_id(app.state, "Customize Schemes...")))
            style = fixture.dialogs.wait(app.process, "Customize Schemes - Default Theme")
            # The native tree publishes only visible rows to accessibility. Home
            # selects the initially collapsed Global Styles; Right expands it,
            # then Down selects its first style.
            tree = next(node for node in fixture.dialogs.children(style) if node.get_name() == "Scheme styles")
            (evidence / (outcome + "-tree.json")).write_text(
                json.dumps(
                    [
                        {
                            "name": node.get_name(),
                            "role": node.get_role_name(),
                            "interfaces": node.get_interfaces(),
                            "focused": node.get_state_set().contains(fixture.dialogs.atspi.StateType.FOCUSED),
                        }
                        for node in [tree, *fixture.dialogs.children(tree)]
                    ],
                    indent=2,
                ),
                encoding="utf-8",
            )
            client = next(node for node in fixture.dialogs.children(tree) if node.get_role_name() == "panel")
            assert client.get_component_iface().grab_focus()
            fixture.dialogs.key(app, "Home", window=style)
            fixture.dialogs.key(app, "Right", window=style)
            fixture.dialogs.key(app, "Down", window=style)
            time.sleep(0.1)
            target = entry(style, "Style settings")
            initial = entry_receipt(target)
            assert "size:13" in initial["text"], ("Global Light style selected", initial)
            draft = "font:$(Code); size:17; fore:#123456; back:#FFFFFF"
            fixture.dialogs.set_input(style, "Style settings", draft)
            before = focus_draft(outcome, target, draft)
            control(1)
            time.sleep(0.5)
            after = entry_receipt(target)
            assert before == after and after["text"] == draft, (outcome, before, after)
            screenshot(outcome + "-before-close")
            if outcome == "cancel-dark":
                fixture.dialogs.cancel(style)
            else:
                fixture.dialogs.click(style, "Preview")
                time.sleep(0.2)
                screenshot(outcome + "-after-preview")
                fixture.dialogs.click(style, "OK")
            app.finish()
            if outcome == "apply-dark":
                # A committed Light draft must remain in its opening profile.
                changed = fixture.config.read_text(encoding="utf-16")
                assert draft in changed, ("Light profile receives edited Light draft", changed)
                assert dark.read_bytes() == files[dark], "Dark profile does not receive Light draft"
                files[fixture.config] = fixture.config.read_bytes()
            verify(outcome + "-closed-system-dark", None, True)
            (evidence / (outcome + "-draft-focus.json")).write_text(
                json.dumps({"before": before, "after": after}, indent=2), encoding="utf-8"
            )
            control(2)
            if outcome == "cancel-dark":
                verify(outcome + "-restored-light", None, False)
            else:
                verify(outcome + "-restored-edited-light", None, False, expected_size="1700")
        (evidence / "result.json").write_text(
            json.dumps(
                {
                    "success": True,
                    "backend": app.state["backend"],
                    "tested_boundary": "private real session D-Bus Settings portal",
                    "full_kde_desktop_tested": False,
                },
                indent=2,
            ),
            encoding="utf-8",
        )
    except BaseException as error:
        (evidence / "result.json").write_text(
            json.dumps({"success": False, "error": repr(error)}, indent=2), encoding="utf-8"
        )
        raise
    finally:
        if app is not None:
            try:
                close(app)
            except BaseException:
                app.stop()
        service.terminate()
        service.wait(timeout=10)
        service_log.close()
        if case_context is not None:
            case_context.cleanup()


if __name__ == "__main__":
    main()
