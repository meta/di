# Copyright (c) Meta Platforms, Inc. and affiliates.
#
# This source code is licensed under the MIT license found in the
# LICENSE file in the root directory of this source tree.

"""Stand-in for a compiler in measure tests: allocate, sleep, exit."""

import argparse
import sys
import time

parser = argparse.ArgumentParser()
parser.add_argument("--allocate-mb", type=int, default=0)
parser.add_argument("--sleep", type=float, default=0.0)
parser.add_argument("--exit-code", type=int, default=0)
args = parser.parse_args()
block = bytearray(args.allocate_mb * 1024 * 1024)
for i in range(0, len(block), 4096):
    block[i] = 1
print("fake compiler diagnostics", file=sys.stderr)
time.sleep(args.sleep)
sys.exit(args.exit_code)
