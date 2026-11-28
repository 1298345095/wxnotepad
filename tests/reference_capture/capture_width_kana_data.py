"""Freeze Windows NLS width/kana facts for the pinned original's Linux mapping.

Generated facts are measured project data. No Windows implementation code or
Unicode normalization database is copied. Requires native Windows; no runtime dependency.
"""

import argparse
import ctypes as c
import json
import platform
import unicodedata
from pathlib import Path

FLAGS = {"Fullwidth": 0x800000, "Halfwidth": 0x400000, "Hiragana": 0x100000, "Katakana": 0x200000}


class NlsVersion(c.Structure):
    _fields_ = [
        ("size", c.c_ulong),
        ("version", c.c_ulong),
        ("defined_version", c.c_ulong),
        ("effective_id", c.c_ulong),
        ("guid", c.c_ubyte * 16),
    ]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--evidence", type=Path, required=True)
    args = parser.parse_args()
    kernel = c.WinDLL("kernel32", use_last_error=True)
    kernel.LCMapStringEx.argtypes = [
        c.c_wchar_p,
        c.c_ulong,
        c.c_wchar_p,
        c.c_int,
        c.c_wchar_p,
        c.c_int,
        c.c_void_p,
        c.c_void_p,
        c.c_longlong,
    ]
    buffer = c.create_unicode_buffer(16)

    def mapping(text, flags):
        length = len(text.encode("utf-16-le")) // 2
        count = kernel.LCMapStringEx(None, flags, text, length, buffer, len(buffer), None, None, 0)
        if not count:
            raise c.WinError(c.get_last_error())
        return buffer[:count].encode("utf-16-le").decode("utf-16-le")

    captured = {}
    # Unicode metadata discovers inputs to measure; it never supplies expected
    # output. NLS also composes non-preferred canonical orders such as Ê + dot.
    canonical_starters = set()
    canonical_marks = set()
    for point in range(0x110000):
        decomposition = unicodedata.decomposition(chr(point)).split()
        if len(decomposition) == 2 and not decomposition[0].startswith("<"):
            parts = [int(value, 16) for value in decomposition]
            canonical_starters.add(ord(unicodedata.normalize("NFD", chr(parts[0]))[0]))
            canonical_marks.add(parts[1])
    bases = []
    marks = []
    hangul_inputs = []
    for point in range(0x110000):
        folded = unicodedata.normalize("NFKD", chr(point))
        if folded and ord(folded[0]) in canonical_starters:
            bases.append(point)
        if point in canonical_marks or (folded and ord(folded[-1]) in canonical_marks):
            marks.append(point)
        if (
            0x1100 <= point <= 0x11FF
            or 0x3130 <= point <= 0x318F
            or 0x3200 <= point <= 0x327F
            or 0xFFA0 <= point <= 0xFFDC
        ):
            hangul_inputs.append(point)
    for name, flag in FLAGS.items():
        singles = {}
        for point in range(0x110000):
            if 0xD800 <= point <= 0xDFFF:
                continue
            text = chr(point)
            result = mapping(text, flag)
            if result != text:
                singles[point] = result
        pairs = {}
        # NLS width/kana context is Japanese voiced and semi-voiced marks.
        # Exhaust the entire BMP before each combining/spacing/halfwidth mark,
        # including hiragana, katakana, halfwidth kana and unrelated scripts.
        for point in range(0x10000):
            if 0xD800 <= point <= 0xDFFF:
                continue
            for mark in (0x3099, 0x309A, 0x309B, 0x309C, 0xFF9E, 0xFF9F):
                text = chr(point) + chr(mark)
                result = mapping(text, flag)
                scalar = singles.get(point, chr(point)) + singles.get(mark, chr(mark))
                if result != scalar:
                    pairs[point << 21 | mark] = result
        # Canonical decomposition gives candidate pairs only. The actual
        # mapping and exclusions are measured from NLS, never inferred from
        # Unicode equivalence. Include width variants of the initial scalar.
        inverse = {}
        for point in range(0x110000):
            candidate = unicodedata.normalize("NFKC", chr(point))
            if len(candidate) == 1 and candidate != chr(point):
                inverse.setdefault(ord(candidate), []).append(point)
        for point, result in singles.items():
            if len(result) == 1:
                inverse.setdefault(ord(result), []).append(point)
        for point in range(0x110000):
            decomposition = unicodedata.decomposition(chr(point)).split()
            if len(decomposition) != 2 or decomposition[0].startswith("<"):
                continue
            first, second = (int(value, 16) for value in decomposition)
            for initial in (first, *inverse.get(first, ())):
                text = chr(initial) + chr(second)
                result = mapping(text, flag)
                scalar = singles.get(initial, chr(initial)) + singles.get(second, chr(second))
                if result != scalar:
                    pairs[initial << 21 | second] = result
        if name == "Fullwidth":
            for first in bases:
                for second in marks:
                    text = chr(first) + chr(second)
                    result = mapping(text, flag)
                    scalar = singles.get(first, chr(first)) + singles.get(second, chr(second))
                    if result != scalar:
                        pairs[first << 21 | second] = result
            roles = {"Lead": {}, "Vowel": {}, "Trail": {}}
            for point in hangul_inputs:
                tests = (
                    ("Lead", chr(point) + chr(0x1161)),
                    ("Vowel", chr(0x1100) + chr(point)),
                    ("Trail", chr(0xAC00) + chr(point)),
                )
                for role, text in tests:
                    result = mapping(text, flag)
                    if len(result) != 1 or not 0xAC00 <= ord(result) < 0xD7A4:
                        continue
                    offset = ord(result) - 0xAC00
                    value = offset // 588 if role == "Lead" else offset // 28 if role == "Vowel" else offset
                    roles[role][point] = value
            for lead, lead_index in roles["Lead"].items():
                for vowel, vowel_index in roles["Vowel"].items():
                    assert mapping(chr(lead) + chr(vowel), flag) == chr(0xAC00 + (lead_index * 21 + vowel_index) * 28)
            for syllable in range(0xAC00, 0xD7A4, 28):
                for trail, trail_index in roles["Trail"].items():
                    assert mapping(chr(syllable) + chr(trail), flag) == chr(syllable + trail_index)
            # All 11,172 modern Hangul compositions are checked independently
            # before using the compact UAX #15 arithmetic in the runtime.
            for lead in range(19):
                for vowel in range(21):
                    syllable = 0xAC00 + (lead * 21 + vowel) * 28
                    assert mapping(chr(0x1100 + lead) + chr(0x1161 + vowel), flag) == chr(syllable)
                    for trail in range(1, 28):
                        assert mapping(chr(syllable) + chr(0x11A7 + trail), flag) == chr(syllable + trail)
        captured[name] = dict(singles=singles, pairs=pairs)
        print(name, len(singles), "scalar mappings;", len(pairs), "contextual pairs", flush=True)
    locale = c.create_unicode_buffer(85)
    kernel.GetUserDefaultLocaleName(locale, len(locale))
    version = NlsVersion()
    version.size = c.sizeof(version)
    kernel.GetNLSVersionEx.argtypes = [c.c_int, c.c_wchar_p, c.POINTER(NlsVersion)]
    assert kernel.GetNLSVersionEx(1, None, c.byref(version))
    args.evidence.mkdir(parents=True, exist_ok=True)
    (args.evidence / "nls-width-kana.json").write_text(
        json.dumps(
            dict(
                platform=platform.platform(),
                locale=locale.value,
                nls_version=version.version,
                nls_defined_version=version.defined_version,
                nls_effective_id=version.effective_id,
                nls_guid=bytes(version.guid).hex(),
                candidate_unicode_version=unicodedata.unidata_version,
                flags=FLAGS,
                mappings=captured,
            ),
            ensure_ascii=False,
            indent=2,
        )
        + "\n",
        encoding="utf-8",
    )
    (args.evidence / "nls-hangul-roles.json").write_text(json.dumps(roles, indent=2) + "\n", encoding="utf-8")
    with args.output.open("w", encoding="utf-8", newline="\n") as stream:
        stream.write(
            "// Generated by tests/reference_capture/capture_width_kana_data.py; measured Windows NLS facts.\n"
        )
        stream.write(f"// {platform.platform()}, locale {locale.value}; Notepad4 89b8b36 flags, no normalization.\n")
        stream.write(
            "#pragma once\n#include <array>\n#include <cstdint>\n#include <utility>\nnamespace WidthKanaData {\nstruct Mapping {\n    uint64_t key;\n    uint32_t first;\n    uint32_t second;\n};\n"
        )
        for name, values in captured.items():
            for kind in ("singles", "pairs"):
                entries = values[kind]
                stream.write(f"inline constexpr std::array<Mapping, {len(entries)}> {name}{kind.title()}{{{{\n")
                for key, result in sorted(entries.items()):
                    assert 1 <= len(result) <= 2 and all(ord(character) != 0 for character in result)
                    assert kind == "singles" or len(result) == 1
                    first = ord(result[0])
                    second = ord(result[1]) if len(result) == 2 else 0
                    stream.write(f"    {{0x{key:x}, 0x{first:x}, 0x{second:x}}},\n")
                stream.write("}};\n")
        for role, values in roles.items():
            stream.write(
                f"inline constexpr std::array<std::pair<uint32_t, uint32_t>, {len(values)}> Hangul{role}{{{{\n"
            )
            for point, value in values.items():
                stream.write(f"    {{0x{point:x}, {value}}},\n")
            stream.write("}};\n")
        stream.write("} // namespace WidthKanaData\n")


if __name__ == "__main__":
    main()
