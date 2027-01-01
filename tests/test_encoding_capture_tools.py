"""Check capture enumeration and file formats at a controlled Windows API boundary."""

import contextlib
import ctypes as c
import io
import json
import runpy
import sys
import tempfile
import unittest
from collections import Counter
from pathlib import Path
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
CAPTURE_DIR = ROOT / "tests/reference_capture"
sys.path.insert(0, str(CAPTURE_DIR))


class NativeBoundary:
    """Supply known API responses; this double does not model Windows NLS mappings."""

    def __init__(self, case, pages, decode, encode, leads=None):
        self.calls = Counter()
        self.resets = 0
        self.leads = leads or {}

        def multi_byte(page, flags, data, size, target, capacity):
            case.assertIn(page, pages)
            case.assertIn(flags, (0, 8))
            case.assertEqual(size, len(data))
            case.assertEqual(capacity, len(target))
            self.calls["decode", page, flags] += 1
            text = decode(page, data, flags)
            if text is None:
                return 0
            count = len(text.encode("utf-16le", "surrogatepass")) // 2 if c.sizeof(c.c_wchar) == 2 else len(text)
            case.assertLessEqual(count, capacity)
            target.value = text
            return count

        def wide_char(page, flags, data, units, target, capacity, default, used):
            case.assertIn(page, pages)
            case.assertIn(flags, (0, 0x400))
            case.assertEqual(capacity, len(target))
            case.assertIsNone(default)
            raw = data.encode("utf-16le", "surrogatepass") if isinstance(data, str) else data
            case.assertEqual(units, len(raw) // 2)
            text = raw.decode("utf-16le", "surrogatepass")
            payload, substituted = encode(page, text)
            case.assertLessEqual(len(payload), capacity)
            if used is not None:
                case.assertEqual(flags, 0x400)
                used._obj.value = int(substituted)
            else:
                case.assertEqual(flags, 0)
            self.calls["encode", page, flags] += 1
            target[: len(payload)] = payload
            return len(payload)

        self.MultiByteToWideChar = multi_byte
        self.WideCharToMultiByte = wide_char
        self.IsDBCSLeadByteEx = lambda page, value: value in self.leads.get(page, ())
        self.IsValidCodePage = lambda page: page in pages

    def reset_error(self, value):
        if value != 0:
            raise AssertionError(f"Expected the capture to clear last error, got {value}")
        self.resets += 1


def numeric_payload(page, text):
    return f"{page}:".encode("ascii") + text.encode("utf-8"), False


class EncodingCaptureToolsTest(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory(prefix="encoding-capture-tools-")
        self.addCleanup(temporary.cleanup)
        self.directory = Path(temporary.name)
        self.work = self.directory / "work"
        self.work.mkdir()

    def invoke(self, name, kernel, *arguments):
        output = io.StringIO()
        with (
            contextlib.chdir(self.work),
            patch.object(sys, "argv", [name, *map(str, arguments)]),
            patch.object(c, "WinDLL", return_value=kernel, create=True) as loader,
            patch.object(c, "set_last_error", new=kernel.reset_error, create=True),
            contextlib.redirect_stdout(output),
        ):
            runpy.run_path(str(CAPTURE_DIR / name), run_name="__main__")
        if name == "capture_utf7_hz_files_api.py":
            loader.assert_called_once_with("kernel32")
        else:
            loader.assert_called_once_with("kernel32", use_last_error=True)
        self.assertEqual(len(kernel.MultiByteToWideChar.argtypes), 6)
        self.assertEqual(len(kernel.WideCharToMultiByte.argtypes), 8)
        return output.getvalue()

    def read_json(self, output, name):
        return json.loads((output / name).read_text(encoding="utf-8"))

    def symlink(self, path, target):
        try:
            path.symlink_to(target)
        except OSError as error:
            if getattr(error, "winerror", None) == 1314:
                self.skipTest(f"Windows symlink privilege unavailable: {error}")
            raise

    def test_cns_capture_preserves_strict_validity_byte_order_and_summary(self):
        def decode(page, data, flags):
            if data == b"\xa1\xa1":
                return "\u3000"
            if all(value < 128 for value in data):
                return data.decode("ascii")
            return None if flags == 8 else "?" + ("\0" if data.endswith(b"\0") else "")

        mapping = {"\0": b"\0", "A": b"A", "\u3000": b"\xa1\xa1"}
        kernel = NativeBoundary(
            self,
            {20000},
            decode,
            lambda page, text: (mapping.get(text, b"?"), text not in mapping),
            {20000: {0xA1}},
        )
        stdout = self.invoke("capture_chinese_cns_api.py", kernel, "capture")
        output = self.work / "capture"
        self.assertEqual(
            {path.name for path in output.iterdir()}, {"cp20000.json", "cp20000.strict.bin", "summary.json"}
        )
        row = self.read_json(output, "cp20000.json")
        self.assertEqual((row["page"], row["available"], row["leads"]), (20000, True, [0xA1]))
        self.assertEqual(len(row["single"]), 256)
        self.assertEqual(row["single"][0], "\0")
        self.assertIsNone(row["strict_single"][255])
        self.assertEqual(row["pair"]["41216"], "?\0")
        self.assertIsNone(row["strict_pair"]["41216"])
        self.assertEqual(row["strict_pair"]["41377"], "\u3000")
        self.assertEqual(row["encode"], {"0": "00", "65": "41", "12288": "a1a1"})
        self.assertEqual(row["no_best_fit"], row["encode"])
        strict = (output / "cp20000.strict.bin").read_bytes()
        self.assertEqual(len(strict), 65792)
        self.assertEqual(
            [strict[index] for index in (0, 127, 128, 255, 256, 256 + 0xA100, 256 + 0xA1A1, 65791)],
            [1, 1, 0, 0, 1, 0, 1, 0],
        )
        self.assertEqual(sum(strict), 128 + 128 * 128 + 1)
        summary = self.read_json(output, "summary.json")
        self.assertEqual(json.loads(stdout), summary)
        self.assertEqual(summary[0]["encode_count"], 3)
        self.assertEqual(summary[0]["invalid_pair_outputs"], ["?", "?\0"])
        self.assertEqual(summary[0]["zero_flag_differences"], [])
        self.assertEqual(kernel.calls["encode", 20000, 0x400], 63488)
        self.assertEqual(kernel.calls["encode", 20000, 0], 3)
        self.assertEqual(kernel.calls["decode", 20000, 8], 66048)

    def iso_boundary(self):
        leads = {20936: {0xA1}, 20000: {0x81}}

        def decode(page, data, flags):
            self.assertEqual(flags, 0)
            if data[:4] in (b"\x1b$)C", b"\x1b$)A", b"\x1b$)G", b"\x1b$*H"):
                self.assertTrue(data[4:].startswith(b"0!"))
                suffix = data[6:]
                if suffix in (b"\xff", b"\xff\xff"):
                    return None
                if suffix in (b"\xfe", b"\xff\xfe"):
                    return "different sentinel"
                return "S" + suffix.decode("latin1")
            if data.startswith(b"\x1b(I"):
                return "K" + data[3:].decode("latin1")
            if data == b"\x80":
                return None
            if data == b"\x81":
                return "A\0😀"
            if len(data) == 2 and data[0] in leads.get(page, ()):
                return chr(0x4E00 + data[1])
            return data.decode("latin1")

        return NativeBoundary(self, {50225, 50227, 50229, 20936, 20000}, decode, numeric_payload, leads)

    def iso_cases(self):
        # An explicitly selected input directory may be outside the invocation's cwd.
        cases = self.directory / "selected-cases"
        cases.mkdir()
        for page in (50225, 50227, 50229):
            (cases / f"cp{page}.cases.txt").write_text("81\told\told\n80\told\told\n00\told\told\n", encoding="ascii")
        return cases

    def test_iso_capture_keeps_designations_failures_scalar_range_and_case_units(self):
        kernel = self.iso_boundary()
        cases = self.iso_cases()
        self.invoke("capture_iso2022_kr_cn_api.py", kernel, "capture", cases)
        output = self.work / "capture"
        self.assertEqual(len(list(output.iterdir())), 19)
        for name in ("kr", "gb", "cns1", "cns2"):
            with self.subTest(plane=name):
                rows = self.read_json(output, f"{name}.pairs.json")
                self.assertEqual(len(rows), 65536)
                self.assertEqual(rows[0], "\0\0")
                self.assertEqual(rows[0x4142], "AB")
                self.assertIsNone(rows[0xFFFE])
                self.assertIsNone(rows[0xFFFF])
                singles = self.read_json(output, f"{name}.singles.json")
                self.assertEqual(len(singles), 256)
                self.assertEqual(singles[0], "\0")
                self.assertIsNone(singles[254])
                self.assertIsNone(singles[255])
        self.assertEqual(self.read_json(output, "ascii.singles.json")[0], "\0")
        self.assertEqual(self.read_json(output, "kana.singles.json")[65], "KA")
        for page, lead in ((20936, 0xA1), (20000, 0x81)):
            row = self.read_json(output, f"cp{page}.decode.json")
            self.assertEqual((row["page"], row["leads"]), (page, [lead]))
            self.assertEqual(len(row["single"]), 256)
            self.assertEqual(len(row["pair"]), 256)
            self.assertEqual(row["pair"][0], [lead * 256, "一"])
            self.assertEqual(row["pair"][255], [lead * 256 + 255, "仿"])
        for page in (50225, 50227, 50229):
            rows = self.read_json(output, f"cp{page}.encode.json")
            prefix = f"{page}:".encode("ascii").hex()
            self.assertEqual(len(rows), 63488)
            self.assertEqual(rows[0], [0, f"{page}:".encode().hex() + "00"])
            self.assertEqual(rows[0xD7FF][0], 0xD7FF)
            self.assertEqual(rows[0xD800][0], 0xE000)
            self.assertEqual(rows[-1], [0xFFFF, f"{page}:".encode().hex() + "efbfbf"])
            self.assertEqual(
                (output / f"cp{page}.converter-cases.txt").read_text(encoding="ascii"),
                f"81\t4100f09f9880\t{prefix}4100f09f9880\n80\t\t\n00\t00\t{prefix}00\n",
            )
            self.assertEqual(kernel.calls["encode", page, 0], 63490)
        escapes = dict(self.read_json(output, "escapes.json"))
        self.assertEqual(escapes["1b2429433021"], "S")
        self.assertEqual(escapes["1b242a483021"], "S")
        self.assertNotIn("1b203021", escapes)
        self.assertEqual(
            kernel.resets, sum(count for (operation, _, _), count in kernel.calls.items() if operation == "decode")
        )

    def test_iso_capture_rejects_output_leaf_symlink_without_overwriting_target(self):
        output = self.work / "capture"
        output.mkdir()
        target = self.directory / "outside.json"
        target.write_bytes(b"retained external output")
        self.symlink(output / "kr.pairs.json", target)
        with self.assertRaisesRegex(ValueError, "working directory"):
            self.invoke("capture_iso2022_kr_cn_api.py", self.iso_boundary(), output)
        self.assertEqual(target.read_bytes(), b"retained external output")
        self.assertEqual({path.name for path in output.iterdir()}, {"kr.pairs.json"})

    def test_iso_capture_rejects_case_leaf_symlink_outside_selected_directory(self):
        cases = self.iso_cases()
        target = self.directory / "outside-cases.txt"
        original = b"81\tretained\tretained\n"
        target.write_bytes(original)
        source = cases / "cp50225.cases.txt"
        source.unlink()
        self.symlink(source, target)
        with self.assertRaisesRegex(ValueError, "cases directory"):
            self.invoke("capture_iso2022_kr_cn_api.py", self.iso_boundary(), "capture", cases)
        self.assertEqual(target.read_bytes(), original)
        self.assertFalse((self.work / "capture/cp50225.converter-cases.txt").exists())

    def test_utf7_hz_capture_enumerates_complete_tables_and_retains_binary_nuls(self):
        def decode(page, data, flags):
            self.assertEqual(flags, 0)
            if data == b"\xff":
                return None
            if data == b"\0":
                return "\0"
            if data == b"~{\0\0":
                return "中\0"
            if data == b"+2AA-":
                return "\ud800"
            return f"{page}/" + data.decode("latin1")

        kernel = NativeBoundary(self, {65000, 52936, 20936}, decode, numeric_payload)
        self.invoke("capture_utf7_hz_api.py", kernel, "capture")
        output = self.work / "capture"
        self.assertEqual(len(list(output.iterdir())), 15)
        for page in (65000, 52936, 20936):
            with self.subTest(page=page):
                rows = self.read_json(output, f"cp{page}.encode.json")
                self.assertEqual(len(rows), 63488)
                self.assertEqual(rows[0], [0, f"{page}:".encode().hex() + "00"])
                self.assertEqual(rows[0xD800][0], 0xE000)
                self.assertEqual(rows[-1][0], 0xFFFF)
                singles = self.read_json(output, f"cp{page}.singles.json")
                self.assertEqual(len(singles), 256)
                self.assertEqual(singles[0], [0, "\0"])
                self.assertEqual(singles[-1], [255, ""])
                bmp = (output / f"cp{page}.bmp.bin").read_bytes()
                self.assertEqual(len(bmp), 188294)
                self.assertTrue(bmp.startswith(f"{page}:".encode() + b"\0\x01\x02"))
                self.assertTrue(bmp.endswith(b"\xef\xbf\xbd\xef\xbf\xbe\xef\xbf\xbf"))
        for name, first in (("hz.ascii", "52936/\0\0"), ("hz.shifted", "中\0"), ("gb2312", "20936/\0\0")):
            rows = self.read_json(output, f"{name}.pairs.json")
            self.assertEqual(len(rows), 65536)
            self.assertEqual(rows[0], [0, first])
            self.assertEqual(rows[-1][0], 65535)
        cases = dict(self.read_json(output, "hz.encode-cases.json"))
        self.assertEqual(len(cases), 11)
        self.assertEqual(cases["中\0文"], b"52936:\xe4\xb8\xad\0\xe6\x96\x87".hex())
        self.assertEqual(cases["中😀文"], b"52936:\xe4\xb8\xad\xf0\x9f\x98\x80\xe6\x96\x87".hex())
        boundaries = dict(self.read_json(output, "utf7.boundaries.json"))
        self.assertEqual(len(boundaries), 14)
        self.assertEqual(boundaries["2b3241412d"], "\ud800")
        self.assertEqual(len(self.read_json(output, "hz.boundaries.json")), 182)
        self.assertEqual(kernel.calls["encode", 65000, 0], 63489)
        self.assertEqual(kernel.calls["encode", 52936, 0], 63500)

    def test_file_capture_normalizes_surrogates_and_skips_empty_native_calls(self):
        original = self.directory / "original"
        original.mkdir()
        report = {
            "pages": [
                {"page": page, "samples": [{"input": value} for value in ("00", "80", "81", "ff")]}
                for page in (65000, 52936)
            ]
        }
        (original / "original.json").write_text(json.dumps(report), encoding="utf-8")
        responses = {b"ASCII": "ASCII", b"\0": "A\0B", b"\x80": "\ud800", b"\x81": "\ud83d\ude00", b"\xff": None}
        kernel = NativeBoundary(self, {65000, 52936}, lambda page, data, flags: responses[data], numeric_payload)
        self.invoke("capture_utf7_hz_files_api.py", kernel, original, "capture")
        output = self.work / "capture"
        self.assertEqual({path.name for path in output.iterdir()}, {"cp65000.files.tsv", "cp52936.files.tsv"})
        for page in (65000, 52936):
            prefix = f"{page}:".encode("ascii").hex()
            self.assertEqual(
                (output / f"cp{page}.files.tsv").read_bytes(),
                (
                    f"\t\t\n4153434949\t4153434949\t{prefix}4153434949\n"
                    f"00\t410042\t{prefix}410042\n80\tefbfbd\t{prefix}efbfbd\n"
                    f"81\tf09f9880\t{prefix}f09f9880\nff\t\t\n"
                ).encode("ascii"),
            )
            self.assertEqual(kernel.calls["decode", page, 0], 5)
            self.assertEqual(kernel.calls["encode", page, 0], 4)


if __name__ == "__main__":
    unittest.main()
