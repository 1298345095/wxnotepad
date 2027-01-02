"""Replay width/kana conversions through the real packaged three-language menus."""

import argparse
import json
import tempfile
from pathlib import Path

from support.app_package import bundle_application, environment, menus, settings
from support.observed_app import Process

TEXT = {
    "en": (
        1033,
        "Text &Transliteration",
        (
            "Halfwidth Form to Full&width",
            "Fullwidth Form to H&alfwidth",
            "Japanese Katakana to &Hiragana",
            "Japanese Hiragana to &Katakana",
        ),
    ),
    "zh_CN": (
        2052,
        "文本转译(&T)",
        ("半角转全角(&W)", "全角转半角(&A)", "日语片假名转平假名(&H)", "日语平假名转片假名(&K)"),
    ),
    "zh_TW": (
        1028,
        "文字轉譯(&T)",
        ("半形轉全形(&W)", "全形轉半形(&A)", "日語片假名轉平假名(&H)", "日語平假名轉片假名(&K)"),
    ),
}
COMMANDS = (40211, 40212, 40215, 40216)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--cmake-dir", type=Path, required=True)
    parser.add_argument("--evidence", type=Path, required=True)
    args = parser.parse_args()
    args.evidence.mkdir(parents=True, exist_ok=True)
    # Exact bytes frozen from the independent original, not from the runtime
    # table or a Unicode normalization implementation.
    fixtures = {}
    for line in (Path(__file__).parent / "data/width_kana_reference.tsv").read_text().splitlines():
        if line.startswith("#"):
            continue
        command, name, before, after = line.split("\t")
        if name in ("voicing", "composition", "preserve"):
            fixtures[int(command), name] = bytes.fromhex(before), bytes.fromhex(after)
    receipts = []
    with tempfile.TemporaryDirectory(prefix="width-kana-package-", dir=args.evidence) as name:
        directory = Path(name).resolve()
        executable = bundle_application(
            args.executable.resolve(), args.cmake_dir.resolve(), directory / "bundle", directory / "bundle-reports"
        )
        for code, (language, submenu, labels) in TEXT.items():
            settings(executable.parent / "wxnotepad.ini", language, "DefaultEOLMode=0\n")
            source = directory / f"{code}.txt"
            source.write_bytes(fixtures[40211, "voicing"][0])
            app = Process(
                executable,
                directory / code,
                environment(executable, directory / "children", code),
                startup=source,
                cwd=directory,
            )
            try:
                items = menus(app.state)
                group = next(identity for identity, item in items.items() if item["label"] == submenu)
                group_path = items[group]["path"]
                assert group_path.startswith("6/"), items[group]
                # The original ordering leaves width and kana in separate groups.
                identities = [
                    next(identity for identity, item in items.items() if item["label"] == label) for label in labels
                ]
                positions = [int(items[identity]["path"].rsplit("/", 1)[1]) for identity in identities]
                assert (
                    positions[0] == 0
                    and positions[1] == 1
                    and positions[2] > positions[1] + 1
                    and positions[3] == positions[2] + 1
                )
                assert all(items[identity]["path"].rsplit("/", 1)[0] == group_path for identity in identities)
                assert all(items[identity]["enabled"] == "0" for identity in identities)
                for command, identity in zip(COMMANDS, identities):
                    for sample in ("voicing", "composition", "preserve"):
                        before, after = fixtures[command, sample]
                        source.write_bytes(before)
                        app.send("open", str(source))
                        app.choose(5037)  # wxID_SELECTALL.
                        assert menus(app.state)[identity]["enabled"] == "1"
                        app.choose(identity)
                        assert app.state["document_path"] == str(source)
                        assert app.state["dirty"] == str(int(before != after))
                        output = directory / f"{code}-{command}-{sample}.txt"
                        app.send("save", str(output))
                        assert output.read_bytes() == after, (
                            code,
                            command,
                            sample,
                            output.read_bytes().hex(),
                            after.hex(),
                        )
                        receipts.append(
                            dict(
                                language=code,
                                command=command,
                                sample=sample,
                                input=before.hex(),
                                output=after.hex(),
                                menu_path=menus(app.state)[identity]["path"],
                            )
                        )
                app.close()
            finally:
                app.stop()
            print(
                f"PASS: packaged {code} width/kana menu labels, groups, exact saved bytes and document identity",
                flush=True,
            )
    (args.evidence / "receipts.json").write_text(json.dumps(receipts, indent=2) + "\n")


if __name__ == "__main__":
    main()
