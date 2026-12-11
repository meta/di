# Copyright (c) Meta Platforms, Inc. and affiliates.
#
# This source code is licensed under the MIT license found in the
# LICENSE file in the root directory of this source tree.

"""CLI: print one generated translation unit to stdout."""

import argparse
import sys

from common.di.benchmarks.gen.emit import emit, Role, Variant
from common.di.benchmarks.gen.shapes import make_graph, Shape, Storage


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--shape", type=Shape, required=True)
    parser.add_argument("--n", type=int, required=True)
    parser.add_argument("--variant", type=Variant, required=True)
    parser.add_argument("--storage", type=Storage, default=Storage.SHARED)
    parser.add_argument("--role", type=Role, default=Role.OWNER)
    parser.add_argument("--seed", type=int, default=1)
    parser.add_argument("--async-fraction", type=float, default=0.5)
    parser.add_argument("--inject-cycle", action="store_true")
    args = parser.parse_args()
    graph = make_graph(
        args.shape,
        args.n,
        args.storage,
        seed=args.seed,
        async_fraction=args.async_fraction,
        inject_cycle=args.inject_cycle,
    )
    sys.stdout.write(emit(graph, args.variant, args.role))


if __name__ == "__main__":
    main()
