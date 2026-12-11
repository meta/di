# Copyright (c) Meta Platforms, Inc. and affiliates.
#
# This source code is licensed under the MIT license found in the
# LICENSE file in the root directory of this source tree.

"""Deterministic DI graph shapes for the facebook::di compile-time harness."""

from __future__ import annotations

import random
from dataclasses import dataclass, replace
from enum import StrEnum


class Shape(StrEnum):
    CHAIN = "chain"
    FANIN4 = "fanin4"
    FANIN16 = "fanin16"
    FANOUT = "fanout"
    DEPS57 = "deps57"
    NAMED = "named"
    LONGNAMES = "longnames"
    ASYNC = "async"
    SELECT = "select"
    MULTIBIND = "multibind"
    TESTBASE = "testbase"
    HOLDER = "holder"
    ANALYSIS = "analysis"
    # The Phase 1 exit workload: a messaging-like module, report-only.
    MESSAGING = "messaging"
    # Every odd binding shares the previous binding's impl and recipe: one
    # object per pair (node identity is (impl, qualifier)).
    MERGED = "merged"
    # The first half of the bindings is the container's, the second half one
    # di::Scope reading them; the root is in the scope.
    SCOPED = "scoped"
    # Separately compiled modules: K units of fan-in-4 bindings, each
    # exporting every 50th node (its last included); a unit's first node needs
    # the previous unit's last export. The root binds as many fan-in-4
    # bindings of its own as one unit has, one consumer of each unit's
    # exports, and a root node over those.
    UNITS = "units"
    # FANIN4's graph, every engine binding recovering its constructor with
    # di::Probe; the hand twin is FANIN4's.
    PROBE = "probe"


class Storage(StrEnum):
    SHARED = "shared"
    INLINE = "inline"


@dataclass(frozen=True)
class Node:
    index: int
    deps: tuple[int, ...]
    iface: str
    impl: str
    is_async: bool = False
    select_group: int | None = None
    # A SELECT node only this select group's gated node consumes.
    gated_by: int | None = None
    contributes_to: int | None = None
    name: str | None = None
    # The node whose impl (and object) this node shares.
    shares: int | None = None
    # Bound in the SCOPED shape's scope rather than in the container.
    scoped: bool = False
    # The UNITS shape's unit; None for the root's own node.
    unit: int | None = None


@dataclass(frozen=True)
class Graph:
    shape: Shape
    storage: Storage
    nodes: tuple[Node, ...]
    root: int
    # UNITS: each unit's node indices, and its exports (the last included).
    units: tuple[tuple[int, ...], ...] = ()
    exports: tuple[tuple[int, ...], ...] = ()


DEPS57_FIELDS = 57
_SELECT_PERIOD = 5  # every 5th node is gated -> 20 %
_NAMED_INTERFACES = 8
_MULTIBIND_PERIOD = 100


def _fanin_deps(n: int, fanin: int, rng: random.Random) -> list[tuple[int, ...]]:
    return [tuple(sorted(rng.sample(range(k), min(fanin, k)))) for k in range(n)]


def long_name_parts(kind: str, k: int) -> tuple[str, str, str]:
    """(namespace, class template name, template arguments) of a LONGNAMES type."""
    namespace = (
        f"benchmark_namespace_alpha::benchmark_namespace_beta_{k % 10}"
        "::benchmark_namespace_gamma_with_a_rather_long_name"
        "::benchmark_namespace_delta_long_enough_to_exceed_two_hundred_chars"
    )
    return (
        namespace,
        f"{kind}_{k}",
        f"benchmark_namespace_tags::TagForBindingNumber_{k}, 3",
    )


def _long_name(kind: str, k: int) -> str:
    namespace, name, args = long_name_parts(kind, k)
    return f"{namespace}::{name}<{args}>"


def _base_deps(shape: Shape, n: int, rng: random.Random) -> list[tuple[int, ...]]:
    """Each node's dependencies, by shape, before the shape-specific extras."""
    if shape == Shape.CHAIN:
        return [((k - 1,) if k > 0 else ()) for k in range(n)]
    if shape == Shape.FANIN16:
        return _fanin_deps(n, 16, rng)
    if shape == Shape.FANOUT:
        return [((0,) if k > 0 else ()) for k in range(n)]
    if shape in (Shape.DEPS57, Shape.MESSAGING) and n < DEPS57_FIELDS + 1:
        raise ValueError(f"{shape} needs n >= {DEPS57_FIELDS + 1}")
    if shape == Shape.DEPS57:
        deps: list[tuple[int, ...]] = [() for _ in range(n)]
        deps[n - 1] = tuple(rng.sample(range(n - 1), DEPS57_FIELDS))
        return deps
    if shape == Shape.MESSAGING:
        deps = [
            tuple(sorted(rng.sample(range(k), min(rng.randint(1, 4), k))))
            for k in range(n)
        ]
        deps[n - 1] = tuple(sorted(rng.sample(range(n - 1), DEPS57_FIELDS)))
        return deps
    return _fanin_deps(n, 4, rng)


def _exclusive_select_deps(n: int) -> range:
    """The node right before each gated node: a dependency only it consumes."""
    return range(_SELECT_PERIOD - 2, n - 2, _SELECT_PERIOD)


def _shape_deps(shape: Shape, n: int, rng: random.Random) -> list[tuple[int, ...]]:
    deps = _base_deps(shape, n, rng)
    if shape == Shape.MERGED:
        for k in range(1, n, 2):
            deps[k] = deps[k - 1]
    if shape == Shape.TESTBASE and n > 1:
        deps[1] = deps[0]
    if shape == Shape.SELECT:
        for exclusive in _exclusive_select_deps(n):
            gated = exclusive + 1
            for c in range(exclusive + 1, n):
                if c != gated and exclusive in deps[c]:
                    deps[c] = tuple(d for d in deps[c] if d != exclusive)
            deps[gated] = tuple(sorted(set(deps[gated]) | {exclusive}))
    if shape == Shape.MULTIBIND:
        for t in range(0, n - 3, _MULTIBIND_PERIOD):
            for consumer in (t + 2, t + 3):
                deps[consumer] = tuple(sorted(set(deps[consumer]) | {t}))
    return deps


def _decorate(nd: Node, shape: Shape, n: int, async_fraction: float) -> Node:
    """The shape's per-node twist: names, sharing, asyncness, groups."""
    k = nd.index
    if shape == Shape.LONGNAMES:
        return replace(nd, iface=_long_name("Iface", k), impl=_long_name("Impl", k))
    if shape == Shape.SCOPED:
        return replace(nd, scoped=k >= n // 2)
    if shape == Shape.MERGED and k % 2 == 1:
        return replace(nd, impl=f"C{k - 1}", shares=k - 1)
    if shape == Shape.TESTBASE and k == 1:
        return replace(nd, impl="C0", shares=0)
    if shape == Shape.NAMED:
        return replace(nd, iface=f"IShared{k % _NAMED_INTERFACES}", name=f"n{k}")
    if shape == Shape.ASYNC:
        return replace(
            nd, is_async=int((k + 1) * async_fraction) > int(k * async_fraction)
        )
    if shape == Shape.SELECT and k % _SELECT_PERIOD == _SELECT_PERIOD - 1:
        return replace(nd, select_group=k // _SELECT_PERIOD)
    if shape == Shape.SELECT and k in _exclusive_select_deps(n):
        return replace(nd, gated_by=(k + 1) // _SELECT_PERIOD)
    group = k - k % _MULTIBIND_PERIOD
    if shape == Shape.MULTIBIND and 5 <= k % _MULTIBIND_PERIOD <= 9 and group <= n - 4:
        return replace(nd, contributes_to=group)
    return nd


_UNIT_SIZE = 500
_EXPORT_EVERY = 50


def _unit_size(n: int) -> int:
    """500 bindings per unit; small graphs (tests) get four units."""
    return _UNIT_SIZE if n >= 4 * _UNIT_SIZE else max(1, n // 4)


def _units_graph(n: int, storage: Storage, rng: random.Random) -> Graph:
    size = _unit_size(n)
    count = max(1, n // size)
    nodes: list[Node] = []
    units: list[tuple[int, ...]] = []
    exports: list[tuple[int, ...]] = []
    for k in range(count):
        start = k * size
        last = start + size - 1
        for i in range(start, start + size):
            if i == start:
                deps: tuple[int, ...] = (exports[-1][-1],) if k > 0 else ()
            else:
                local = sorted(rng.sample(range(start, i), min(4, i - start)))
                if i == last:
                    # The last export reaches the unit's import.
                    local = sorted(set(local) | {start})
                deps = tuple(local)
            nodes.append(Node(index=i, deps=deps, iface=f"I{i}", impl=f"C{i}", unit=k))
        units.append(tuple(range(start, start + size)))
        every = [
            i
            for i in range(start, start + size)
            if (i - start) % _EXPORT_EVERY == _EXPORT_EVERY - 1
        ]
        exports.append(tuple(sorted(set(every) | {last})))
    own = count * size
    for i in range(own, own + size):
        local = sorted(rng.sample(range(own, i), min(4, i - own)))
        nodes.append(Node(index=i, deps=tuple(local), iface=f"I{i}", impl=f"C{i}"))
    consumers = list(range(own + size, own + size + count))
    for k, i in enumerate(consumers):
        nodes.append(Node(index=i, deps=exports[k], iface=f"I{i}", impl=f"C{i}"))
    root = own + size + count
    nodes.append(
        Node(
            index=root,
            deps=tuple(consumers) + (own + size - 1,),
            iface=f"I{root}",
            impl=f"C{root}",
        )
    )
    return Graph(
        shape=Shape.UNITS,
        storage=storage,
        nodes=tuple(nodes),
        root=root,
        units=tuple(units),
        exports=tuple(exports),
    )


def make_graph(
    shape: Shape,
    n: int,
    storage: Storage,
    seed: int = 1,
    async_fraction: float = 0.5,
    inject_cycle: bool = False,
) -> Graph:
    if n < 1:
        raise ValueError("n must be >= 1")
    if shape == Shape.UNITS:
        return _units_graph(n, storage, random.Random(seed))
    deps = _shape_deps(shape, n, random.Random(seed))
    if inject_cycle and n > 1:
        deps[0] = tuple(sorted(set(deps[0]) | {n - 1}))
    nodes = [
        _decorate(
            Node(index=k, deps=deps[k], iface=f"I{k}", impl=f"C{k}"),
            shape,
            n,
            async_fraction,
        )
        for k in range(n)
    ]
    return Graph(shape=shape, storage=storage, nodes=tuple(nodes), root=n - 1)
