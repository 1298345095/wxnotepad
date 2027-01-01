"""Check encoding table generation and fixture assembly from independent small captures."""

import json
import re
import subprocess
import sys
import tempfile
import unittest
from hashlib import sha256
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


class EncodingMappingTools(unittest.TestCase):
    def setUp(self):
        self.root = Path(self.enterContext(tempfile.TemporaryDirectory())).resolve()
        self.capture = self.root / "capture"
        self.capture.mkdir()
        self.output = self.root / "mappings.h"

    def write_json(self, name, data, directory=None):
        path = (directory or self.capture) / name
        path.write_text(json.dumps(data, ensure_ascii=True) + "\n", encoding="utf-8", newline="\n")
        return path

    def run_tool(self, name, *arguments, succeeds=True):
        result = subprocess.run(
            [sys.executable, str(ROOT / "tests/reference_capture" / name), *map(str, arguments)],
            cwd=self.root,
            capture_output=True,
            text=True,
            encoding="utf-8",
            timeout=15,
        )
        if succeeds:
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        else:
            self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)
        return result

    def array_body(self, header, name):
        match = re.search(rf"\b{re.escape(name)}(?:\[\d*\])? = \{{\{{?\n(.*?)\n\}}\}}?;", header, re.S)
        self.assertIsNotNone(match, f"Missing generated array {name}")
        return match.group(1)

    def scalars(self, header, name):
        return [int(value, 16) for value in re.findall(r"0x([0-9a-f]+)", self.array_body(header, name))]

    def pairs(self, header, name):
        return [
            (int(key, 16), int(value, 16))
            for key, value in re.findall(r"\{0x([0-9a-f]+), 0x([0-9a-f]+)\}", self.array_body(header, name))
        ]

    @staticmethod
    def cns_capture():
        return {
            "available": True,
            "single": [chr(value) for value in range(256)],
            "strict_single": [None if value == 128 else chr(value) for value in range(256)],
            "leads": [161, 254],
            "strict_pair": {"41282": "文", "41281": "中", "41216": None, "41283": None},
            "pair": {"41282": "文", "41281": "中", "41216": "?\0", "41283": "?"},
            "encode": {"25991": "a142", "20013": "a141"},
            "no_best_fit": {"25991": "a142", "20013": "a141"},
        }

    def test_cns_tables_preserve_strict_validity_sort_pairs_and_record_capture_hash(self):
        source = self.write_json("cp20000.json", self.cns_capture())
        self.run_tool("generate_chinese_cns_mappings.py", self.capture, self.output)
        header = self.output.read_text(encoding="utf-8")
        self.assertIn(f"// CP20000 capture SHA-256: {sha256(source.read_bytes()).hexdigest()}\n", header)
        self.assertEqual(self.scalars(header, "cnsSingle"), list(range(256)))
        self.assertEqual(self.scalars(header, "cnsStrictSingle"), [int(value != 128) for value in range(256)])
        self.assertEqual(self.scalars(header, "cnsLead"), [int(value in (161, 254)) for value in range(256)])
        self.assertEqual(self.pairs(header, "cnsDecode"), [(0xA141, 0x4E2D), (0xA142, 0x6587)])
        self.assertEqual(self.pairs(header, "cnsEncode"), [(0x4E2D, 0xA141), (0x6587, 0xA142)])
        self.assertTrue(header.endswith("// clang-format on\n"))
        self.assertNotIn(b"\r", self.output.read_bytes())

    def test_cns_rejects_unavailable_best_fit_or_inconsistent_strict_observations(self):
        for defect in ("unavailable", "best-fit", "strict-pair", "invalid-pair", "nul-trail"):
            with self.subTest(defect=defect):
                data = self.cns_capture()
                if defect == "unavailable":
                    data["available"] = False
                elif defect == "best-fit":
                    data["no_best_fit"]["20013"] = "3f"
                elif defect == "strict-pair":
                    data["pair"]["41281"] = "文"
                elif defect == "invalid-pair":
                    data["pair"]["41283"] = "X"
                else:
                    data["pair"]["41216"] = "?"
                self.write_json("cp20000.json", data)
                result = self.run_tool("generate_chinese_cns_mappings.py", self.capture, self.output, succeeds=False)
                self.assertIn("AssertionError", result.stderr)
                self.assertFalse(self.output.exists())

    def test_hz_tables_filter_substitution_and_single_byte_pairs_and_keep_capture_order(self):
        sources = [
            self.write_json(
                "gb2312.pairs.json",
                [[0xD6D0, "中"], [0x0041, "\0A"], [0xA1A1, "?"], [0x0000, ""], [0xCEC4, "文"]],
            ),
            self.write_json("cp20936.singles.json", [[value, chr(value)] for value in range(256)]),
            self.write_json(
                "cp20936.encode.json", [[65, "41"], [0x4E2D, "d6d0"], [0x1F600, "3f"], [128, "80"], [0x6587, "cec4"]]
            ),
        ]
        self.run_tool("generate_hz_mappings.py", self.capture, self.output)
        header = self.output.read_text(encoding="utf-8")
        for source in sources:
            self.assertIn(f"// {source.name} SHA256 {sha256(source.read_bytes()).hexdigest()}\n", header)
        self.assertEqual(self.scalars(header, "hzSingles"), list(range(256)))
        self.assertEqual(self.pairs(header, "hzDecode"), [(0xD6D0, 0x4E2D), (0xCEC4, 0x6587)])
        self.assertEqual(self.pairs(header, "hzEncode"), [(0x4E2D, 0xD6D0), (128, 128), (0x6587, 0xCEC4)])
        self.assertTrue(header.endswith("// clang-format on\n"))

    def test_iso_decode_tables_preserve_leads_nul_trails_and_full_plane_offsets(self):
        self.write_json(
            "cp20936.decode.json",
            {
                "leads": [0xA1, 0xFE],
                "single": [chr(value) for value in range(256)],
                "pair": [[0xA100, "?\0"], [0xA101, "中"], [0xFEFF, "文"]],
            },
        )
        self.run_tool("generate_iso2022_decode_mappings.py", self.capture, self.output)
        header = self.output.read_text(encoding="utf-8")
        self.assertEqual(self.scalars(header, "iso2022Page20936Leads"), [int(i in (161, 254)) for i in range(256)])
        self.assertEqual(self.scalars(header, "iso2022Page20936Singles"), list(range(256)))
        expected = [0x3F] * 24064
        expected[1], expected[-1] = 0x4E2D, 0x6587
        self.assertEqual(self.scalars(header, "iso2022Page20936Pairs"), expected)
        self.assertIn("std::array<char16_t, 24064> iso2022Page20936Pairs", header)

    def test_iso_decode_rejects_a_multiscalar_mapping(self):
        self.write_json("cp20936.decode.json", {"leads": [161], "single": ["?"], "pair": [[0xA101, "AB"]]})
        result = self.run_tool("generate_iso2022_decode_mappings.py", self.capture, self.output, succeeds=False)
        self.assertIn("AssertionError", result.stderr)
        self.assertFalse(self.output.exists())

    def write_iso_encodings(self):
        for page, encoded in (
            (50225, "1b2429430e2122"),
            (50227, "1b2429410e2324"),
            (50229, "1b2429470e2526"),
        ):
            self.write_json(
                f"cp{page}.encode.json",
                [[0, "00"], [65, "41"], [0x4E2D, encoded], [0x6587, "1b242a480e3031"], [0x1F600, "3f"]],
            )

    def test_iso_encode_tables_keep_numeric_pages_and_distinguish_second_plane(self):
        self.write_iso_encodings()
        self.run_tool("generate_iso2022_kr_cn_mappings.py", self.capture, self.output)
        header = self.output.read_text(encoding="utf-8")
        for page, packed in ((50225, 0xA122), (50227, 0xA324), (50229, 0xA526)):
            with self.subTest(page=page):
                self.assertIn(f"std::array<Iso2022ScalarMapping, 4> iso2022Page{page}", header)
                self.assertEqual(
                    self.pairs(header, f"iso2022Page{page}"),
                    [(0, 0), (65, 65), (0x4E2D, packed), (0x6587, 0x1B031)],
                )

    def test_iso_encode_rejects_wrong_designation_and_unexpected_byte_length(self):
        self.write_iso_encodings()
        for invalid in ("1b2429410e2122", "4142"):
            with self.subTest(encoded=invalid):
                self.write_json("cp50225.encode.json", [[0x4E2D, invalid]])
                result = self.run_tool("generate_iso2022_kr_cn_mappings.py", self.capture, self.output, succeeds=False)
                self.assertIn("AssertionError", result.stderr)
                self.assertFalse(self.output.exists())

    def test_fixture_assembly_preserves_original_observations_and_uses_native_hz_bytes(self):
        original = self.root / "original"
        original.mkdir()
        destination = self.root / "fixtures"
        self.write_json(
            "original.json",
            {
                "pages": [
                    {
                        "page": page,
                        "samples": [
                            {"input": encoded, "before": {"codepage": 65001, "hex": decoded}},
                            {"input": "ff", "before": {"codepage": page, "hex": "ff"}},
                        ],
                    }
                    for page, encoded, decoded in ((65000, "2b4141412d", "00"), (52936, "7e7b56507e7d", "e4b8ad"))
                ]
            },
            original,
        )
        self.write_json("cp65000.singles.json", [[0, "\0"], [65, "A"], [255, "\ud800"]])
        self.write_json("cp52936.singles.json", [[0, "\0"], [65, "A"], [128, "€"]])
        self.write_json("hz.ascii.pairs.json", [[0x4142, "AB"], [0, "\0\0"]])
        self.write_json("hz.shifted.pairs.json", [[0x5650, "中"], [0x7E7D, ""]])
        self.write_json("utf7.boundaries.json", [["2b3244336541412d", "\ud83d\ude00"], ["2b2d", "+"]])
        self.write_json("hz.boundaries.json", [["7e7b5650ff", "中\ud800"]])
        self.write_json("hz.encode-cases.json", [["中\0", "7e7b56507e7d00"], ["😀", "3f"]])
        for page in (65000, 52936):
            (original / f"cp{page}.bmp.utf8").write_bytes(f"original decoded {page}".encode() + b"\0")
            (original / f"cp{page}.bmp.bin").write_bytes(f"original encoded {page}".encode() + b"\0")
            (self.capture / f"cp{page}.bmp.bin").write_bytes(f"native encoded {page}".encode() + b"\0")
        self.run_tool("prepare_utf7_hz_fixtures.py", original, self.capture, destination)
        self.assertEqual((destination / "original.json").read_bytes(), (original / "original.json").read_bytes())
        self.assertEqual(
            (destination / "cp65000.decode.tsv").read_bytes(),
            b"00\t00\n41\t41\nff\tefbfbd\n2b3244336541412d\tf09f9880\n2b2d\t2b\n2b4141412d\t00\n",
        )
        self.assertEqual(
            (destination / "cp52936.decode.tsv").read_bytes(),
            b"00\t00\n41\t41\n80\te282ac\n4142\t4142\n0000\t0000\n7e7b5650\te4b8ad\n7e7b7e7d\t\n"
            b"7e7b5650ff\te4b8adefbfbd\n7e7b56507e7d\te4b8ad\n",
        )
        for page in (65000, 52936):
            self.assertEqual(
                (destination / f"cp{page}.bmp.utf8").read_bytes(), (original / f"cp{page}.bmp.utf8").read_bytes()
            )
        self.assertEqual((destination / "cp65000.bmp.bin").read_bytes(), b"original encoded 65000\0")
        self.assertEqual((destination / "cp52936.bmp.bin").read_bytes(), b"native encoded 52936\0")
        self.assertEqual(
            (destination / "hz.encode-cases.json").read_bytes(), (self.capture / "hz.encode-cases.json").read_bytes()
        )
        self.assertEqual((destination / "hz.encode.tsv").read_bytes(), b"e4b8ad00\t7e7b56507e7d00\nf09f9880\t3f\n")


if __name__ == "__main__":
    unittest.main()
