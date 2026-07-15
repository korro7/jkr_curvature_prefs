#!/usr/bin/env python3
"""Run a verifier command with a hard wall-clock timeout."""

import argparse
import subprocess
import sys


def positive_integer(value):
    parsed = int(value)
    if parsed <= 0:
        raise argparse.ArgumentTypeError("must be greater than zero")
    return parsed


def main(argv=None):
    parser = argparse.ArgumentParser(
        description="Run a verifier and propagate its non-zero exit status."
    )
    parser.add_argument("--timeout-ms", type=positive_integer, default=10000)
    parser.add_argument("command", nargs=argparse.REMAINDER)
    arguments = parser.parse_args(argv)

    command = arguments.command
    if command and command[0] == "--":
        command = command[1:]
    if not command:
        parser.error("a verifier command is required after --")

    print("Verifier command:", subprocess.list2cmdline(command), flush=True)
    try:
        completed = subprocess.run(
            command,
            timeout=arguments.timeout_ms / 1000.0,
            check=False,
        )
    except subprocess.TimeoutExpired:
        print(
            "FAIL: verifier timed out after {} ms".format(arguments.timeout_ms),
            file=sys.stderr,
        )
        return 124
    except OSError as error:
        print("FAIL: unable to start verifier: {}".format(error), file=sys.stderr)
        return 127

    return completed.returncode


if __name__ == "__main__":
    sys.exit(main())
