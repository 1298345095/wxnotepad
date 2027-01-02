"""Caret preferences through independent real application processes and saved INI bytes."""

import argparse
import os
import shutil
from pathlib import Path

from english_settings import english_settings
from support.observed_app import Application
from temporary_directory import TemporaryDirectory


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    args = parser.parse_args()
    source = args.executable.resolve()
    with TemporaryDirectory(prefix="wxnotepad-caret-") as name:
        folder = Path(name)
        executable = folder / source.name
        shutil.copy2(source, executable)
        environment = dict(os.environ, PATH=str(source.parent) + os.pathsep + os.environ["PATH"])
        config = folder / "wxnotepad.ini"
        seed = folder / "wxnotepad.ini-default"
        seed.write_text(
            english_settings(
                "; keep comment\n[Settings]\nSaveSettings=0\nCaretStyle=113suffix\n"
                "CaretBlinkPeriod=275suffix\nUnrelated=keep\n[Styles]\nUnrelatedStyle=保留\n"
            ),
            encoding="utf-16",
        )
        app = Application(executable, folder, environment)
        try:
            assert (app.state["caret_style"], app.state["caret_period"]) == ("273", "275"), app.state
            app.menu("No Blink")
            assert app.state["caret_period"] == "0", app.state
            app.menu("Save Settings Now")
            app.menu("Line Width 1")
            app.close()
        finally:
            app.stop()
        saved = config.read_bytes().decode("utf-16")
        assert "CaretStyle=113" in saved and "CaretBlinkPeriod=0" in saved and "SaveSettings=0" in saved, saved
        assert "; keep comment" in saved and "Unrelated=keep" in saved and "UnrelatedStyle=保留" in saved, saved
        app = Application(executable, folder, environment)
        try:
            assert (app.state["caret_style"], app.state["caret_period"]) == ("273", "0"), app.state
            app.menu("Draw Block Caret in Selection")
            app.menu("Block (OVR Mode)")
            app.menu("Line Width 1")
            app.menu("No Blink")
            system_period = app.state["caret_period"]
            app.menu("Save Settings On Exit")
            app.close()
        finally:
            app.stop()
        saved = config.read_bytes().decode("utf-16")
        assert "CaretStyle=" not in saved and "CaretBlinkPeriod=" not in saved, saved
        fixtures = (Path(__file__).parent / "data/caret_reference.tsv").read_text(encoding="utf-8")
        for line in fixtures.splitlines():
            if not line or line.startswith("#"):
                continue
            packed, blink, style, normalized = map(int, line.split("\t"))
            config.write_text(
                english_settings(f"[Settings]\nCaretStyle={packed}\nCaretBlinkPeriod={blink}\n"), encoding="utf-16"
            )
            app = Application(executable, folder, environment)
            try:
                assert app.state["caret_style"] == str(style), (line, app.state)
                assert app.state["caret_period"] == (system_period if blink < 0 else str(blink)), (line, app.state)
                app.menu("Save Settings Now")
                initial_saved = config.read_bytes().decode("utf-16")
                assert (
                    "CaretBlinkPeriod=" not in initial_saved
                    if blink == -1
                    else f"CaretBlinkPeriod={blink}\r\n" in initial_saved
                ), initial_saved
                app.menu("No Blink")
                assert app.state["caret_period"] == (system_period if blink == 0 else "0"), (line, app.state)
                app.close()
            finally:
                app.stop()
            saved = config.read_bytes().decode("utf-16")
            assert "CaretStyle=" not in saved if normalized == 1 else f"CaretStyle={normalized}\r\n" in saved, saved
            assert "CaretBlinkPeriod=" not in saved if blink == 0 else "CaretBlinkPeriod=0\r\n" in saved, saved
        for packed, blink in [("invalid", "invalid"), ("1suffix", "-7suffix")]:
            config.write_text(
                english_settings(f"[Settings]\nCaretStyle={packed}\nCaretBlinkPeriod={blink}\n"), encoding="utf-16"
            )
            app = Application(executable, folder, environment)
            try:
                assert (app.state["caret_style"], app.state["caret_period"]) == ("1", system_period), app.state
                app.close()
            finally:
                app.stop()
    print(
        "PASS: original packed caret fixtures, system/custom/zero periods, seed, independent restart and INI persistence"
    )


if __name__ == "__main__":
    main()
