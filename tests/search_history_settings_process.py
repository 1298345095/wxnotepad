"""History deletion and independent close preferences through real frame restarts."""

import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path


def exercise(source, binary_folder, config, environment):
    executable = binary_folder / source.name
    shutil.copy2(source, executable)
    config.parent.mkdir(parents=True, exist_ok=True)
    seed = (
        "[Settings]\nSaveFindReplace=1\nSelectOption=0\nFindReplaceOption=18\nUnrelated=keep\n"
        '[Recent Find]\n01="stored"\n02="older"\n'
        '[Recent Replace]\n01="replacement"\n'
        '[Recent Files]\n01="untouched.txt"\n'
    )

    def run(action, expected, explicit=False):
        completed = subprocess.run(
            [str(executable), action, str(expected), "explicit" if explicit else "exit"],
            env=environment,
            capture_output=True,
            text=True,
            encoding="utf-8",
            timeout=20,
        )
        assert completed.returncode == 0, completed.stdout + completed.stderr
        saved = config.read_text(encoding="utf-16")
        assert "Unrelated=keep" in saved and "untouched.txt" in saved, saved
        return saved

    config.write_text(seed.replace('"stored"', r'"a\nb"'), encoding="utf-16")
    run("multiline-save", 18)
    run("multiline-recall", 18)
    config.write_text(seed.replace('"stored"', '"target"'), encoding="utf-16")
    saved = run("resubmit", 18)
    assert '01="target"' in saved and '01="replacement"' in saved and '"older"' not in saved, saved
    assert "FindReplaceFlag=512" in saved, saved
    config.write_text(seed, encoding="utf-16")
    run("inspect", 18)
    run("draft", 18, explicit=True)
    run("inspect", 18)
    saved = run("submit-replace", 18, explicit=True)
    assert "FindReplaceOption=50" in saved and '01="replacement"' in saved, saved
    assert "FindReplaceFlag=32768" in saved, saved
    run("inspect", 50)
    saved = run("clear-find", 50)
    assert "[Recent Find]" not in saved and '01="replacement"' in saved, saved
    run("inspect", 50)
    config.write_text(seed, encoding="utf-16")
    saved = run("clear-replace", 18, explicit=True)
    assert "[Recent Replace]" not in saved and '01="stored"' in saved, saved
    config.write_text(seed.replace("[Settings]", "[Settings]\nSaveSettings=0"), encoding="utf-16")
    saved = run("clear-find", 18)
    assert "[Recent Find]" not in saved and '01="replacement"' in saved, saved
    for save_settings, explicit, expected in ((True, False, 18), (False, False, 2), (False, True, 18)):
        disabled = seed.replace("SaveFindReplace=1", "SaveFindReplace=0").replace(
            "FindReplaceOption=18", "FindReplaceOption=2"
        )
        if not save_settings:
            disabled = disabled.replace("[Settings]", "[Settings]\nSaveSettings=0")
        config.write_text(disabled, encoding="utf-16")
        run("submit-find", 2, explicit)
        run("inspect", expected)
        saved = run("clear-find", expected, explicit=True)
        assert '01="stored"' in saved and '01="replacement"' in saved, saved


source = Path(sys.argv[1]).resolve()
environment = dict(os.environ, PATH=str(source.parent) + os.pathsep + os.environ["PATH"])
with tempfile.TemporaryDirectory(prefix="wxnotepad-history-settings-") as name:
    folder = Path(name)
    portable = folder / "portable"
    portable.mkdir()
    exercise(source, portable, portable / "wxnotepad.ini", environment)
    installed_root = os.environ.get("WXNOTEPAD_INSTALLED_TEST_DIR")
    if installed_root and sys.platform != "win32":
        with tempfile.TemporaryDirectory(prefix="history-", dir=installed_root) as installed:
            config_home = folder / "user-config"
            exercise(
                source,
                Path(installed),
                config_home / "wxnotepad" / "wxnotepad.ini",
                dict(environment, XDG_CONFIG_HOME=str(config_home)),
            )
print("PASS: portable/system-user configuration, immediate isolated clear, independent close bits and restart")
