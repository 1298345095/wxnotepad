"""Independent associated application records the actual desktop-link open result."""

import json
import os
import sys
from pathlib import Path

source = Path(sys.argv[1]).resolve(strict=True)
root = Path(os.environ["WXNOTEPAD_FILE_ACTION_ROOT"])
payload = {"argument": sys.argv[1], "target": str(source), "hex": source.read_bytes().hex()}
(root / "opened.tmp").write_text(json.dumps(payload), encoding="utf-8")
(root / "opened.tmp").replace(root / "opened.json")
