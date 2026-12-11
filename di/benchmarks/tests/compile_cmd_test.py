# Copyright (c) Meta Platforms, Inc. and affiliates.
#
# This source code is licensed under the MIT license found in the
# LICENSE file in the root directory of this source tree.

import json
import unittest
from pathlib import Path

from common.di.benchmarks.runner.compile_cmd import (
    CompileCommand,
    parse_compile_commands,
    substitute,
)

FIXTURE = Path(__file__).resolve().parent / "data" / "compile_commands_fixture.json"
REPO_ROOT = Path("/repo")


class CompileCmdTest(unittest.TestCase):
    def cmd(self) -> CompileCommand:
        return parse_compile_commands(json.loads(FIXTURE.read_text()), REPO_ROOT)

    def test_picks_probe_entry(self) -> None:
        cmd = self.cmd()
        self.assertEqual(cmd.source, "fbcode/common/di/benchmarks/probe/Probe.cpp")
        self.assertEqual(cmd.directory, REPO_ROOT)

    def test_substitute_source_and_output(self) -> None:
        cmd = self.cmd()
        argv = substitute(cmd, Path("/tmp/t.cpp"), Path("/out/obj/t.o"))
        expected_prefix = [
            a
            for a in cmd.argv
            if a
            not in (
                "-MD",
                "-MF",
                "buck-out/v2/gen/fbcode/common/di/benchmarks/__probe__/Probe.cpp.d",
                "buck-out/v2/gen/fbcode/common/di/benchmarks/__probe__/Probe.cpp.o",
                cmd.source,
                "-o",
            )
        ]
        self.assertEqual(argv.count("/tmp/t.cpp"), 1)
        self.assertEqual(argv[argv.index("-o") + 1], "/out/obj/t.o")
        self.assertNotIn("-MD", argv)
        self.assertNotIn("-MF", argv)
        kept = [
            a
            for a in argv
            if a not in ("/tmp/t.cpp", "-o", "/out/obj/t.o", "-I", "fbcode")
        ]
        self.assertEqual(kept, expected_prefix)

    def test_substitute_appends_include_and_extra_flags(self) -> None:
        argv = substitute(
            self.cmd(),
            Path("/tmp/t.cpp"),
            Path("/out/obj/t.o"),
            ("-fconstexpr-steps=430000",),
        )
        self.assertEqual(argv[-3:], ["-I", "fbcode", "-fconstexpr-steps=430000"])

    def test_substitute_sets_output_when_db_entry_has_none(self) -> None:
        cmd = CompileCommand(
            argv=("clang++", "-gsplit-dwarf=split", "-c", "probe.cpp"),
            directory=Path("."),
            source="probe.cpp",
        )
        argv = substitute(cmd, Path("/tmp/t.cpp"), Path("/out/obj/t.o"))
        self.assertEqual(argv.count("-o"), 1)
        self.assertEqual(argv[argv.index("-o") + 1], "/out/obj/t.o")

    def test_substitute_raises_when_source_not_in_argv(self) -> None:
        cmd = CompileCommand(
            argv=("clang++", "-c", "/abs/probe.cpp"),
            directory=REPO_ROOT,
            source="probe.cpp",
        )
        with self.assertRaisesRegex(ValueError, "probe.cpp"):
            substitute(cmd, Path("/tmp/t.cpp"), Path("/out/obj/t.o"))

    def test_missing_probe_entry_raises(self) -> None:
        with self.assertRaisesRegex(
            LookupError, "probe/Probe.cpp not in compilation database"
        ):
            parse_compile_commands(
                [{"file": "x.cpp", "directory": ".", "arguments": []}], REPO_ROOT
            )
