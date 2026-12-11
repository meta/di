# Copyright (c) Meta Platforms, Inc. and affiliates.
#
# This source code is licensed under the MIT license found in the
# LICENSE file in the root directory of this source tree.

import json
import unittest
from collections.abc import Callable, Sequence
from dataclasses import replace
from pathlib import Path

from common.di.benchmarks.gen.emit import Role, Variant
from common.di.benchmarks.gen.shapes import Shape, Storage
from common.di.benchmarks.runner.compile_cmd import Mode
from common.di.benchmarks.runner.gates import evaluate, GateResult, Sample, Status

GATES = json.loads((Path(__file__).resolve().parents[1] / "gates.json").read_text())
SIZES = (250, 500, 1000, 2000, 4000)


def s(
    variant: Variant,
    n: int,
    instr: int | None,
    kb: int | None = 100_000,
    shape: Shape = Shape.FANIN4,
    storage: Storage = Storage.SHARED,
    role: Role = Role.OWNER,
    status: Status = "ok",
) -> Sample:
    return Sample(
        shape=shape,
        variant=variant,
        storage=storage,
        role=role,
        n=n,
        mode=Mode.DEV,
        status=status,
        instructions=instr,
        peak_kb=kb,
        wall_s=1.0,
        stderr_tail="",
    )


def sweep(
    base_fn: Callable[[int], int],
    var_fn: Callable[[int], int],
    kb_base: Callable[[int], int] = lambda n: 100_000 + 40 * n,
    kb_var: Callable[[int], int] = lambda n: 100_000 + 45 * n,
    **kw,
) -> list[Sample]:
    out = []
    for n in SIZES:
        out.append(s(Variant.HAND, n, base_fn(n), kb_base(n), **kw))
        out.append(s(Variant.ENGINE, n, var_fn(n), kb_var(n), **kw))
    return out


def failed(results: Sequence[GateResult], gate: str) -> list[GateResult]:
    return [r for r in results if r.gate == gate and not r.passed]


class GatesTest(unittest.TestCase):
    def test_linear_engine_overhead_passes(self) -> None:
        samples = sweep(lambda n: 1000 * n, lambda n: 1300 * n + 50_000)
        self.assertFalse(failed(evaluate(samples, GATES), "engine_linear"))

    def test_engine_cheaper_than_hand_passes(self) -> None:
        samples = sweep(lambda n: 1000 * n, lambda n: 900 * n)
        self.assertFalse(failed(evaluate(samples, GATES), "engine_linear"))

    def test_quadratic_engine_overhead_fails(self) -> None:
        samples = sweep(lambda n: 1000 * n, lambda n: 1100 * n + n * n)
        bad = failed(evaluate(samples, GATES), "engine_linear")
        self.assertEqual(len(bad), 1)
        self.assertIn("N=4000", bad[0].detail)

    def test_linear_lazy_overhead_passes(self) -> None:
        samples = [s(Variant.HAND, n, 1000 * n) for n in SIZES] + [
            s(Variant.LAZY, n, 1300 * n + 50_000) for n in SIZES
        ]
        results = evaluate(samples, GATES)
        self.assertTrue([r for r in results if r.gate == "lazy_linear" and r.passed])

    def test_quadratic_lazy_overhead_fails(self) -> None:
        samples = [s(Variant.HAND, n, 1000 * n) for n in SIZES] + [
            s(Variant.LAZY, n, 1100 * n + n * n) for n in SIZES
        ]
        self.assertTrue(failed(evaluate(samples, GATES), "lazy_linear"))

    def test_messaging_is_report_only(self) -> None:
        samples = sweep(
            lambda n: 1000 * n, lambda n: 1100 * n + n * n, shape=Shape.MESSAGING
        )
        self.assertEqual(evaluate(samples, GATES), [])

    def test_inline_storage_is_gated_for_linearity(self) -> None:
        samples = sweep(
            lambda n: 1000 * n, lambda n: 1100 * n + n * n, storage=Storage.INLINE
        )
        self.assertTrue(failed(evaluate(samples, GATES), "engine_linear"))

    def test_engine_overhead_turning_positive_fails(self) -> None:
        samples = sweep(lambda n: 1000 * n, lambda n: 900 * n + n * n // 20)
        self.assertTrue(failed(evaluate(samples, GATES), "engine_linear"))

    def test_engine_vs_hand_skips_samples_without_counts(self) -> None:
        samples = sweep(lambda n: 1000 * n, lambda n: 1100 * n)
        samples = [
            (
                replace(x, instructions=None)
                if x.variant == Variant.HAND and x.n == 1000
                else x
            )
            for x in samples
        ]
        self.assertFalse(failed(evaluate(samples, GATES), "engine_linear"))

    def test_engine_vs_hand_fails_without_two_sizes(self) -> None:
        samples = [
            replace(x, instructions=None) if x.n != 1000 else x
            for x in sweep(lambda n: 1000 * n, lambda n: 1100 * n)
        ]
        self.assertTrue(failed(evaluate(samples, GATES), "engine_linear"))

    def test_only_engine_failures_fail_gates(self) -> None:
        samples = sweep(lambda n: 1000 * n, lambda n: 900 * n) + [
            s(Variant.BOOSTDI, 1000, None, None, status="failed")
        ]
        self.assertEqual([r for r in evaluate(samples, GATES) if not r.passed], [])

    def test_engine_failure_fails_must_compile(self) -> None:
        samples = [
            s(Variant.ENGINE, 4000, None, None, shape=Shape.CHAIN, status="killed"),
            s(Variant.BOOSTDI, 1000, None, None, status="failed"),
        ]
        results = evaluate(samples, GATES)
        self.assertEqual(
            {(r.gate, r.shape) for r in results if not r.passed},
            {("must_compile", Shape.CHAIN), ("engine_compiles", Shape.CHAIN)},
        )

    def test_holder_linear(self) -> None:
        def holder(per_key: Callable[[int], int]) -> list[Sample]:
            out = []
            for n in SIZES:
                base = 4_000_000 * n
                out.append(
                    s(Variant.ENGINE, n, base, shape=Shape.HOLDER, role=Role.BASELINE)
                )
                out.append(
                    s(
                        Variant.ENGINE,
                        n,
                        base + per_key(n) * n,
                        shape=Shape.HOLDER,
                        role=Role.HOLDER,
                    )
                )
            return out

        self.assertFalse(
            failed(evaluate(holder(lambda n: 2_000_000), GATES), "holder_linear")
        )
        self.assertTrue(
            failed(evaluate(holder(lambda n: 2_000 * n), GATES), "holder_linear")
        )

    def test_testbase_owner_gate_is_named_testbase_linear(self) -> None:
        samples = sweep(
            lambda n: 4_000_000 * n,
            lambda n: 4_000_000 * n + 30_000_000 * n,
            shape=Shape.TESTBASE,
        )
        names = {r.gate for r in evaluate(samples, GATES)}
        self.assertIn("testbase_linear", names)
        self.assertNotIn("engine_linear", names)

    def test_select_owner_gate_is_named_select_linear(self) -> None:
        samples = sweep(
            lambda n: 4_000_000 * n,
            lambda n: 4_000_000 * n + 30_000_000 * n,
            shape=Shape.SELECT,
        )
        names = {r.gate for r in evaluate(samples, GATES)}
        self.assertIn("select_linear", names)
        self.assertNotIn("engine_linear", names)

    def test_units_root_gate_named(self) -> None:
        samples = []
        for n in (5000, 10000, 20000):
            samples.append(
                s(Variant.ENGINE, n, 1000 * n, shape=Shape.UNITS, role=Role.BASELINE)
            )
            samples.append(s(Variant.ENGINE, n, 1300 * n, shape=Shape.UNITS))
        results = evaluate(samples, GATES)
        self.assertEqual(
            [r.gate for r in results if r.shape == Shape.UNITS], ["units_root_linear"]
        )
        self.assertTrue(all(r.passed for r in results))

    def test_scale_sizes_are_not_gated(self) -> None:
        small = sweep(lambda n: 1000 * n, lambda n: 1300 * n)
        large = [s(Variant.HAND, 5000, 1000 * 5000), s(Variant.ENGINE, 5000, 9**12)]
        self.assertFalse(failed(evaluate(small + large, GATES), "engine_linear"))

    def test_scoped_owner_gate_is_named_scope_linear(self) -> None:
        samples = sweep(
            lambda n: 4_000_000 * n,
            lambda n: 4_000_000 * n + 30_000_000 * n,
            shape=Shape.SCOPED,
        )
        names = {r.gate for r in evaluate(samples, GATES)}
        self.assertIn("scope_linear", names)
        self.assertNotIn("engine_linear", names)

    def test_probe_gate_named(self) -> None:
        samples = sweep(
            lambda n: 4_000_000 * n,
            lambda n: 4_000_000 * n + 30_000_000 * n,
            shape=Shape.PROBE,
        )
        names = {r.gate for r in evaluate(samples, GATES)}
        self.assertIn("probe_linear", names)
        self.assertNotIn("engine_linear", names)

    def test_testtu_linear_fails_on_growth(self) -> None:
        def testtu(per_key: Callable[[int], int]) -> list[Sample]:
            out = []
            for n in SIZES:
                base = 4_000_000 * n
                out.append(
                    s(Variant.ENGINE, n, base, shape=Shape.TESTBASE, role=Role.BASELINE)
                )
                out.append(
                    s(
                        Variant.ENGINE,
                        n,
                        base + per_key(n) * n,
                        shape=Shape.TESTBASE,
                        role=Role.TEST,
                    )
                )
            return out

        self.assertFalse(
            failed(evaluate(testtu(lambda n: 2_000_000), GATES), "testtu_linear")
        )
        self.assertTrue(
            failed(evaluate(testtu(lambda n: 2_000 * n), GATES), "testtu_linear")
        )

    def test_holder_uses_fastest_of_repeated_samples(self) -> None:
        samples = []
        for n, noisy in ((1000, 1.5), (4000, 1.0)):
            base = 4_000_000 * n
            samples += [
                s(Variant.ENGINE, n, b, shape=Shape.HOLDER, role=Role.BASELINE)
                for b in (base, int(base * noisy))
            ]
            samples += [
                s(Variant.ENGINE, n, h, shape=Shape.HOLDER, role=Role.HOLDER)
                for h in (base + 2_000_000 * n, int(base * 2))
            ]
        self.assertFalse(failed(evaluate(samples, GATES), "holder_linear"))
