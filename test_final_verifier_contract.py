import pathlib
import re
import unittest


ROOT = pathlib.Path(__file__).resolve().parent
SOURCE = (ROOT / "verify_final_jkr.cpp").read_text(encoding="utf-8")


class FinalVerifierContractTests(unittest.TestCase):
    def test_requires_exactly_dll_and_preferences_arguments(self):
        self.assertRegex(SOURCE, r"if\s*\(\s*argc\s*!=\s*3\s*\)")
        self.assertNotRegex(SOURCE, r"argc\s*>\s*[12]")

    def test_has_no_machine_specific_or_tracked_output_path(self):
        self.assertNotIn(r"D:\\wzh_pro", SOURCE)
        self.assertNotIn("verify_final_jkr_result.txt", SOURCE)
        self.assertNotIn("std::ofstream", SOURCE)

    def test_emits_results_to_standard_output(self):
        self.assertRegex(SOURCE, r"std::ostream\s*&\s*log\s*=\s*std::cout\s*;")

    def test_reports_the_effective_input_paths(self):
        self.assertIn('"DLL path: "', SOURCE)
        self.assertIn('"Preferences path: "', SOURCE)
        self.assertRegex(SOURCE, r"log\s*<<\s*\"DLL path: \"\s*<<\s*dllPath")
        self.assertRegex(SOURCE, r"log\s*<<\s*\"Preferences path: \"\s*<<\s*prefPath")

    def test_usage_and_verification_failures_are_nonzero(self):
        self.assertRegex(SOURCE, r"if\s*\(\s*argc\s*!=\s*3\s*\)[\s\S]*?return\s+[1-9]\d*\s*;")
        self.assertIn("return failures == 0 ? 0 : 1;", SOURCE)


if __name__ == "__main__":
    unittest.main()
