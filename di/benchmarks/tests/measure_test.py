# Copyright (c) Meta Platforms, Inc. and affiliates.
#
# This source code is licensed under the MIT license found in the
# LICENSE file in the root directory of this source tree.

import os
import sys
import tempfile
import threading
import time
import unittest
from collections.abc import Sequence
from pathlib import Path
from unittest import mock

from common.di.benchmarks.gen.emit import Role, Variant
from common.di.benchmarks.gen.shapes import Shape, Storage
from common.di.benchmarks.runner.compile_cmd import CompileCommand, Mode
from common.di.benchmarks.runner.main import Config, expand, parse_args, run_sweep
from common.di.benchmarks.runner.measure import (
    measure,
    Measurement,
    require_instruction_counter,
)

FAKE = Path(__file__).resolve().parent / "data" / "fake_compiler.py"


def fake(*args: str) -> list[str]:
    return [sys.executable, str(FAKE), *args]


class MeasureTest(unittest.TestCase):
    def test_measure_ok(self) -> None:
        r = measure(fake("--allocate-mb", "50"), Path("."))
        self.assertEqual(r.status, "ok")
        assert r.peak_kb is not None
        self.assertGreater(r.peak_kb, 40 * 1024)
        self.assertIn("fake compiler diagnostics", r.stderr_tail)

    def test_peak_is_the_compiler_not_the_wrapper_group(self) -> None:
        r = measure(fake("--allocate-mb", "100", "--sleep", "1.5"), Path("."))
        assert r.peak_kb is not None
        self.assertGreater(r.peak_kb, 100 * 1024)
        self.assertLess(r.peak_kb, 135 * 1024)

    def test_abort_kills_running_compile(self) -> None:
        abort = threading.Event()
        abort.set()
        start = time.monotonic()
        r = measure(fake("--sleep", "20"), Path("."), abort=abort)
        self.assertEqual(r.status, "killed")
        self.assertLess(time.monotonic() - start, 10)

    def test_missing_perf_fails_loudly(self) -> None:
        with tempfile.TemporaryDirectory() as empty, mock.patch.dict(
            os.environ, {"PATH": empty}
        ):
            with self.assertRaisesRegex(RuntimeError, "instructions"):
                require_instruction_counter()

    def test_sweep_repeats_holder_configs(self) -> None:
        configs = expand([Shape.HOLDER], [250], [Variant.ENGINE], [Storage.SHARED])
        cmd = CompileCommand(
            argv=("clang++", "-c", "probe.cpp"), directory=Path("."), source="probe.cpp"
        )

        def fake_measure(argv: Sequence[str], cwd: Path, **kw) -> Measurement:
            return Measurement("ok", 1000, 2000, 0.1, "")

        with tempfile.TemporaryDirectory() as out:
            samples = run_sweep(
                configs, cmd, Mode.OPT, Path(out), measure_fn=fake_measure
            )
        self.assertEqual(len(configs), 2)
        self.assertEqual(len(samples), 10)

    def test_measure_failure(self) -> None:
        r = measure(fake("--exit-code", "3"), Path("."))
        self.assertEqual(r.status, "failed")

    def test_guard_kills_on_rss_limit(self) -> None:
        start = time.monotonic()
        r = measure(
            fake("--allocate-mb", "300", "--sleep", "20"),
            Path("."),
            rss_limit_kb=100 * 1024,
        )
        self.assertEqual(r.status, "killed")
        self.assertLess(time.monotonic() - start, 10)

    def test_guard_kills_on_timeout(self) -> None:
        r = measure(fake("--sleep", "30"), Path("."), timeout_s=1.0)
        self.assertEqual(r.status, "killed")

    def test_default_sweep_is_quick(self) -> None:
        args = parse_args(["--shapes", "chain", "--out", "/tmp/sweep"])
        self.assertEqual(args.sizes, "250,500,1000")
        self.assertEqual(args.jobs, 16)
        self.assertEqual(args.mode, "opt")

    def test_expand_adds_roles(self) -> None:
        configs = expand(
            [Shape.FANIN4, Shape.HOLDER, Shape.ANALYSIS],
            [250],
            [Variant.HAND, Variant.BOOSTDI, Variant.ENGINE],
            [Storage.SHARED, Storage.INLINE],
        )
        self.assertIn(
            Config(Shape.HOLDER, Variant.ENGINE, Storage.SHARED, Role.BASELINE, 250),
            configs,
        )
        self.assertIn(
            Config(
                Shape.ANALYSIS, Variant.ENGINE, Storage.SHARED, Role.ANALYSIS, 10000
            ),
            configs,
        )
        self.assertNotIn(
            Config(Shape.FANIN4, Variant.BOOSTDI, Storage.INLINE, Role.OWNER, 250),
            configs,
        )

    def test_sweep_records_failure_and_continues(self) -> None:
        configs = expand(
            [Shape.FANIN4],
            [250, 1000],
            [Variant.HAND, Variant.BOOSTDI, Variant.ENGINE],
            [Storage.SHARED],
        )
        cmd = CompileCommand(
            argv=("clang++", "-c", "probe.cpp"), directory=Path("."), source="probe.cpp"
        )

        def fake_measure(argv: Sequence[str], cwd: Path, **kw) -> Measurement:
            tu = next(a for a in argv if a.endswith(".cpp"))
            if "boostdi" in tu and "1000" in tu:
                return Measurement("failed", None, None, 0.1, "error: depth exceeded")
            return Measurement("ok", 1000, 2000, 0.1, "")

        with tempfile.TemporaryDirectory() as out:
            samples = run_sweep(
                configs, cmd, Mode.DEV, Path(out), jobs=2, measure_fn=fake_measure
            )
        self.assertEqual(len(samples), len(configs))
        bad = [s for s in samples if s.status == "failed"]
        self.assertEqual(len(bad), 1)
        self.assertEqual(bad[0].variant, Variant.BOOSTDI)
        self.assertIn("depth", bad[0].stderr_tail)

    def test_sweep_writes_objects_under_out_dir_and_removes_them(self) -> None:
        configs = expand([Shape.CHAIN], [250], [Variant.HAND], [Storage.SHARED])
        cmd = CompileCommand(
            argv=("clang++", "-c", "probe.cpp", "-o", "probe.o"),
            directory=Path("."),
            source="probe.cpp",
        )
        outputs: list[Path] = []

        def fake_measure(argv: Sequence[str], cwd: Path, **kw) -> Measurement:
            obj = Path(argv[argv.index("-o") + 1])
            obj.write_bytes(b"")
            obj.with_suffix(".dwo").write_bytes(b"")
            outputs.append(obj)
            return Measurement("ok", 1000, 2000, 0.1, "")

        with tempfile.TemporaryDirectory() as out:
            run_sweep(configs, cmd, Mode.DEV, Path(out), measure_fn=fake_measure)
            self.assertEqual(len(outputs), 1)
            self.assertTrue(outputs[0].is_relative_to(out))
            self.assertEqual(list(outputs[0].parent.iterdir()), [])
