"""Capture width/kana bytes and history from an independent pinned original.

Usage: python capture_width_kana.py ORIGINAL_EXE EXTERNAL_EVIDENCE_DIRECTORY
The original is copied to an owned portable directory and run on a private desktop.
"""

import ctypes as c
import hashlib
import json
import os
import shutil
import sys
from ctypes import wintypes as w
from pathlib import Path

from original_host import Original, user


def run(executable, output):
    output.mkdir(parents=True, exist_ok=True)
    host = output / "original-portable"
    host.mkdir()
    owned = host / "Notepad4.exe"
    shutil.copy2(executable, owned)
    (host / "Notepad4.ini").write_text("[Notepad4]\n[Settings]\nSaveSettings=0\n", encoding="utf-8")
    user.CreateDesktopW.argtypes = [w.LPCWSTR, w.LPCWSTR, c.c_void_p, w.DWORD, w.DWORD, c.c_void_p]
    user.CreateDesktopW.restype = w.HANDLE
    user.CloseDesktop.argtypes = [w.HANDLE]
    name = f"wxnotepad-width-kana-{os.getpid()}"
    desktop = user.CreateDesktopW(name, None, None, 0, 0x1FF, None)
    assert desktop
    rows = []
    original = None
    try:
        original = Original(None, owned, desktop, name)
        samples = [
            ("ascii", "Az09 !\"#$%&'()*+,-./:;<=>?@[\\]^_`{|}~\t\r\n"),
            ("fullwidth", "Ａｚ０９　！＂＃＄％＆＇（）＊＋，－．／：；＜＝＞？＠［＼］＾＿｀｛｜｝～\r\n"),
            ("half-kana", "｡｢｣､･ｦｧｨｩｪｫｬｭｮｯｰｱｲｳｴｵｶｷｸｹｺｻｼｽｾｿﾀﾁﾂﾃﾄﾅﾆﾇﾈﾉﾊﾋﾌﾍﾎﾏﾐﾑﾒﾓﾔﾕﾖﾗﾘﾙﾚﾛﾜﾝﾞﾟ"),
            ("voicing", "ｶﾞﾊﾟｳﾞﾜﾞｦﾞｲﾞｴﾞ ｶ\u3099 か\u3099 カ\u3099 は\u309a ハ\u309a ガパヴヷヸヹヺ がぱゔ"),
            ("mixed-kana", "ひらがな カタカナ ｶﾀｶﾅ ゃゅょっぁぃぅぇぉゎゕゖ ャュョッァィゥェォヮヵヶ ヽヾゝゞー ゟヿ"),
            ("preserve", "中文 體简 한글 ﾡﾢ ㄱㄲ ᄀᄁ é e\u0301 Å①Ⅳﬃ ©®±￥￦¢£¬¯¦¥₩ 〜～😀𐀀\n\r\n"),
            ("composition", "é Á Ǻ Ａ́ ẹ́ ẹ́ 가 각 각 𝐀𝐚 𝟡 K Å\r\n"),
            ("rectangle-lines", "ｶﾞＡか\nﾊﾟＢは"),
            ("nul-leading", "\0Aｶﾞカ"),
            ("nul-prefix-unchanged", "中\0Aｶﾞカ"),
            ("nul-prefix-changed", "aｶﾞか\0Aカ"),
            ("unchanged", "中😀\r\n"),
        ]
        for command in (40211, 40212, 40215, 40216):
            for label, text in samples:
                data = text.encode()
                for shape in ("forward", "reverse", "empty", "readonly", "multiple", "rectangle"):
                    original.reset(
                        data, len(data) if shape == "reverse" else 0, 0 if shape in ("reverse", "empty") else len(data)
                    )
                    if shape == "multiple":
                        original.send(2563, 1)
                        first = len(text[0].encode())
                        last = len(data) - len(text[-1].encode())
                        original.send(2572, first, 0)  # SetSelection(caret, anchor).
                        original.send(2573, last, len(data))
                    elif shape == "rectangle":
                        original.send(2422, 1)
                        original.send(2590, 0)  # SetRectangularSelectionAnchor.
                        original.send(2588, len(data))  # SetRectangularSelectionCaret.
                    original.send(2282, 1, original.put(b"!"))
                    original.send(2176)
                    if shape == "readonly":
                        original.send(2171, 1)
                    before = original.state()
                    if shape == "multiple":
                        assert before["selections"] == 2, before
                    if shape == "rectangle":
                        assert before["selectionMode"] == 1, before
                    original.command(command)
                    after = original.state()
                    selections = [(original.send(2579, n), original.send(2577, n)) for n in range(after["selections"])]
                    original.send(2171, 0)
                    if after["undo"]:
                        original.send(2176)
                    undo = original.state()
                    if undo["redo"]:
                        original.send(2011)
                    redo = original.state()
                    rows.append(
                        dict(
                            command=command,
                            name=label,
                            shape=shape,
                            before=before,
                            after=after,
                            selections=selections,
                            undo=undo,
                            redo=redo,
                        )
                    )
        result = dict(
            revision="89b8b36e0ee2c23f73be922315f17261ccfbbe1a",
            executable_sha256=hashlib.sha256(owned.read_bytes()).hexdigest(),
            cases=rows,
        )
        (output / "original.json").write_text(json.dumps(result, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
        # Reviewed literals enter the public editor-command test unchanged.
        with (output / "width-kana-reference.tsv").open("w", encoding="utf-8", newline="\n") as stream:
            stream.write(
                "# pinned independent Notepad4 width/kana public command capture; command name input_hex output_hex\n"
            )
            for row in rows:
                if row["shape"] == "forward":
                    stream.write(f"{row['command']}\t{row['name']}\t{row['before']['hex']}\t{row['after']['hex']}\n")
        with (output / "width-kana-states.tsv").open("w", encoding="utf-8", newline="\n") as stream:
            stream.write(
                "# command name shape; before/after/undo/redo: hex anchor caret modified undo redo selections main mode codepage eol readonly\n"
            )
            for row in rows:
                fields = [str(row["command"]), row["name"], row["shape"]]
                for key in ("before", "after", "undo", "redo"):
                    fields += [str(value) for value in row[key].values()]
                fields += [str(value) for pair in row["selections"] for value in pair]
                stream.write("\t".join(fields) + "\n")
        print(f"Captured {len(rows)} original command/history scenes", flush=True)
    finally:
        if original:
            original.close()
        user.CloseDesktop(desktop)


if __name__ == "__main__":
    run(*map(Path, sys.argv[1:3]))
