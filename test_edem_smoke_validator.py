from __future__ import annotations

import unittest

from validate_edem_smoke import REQUIRED_PROPERTIES, validate_measurements


def valid_fixture():
    properties = {
        "JKR Contact State": [5.0],
        "JKR Rolling Displacement": [[0.0, 0.0003, 0.0]],
        "JKR Actual Tangential Force": [0.0006],
        "JKR Tangential Force Limit": [0.007],
        "JKR Repulsive Normal Force": [0.015],
        "JKR Adhesive Normal Force": [0.012],
        "JKR Net Normal Force": [0.003],
        "JKR Contact Patch Radius": [0.00029],
        "JKR Contact Slip Speed": [1.0e-9],
        "JKR Rolling Torque": [2.0e-6],
        "JKR Rolling Torque Limit": [3.0e-6],
    }
    return {
        "contact_count": 1,
        "normal_force": [[0.0, 0.0, 0.003]],
        "tangential_force": [[-0.0006, 0.0, 0.0]],
        "properties": properties,
        "geometry_adhesion": [0.012, 0.0],
        "geometry_friction": [0.0006, 0.0],
    }


class EdemSmokeValidatorTests(unittest.TestCase):
    def test_accepts_finite_consistent_jkr_measurements(self):
        report = validate_measurements(**valid_fixture())
        self.assertEqual(report["surfaceGeometryContacts"], 1)
        self.assertAlmostEqual(report["geometryAdhesionSum"], 0.012)

    def test_rejects_missing_or_nonfinite_properties(self):
        fixture = valid_fixture()
        del fixture["properties"][REQUIRED_PROPERTIES[-1]]
        with self.assertRaisesRegex(ValueError, "missing JKR contact properties"):
            validate_measurements(**fixture)

        fixture = valid_fixture()
        fixture["properties"]["JKR Contact Patch Radius"][0] = float("nan")
        with self.assertRaisesRegex(ValueError, "NaN or Inf"):
            validate_measurements(**fixture)

    def test_rejects_force_decomposition_or_vector_mismatch(self):
        fixture = valid_fixture()
        fixture["properties"]["JKR Net Normal Force"][0] = 0.004
        with self.assertRaisesRegex(ValueError, "net normal force decomposition"):
            validate_measurements(**fixture)

        fixture = valid_fixture()
        fixture["tangential_force"][0][0] = -0.001
        with self.assertRaisesRegex(ValueError, "snapshots diverge"):
            validate_measurements(**fixture)

    def test_allows_small_tangential_snapshot_offset_relative_to_limit(self):
        fixture = valid_fixture()
        fixture["tangential_force"][0][0] = -0.00065
        report = validate_measurements(**fixture)
        self.assertAlmostEqual(
            report["maximumTangentialSnapshotDifferenceToLimitRatio"],
            0.00005 / 0.007,
        )

    def test_rejects_limits_or_cross_timestep_geometry_accumulation(self):
        fixture = valid_fixture()
        fixture["properties"]["JKR Rolling Torque"][0] = 4.0e-6
        with self.assertRaisesRegex(ValueError, "rolling torque exceeds"):
            validate_measurements(**fixture)

        fixture = valid_fixture()
        fixture["geometry_adhesion"][0] = 0.024
        with self.assertRaisesRegex(ValueError, "geometry Adhesion aggregation"):
            validate_measurements(**fixture)


if __name__ == "__main__":
    unittest.main()
