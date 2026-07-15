from __future__ import annotations

import re
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parent
PIPELINE = ROOT / "run_all_verification.ps1"


class VerificationPipelineContractTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        if not PIPELINE.is_file():
            raise AssertionError(
                "run_all_verification.ps1 must provide the one-command clean verification pipeline"
            )
        cls.source = PIPELINE.read_text(encoding="utf-8")

    def test_sdk_and_isolated_run_directory_are_configurable(self) -> None:
        self.assertRegex(self.source, r"(?i)\[string\]\s*\$EdemSdkDir")
        self.assertIn("EDEM_SDK_DIR", self.source)
        self.assertRegex(self.source, r"(?i)\[string\]\s*\$VerificationRoot")
        self.assertIn(".verification", self.source)

    def test_clean_build_never_targets_the_tracked_release_dll(self) -> None:
        self.assertIn("vs_compile_jkr.bat", self.source)
        self.assertIn("JKR_OUTPUT_DIR", self.source)
        self.assertNotIn("verify_final_jkr_result.txt", self.source)
        self.assertNotIn("verify_contact_radius_result.txt", self.source)
        self.assertNotIn("verify_jkr_setup_result.txt", self.source)

    def test_all_three_verifiers_are_compiled_and_run_through_timeout_runner(self) -> None:
        for source_name in (
            "verify_final_jkr.cpp",
            "verify_contact_radius.cpp",
            "verify_jkr_setup.cpp",
        ):
            self.assertIn(source_name, self.source)

        self.assertIn("run_verifier_with_timeout.py", self.source)
        self.assertIn("--timeout-ms", self.source)
        self.assertRegex(
            self.source,
            r"(?is)verify_jkr_setup\.cpp.{0,300}verify_plugin_configuration\.exe",
        )
        self.assertNotRegex(self.source, r'(?i)exe\s*=\s*"[^"]*setup[^"]*\.exe"')

    def test_each_verifier_has_its_own_stdout_log(self) -> None:
        self.assertIn("stdout.log", self.source)
        self.assertIn("stderr.log", self.source)
        self.assertRegex(self.source, r"(?i)Invoke-LoggedProcess")

    def test_manifest_contains_reproducibility_and_result_evidence(self) -> None:
        for required_token in (
            "manifest.json",
            "gitCommit",
            "gitDirty",
            "sdkPath",
            "toolchain",
            "dllPath",
            "dllSize",
            "dllSha256",
            "commands",
            "exitCode",
            "status",
            "Get-FileHash",
            "ConvertTo-Json",
        ):
            self.assertIn(required_token, self.source)


if __name__ == "__main__":
    unittest.main()
