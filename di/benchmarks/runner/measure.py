# Copyright (c) Meta Platforms, Inc. and affiliates.
#
# This source code is licensed under the MIT license found in the
# LICENSE file in the root directory of this source tree.

"""Run one compile under perf stat with an RSS and wall-time guard."""

from __future__ import annotations

import os
import shutil
import signal
import subprocess
import sys
import tempfile
import threading
import time
from collections.abc import Sequence
from dataclasses import dataclass
from pathlib import Path
from typing import Literal

# A 97 GB clang once swapped the machine during the library comparison; never
# run a generated TU without this guard.
DEFAULT_RSS_LIMIT_KB = 24 * 1024 * 1024
DEFAULT_TIMEOUT_S = 600.0
_POLL_S = 0.5
_STDERR_TAIL_LINES = 40


@dataclass(frozen=True)
class Measurement:
    status: Literal["ok", "failed", "killed"]
    instructions: int | None
    peak_kb: int | None
    wall_s: float
    stderr_tail: str


def _group_members(pgid: int) -> list[int]:
    # /proc/<pid>/task/<tid>/children needs CONFIG_PROC_CHILDREN, which some
    # kernels lack; every descendant shares the session's process group instead.
    members: list[int] = []
    for entry in os.listdir("/proc"):
        if not entry.isdigit():
            continue
        try:
            with open(f"/proc/{entry}/stat") as f:
                fields = f.read().rsplit(")", 1)[1].split()
        except OSError:
            continue
        if int(fields[2]) == pgid:
            members.append(int(entry))
    return members


def _rss_kb(pid: int) -> int:
    try:
        with open(f"/proc/{pid}/status") as f:
            for line in f:
                if line.startswith("VmRSS:"):
                    return int(line.split()[1])
    except OSError:
        pass
    return 0


def group_rss_kb(pgid: int) -> int:
    return sum(_rss_kb(p) for p in _group_members(pgid))


def _parse_perf(path: Path) -> int | None:
    for line in path.read_text().splitlines():
        fields = line.split(",")
        if (
            len(fields) > 2
            and fields[2].startswith("instructions")
            and fields[0].isdigit()
        ):
            return int(fields[0])
    return None


def measure(
    argv: Sequence[str],
    cwd: Path,
    rss_limit_kb: int = DEFAULT_RSS_LIMIT_KB,
    timeout_s: float = DEFAULT_TIMEOUT_S,
    abort: threading.Event | None = None,
) -> Measurement:
    perf = shutil.which("perf")
    if perf is None:
        raise RuntimeError("perf not on PATH: cannot count instructions")
    with tempfile.TemporaryDirectory() as tmp:
        perf_out = Path(tmp) / "perf.csv"
        stderr_path = Path(tmp) / "stderr.txt"
        full = [
            perf,
            "stat",
            "-x,",
            "-e",
            "instructions:u",
            "-o",
            str(perf_out),
            "--",
            *argv,
        ]
        start = time.monotonic()
        with open(stderr_path, "w") as err:
            proc = subprocess.Popen(
                full,
                cwd=cwd,
                stdout=subprocess.DEVNULL,
                stderr=err,
                start_new_session=True,
            )
            group_peak, killed, exit_code, ru_maxrss = 0, False, None, 0
            try:
                while exit_code is None:
                    pid, status, usage = os.wait4(proc.pid, os.WNOHANG)
                    if pid != 0:
                        exit_code = os.waitstatus_to_exitcode(status)
                        ru_maxrss = usage.ru_maxrss
                        break
                    group_peak = max(group_peak, group_rss_kb(proc.pid))
                    if (
                        group_peak > rss_limit_kb
                        or time.monotonic() - start > timeout_s
                        or (abort is not None and abort.is_set())
                    ):
                        os.killpg(proc.pid, signal.SIGKILL)
                        killed = True
                    time.sleep(_POLL_S)
            finally:
                if exit_code is None:
                    os.killpg(proc.pid, signal.SIGKILL)
                    os.wait4(proc.pid, 0)
            proc.returncode = exit_code
        wall = time.monotonic() - start
        tail = "\n".join(
            stderr_path.read_text(errors="replace").splitlines()[-_STDERR_TAIL_LINES:]
        )
        if killed:
            return Measurement("killed", None, group_peak or None, wall, tail)
        instructions = _parse_perf(perf_out) if perf_out.exists() else None
        status = "ok" if exit_code == 0 else "failed"
        # ru_maxrss is the exact peak of the largest process (the compiler); the
        # polled group sum also counts perf and the compiler wrapper and only feeds the guard.
        return Measurement(status, instructions, ru_maxrss or None, wall, tail)


def require_instruction_counter() -> None:
    m = measure([sys.executable, "-c", "pass"], Path("."))
    if m.instructions is None:
        raise RuntimeError(
            "perf stat reported no instructions:u count; this host has no usable counters"
        )
