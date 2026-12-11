# Copyright (c) Meta Platforms, Inc. and affiliates.
#
# This source code is licensed under the MIT license found in the
# LICENSE file in the root directory of this source tree.

"""CLI: sweep shapes x sizes x variants, measure each compile, enforce gates."""

from __future__ import annotations

import argparse
import json
import signal
import sys
import threading
from collections.abc import Callable, Sequence
from concurrent.futures import ThreadPoolExecutor
from dataclasses import asdict, dataclass
from pathlib import Path

from common.di.benchmarks.gen.emit import emit, Role, Variant
from common.di.benchmarks.gen.shapes import Graph, make_graph, Shape, Storage
from common.di.benchmarks.runner.compile_cmd import (
    CompileCommand,
    load_compile_command,
    Mode,
    substitute,
)
from common.di.benchmarks.runner.gates import evaluate, GateResult, Sample
from common.di.benchmarks.runner.measure import (
    measure,
    Measurement,
    require_instruction_counter,
)

ANALYSIS_EXTRA_SIZES = (5000, 10000)
# K = 10, 20, 40 units of 500 bindings each.
UNITS_SIZES = (5000, 10000, 20000)
# --scale: chain and fanin4 at 5k, owner and analysis-only TUs, for the
# analysis/codegen split. A 10k-binding module (hand-wired included) exceeds
# the 10-minute compile limit; the units shape covers 5k-20k.
SCALE_SIZES = (5000,)
SCALE_SHAPES = (Shape.CHAIN, Shape.FANIN4)
# Holder and baseline TUs differ by well under 1%, below one compile's run-to-run
# spread (~1.4%); the gates take the minimum of these repeats.
HOLDER_REPEATS = 5


@dataclass(frozen=True)
class Config:
    shape: Shape
    variant: Variant
    storage: Storage
    role: Role
    n: int
    async_fraction: float = 0.5

    @property
    def stem(self) -> str:
        stem = f"{self.shape}_{self.variant}_{self.storage}_{self.role}_{self.n}"
        if self.shape == Shape.ASYNC:
            stem += f"_af{self.async_fraction:g}"
        return stem

    def graph(self, n: int | None = None) -> Graph:
        return make_graph(
            self.shape,
            self.n if n is None else n,
            self.storage,
            async_fraction=self.async_fraction,
        )


def _supported(c: Config) -> bool:
    try:
        emit(c.graph(max(c.n, 58)), c.variant, c.role)
    except (NotImplementedError, ValueError):
        return False
    return True


def expand(
    shapes: Sequence[Shape],
    sizes: Sequence[int],
    variants: Sequence[Variant],
    storages: Sequence[Storage],
    async_fraction: float = 0.5,
    scale: bool = False,
) -> list[Config]:
    """Paired order: within one (shape, storage, n) the baseline sits next to the engine."""
    out: list[Config] = []
    for shape in shapes:
        if shape == Shape.ANALYSIS:
            shape_sizes = sorted({*sizes, *ANALYSIS_EXTRA_SIZES})
        elif shape == Shape.UNITS:
            shape_sizes = list(UNITS_SIZES)
        elif scale and shape in SCALE_SHAPES:
            shape_sizes = sorted({*sizes, *SCALE_SIZES})
        else:
            shape_sizes = list(sizes)
        for storage in storages:
            for n in shape_sizes:
                if shape == Shape.UNITS:
                    candidates = [
                        Config(shape, Variant.ENGINE, storage, r, n)
                        for r in (Role.BASELINE, Role.OWNER, Role.UNIT)
                    ]
                elif scale and shape in SCALE_SHAPES and n in SCALE_SIZES:
                    candidates = [
                        Config(shape, v, storage, Role.OWNER, n) for v in variants
                    ] + [
                        Config(shape, Variant.ENGINE, storage, r, n)
                        for r in (Role.BASELINE, Role.ANALYSIS)
                    ]
                elif shape == Shape.TESTBASE:
                    candidates = [
                        Config(shape, v, storage, Role.OWNER, n) for v in variants
                    ] + [
                        Config(shape, Variant.ENGINE, storage, r, n)
                        for r in (Role.BASELINE, Role.TEST)
                    ]
                elif shape == Shape.HOLDER:
                    candidates = [
                        Config(shape, Variant.ENGINE, storage, r, n)
                        for r in (Role.BASELINE, Role.HOLDER)
                    ]
                elif shape == Shape.ANALYSIS:
                    candidates = [
                        Config(shape, Variant.ENGINE, storage, r, n)
                        for r in (Role.BASELINE, Role.ANALYSIS)
                    ]
                else:
                    candidates = [
                        Config(shape, v, storage, Role.OWNER, n, async_fraction)
                        for v in variants
                    ]
                out += [c for c in candidates if _supported(c)]
    return out


def _sample(c: Config, mode: Mode, m: Measurement) -> Sample:
    return Sample(
        shape=c.shape,
        variant=c.variant,
        storage=c.storage,
        role=c.role,
        n=c.n,
        mode=mode,
        status=m.status,
        instructions=m.instructions,
        peak_kb=m.peak_kb,
        wall_s=m.wall_s,
        stderr_tail=m.stderr_tail,
    )


def run_sweep(
    configs: Sequence[Config],
    cmd: CompileCommand,
    mode: Mode,
    out_dir: Path,
    jobs: int = 3,
    measure_fn: Callable[..., Measurement] = measure,
) -> list[Sample]:
    tus = out_dir / "tus"
    objs = out_dir / "obj"
    tus.mkdir(parents=True, exist_ok=True)
    objs.mkdir(exist_ok=True)
    abort = threading.Event()

    def one(c: Config) -> list[Sample]:
        tu = tus / f"{c.stem}.cpp"
        tu.write_text(emit(c.graph(), c.variant, c.role))
        argv = substitute(cmd, tu, objs / f"{c.stem}.o")
        repeats = (
            HOLDER_REPEATS
            if c.shape == Shape.HOLDER
            or c.role == Role.TEST
            or (c.shape == Shape.TESTBASE and c.role == Role.BASELINE)
            else 1
        )
        try:
            return [
                _sample(c, mode, measure_fn(argv, cmd.directory, abort=abort))
                for _ in range(repeats)
            ]
        finally:
            for artifact in objs.glob(f"{c.stem}.*"):
                artifact.unlink()

    with ThreadPoolExecutor(max_workers=jobs) as pool:
        try:
            return [s for batch in pool.map(one, configs) for s in batch]
        except BaseException:
            abort.set()
            raise


def _split(samples: Sequence[Sample]) -> list[str]:
    """Per binding: analysis = analysis-only TU - baseline, codegen = owner TU
    - analysis-only TU, where all three were measured."""
    best: dict[tuple, int] = {}
    for x in samples:
        if x.variant != Variant.ENGINE or x.status != "ok" or not x.instructions:
            continue
        key = (x.shape, x.storage, x.n, x.role)
        best[key] = min(best.get(key, x.instructions), x.instructions)
    rows = []
    for shape, storage, n, role in sorted(best):
        if role != Role.ANALYSIS:
            continue
        base = best.get((shape, storage, n, Role.BASELINE))
        owner = best.get((shape, storage, n, Role.OWNER))
        if base is None or owner is None:
            continue
        analysis = best[(shape, storage, n, role)] - base
        codegen = owner - best[(shape, storage, n, role)]
        rows.append(
            f"| {shape} | {storage} | {n} | {analysis / n / 1e6:.2f}M | {codegen / n / 1e6:.2f}M |"
        )
    if not rows:
        return []
    return [
        "## Analysis/codegen split (per binding)",
        "",
        "| shape | storage | N | analysis | codegen |",
        "|---|---|---|---|---|",
        *rows,
        "",
    ]


def _report(
    samples: Sequence[Sample], results: Sequence[GateResult], skipped: Sequence[str]
) -> str:
    lines = ["# facebook::di compile-time sweep", ""]
    for shape in sorted({s.shape for s in samples}):
        lines += [
            f"## {shape}",
            "",
            "| mode | storage | role | variant | N | status | instructions | peak MB | wall s |",
            "|---|---|---|---|---|---|---|---|---|",
        ]
        for s in sorted(
            (x for x in samples if x.shape == shape),
            key=lambda x: (x.mode, x.storage, x.n, x.role, x.variant),
        ):
            instr = f"{s.instructions:,}" if s.instructions else "-"
            mb = f"{s.peak_kb / 1024:.0f}" if s.peak_kb else "-"
            lines.append(
                f"| {s.mode} | {s.storage} | {s.role} | {s.variant} | {s.n} | {s.status} | {instr} | {mb} | {s.wall_s:.1f} |"
            )
        lines.append("")
    lines += _split(samples)
    lines += [
        "## Gates",
        "",
        "| gate | shape | storage | mode | result | detail |",
        "|---|---|---|---|---|---|",
    ]
    lines += [
        f"| {r.gate} | {r.shape} | {r.storage} | {r.mode} | {'PASS' if r.passed else 'FAIL'} | {r.detail} |"
        for r in results
    ]
    if skipped:
        lines += ["", "## Not measured (unsupported in this phase)", ""] + [
            f"- {x}" for x in skipped
        ]
    return "\n".join(lines) + "\n"


def _repo_root(start: Path) -> Path:
    for p in (start, *start.parents):
        if (p / "fbcode").is_dir() and (p / "third-party").is_dir():
            return p
    raise FileNotFoundError("run from inside an fbsource checkout")


def parse_args(argv: Sequence[str] | None = None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--mode", choices=["dev", "opt"], default="opt")
    parser.add_argument("--shapes", required=True)
    # Three sizes show whether growth is linear; N >= 2000 shared TUs take
    # minutes each and belong in a deliberate full run.
    parser.add_argument("--sizes", default="250,500,1000")
    parser.add_argument("--variants", default="hand,boostdi,engine")
    parser.add_argument("--storage", default="shared")
    parser.add_argument("--async-fraction", type=float, default=0.5)
    # TUs up to N=1000 peak near 2 GB each.
    parser.add_argument("--jobs", type=int, default=16)
    parser.add_argument("--out", type=Path, required=True)
    # Adds chain and fanin4 at 5k-20k bindings (owner and analysis-only TUs);
    # those TUs take several GB each, so lower --jobs.
    parser.add_argument("--scale", action="store_true")
    return parser.parse_args(argv)


def main() -> None:
    args = parse_args()

    mode = Mode.DEV if args.mode == "dev" else Mode.OPT
    shapes = [Shape(x) for x in args.shapes.split(",")]
    sizes = [int(x) for x in args.sizes.split(",")]
    variants = [Variant(x) for x in args.variants.split(",")]
    storages = [Storage(x) for x in args.storage.split(",")]
    configs = expand(
        shapes, sizes, variants, storages, args.async_fraction, scale=args.scale
    )
    requested = {
        Config(sh, v, st, Role.OWNER, n, args.async_fraction)
        for sh in shapes
        for v in variants
        for st in storages
        for n in sizes
        if sh not in (Shape.HOLDER, Shape.ANALYSIS, Shape.UNITS)
    }
    skipped = sorted(c.stem for c in requested - set(configs))

    signal.signal(signal.SIGTERM, signal.default_int_handler)
    require_instruction_counter()
    out = args.out.resolve()
    root = _repo_root(Path.cwd())
    cmd = load_compile_command(mode, root)
    out.mkdir(parents=True, exist_ok=True)
    samples = run_sweep(configs, cmd, mode, out, jobs=args.jobs)
    (out / "results.json").write_text(
        json.dumps([asdict(s) for s in samples], indent=1)
    )
    gates = json.loads((Path(__file__).resolve().parents[1] / "gates.json").read_text())
    results = evaluate(samples, gates)
    (out / "report.md").write_text(_report(samples, results, skipped))
    failed = [r for r in results if not r.passed]
    print(
        f"{len(samples)} compiles, {len(results)} gate checks, {len(failed)} failed -> {out / 'report.md'}"
    )
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
