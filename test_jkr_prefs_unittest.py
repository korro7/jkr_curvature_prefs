from __future__ import annotations

from contextlib import redirect_stdout
import io
from pathlib import Path
import tempfile
import unittest

from test_jkr_prefs import parse_prefs_file


class ParsePrefsFileTests(unittest.TestCase):
    def _parse(self, contents: str) -> tuple[int, str]:
        with tempfile.TemporaryDirectory() as directory:
            pref_file = Path(directory) / "jkr_prefs.txt"
            pref_file.write_text(contents, encoding="utf-8")
            output = io.StringIO()
            with redirect_stdout(output):
                status = parse_prefs_file(str(pref_file))
            return status, output.getvalue()

    def test_valid_records_succeed(self) -> None:
        status, output = self._parse(
            "particle:particle 0.08\nparticle:blade 9.0e-2\n"
        )

        self.assertEqual(0, status)
        self.assertIn("Total parsed records: 2", output)
        self.assertIn("VALIDATION OK", output)

    def test_full_line_and_inline_comments_are_ignored(self) -> None:
        status, output = self._parse(
            "# material pairs\nparticle:particle 0.08 # same material\n\n"
        )

        self.assertEqual(0, status)
        self.assertIn("Total parsed records: 1", output)

    def test_missing_file_fails(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            missing = Path(directory) / "missing.txt"
            output = io.StringIO()
            with redirect_stdout(output):
                status = parse_prefs_file(str(missing))

        self.assertNotEqual(0, status)
        self.assertIn("OPEN FAILED", output.getvalue())

    def test_malformed_material_pairs_fail(self) -> None:
        for malformed_pair in ("particle", ":blade", "particle:", "a:b:c"):
            with self.subTest(pair=malformed_pair):
                status, _ = self._parse(f"{malformed_pair} 0.08\n")
                self.assertNotEqual(0, status)

    def test_nonfinite_surface_energy_fails(self) -> None:
        for surface_energy in ("nan", "inf", "-inf", "1e999"):
            with self.subTest(surface_energy=surface_energy):
                status, _ = self._parse(f"particle:blade {surface_energy}\n")
                self.assertNotEqual(0, status)

    def test_negative_surface_energy_fails(self) -> None:
        status, output = self._parse("particle:blade -0.01\n")

        self.assertNotEqual(0, status)
        self.assertIn("must be non-negative", output)

    def test_trailing_token_fails_even_when_another_record_is_valid(self) -> None:
        status, output = self._parse(
            "particle:particle 0.08\nparticle:blade 0.09 trailing\n"
        )

        self.assertNotEqual(0, status)
        self.assertIn("one or more preference records are invalid", output)

    def test_empty_or_comment_only_file_fails(self) -> None:
        for contents in ("", " \n\t\n", "# no records\n"):
            with self.subTest(contents=contents):
                status, output = self._parse(contents)
                self.assertNotEqual(0, status)
                self.assertIn("no valid preference records", output)


if __name__ == "__main__":
    unittest.main()
