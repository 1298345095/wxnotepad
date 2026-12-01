"""Capture the pinned original's four local ELS Latin commands and history."""

import ctypes as c
import hashlib
import json
import os
import shutil
import sys
from ctypes import wintypes as w
from pathlib import Path

from original_host import Original, user
from transliteration_capture import capture_command_history, prepare_selection

SAMPLES = {
    40220: [
        "বাংলা বাংলাদেশ",
        "ক্ষ জ্ঞ শ্র ক্ক র্ক কা কি কী কু কূ কৃ কে কৈ কো কৌ",
        "A বাংলা 123 😀\r\nবাংলা\rবাংলা\n",
        "বাংলা\0বাংলাদেশ",
        "A\0বাংলা",
        "\0বাংলা",
        "ASCII 123 😀 漢字",
        "় ্ ঁ ঃ ং",
    ],
    40219: [
        "Привет Москва Щука Юлия",
        "Ё ё Й й Ъ ъ Ь ь Ж ж Ц ц Щ щ Ї ї Є є Љ љ Њ њ",
        "A Москва 123 😀\r\nПривет\rМосква\n",
        "Москва\0Привет",
        "A\0Москва",
        "\0Москва",
        "ASCII 123 😀 漢字",
        "И\u0306 Е\u0308 й ё",
    ],
    40218: [
        "हिन्दी भारत संस्कृत",
        "क्ष ज्ञ श्र क्क र्क का कि की कु कू कृ के कै को कौ",
        "A हिन्दी 123 😀\r\nभारत\rहिन्दी\n",
        "भारत\0हिन्दी",
        "A\0भारत",
        "\0भारत",
        "ASCII 123 😀 漢字",
        "़ ् ँ ः ं",
    ],
    40217: [
        "മലയാളം കേരളം",
        "ക്ഷ ജ്ഞ ശ്ര ക്ക ര്ക കാ കി കീ കു കൂ കൃ കേ കൈ കോ കൗ",
        "A മലയാളം 123 😀\r\nകേരളം\rമലയാളം\n",
        "കേരളം\0മലയാളം",
        "A\0കേരളം",
        "\0കേരളം",
        "ASCII 123 😀 漢字",
        "് ം ഃ ൻ ർ ൽ ൾ ൺ",
    ],
}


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
    name = f"wxnotepad-latin-{os.getpid()}"
    desktop = user.CreateDesktopW(name, None, None, 0, 0x1FF, None)
    assert desktop
    original = None
    rows = []
    files = []
    try:
        original = Original(None, owned, desktop, name)
        for command, samples in SAMPLES.items():
            for index, sample in enumerate(samples):
                for shape in ("forward", "reverse", "empty", "readonly", "multiple", "rectangle"):
                    prepare_selection(original, sample, shape)
                    before = original.state()
                    history = capture_command_history(original, command)
                    rows.append(dict(command=command, sample=index, shape=shape, before=before, **history))
                original.reset(sample.encode(), 0, len(sample.encode()))
                original.command(command)
                after = original.text().decode()
                for codec, bom in (
                    ("utf-8", b""),
                    ("utf-8", b"\xef\xbb\xbf"),
                    ("utf-16-le", b"\xff\xfe"),
                    ("utf-16-be", b"\xfe\xff"),
                ):
                    files.append(
                        dict(
                            command=command,
                            sample=index,
                            codec=codec,
                            before=(bom + sample.encode(codec)).hex(),
                            after=(bom + after.encode(codec)).hex(),
                            before_utf8=sample.encode().hex(),
                            after_utf8=after.encode().hex(),
                        )
                    )
        result = dict(
            revision="89b8b36e0ee2c23f73be922315f17261ccfbbe1a",
            executable_sha256=hashlib.sha256(owned.read_bytes()).hexdigest(),
            cases=rows,
            files=files,
        )
        (output / "original.json").write_text(json.dumps(result, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
        with (output / "latin-reference.tsv").open("w", encoding="utf-8", newline="\n") as stream:
            stream.write("# command sample shape before_hex; after/undo/redo states; selection endpoints\n")
            for row in rows:
                fields = [str(row["command"]), str(row["sample"]), row["shape"], row["before"]["hex"]]
                for key in ("after", "undo", "redo"):
                    fields += [str(value) for value in row[key].values()]
                fields += [str(value) for pair in row["selections"] for value in pair]
                stream.write("\t".join(fields) + "\n")
        with (output / "latin-files.tsv").open("w", encoding="utf-8", newline="\n") as stream:
            stream.write("# command sample codec before after before_utf8 after_utf8\n")
            for row in files:
                stream.write("\t".join(str(value) for value in row.values()) + "\n")
        print(
            f"Captured {len(rows)} original selection/history scenes and {len(files)} independent encoded file bodies",
            flush=True,
        )
    finally:
        if original:
            original.close()
        user.CloseDesktop(desktop)


if __name__ == "__main__":
    run(*map(Path, sys.argv[1:3]))
