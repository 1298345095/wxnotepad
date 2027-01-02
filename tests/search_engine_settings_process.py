"""Observe original search option INI identities across independent GUI processes."""

import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

source = Path(sys.argv[1]).resolve()
with tempfile.TemporaryDirectory(prefix="wxnotepad-engine-settings-") as name:
    folder = Path(name)
    executable = folder / source.name
    shutil.copy2(source, executable)
    environment = dict(os.environ, PATH=str(source.parent) + os.pathsep + os.environ["PATH"])
    config = folder / "wxnotepad.ini"
    # 512 is an unrelated retained bit in each packed field; 880 adds the
    # original WordStart16, DotAll256 and submitted POSIX96 identities.
    seed = (
        "[Settings]\nSaveFindReplace=1\nSelectOption=0\nFindReplaceOption=514\n"
        'FindReplaceFlag=880\nUnrelatedSetting=keep\n[Recent Find]\n01="a.b"\n'
    )
    config.write_text(seed, encoding="utf-16")

    def run(mode, flags, options):
        subprocess.run([str(executable), mode], env=environment, check=True, timeout=30)
        saved = config.read_text(encoding="utf-16")
        for key, expected in [("FindReplaceFlag", flags), ("FindReplaceOption", options)]:
            match = re.search(rf"^{key}=(\d+)$", saved, re.MULTILINE)
            actual = int(match[1]) if match else (3 if key == "FindReplaceOption" else 0)
            assert actual == expected, (mode, key, expected, saved)
        assert "UnrelatedSetting=keep" in saved, saved

    run("import", 880, 514)
    run("preference", 880, 515)
    run("submit-boost", 944, 515)
    run("restored-boost", 944, 515)
    run("submit-posix", 624, 514)
    run("restored-posix", 624, 514)
    config.write_text("[Settings]\nSaveFindReplace=1\nSelectOption=0\nUnrelatedSetting=keep\n", encoding="utf-16")
    run("fresh", 160, 3)
    # Older -mr requests could leave wildcard or transform enabled alongside regex.
    regex = 0xA0
    wildcard = 16 << 10
    transform = 8 << 10
    unrelated = 512
    for mode, conflict, expected in (
        ("transform-conflict", transform, regex),
        ("wildcard-conflict", wildcard, wildcard | transform),
    ):
        config.write_text(
            "[Settings]\nSaveFindReplace=1\nSelectOption=2\nUnrelatedSetting=keep\n"
            f'FindReplaceFlag={unrelated | regex | conflict}\n[Recent Find]\n01="\\ba"\n',
            encoding="utf-16",
        )
        run(mode, unrelated | expected, 3)
print("Search word-start/DotAll and separate preferred/submitted engines persist through real INI/restart")
