"""Coverage and byte integrity of the independently captured all-scheme oracle."""

import hashlib
import json
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tests/reference_capture"))
from all_schemes_samples import DIALECTS, SAMPLES  # noqa: E402 -- shared human-authored capture inputs
from capture_all_scheme_comments import CASES  # noqa: E402 -- independently captured exact comment inputs

DATA = ROOT / "tests/data"


class AllSchemesReferenceTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.provenance = json.loads((DATA / "all_schemes_provenance.json").read_text(encoding="utf-8"))

    def test_exact_original_executable_and_all_explicit_schemes(self):
        self.assertEqual(self.provenance["revision"], "89b8b36e0ee2c23f73be922315f17261ccfbbe1a")
        self.assertEqual(
            self.provenance["executable_sha256"], "c4ae363348fe833b39c9d9b77f1f0b85565f140f7c5e52c51a0b91cf896227d9"
        )
        expected = {(identity, name) for identity, name, *_ in [*SAMPLES, *DIALECTS]}
        actual = {(scheme["scheme_id"], scheme["name"]) for scheme in self.provenance["schemes"]}
        self.assertEqual(actual, expected)
        self.assertEqual(len(actual), 60)
        for scheme in self.provenance["schemes"]:
            self.assertTrue(scheme["original_s_argument"])
            self.assertGreater(scheme["lexer"], 0)

    def test_every_original_style_byte_and_fold_line_is_retained(self):
        expected = {(identity, name): (complete, incomplete) for identity, name, complete, incomplete in SAMPLES}
        expected.update(
            {(identity, name): (complete, incomplete) for identity, name, _, complete, incomplete in DIALECTS}
        )
        observed = set()
        for group in range(6):
            rows = self.rows(f"all_schemes_styles_{group}.tsv")
            self.assertEqual(len(rows), 80)
            for start in range(0, len(rows), 4):
                sequence = rows[start : start + 4]
                self.assertEqual([row[1] for row in sequence], ["base", "edit", "undo", "redo"])
                self.assertEqual(len({row[0] for row in sequence}), 1)
                identity, name, sample = sequence[0][0].split("|")
                key = (int(identity), name)
                observed.add((*key, sample))
                base = bytes.fromhex(sequence[0][3])
                self.assertEqual(base.decode("utf-8"), expected[key][sample == "incomplete"])
                deleted = int(sequence[0][2])
                edited = base[:deleted] + base[deleted + 1 :]
                self.assertEqual([bytes.fromhex(row[3]) for row in sequence], [base, edited, base, edited])
                for row in sequence:
                    self.assertEqual(len(row), 7)
                    text = bytes.fromhex(row[3])
                    text.decode("utf-8")
                    self.assertEqual(len(bytes.fromhex(row[4])), len(text))
                    self.assertEqual(len(row[5].split(",")), text.count(b"\n") + 1)
                    self.assertEqual(len(row[6].split(",")), text.count(b"\n") + 1)
        self.assertEqual(observed, {(*key, sample) for key in expected for sample in ["complete", "incomplete"]})

    def test_all_original_operation_states_are_retained(self):
        names = {scheme["name"] for scheme in self.provenance["schemes"]}
        observed = set()
        for group in range(6):
            for row in self.rows(f"all_schemes_operations_{group}.tsv"):
                self.assertEqual(len(row), 23)
                observed.add(row[0])
                for column in [2, 4, 8, 11, 12]:
                    bytes.fromhex(row[column]).decode("utf-8")
                for column in [3, 5, 6, *range(9, 11), *range(13, 23)]:
                    self.assertGreaterEqual(int(row[column]), 0)
        self.assertTrue(names <= observed)

    def test_exact_comment_context_and_newline_boundary_inputs_are_retained(self):
        reference = json.loads((DATA / "all_scheme_comments_reference.json").read_text(encoding="utf-8"))
        self.assertEqual(reference["revision"], self.provenance["revision"])
        self.assertEqual(reference["executable_sha256"], self.provenance["executable_sha256"])
        self.assertEqual(len(reference["cases"]), len(CASES))
        for row, (name, text, anchor, caret, eol, block, readonly, twice) in zip(
            reference["cases"], CASES, strict=True
        ):
            self.assertEqual((row["scheme"], row["block"]), (name, block))
            state = row["before"]
            self.assertEqual(bytes.fromhex(state["hex"]).decode(), text)
            self.assertEqual(
                (state["anchor"], state["caret"], state["eol"], state["readonly"]), (anchor, caret, eol, readonly)
            )
            self.assertEqual(len(bytes.fromhex(row["styles_before"])), len(text.encode()))
            self.assertEqual("second" in row, twice)
            final = row["second" if twice else "first"]
            self.assertEqual(row["redo"]["hex"], final["hex"])

    def rows(self, name):
        data = (DATA / name).read_bytes()
        record = self.provenance["files"][name]
        self.assertEqual(hashlib.sha256(data).hexdigest(), record["sha256"])
        rows = [line.split("\t") for line in data.decode("utf-8").splitlines() if line and not line.startswith("#")]
        self.assertEqual(len(rows), record["rows"])
        return rows


if __name__ == "__main__":
    unittest.main()
