from __future__ import annotations

import argparse
import math
from pathlib import Path
import re


PREFS_FILE = "jkr_prefs.txt"
_FINITE_DOUBLE_PATTERN = re.compile(
    r"^[+-]?(?:(?:[0-9]+(?:\.[0-9]*)?)|(?:\.[0-9]+))(?:[eE][+-]?[0-9]+)?$"
)


def _validate_record(line: str) -> tuple[str, str, float]:
    parts = line.split()
    if len(parts) != 2:
        raise ValueError(
            "expected exactly 'materialA:materialB nonNegativeSurfaceEnergy'"
        )

    pair, surface_energy_text = parts
    if pair.count(":") != 1:
        raise ValueError("material pair must contain exactly one ':' separator")

    surf_a, surf_b = pair.split(":", 1)
    if not surf_a or not surf_b:
        raise ValueError("both material names in the pair must be non-empty")

    if not _FINITE_DOUBLE_PATTERN.fullmatch(surface_energy_text):
        raise ValueError("surface energy is not a valid double")

    try:
        surface_energy = float(surface_energy_text)
    except ValueError as error:
        raise ValueError("surface energy is not a valid double") from error

    if not math.isfinite(surface_energy):
        raise ValueError("surface energy must be finite")
    if surface_energy < 0.0:
        raise ValueError("surface energy must be non-negative")

    return surf_a, surf_b, surface_energy


def parse_prefs_file(pref_file: str) -> int:
    """Validate a JKR preference file and return a process-compatible status."""
    print(f"Requested prefFile: {pref_file}")
    print(f"Current working dir: {Path.cwd()}")

    path = Path(pref_file)
    print(f"Resolved path: {path.resolve(strict=False)}")

    if not path.exists():
        print("OPEN FAILED: file does not exist at the requested path.")
        return 1

    if not path.is_file():
        print("OPEN FAILED: requested path is not a regular file.")
        return 1

    records: list[tuple[int, str, str, float]] = []
    errors: list[str] = []
    try:
        with path.open("r", encoding="utf-8") as handle:
            for line_no, raw_line in enumerate(handle, start=1):
                # The plugin treats everything after '#' as a comment.
                line = raw_line.split("#", 1)[0].strip()
                if not line:
                    continue

                try:
                    surf_a, surf_b, surface_energy = _validate_record(line)
                except ValueError as error:
                    errors.append(f"line {line_no}: {error} -> {line}")
                    continue

                records.append((line_no, surf_a, surf_b, surface_energy))
    except (OSError, UnicodeError) as error:
        print(f"READ FAILED: {error}")
        return 1

    print("OPEN OK")
    print("Parsed records:")
    for line_no, surf_a, surf_b, surface_energy in records:
        print(
            f"  line {line_no}: surfA={surf_a}, surfB={surf_b}, "
            f"surfaceEnergy={surface_energy}"
        )

    if errors:
        print("INVALID RECORDS:")
        for error in errors:
            print(f"  {error}")

    print(f"Total parsed records: {len(records)}")
    if not records:
        print("VALIDATION FAILED: no valid preference records were found.")
        return 1
    if errors:
        print("VALIDATION FAILED: one or more preference records are invalid.")
        return 1

    print("VALIDATION OK")
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Standalone check for the jkr_prefs.txt lookup used by the JKR plugin."
    )
    parser.add_argument(
        "pref_file",
        nargs="?",
        default=PREFS_FILE,
        help="Path passed to setup(prefFile). Defaults to jkr_prefs.txt.",
    )
    args = parser.parse_args()
    return parse_prefs_file(args.pref_file)


if __name__ == "__main__":
    raise SystemExit(main())
