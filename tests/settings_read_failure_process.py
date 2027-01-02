"""Keep independent disk bytes while real settings writers cannot read an owned INI."""

import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

source = Path(sys.argv[1]).resolve()
with tempfile.TemporaryDirectory(prefix="wxnotepad-unreadable-settings-") as name:
    folder = Path(name)
    executable = folder / source.name
    shutil.copy2(source, executable)
    config = folder / "wxnotepad.ini"
    original = "[Settings]\nSaveSettings=0\n; user comment\nUnrelated=keep\n[Custom]\nValue=preserved\n".encode(
        "utf-16"
    )
    config.write_bytes(original)
    environment = dict(os.environ, PATH=str(source.parent) + os.pathsep + os.environ["PATH"])
    result = subprocess.run([str(executable)], env=environment, timeout=20, check=False)
    assert config.read_bytes() == original, "unreadable configuration was destructively replaced"
    assert result.returncode == 0, result.returncode
    config.unlink()
    subprocess.run([str(executable)], env=environment, timeout=20, check=True)
    assert config.read_bytes() == "[Notepad4]\r\n[wxnotepad]\r\nColorMode=0\r\n".encode("utf-16")
    sibling = folder / "other.txt"
    for content in (b"", b";"):
        config.unlink()
        sibling.write_bytes(content)
        os.link(sibling, config)
        subprocess.run([str(executable)], env=environment, timeout=20, check=True)
        assert config.read_bytes() == "[Notepad4]\r\n".encode("utf-16"), "short INI was not initialized"
        assert sibling.read_bytes() == content, "starting with a short INI changed another hard link"
print("PASS: refused writes and short INI initialization preserve independent files")
