from __future__ import annotations

import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parent
RUNNER = ROOT / "run_edem_smoke.ps1"


class EdemSmokeRunnerContractTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.source = RUNNER.read_text(encoding="utf-8")

    def test_uses_isolated_seed_and_a_hard_timeout(self) -> None:
        for token in (
            ".verification",
            "111_data\\0.h5",
            "run_verifier_with_timeout.py",
            "--timeout-ms",
            "--steps-total",
            '"300"',
            "--file-logger",
        ):
            self.assertIn(token, self.source)

    def test_deployment_is_hash_checked_and_always_restored(self) -> None:
        self.assertIn("try {", self.source)
        self.assertIn("} finally {", self.source)
        for token in (
            "candidateSidecar",
            "deployedCandidateHash",
            "backupDirectory",
            "originalDllHash",
            "restoredDllHash",
            "originalPreferencesHash",
            "restoredPreferencesHash",
            "originalLegacyHash",
            "restoredLegacyHash",
        ):
            self.assertIn(token, self.source)

    def test_rejects_existing_edem_processes_and_scopes_cleanup_to_edem_root(self) -> None:
        self.assertIn("Get-EdemRootProcesses", self.source)
        self.assertIn("Refusing to replace the plugin", self.source)
        self.assertIn("StartsWith($edemPathPrefix", self.source)

    def test_requires_logs_edempy_physics_and_source_tree_integrity(self) -> None:
        for token in (
            "Simulation Wall time",
            "calculate surface-geometry contact force",
            "CSolverPropertyHandler::perTimestepConfig()",
            "forbiddenLogPattern",
            "validate_edem_smoke.py",
            "seedInputsUnchanged",
            "manifest.json",
        ):
            self.assertIn(token, self.source)


if __name__ == "__main__":
    unittest.main()
