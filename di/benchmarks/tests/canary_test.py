# Copyright (c) Meta Platforms, Inc. and affiliates.
#
# This source code is licensed under the MIT license found in the
# LICENSE file in the root directory of this source tree.

import json
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


class CanaryTest(unittest.TestCase):
    def test_every_gated_canary_is_a_build_target(self) -> None:
        canaries = json.loads((ROOT / "gates.json").read_text())["canaries"]
        buck = (ROOT / "BUCK").read_text()
        # Canaries are declared in a list comprehension as ("name", gen args, flags).
        declared = set(re.findall(r'\(\s*"(canary_[a-z0-9_]+)",', buck))
        self.assertTrue(canaries)
        self.assertEqual(set(canaries), declared)
