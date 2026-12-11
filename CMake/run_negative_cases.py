# Copyright (c) Meta Platforms, Inc. and affiliates.
#
# This source code is licensed under the MIT license found in the
# LICENSE file in the root directory of this source tree.

"""Runs di/tests/negative in the CMake build.

Compiles every compile-fail case with the flags CMake gives a TU that links
di_testing, keeps each case's stderr, and runs test_negative.py over them, as
the BUCK genrules and test do.
"""

from __future__ import annotations

import argparse
import json
import os
import shlex
import shutil
import subprocess
import sys
import unittest
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

# Flags that name the probe's own outputs; each takes the next argument.
_OUTPUT_FLAGS = {"-o", "-MF", "-MT", "-MQ"}
# Color would put escape codes into the stderr compared with the goldens.
_COLOR_FLAGS = ("-fcolor-diagnostics", "-fdiagnostics-color")
# A case compiles in seconds; one that takes longer is stuck.
_CASE_TIMEOUT_S = 300


def case_command(compile_commands: Path, probe: Path) -> tuple[list[str], str]:
    for entry in json.loads(compile_commands.read_text()):
        if Path(entry["file"]) == probe:
            args = entry.get("arguments") or shlex.split(entry["command"])
            break
    else:
        sys.exit(f"{probe} is not in {compile_commands}")
    command = []
    skip = False
    for arg in args:
        if skip:
            skip = False
        elif arg in _OUTPUT_FLAGS:
            skip = True
        elif arg in ("-c", "-MD", "-MMD") or Path(arg) == probe:
            pass
        elif arg.startswith(_COLOR_FLAGS):
            pass
        else:
            command.append(arg)
    return command + ["-fsyntax-only", "-fno-color-diagnostics"], entry["directory"]


def case_stderr(command: list[str], cwd: str, source: Path) -> str:
    """The case's stderr, or why the compiler gave none, which fails the case."""
    try:
        result = subprocess.run(
            command + [str(source)],
            cwd=cwd,
            capture_output=True,
            encoding="utf-8",
            errors="replace",
            timeout=_CASE_TIMEOUT_S,
        )
    except (OSError, subprocess.TimeoutExpired) as e:
        return f"could not compile the case: {e}\n"
    if result.returncode == 0:
        return "compiled unexpectedly\n"
    if result.returncode < 0:
        return f"the compiler died of signal {-result.returncode}\n{result.stderr}"
    return result.stderr


def compile_case(command: list[str], cwd: str, source: Path, out: Path) -> None:
    out.write_text(case_stderr(command, cwd, source), encoding="utf-8")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--compile-commands", type=Path, required=True)
    parser.add_argument("--probe", type=Path, required=True)
    parser.add_argument("--cases", type=Path, required=True)
    parser.add_argument("--work", type=Path, required=True)
    args = parser.parse_args()

    command, cwd = case_command(args.compile_commands, args.probe)
    manifest = json.loads((args.cases / "manifest.json").read_text())
    cases = list(manifest["di"]) + list(manifest["clang"])

    # test_negative.py reads its inputs next to itself.
    if args.work.exists():
        shutil.rmtree(args.work)
    (args.work / "out").mkdir(parents=True)
    for name in ("test_negative.py", "manifest.json"):
        shutil.copy(args.cases / name, args.work / name)
    shutil.copytree(args.cases / "golden", args.work / "golden")

    # Each compile of a case can take a GiB or two.
    jobs = int(os.environ.get("DI_NEGATIVE_JOBS", min(os.cpu_count() or 1, 16)))
    with ThreadPoolExecutor(max_workers=jobs) as pool:
        for future in [
            pool.submit(
                compile_case,
                command,
                cwd,
                args.cases / "cases" / f"{case}.cpp",
                args.work / "out" / f"{case}.stderr",
            )
            for case in cases
        ]:
            future.result()

    suite = unittest.defaultTestLoader.discover(
        str(args.work), pattern="test_negative.py"
    )
    result = unittest.TextTestRunner(verbosity=2).run(suite)
    return 0 if result.wasSuccessful() else 1


if __name__ == "__main__":
    sys.exit(main())
