# Copyright (c) Meta Platforms, Inc. and affiliates.
#
# This source code is licensed under the MIT license found in the
# LICENSE file in the root directory of this source tree.

from __future__ import annotations

import json
import tempfile
import unittest
from pathlib import Path

import run_negative_cases


class CaseCommandTest(unittest.TestCase):
    def test_keeps_the_flags_and_drops_the_probes_outputs_and_color(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            probe = Path(directory, "probe.cpp")
            compile_commands = Path(directory, "compile_commands.json")
            compile_commands.write_text(
                json.dumps(
                    [
                        {
                            "directory": directory,
                            "file": str(probe),
                            "arguments": [
                                "clang++",
                                "-Iinclude",
                                "-DNAME=1",
                                "-fcolor-diagnostics",
                                "-fdiagnostics-color=always",
                                "-MD",
                                "-MT",
                                "probe.o",
                                "-MF",
                                "probe.d",
                                "-o",
                                "probe.o",
                                "-c",
                                str(probe),
                            ],
                        }
                    ]
                )
            )
            command, cwd = run_negative_cases.case_command(compile_commands, probe)
        self.assertEqual(
            command,
            [
                "clang++",
                "-Iinclude",
                "-DNAME=1",
                "-fsyntax-only",
                "-fno-color-diagnostics",
            ],
        )
        self.assertEqual(cwd, directory)


if __name__ == "__main__":
    unittest.main()
