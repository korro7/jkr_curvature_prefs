import pathlib
import re
import subprocess
import sys
import time
import unittest


ROOT = pathlib.Path(__file__).resolve().parent
RUNNER = ROOT / "run_verifier_with_timeout.py"


class LegacyVerifierContractTests(unittest.TestCase):
    def source(self, name):
        return (ROOT / name).read_text(encoding="utf-8")

    def test_contact_radius_verifier_is_explicit_and_assertive(self):
        source = self.source("verify_contact_radius.cpp")

        self.assertRegex(source, r"int\s+main\s*\(\s*int\s+argc")
        self.assertIn("DLL under test:", source)
        self.assertIn("PASS:", source)
        self.assertIn("FAIL:", source)
        self.assertRegex(source, r"return\s+failures\s*==\s*0\s*\?\s*0\s*:")
        self.assertNotIn("verify_contact_radius_result.txt", source)
        self.assertNotRegex(source, re.escape("D:\\wzh_pro\\"))

    def test_setup_verifier_is_explicit_and_bounded(self):
        source = self.source("verify_jkr_setup.cpp")

        self.assertRegex(source, r"int\s+main\s*\(\s*int\s+argc")
        self.assertIn("DLL under test:", source)
        self.assertIn("PASS:", source)
        self.assertIn("FAIL:", source)
        self.assertNotIn("verify_jkr_setup_result.txt", source)
        self.assertNotRegex(source, re.escape("D:\\wzh_pro\\"))

    def test_timeout_runner_propagates_failure(self):
        completed = subprocess.run(
            [
                sys.executable,
                str(RUNNER),
                "--timeout-ms",
                "1000",
                "--",
                sys.executable,
                "-c",
                "import sys; sys.exit(7)",
            ],
            check=False,
            capture_output=True,
            text=True,
        )

        self.assertEqual(completed.returncode, 7, completed.stdout + completed.stderr)

    def test_timeout_runner_terminates_hung_verifier(self):
        started = time.monotonic()
        completed = subprocess.run(
            [
                sys.executable,
                str(RUNNER),
                "--timeout-ms",
                "100",
                "--",
                sys.executable,
                "-c",
                "import time; time.sleep(5)",
            ],
            check=False,
            capture_output=True,
            text=True,
            timeout=3,
        )

        self.assertEqual(completed.returncode, 124, completed.stdout + completed.stderr)
        self.assertLess(time.monotonic() - started, 3.0)


if __name__ == "__main__":
    unittest.main()
