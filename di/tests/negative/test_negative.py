# Copyright (c) Meta Platforms, Inc. and affiliates.
#
# This source code is licensed under the MIT license found in the
# LICENSE file in the root directory of this source tree.

"""Each compile-fail case must fail with exactly its golden di: message."""

import json
import unittest
from pathlib import Path

# Not resolve(): it would follow the link tree back to the source directory,
# which has no genrule outputs.
HERE = Path(__file__).absolute().parent
MARKER = "static assertion failed: "


def di_block(stderr: str) -> str:
    """The di: message: from the static_assert text through its `  fix:` line."""
    start = stderr.index(MARKER) + len(MARKER)
    block = []
    for line in stderr[start:].splitlines(keepends=True):
        block.append(line)
        if line.startswith("  fix:"):
            break
    return "".join(block)


class NegativeTest(unittest.TestCase):
    def setUp(self) -> None:
        manifest = json.loads((HERE / "manifest.json").read_text())
        # di: cases must fail with their golden message; clang cases with an
        # expected compiler error (for guarantees the language enforces).
        self.di_cases = manifest["di"]
        self.clang_cases = manifest["clang"]
        # A failed graph query also fails the caller's own static_assert; every
        # other case must produce exactly one error.
        self.errors = manifest.get("errors", {})

    def test_manifest_matches_cases_and_goldens(self) -> None:
        self.assertEqual(
            sorted(p.stem for p in (HERE / "golden").glob("*.txt")), self.di_cases
        )
        self.assertEqual(
            sorted(p.stem for p in (HERE / "out").glob("*.stderr")),
            sorted(self.di_cases + list(self.clang_cases)),
        )

    def test_each_case_fails_with_its_golden_message(self) -> None:
        for case in self.di_cases:
            with self.subTest(case=case):
                stderr = (HERE / "out" / f"{case}.stderr").read_text()
                self.assertNotIn("compiled unexpectedly", stderr)
                count = self.errors.get(case, 1)
                plural = "error" if count == 1 else "errors"
                self.assertIn(f"{count} {plural} generated.", stderr)
                golden = (HERE / "golden" / f"{case}.txt").read_text()
                self.assertEqual(di_block(stderr), golden)

    def test_each_clang_case_fails_with_its_expected_error(self) -> None:
        for case, expected in self.clang_cases.items():
            with self.subTest(case=case):
                stderr = (HERE / "out" / f"{case}.stderr").read_text()
                self.assertNotIn("compiled unexpectedly", stderr)
                self.assertIn(expected, stderr)
