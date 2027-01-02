"""Verify Chinese commands in the delivered English, Simplified and Traditional UI."""

import argparse
import json
import sys
import tempfile
from pathlib import Path

from support.app_package import bundle_application, environment, menus, settings
from support.observed_app import Process

TEXT = {
    "en": (1033, "Text &Transliteration", ("Chinese Traditional to &Simplified", "Chinese Simplified to &Traditional")),
    "zh_CN": (2052, "文本转译(&T)", ("中文繁体转简体(&S)", "中文简体转繁体(&T)")),
    "zh_TW": (1028, "文字轉譯(&T)", ("中文繁體轉簡體(&S)", "中文簡體轉繁體(&T)")),
}
COMMANDS = (40213, 40214)
SELECT_ALL = 5037  # Public wxID_SELECTALL command.
BOM = b"\xef\xbb\xbf"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--cmake-dir", type=Path, required=True)
    parser.add_argument("--evidence", type=Path, required=True)
    args = parser.parse_args()
    args.evidence.mkdir(parents=True, exist_ok=True)
    capability = "els" if sys.platform == "win32" else "nls-fallback"
    fixtures = {}
    for line in (Path(__file__).parent / "data/chinese_reference.tsv").read_text().splitlines():
        if line.startswith("#"):
            continue
        fields = line.split("\t")
        if fields[0] == capability and fields[3] == "forward":
            fixtures[int(fields[1]), int(fields[2])] = bytes.fromhex(fields[4]), bytes.fromhex(fields[5])
    receipts = []
    with tempfile.TemporaryDirectory(prefix="chinese-package-", dir=args.evidence) as name:
        directory = Path(name).resolve()
        executable = bundle_application(
            args.executable.resolve(), args.cmake_dir.resolve(), directory / "bundle", directory / "bundle-reports"
        )
        for code, (language, submenu, labels) in TEXT.items():
            settings(executable.parent / "wxnotepad.ini", language, "DefaultEOLMode=0\n")
            source = directory / f"{code}.txt"
            # Reuse the same relocated bundle and saved language preference on restart.
            for restart in (False, True):
                source.write_bytes(BOM + fixtures[40213, 3][0])
                app = Process(
                    executable,
                    directory / f"{code}-{int(restart)}",
                    environment(executable, directory / "children", "en"),
                    startup=source,
                    cwd=directory,
                )
                try:
                    items = menus(app.state)
                    group = next(identity for identity, item in items.items() if item["label"] == submenu)
                    group_path = items[group]["path"]
                    assert group_path.startswith("6/"), items[group]
                    identities = [
                        next(identity for identity, item in items.items() if item["label"] == label) for label in labels
                    ]
                    assert [items[identity]["path"] for identity in identities] == [
                        group_path + "/3",
                        group_path + "/4",
                    ]
                    assert all(items[identity]["enabled"] == "0" for identity in identities)
                    assert all("\t" not in items[identity]["label"] for identity in identities)
                    for command, identity in zip(COMMANDS, identities):
                        for sample in ((3 if command == 40213 else 2), 4, 6):
                            before, after = fixtures[command, sample]
                            source.write_bytes(BOM + before)
                            app.send("open", str(source))
                            metadata = {key: app.state[key] for key in ("document_path", "encoding", "bom", "eol_mode")}
                            app.choose(SELECT_ALL)
                            assert menus(app.state)[identity]["enabled"] == "1"
                            app.choose(identity)
                            assert {key: app.state[key] for key in metadata} == metadata
                            assert source.read_bytes() == BOM + before, "conversion does not automatically save"
                            assert app.state["dirty"] == str(int(before != after))
                            app.send("save")
                            assert source.read_bytes() == BOM + after, (
                                code,
                                command,
                                sample,
                                source.read_bytes().hex(),
                            )
                            assert app.state["dirty"] == "0"
                            receipts.append(
                                dict(
                                    language=code,
                                    restart=restart,
                                    capability=capability,
                                    command=command,
                                    sample=sample,
                                    input=before.hex(),
                                    output=after.hex(),
                                    metadata=metadata,
                                )
                            )
                    app.close()
                finally:
                    app.stop()
                print(
                    f"PASS: packaged {code} Chinese commands, exact original {capability} bytes; restart={restart}",
                    flush=True,
                )
    (args.evidence / "receipts.json").write_text(json.dumps(receipts, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
