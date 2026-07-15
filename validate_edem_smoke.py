#!/usr/bin/env python3
"""Validate that an EDEM deck contains finite, physically consistent JKR output."""

from __future__ import print_function

import argparse
import json
import math
import os
import sys

REQUIRED_PROPERTIES = (
    "JKR Contact State",
    "JKR Rolling Displacement",
    "JKR Actual Tangential Force",
    "JKR Tangential Force Limit",
    "JKR Repulsive Normal Force",
    "JKR Adhesive Normal Force",
    "JKR Net Normal Force",
    "JKR Contact Patch Radius",
    "JKR Contact Slip Speed",
    "JKR Rolling Torque",
    "JKR Rolling Torque Limit",
)


def _flatten(value):
    if hasattr(value, "tolist"):
        value = value.tolist()
    if isinstance(value, (list, tuple)):
        flattened = []
        for item in value:
            flattened.extend(_flatten(item))
        return flattened
    return [float(value)]


def _finite_array(value, name, expected_size=None):
    array = _flatten(value)
    if not array:
        raise ValueError("{} is empty".format(name))
    if expected_size is not None and len(array) != expected_size:
        raise ValueError(
            "{} has {} values; expected {}".format(name, len(array), expected_size)
        )
    if not all(math.isfinite(item) for item in array):
        raise ValueError("{} contains NaN or Inf".format(name))
    return array


def _assert_close(actual, expected, name, rtol=2.0e-4, atol=1.0e-9):
    actual_values = _flatten(actual)
    expected_values = _flatten(expected)
    if len(actual_values) != len(expected_values):
        raise ValueError("{} has inconsistent array sizes".format(name))
    mismatches = [
        abs(left - right)
        for left, right in zip(actual_values, expected_values)
        if not math.isclose(left, right, rel_tol=rtol, abs_tol=atol)
    ]
    if mismatches:
        difference = max(mismatches)
        raise ValueError("{} is inconsistent (max difference {})".format(name, difference))


def validate_measurements(
    contact_count,
    normal_force,
    tangential_force,
    properties,
    geometry_adhesion,
    geometry_friction,
):
    """Validate extracted arrays and return compact numeric evidence."""
    if contact_count < 1:
        raise ValueError("the last timestep has no surface-geometry contacts")

    missing = [name for name in REQUIRED_PROPERTIES if name not in properties]
    if missing:
        raise ValueError("missing JKR contact properties: {}".format(", ".join(missing)))

    normal = _finite_array(normal_force, "normal force", contact_count * 3)
    tangential = _finite_array(tangential_force, "tangential force", contact_count * 3)

    scalar_names = [name for name in REQUIRED_PROPERTIES if name != "JKR Rolling Displacement"]
    arrays = {}
    for name in scalar_names:
        arrays[name] = _finite_array(properties[name], name, contact_count)
    _finite_array(
        properties["JKR Rolling Displacement"],
        "JKR Rolling Displacement",
        contact_count * 3,
    )

    state = arrays["JKR Contact State"]
    patch = arrays["JKR Contact Patch Radius"]
    actual_tangential = arrays["JKR Actual Tangential Force"]
    tangential_limit = arrays["JKR Tangential Force Limit"]
    repulsive = arrays["JKR Repulsive Normal Force"]
    adhesive = arrays["JKR Adhesive Normal Force"]
    net = arrays["JKR Net Normal Force"]
    rolling = arrays["JKR Rolling Torque"]
    rolling_limit = arrays["JKR Rolling Torque Limit"]

    if not all(value > 0.5 for value in state):
        raise ValueError("JKR Contact State is not established for every last-frame contact")
    if not all(value > 0.0 for value in patch):
        raise ValueError("JKR Contact Patch Radius is not positive")
    if any(value < 0.0 for value in actual_tangential + tangential_limit):
        raise ValueError("tangential magnitudes or limits are negative")
    if any(value < 0.0 for value in rolling + rolling_limit):
        raise ValueError("rolling magnitudes or limits are negative")

    if any(
        actual > limit + 1.0e-9 + abs(limit) * 1.0e-6
        for actual, limit in zip(actual_tangential, tangential_limit)
    ):
        raise ValueError("actual tangential force exceeds its JKR limit")
    if any(
        actual > limit + 1.0e-12 + abs(limit) * 1.0e-6
        for actual, limit in zip(rolling, rolling_limit)
    ):
        raise ValueError("rolling torque exceeds its JKR limit")

    normal_magnitude = [
        math.sqrt(sum(component * component for component in normal[index : index + 3]))
        for index in range(0, len(normal), 3)
    ]
    tangential_magnitude = [
        math.sqrt(sum(component * component for component in tangential[index : index + 3]))
        for index in range(0, len(tangential), 3)
    ]
    _assert_close(
        net,
        [repulsive_value - adhesive_value for repulsive_value, adhesive_value in zip(repulsive, adhesive)],
        "net normal force decomposition",
    )
    _assert_close(normal_magnitude, [abs(value) for value in net], "normal force vector magnitude")
    # Treat the EDEM force vector and the plugin custom property as separately
    # recorded snapshots. Bound their offset tightly against the Coulomb
    # capacity, and independently require both to remain below that capacity.
    tangential_snapshot_differences = [
        abs(vector_value - property_value)
        for vector_value, property_value in zip(tangential_magnitude, actual_tangential)
    ]
    tangential_snapshot_tolerances = [
        1.0e-9 + abs(limit) * 1.0e-2 for limit in tangential_limit
    ]
    if any(
        difference > tolerance
        for difference, tolerance in zip(
            tangential_snapshot_differences, tangential_snapshot_tolerances
        )
    ):
        raise ValueError(
            "tangential force snapshots diverge by more than 1% of the JKR limit"
        )
    if any(
        vector_value > limit + tolerance
        for vector_value, limit, tolerance in zip(
            tangential_magnitude, tangential_limit, tangential_snapshot_tolerances
        )
    ):
        raise ValueError("EDEM tangential force vector exceeds its JKR limit")

    geometry_adhesion_array = _finite_array(
        geometry_adhesion, "geometry Adhesion"
    )
    geometry_friction_array = _finite_array(
        geometry_friction, "geometry Friction"
    )
    geometry_adhesion_sum = float(sum(geometry_adhesion_array))
    geometry_friction_sum = float(sum(geometry_friction_array))
    contact_adhesion_sum = float(sum(adhesive))
    contact_friction_sum = float(sum(actual_tangential))
    _assert_close(
        geometry_adhesion_sum,
        contact_adhesion_sum,
        "geometry Adhesion aggregation",
    )
    _assert_close(
        geometry_friction_sum,
        contact_friction_sum,
        "geometry Friction aggregation",
    )

    return {
        "surfaceGeometryContacts": int(contact_count),
        "minimumContactState": float(min(state)),
        "minimumPatchRadius": float(min(patch)),
        "netNormalForceSum": float(sum(net)),
        "normalForceMagnitudeSum": float(sum(normal_magnitude)),
        "actualTangentialForceSum": contact_friction_sum,
        "tangentialForceMagnitudeSum": float(sum(tangential_magnitude)),
        "tangentialForceLimitSum": float(sum(tangential_limit)),
        "maximumTangentialSnapshotDifference": float(
            max(tangential_snapshot_differences)
        ),
        "maximumTangentialSnapshotDifferenceToLimitRatio": float(
            max(
                difference / limit if limit > 0.0 else 0.0
                for difference, limit in zip(
                    tangential_snapshot_differences, tangential_limit
                )
            )
        ),
        "rollingTorqueSum": float(sum(rolling)),
        "rollingTorqueLimitSum": float(sum(rolling_limit)),
        "geometryAdhesionSum": geometry_adhesion_sum,
        "geometryFrictionSum": geometry_friction_sum,
    }


def validate_deck(deck_path):
    from edempy import Deck

    with Deck(deck_path, mode="r", warningBehavior="ignore") as deck:
        if deck.numTimesteps < 2:
            raise ValueError("the smoke deck has fewer than two timesteps")
        timestep_index = deck.numTimesteps - 1
        timestep = deck.timestep[timestep_index]
        contacts = timestep.contact.surfGeom
        contact_count = int(contacts.getNumContacts())
        custom = deck.contactCustomProperties.surfGeom
        available = list(custom.customPropertyNames)
        missing = [name for name in REQUIRED_PROPERTIES if name not in available]
        if missing:
            raise ValueError(
                "missing JKR contact properties: {}".format(", ".join(missing))
            )
        properties = {
            name: custom.getData(name, timestep_index) for name in REQUIRED_PROPERTIES
        }
        geometry_names = list(timestep.geometryNames)
        if "blade" not in geometry_names:
            raise ValueError("the expected blade geometry is missing")
        geometry_custom = deck.geometryCustomProperties
        geometry_available = list(geometry_custom.customPropertyNames)
        for name in ("Adhesion", "Friction"):
            if name not in geometry_available:
                raise ValueError("missing geometry custom property: {}".format(name))

        metrics = validate_measurements(
            contact_count,
            contacts.getNormalForce(),
            contacts.getTangentialForce(),
            properties,
            geometry_custom.getData("Adhesion", timestep_index, "blade"),
            geometry_custom.getData("Friction", timestep_index, "blade"),
        )
        metrics.update(
            {
                "deckPath": os.path.abspath(deck_path),
                "numTimesteps": int(deck.numTimesteps),
                "lastTimestepIndex": int(timestep_index),
                "lastTimestep": float(timestep.timestep),
                "requiredProperties": list(REQUIRED_PROPERTIES),
            }
        )
        return metrics


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("deck", help="EDEM .dem deck to inspect in read-only mode")
    arguments = parser.parse_args(argv)
    try:
        report = validate_deck(os.path.abspath(arguments.deck))
    except Exception as error:
        print("EDEM smoke validation failed: {}".format(error), file=sys.stderr)
        return 1
    print(json.dumps(report, indent=2, sort_keys=True))
    return 0


if __name__ == "__main__":
    sys.exit(main())
