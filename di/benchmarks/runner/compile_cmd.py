# Copyright (c) Meta Platforms, Inc. and affiliates.
#
# This source code is licensed under the MIT license found in the
# LICENSE file in the root directory of this source tree.

"""Reuse the real fbcode compile command of a probe target for generated TUs."""

from __future__ import annotations

import json
import subprocess
from collections.abc import Sequence
from dataclasses import dataclass
from enum import StrEnum
from pathlib import Path


class Mode(StrEnum):
    DEV = "@fbcode//mode/dev"
    OPT = "@fbcode//mode/opt"


PROBE_TARGET = "fbcode//common/di/benchmarks:probe"
PROBE_SOURCE_SUFFIX = "probe/Probe.cpp"
_DEPFILE_FLAGS_WITH_VALUE = {"-MF", "-MT", "-MQ"}
_DEPFILE_FLAGS = {"-MD", "-MMD"}


@dataclass(frozen=True)
class CompileCommand:
    argv: tuple[str, ...]
    directory: Path
    source: str


def parse_compile_commands(entries: Sequence[dict], repo_root: Path) -> CompileCommand:
    for entry in entries:
        if entry["file"].endswith(PROBE_SOURCE_SUFFIX):
            return CompileCommand(
                argv=tuple(entry["arguments"]),
                directory=(repo_root / entry["directory"]).resolve(),
                source=entry["file"],
            )
    raise LookupError(f"{PROBE_SOURCE_SUFFIX} not in compilation database")


def load_compile_command(mode: Mode, repo_root: Path) -> CompileCommand:
    out = subprocess.run(
        [
            "buck2",
            "build",
            str(mode),
            f"{PROBE_TARGET}[compilation-database]",
            "--show-full-output",
        ],
        cwd=repo_root,
        check=True,
        capture_output=True,
        text=True,
    ).stdout
    db_path = Path(out.split()[-1])
    return parse_compile_commands(json.loads(db_path.read_text()), repo_root)


def substitute(
    cmd: CompileCommand, tu: Path, output: Path, extra_flags: Sequence[str] = ()
) -> list[str]:
    """Buck's compilation database omits `-o`, so without an explicit one the
    compiler writes `<tu>.o` (and the split-DWARF `.dwo`) into the repo root."""
    argv: list[str] = []
    args = iter(cmd.argv)
    for a in args:
        if a in _DEPFILE_FLAGS:
            continue
        if a in _DEPFILE_FLAGS_WITH_VALUE or a == "-o":
            next(args, None)
            continue
        argv.append(str(tu) if a == cmd.source else a)
    if argv.count(str(tu)) != 1:
        raise ValueError(f"source {cmd.source} appears {argv.count(str(tu))}x in argv")
    return argv + ["-o", str(output), "-I", "fbcode", *extra_flags]
