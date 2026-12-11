# Copyright (c) Meta Platforms, Inc. and affiliates.
#
# This source code is licensed under the MIT license found in the
# LICENSE file in the root directory of this source tree.

"""Compile-time gates: the engine's cost over hand-wiring, and a holder TU's cost
over a same-include baseline, must grow no faster than linearly in N."""

from __future__ import annotations

from collections import defaultdict
from collections.abc import Sequence
from dataclasses import dataclass
from typing import Literal

from common.di.benchmarks.gen.emit import Role, Variant
from common.di.benchmarks.gen.shapes import Shape, Storage
from common.di.benchmarks.runner.compile_cmd import Mode

Status = Literal["ok", "failed", "killed"]


@dataclass(frozen=True)
class Sample:
    shape: Shape
    variant: Variant
    storage: Storage
    role: Role
    n: int
    mode: Mode
    status: Status
    instructions: int | None
    peak_kb: int | None
    wall_s: float
    stderr_tail: str


@dataclass(frozen=True)
class GateResult:
    gate: str
    shape: Shape
    storage: Storage
    mode: Mode
    passed: bool
    detail: str


def _fastest(samples: Sequence[Sample]) -> dict[int, int]:
    """Instructions per N, the minimum over repeats: noise only ever adds work."""
    out: dict[int, int] = {}
    for x in samples:
        if x.status == "ok" and x.instructions is not None:
            out[x.n] = min(out.get(x.n, x.instructions), x.instructions)
    return out


def _paired(
    base: Sequence[Sample], variant: Sequence[Sample]
) -> list[tuple[int, int, int]]:
    b, v = _fastest(base), _fastest(variant)
    return sorted((n, b[n], v[n]) for n in v.keys() & b.keys())


def _linear_gate(
    name: str,
    key: tuple[Shape, Storage, Mode],
    base: list[Sample],
    variant: list[Sample],
    limit: float,
) -> GateResult:
    """The variant's extra instructions per binding over the base must not grow
    across the measured sizes by more than `limit`: linear overhead stays flat,
    a superlinear term grows with N."""
    shape, storage, mode = key
    pairs = _paired(base, variant)
    if len(pairs) < 2:
        return GateResult(
            name, shape, storage, mode, False, "needs instruction counts at two sizes"
        )
    (n0, b0, v0), (n1, b1, v1) = pairs[0], pairs[-1]
    first = (v0 - b0) / n0
    last = (v1 - b1) / n1
    passed = last <= 0 or (first > 0 and last <= first * limit)
    return GateResult(
        name,
        shape,
        storage,
        mode,
        passed,
        f"{first / 1e6:.2f}M per binding at N={n0} -> {last / 1e6:.2f}M at N={n1}"
        f" (limit {limit}x)",
    )


def _analysis_gates(
    key, baseline: list[Sample], analysis: list[Sample], gates: dict
) -> list[GateResult]:
    shape, storage, mode = key
    marginal = {n: v - b for n, b, v in _paired(baseline, analysis)}
    if 5000 not in marginal or 10000 not in marginal or marginal[5000] <= 0:
        return []
    ratio = marginal[10000] / marginal[5000]
    limit = gates["analysis_ratio_10k_over_5k_max"]
    return [
        GateResult(
            "analysis_ratio_10k_over_5k",
            shape,
            storage,
            mode,
            ratio <= limit,
            f"{ratio:.2f} (limit {limit})",
        )
    ]


def _must_compile(samples: Sequence[Sample], gates: dict) -> list[GateResult]:
    out = []
    for shape_name, n in gates["must_compile"]:
        hits = [
            s
            for s in samples
            if s.variant == Variant.ENGINE
            and s.shape == Shape(shape_name)
            and s.n == n
            and s.role != Role.BASELINE
        ]
        for s in hits:
            out.append(
                GateResult(
                    "must_compile",
                    s.shape,
                    s.storage,
                    s.mode,
                    s.status == "ok",
                    f"{shape_name} N={n}: {s.status}",
                )
            )
    return out


# Owner TUs at or above this size (--scale) feed the split report only.
SCALE_MIN = 5000


def evaluate(samples: Sequence[Sample], gates: dict) -> list[GateResult]:
    groups: dict[tuple, dict[tuple[Variant, Role], list[Sample]]] = defaultdict(
        lambda: defaultdict(list)
    )
    for s in samples:
        groups[(s.shape, s.storage, s.mode)][(s.variant, s.role)].append(s)

    results: list[GateResult] = []
    for key, by in groups.items():
        # The exit workload is measured at one size and reported, not gated.
        if key[0] == Shape.MESSAGING:
            continue
        engine_owner = by.get((Variant.ENGINE, Role.OWNER), [])
        hand = by.get((Variant.HAND, Role.OWNER), [])
        limit = gates["linear_growth_max"]
        if engine_owner and hand:
            name = {
                Shape.TESTBASE: "testbase_linear",
                Shape.SCOPED: "scope_linear",
                Shape.SELECT: "select_linear",
                Shape.PROBE: "probe_linear",
            }.get(key[0], "engine_linear")
            small = [x for x in engine_owner if x.n < SCALE_MIN]
            if small:
                results.append(_linear_gate(name, key, hand, small, limit))
        if key[0] == Shape.UNITS:
            units_baseline = by.get((Variant.ENGINE, Role.BASELINE), [])
            if engine_owner and units_baseline:
                results.append(
                    _linear_gate(
                        "units_root_linear", key, units_baseline, engine_owner, limit
                    )
                )
        lazy_owner = by.get((Variant.LAZY, Role.OWNER), [])
        if lazy_owner and hand:
            results.append(_linear_gate("lazy_linear", key, hand, lazy_owner, limit))
        baseline = by.get((Variant.ENGINE, Role.BASELINE), [])
        holder = by.get((Variant.ENGINE, Role.HOLDER), [])
        if baseline and holder:
            results.append(_linear_gate("holder_linear", key, baseline, holder, limit))
        test = by.get((Variant.ENGINE, Role.TEST), [])
        if baseline and test:
            results.append(_linear_gate("testtu_linear", key, baseline, test, limit))
        if baseline:
            results += _analysis_gates(
                key, baseline, by.get((Variant.ENGINE, Role.ANALYSIS), []), gates
            )
        for s in [
            x
            for (v, _), xs in by.items()
            if v in (Variant.ENGINE, Variant.LAZY)
            for x in xs
        ]:
            if s.status != "ok":
                results.append(
                    GateResult(
                        "engine_compiles",
                        s.shape,
                        s.storage,
                        s.mode,
                        False,
                        f"{s.role} N={s.n}: {s.status}",
                    )
                )
    return results + _must_compile(samples, gates)
