from __future__ import annotations

import hashlib
import json
import math
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parent
EVIDENCE = ROOT / "edem_smoke_evidence.json"
RELEASE_DLL = ROOT / "x64" / "Release" / "jkr_src_2010_10.dll"
RELEASE_SIDECAR = ROOT / "x64" / "Release" / "jkr_src_2010_10.sha256"


class EdemSmokeEvidenceTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.evidence = json.loads(EVIDENCE.read_text(encoding="utf-8"))

    def test_evidence_is_for_the_committed_release_dll(self) -> None:
        actual = hashlib.sha256(RELEASE_DLL.read_bytes()).hexdigest().upper()
        sidecar = RELEASE_SIDECAR.read_text(encoding="ascii").split()[0].upper()
        dll = self.evidence["dll"]
        self.assertEqual(actual, sidecar)
        self.assertEqual(dll["releaseSha256"], actual)
        self.assertEqual(dll["sidecarSha256"], actual)
        self.assertEqual(dll["deployedDuringSmokeSha256"], actual)

    def test_solver_logs_validation_and_isolation_all_passed(self) -> None:
        execution = self.evidence["execution"]
        self.assertEqual(self.evidence["status"], "PASS")
        self.assertEqual(execution["solverExitCode"], 0)
        self.assertEqual(execution["validationExitCode"], 0)
        self.assertTrue(execution["seedInputsUnchanged"])
        self.assertTrue(all(execution["logChecks"].values()))
        for digest in self.evidence["artifacts"].values():
            self.assertRegex(digest, r"^[0-9A-F]{64}$")

    def test_external_plugin_state_was_restored_byte_for_byte(self) -> None:
        restoration = self.evidence["restoration"]
        self.assertEqual(
            restoration["originalDllSha256"], restoration["restoredDllSha256"]
        )
        self.assertEqual(
            restoration["originalPreferencesSha256"],
            restoration["restoredPreferencesSha256"],
        )
        self.assertEqual(
            restoration["originalLegacyDllSha256"],
            restoration["restoredLegacyDllSha256"],
        )

    def test_recorded_jkr_outputs_are_finite_and_within_limits(self) -> None:
        physics = self.evidence["physics"]
        self.assertGreaterEqual(physics["numTimesteps"], 2)
        self.assertGreaterEqual(physics["surfaceGeometryContacts"], 1)
        self.assertEqual(physics["requiredPropertyCount"], 11)
        self.assertGreater(physics["minimumContactState"], 0.5)
        self.assertGreater(physics["minimumPatchRadius"], 0.0)
        self.assertTrue(all(math.isfinite(value) for value in physics.values()))
        self.assertLessEqual(
            physics["actualTangentialForceSum"], physics["tangentialForceLimitSum"]
        )
        self.assertLessEqual(
            physics["tangentialForceMagnitudeSum"], physics["tangentialForceLimitSum"]
        )
        self.assertLessEqual(
            physics["maximumTangentialSnapshotDifferenceToLimitRatio"], 0.01
        )
        self.assertLessEqual(
            physics["rollingTorqueSum"], physics["rollingTorqueLimitSum"]
        )
        self.assertTrue(
            math.isclose(
                physics["geometryFrictionSum"],
                physics["actualTangentialForceSum"],
                rel_tol=2.0e-4,
                abs_tol=1.0e-9,
            )
        )


if __name__ == "__main__":
    unittest.main()
