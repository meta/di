# Copyright (c) Meta Platforms, Inc. and affiliates.
#
# This source code is licensed under the MIT license found in the
# LICENSE file in the root directory of this source tree.

"""Render a Graph as a C++ translation unit for one DI variant."""

from __future__ import annotations

import random
from enum import StrEnum

from common.di.benchmarks.gen.shapes import Graph, long_name_parts, Node, Shape, Storage


class Variant(StrEnum):
    HAND = "hand"
    BOOSTDI = "boostdi"
    ENGINE = "engine"
    LAZY = "lazy"


class Role(StrEnum):
    OWNER = "owner"
    HOLDER = "holder"
    BASELINE = "baseline"
    ANALYSIS = "analysis"
    # A test TU over a keys-only test base: five overrides, then a get.
    TEST = "test"
    # One unit's owner TU (UNITS shape).
    UNIT = "unit"


# Shapes whose emitters arrive with the engine feature they exercise.
_PHASE_OF_SHAPE: dict[Shape, int] = {
    Shape.MULTIBIND: 5,
    Shape.NAMED: 5,
}

ASYNC_INCLUDES = [
    "#include <folly/coro/BlockingWait.h>",
    "#include <folly/coro/Task.h>",
]
ENGINE_HEADER = "common/di/Container.h"
ENGINE_IMPL_HEADER = "common/di/ContainerImpl.h"
PROBE_HEADER = "common/di/experimental/Probe.h"
CONTAINER = "facebook::di::Container<Mod>"
LAZY_HEADER = "common/di/LazyContainer.h"
LAZY_IMPL_HEADER = "common/di/LazyContainerImpl.h"
LAZY_CONTAINER = "facebook::di::LazyContainer<Mod>"


def emit(graph: Graph, variant: Variant, role: Role = Role.OWNER) -> str:
    phase = _PHASE_OF_SHAPE.get(graph.shape)
    if phase is not None:
        raise NotImplementedError(
            f"{variant} variant for shape {graph.shape} lands in Phase {phase}"
        )
    if graph.shape == Shape.MERGED and (
        graph.storage == Storage.INLINE or variant == Variant.BOOSTDI
    ):
        raise NotImplementedError("merged is a shared-storage engine/hand shape")
    if graph.shape == Shape.ASYNC:
        if variant == Variant.BOOSTDI:
            raise NotImplementedError("boost.di has no async construction")
        if graph.storage == Storage.INLINE:
            raise NotImplementedError("di::CoFn rejects di::Inline")
    if graph.shape == Shape.SELECT and (
        graph.storage == Storage.INLINE or variant == Variant.BOOSTDI
    ):
        raise NotImplementedError("select is a shared-storage engine/hand shape")
    if graph.shape == Shape.UNITS:
        if variant != Variant.ENGINE or graph.storage != Storage.SHARED:
            raise NotImplementedError("units is a shared-storage engine shape")
        return _emit_units(graph, role)
    if graph.shape == Shape.TESTBASE:
        return _emit_testbase(graph, variant, role)
    if graph.shape == Shape.SCOPED:
        return _emit_scoped(graph, variant, role)
    if variant == Variant.ENGINE:
        return _emit_engine(graph, role)
    if role != Role.OWNER:
        raise NotImplementedError(f"role {role} exists only for the engine variant")
    if variant == Variant.LAZY:
        return _emit_lazy(graph)
    if variant == Variant.HAND:
        return _emit_hand(graph)
    if graph.storage == Storage.INLINE:
        raise NotImplementedError("boost.di has no inline storage")
    return _emit_boostdi(graph)


def _is_deps_root(graph: Graph, node: Node) -> bool:
    return graph.shape in (Shape.DEPS57, Shape.MESSAGING) and node.index == graph.root


# The exit workload's root takes its 57 dependencies as not_null fields, like
# the biz/api Deps structs it models.
def _not_null_root(graph: Graph) -> bool:
    return graph.shape == Shape.MESSAGING


NOT_NULL_INCLUDE = "#include <folly/memory/not_null.h>"


def _includes(graph: Graph) -> list[str]:
    return ["#include <memory>"] + ([NOT_NULL_INCLUDE] if _not_null_root(graph) else [])


def _param(graph: Graph, dep: Node) -> str:
    if graph.storage == Storage.INLINE:
        return f"{dep.iface}&"
    return f"std::shared_ptr<{dep.iface}>"


def _iface_body(name: str) -> str:
    return f"{{ virtual ~{name}() = default; virtual int f() = 0; }}"


def _field(graph: Graph, dep: Node) -> str:
    if _not_null_root(graph):
        return f"folly::not_null_shared_ptr<{dep.iface}>"
    return _param(graph, dep)


def _deps_struct(graph: Graph, node: Node) -> str:
    fields = " ".join(
        f"{_field(graph, graph.nodes[d])} f{i};" for i, d in enumerate(node.deps)
    )
    return f"struct RootDeps {{ {fields} }};"


def _impl_def(graph: Graph, node: Node, cls: str, base: str, prefix: str = "") -> str:
    if _is_deps_root(graph, node):
        return (
            f"{_deps_struct(graph, node)}\n"
            f"{prefix}struct {cls} final : {base} {{ using Deps = RootDeps; "
            f"explicit {cls}(RootDeps d) : d_(d) {{}} "
            f"int f() override {{ return {node.index}; }} RootDeps d_; }};"
        )
    params = ", ".join(_param(graph, graph.nodes[d]) for d in node.deps)
    return (
        f"{prefix}struct {cls} final : {base} {{ explicit {cls}({params}) {{}} "
        f"int f() override {{ return {node.index}; }} }};"
    )


def _declarations(graph: Graph, complete_impls: bool) -> str:
    out: list[str] = []
    for node in graph.nodes:
        if graph.shape == Shape.LONGNAMES:
            ns, iface_t, _ = long_name_parts("Iface", node.index)
            _, impl_t, _ = long_name_parts("Impl", node.index)
            out.append(
                f"namespace benchmark_namespace_tags {{ struct TagForBindingNumber_{node.index}; }}"
            )
            out.append(
                f"namespace {ns} {{ template <class T, int N> struct {iface_t} "
                f"{_iface_body(iface_t)}; }}"
            )
            if complete_impls:
                impl = _impl_def(graph, node, impl_t, f"{iface_t}<T, N>")
                out.append(f"namespace {ns} {{ template <class T, int N> {impl} }}")
            else:
                out.append(
                    f"namespace {ns} {{ template <class T, int N> struct {impl_t}; }}"
                )
            continue
        out.append(f"struct {node.iface} {_iface_body(node.iface)};")
    sharers = {n.shares: n for n in graph.nodes if n.shares is not None}
    for node in graph.nodes:
        if graph.shape == Shape.LONGNAMES or node.shares is not None:
            continue
        if complete_impls:
            bases = node.iface
            if node.index in sharers:
                bases += f", {sharers[node.index].iface}"
            out.append(_impl_def(graph, node, node.impl, bases))
        else:
            out.append(f"struct {node.impl};")
    out += _select_declarations(graph)
    return "\n".join(out)


# A gated node's null object and selector: even groups pick the real impl.
def _select_declarations(graph: Graph) -> list[str]:
    out: list[str] = []
    for n in graph.nodes:
        if n.select_group is None:
            continue
        out.append(
            f"struct Null{n.index} final : {n.iface} {{ int f() override {{ return 0; }} }};"
        )
        chosen = "true" if n.select_group % 2 == 0 else "false"
        out.append(f"inline bool pick{n.select_group}() {{ return {chosen}; }}")
    return out


def _async_factories(graph: Graph) -> str:
    out: list[str] = []
    for node in graph.nodes:
        if not node.is_async:
            continue
        params = ", ".join(
            f"{_param(graph, graph.nodes[d])} p{i}" for i, d in enumerate(node.deps)
        )
        args = ", ".join(f"p{i}" for i in range(len(node.deps)))
        out.append(
            f"inline folly::coro::movable_task<std::unique_ptr<{node.impl}>> make{node.index}({params}) "
            f"{{ co_return std::make_unique<{node.impl}>({args}); }}"
        )
    return "\n".join(out)


def _hand_args(graph: Graph, node: Node, prefix: str) -> str:
    if _is_deps_root(graph, node) and _not_null_root(graph):
        args = ", ".join(
            f"{_field(graph, graph.nodes[d])}({prefix}c{d})" for d in node.deps
        )
    else:
        args = ", ".join(f"{prefix}c{d}" for d in node.deps)
    return f"RootDeps{{{args}}}" if _is_deps_root(graph, node) else args


def _emit_hand(graph: Graph) -> str:
    if graph.shape == Shape.ASYNC:
        return _emit_hand_async(graph)
    if graph.storage == Storage.INLINE:
        return _emit_hand_inline(graph)
    return _emit_hand_shared(graph)


def _emit_hand_inline(graph: Graph) -> str:
    lines = [
        "#include <memory>",
        _declarations(graph, complete_impls=True),
        "int main() {",
    ]
    lines += [
        f"  {node.impl} c{node.index}{{{_hand_args(graph, node, '')}}};"
        for node in graph.nodes
    ]
    lines += [f"  return c{graph.root}.f();", "}"]
    return "\n".join(lines) + "\n"


def _emit_hand_shared(graph: Graph) -> str:
    # One function per node, like the engine's node<>::build. A single main()
    # holding N live shared_ptrs makes the optimizer superlinear in N, which
    # would let a superlinear engine look cheaper than hand-wiring.
    lines = [
        *_includes(graph),
        _declarations(graph, complete_impls=True),
        "struct Graph {",
    ]
    lines += [
        f"  std::shared_ptr<{n.iface if n.select_group is not None else n.impl}> c{n.index};"
        for n in graph.nodes
    ]
    lines.append("};")
    lines += [
        f"[[gnu::noinline]] static void build{n.index}(Graph& g) "
        + (
            f"{{ g.c{n.index} = g.c{n.shares}; }}"
            if n.shares is not None
            else (
                (
                    f"{{ g.c{n.index} = pick{n.select_group}() ? "
                    f"std::shared_ptr<{n.iface}>(std::make_shared<{n.impl}>({_hand_args(graph, n, 'g.')})) "
                    f": std::make_shared<Null{n.index}>(); }}"
                )
                if n.select_group is not None
                else (
                    f"{{ if (pick{n.gated_by}()) {{ g.c{n.index} = std::make_shared<{n.impl}>({_hand_args(graph, n, 'g.')}); }} }}"
                    if n.gated_by is not None
                    else f"{{ g.c{n.index} = std::make_shared<{n.impl}>({_hand_args(graph, n, 'g.')}); }}"
                )
            )
        )
        for n in graph.nodes
    ]
    lines += ["int main() {", "  Graph g;"]
    lines += [f"  build{n.index}(g);" for n in graph.nodes]
    lines += [f"  return g.c{graph.root}->f();", "}"]
    return "\n".join(lines) + "\n"


def _emit_hand_async(graph: Graph) -> str:
    # One coroutine per async node awaiting its factory, sync nodes as in
    # _emit_hand_shared, all in topological order.
    lines = [
        "#include <memory>",
        *ASYNC_INCLUDES,
        _declarations(graph, complete_impls=True),
        _async_factories(graph),
        "struct Graph {",
    ]
    lines += [f"  std::shared_ptr<{n.impl}> c{n.index};" for n in graph.nodes]
    lines.append("};")
    for n in graph.nodes:
        args = _hand_args(graph, n, "g.")
        if n.is_async:
            lines.append(
                f"[[gnu::noinline]] static folly::coro::movable_task<void> build{n.index}(Graph& g) "
                f"{{ g.c{n.index} = co_await make{n.index}({args}); }}"
            )
        else:
            lines.append(
                f"[[gnu::noinline]] static void build{n.index}(Graph& g) "
                f"{{ g.c{n.index} = std::make_shared<{n.impl}>({args}); }}"
            )
    lines.append("static folly::coro::movable_task<void> buildAll(Graph& g) {")
    lines += [
        f"  co_await build{n.index}(g);" if n.is_async else f"  build{n.index}(g);"
        for n in graph.nodes
    ]
    lines += [
        "}",
        "int main() {",
        "  Graph g;",
        "  folly::coro::blockingWait(buildAll(g));",
        f"  return g.c{graph.root}->f();",
        "}",
    ]
    return "\n".join(lines) + "\n"


def _emit_boostdi(graph: Graph) -> str:
    binds = ",\n".join(
        f"      boost::di::bind<{n.iface}>.to<{n.impl}>()" for n in graph.nodes
    )
    root = graph.nodes[graph.root].iface
    return (
        "\n".join(
            [
                "#include <memory>",
                "#include <boost/di.hpp>",
                "#include <boost/di/extension/scopes/shared.hpp>",
                _declarations(graph, complete_impls=True),
                "int main() {",
                "  auto injector = boost::di::make_injector<boost::di::extension::shared_config>(",
                binds + ");",
                f"  return injector.create<std::shared_ptr<{root}>>()->f();",
                "}",
            ]
        )
        + "\n"
    )


def _engine_bind(graph: Graph, node: Node) -> str:
    if node.select_group is not None:
        params = ", ".join(_param(graph, graph.nodes[d]) for d in node.deps)
        return (
            f"di::Bind<{node.iface}, di::Select<&pick{node.select_group}, "
            f"di::Alt<{node.impl}, di::Ctor<{params}>>, "
            f"di::Alt<Null{node.index}, di::Ctor<>>>>"
        )
    mods = []
    if node.is_async:
        mods.append(f"di::CoFn<&make{node.index}>")
    elif graph.shape == Shape.PROBE:
        mods.append("di::Probe")
    elif not _is_deps_root(graph, node):
        params = ", ".join(_param(graph, graph.nodes[d]) for d in node.deps)
        mods.append(f"di::Ctor<{params}>")
    if graph.storage == Storage.INLINE:
        mods.append("di::Inline")
    return f"di::Bind<{node.iface}, {node.impl}" + "".join(f", {m}" for m in mods) + ">"


def _module(name: str, entries: list[str]) -> str:
    return f"struct {name} : di::Module<\n    " + ",\n    ".join(entries) + "> {};"


def _engine_module(graph: Graph) -> str:
    order = list(graph.nodes)
    random.Random(len(order)).shuffle(order)
    entries = [_engine_bind(graph, node) for node in order]
    entries.append(f"di::Roots<{graph.nodes[graph.root].iface}>")
    if not any(n.is_async for n in graph.nodes):
        entries.append("di::SyncOnly")
    return "namespace di = facebook::di;\n" + _module("Mod", entries)


# The engine's owner TU with a LazyContainer: instantiates every node's
# thunks, then requests the root.
def _emit_lazy(graph: Graph) -> str:
    root = graph.nodes[graph.root].iface
    is_async = graph.shape == Shape.ASYNC
    head = [
        f"#include <{LAZY_HEADER}>",
        f"#include <{LAZY_IMPL_HEADER}>",
        "#include <memory>",
    ]
    if is_async:
        head += ASYNC_INCLUDES + ["#include <folly/coro/Cleanup.h>"]
    body = [_declarations(graph, complete_impls=True)]
    if is_async:
        body.append(_async_factories(graph))
    body.append(_engine_module(graph))
    if is_async:
        run = (
            "return folly::coro::blockingWait([&]() -> folly::coro::movable_task<int> { "
            f"int v = (co_await c.co_get<{root}>()).f(); "
            "co_await folly::coro::co_cleanup(std::move(c)); co_return v; }());"
        )
    else:
        run = f"return c.get<{root}>().f();"
    use = [
        f"template class {LAZY_CONTAINER};",
        f"int main() {{ {LAZY_CONTAINER} c; {run} }}",
    ]
    return "\n".join(head + body + use) + "\n"


def _emit_engine(graph: Graph, role: Role) -> str:
    root = graph.nodes[graph.root].iface
    natural = {Shape.HOLDER: Role.HOLDER, Shape.ANALYSIS: Role.ANALYSIS}.get(
        graph.shape, Role.OWNER
    )
    shape_role = natural if role == Role.BASELINE else role
    keys_only = shape_role == Role.HOLDER

    head = [f"#include <{ENGINE_HEADER}>"]
    if not keys_only:
        head.append(f"#include <{ENGINE_IMPL_HEADER}>")
    head += _includes(graph)
    if graph.shape == Shape.PROBE:
        head.append(f"#include <{PROBE_HEADER}>")
    is_async = graph.shape == Shape.ASYNC
    if is_async:
        head += ASYNC_INCLUDES
    body = [_declarations(graph, complete_impls=not keys_only)]
    if is_async:
        body.append(_async_factories(graph))
    body.append(_engine_module(graph))

    if shape_role == Role.HOLDER:
        body.append(f"extern template class {CONTAINER};")
        use = [f"int use({CONTAINER}& c) {{ return c.get<{root}>().f(); }}"]
    elif shape_role == Role.ANALYSIS:
        use = [
            "static_assert(facebook::di::detail::PlanFor<Mod>::value.firstError =="
            " facebook::di::detail::ErrorKind::None);"
        ]
    else:
        build = "folly::coro::blockingWait(c.co_build())" if is_async else "c.build()"
        use = [
            f"template class {CONTAINER};",
            f"int main() {{ {CONTAINER} c; {build}; return c.get<{root}>().f(); }}",
        ]
    if role == Role.BASELINE:
        use = []
    return "\n".join(head + body + use) + "\n"


UNIT_HEADER = "common/di/Unit.h"
UNIT_IMPL_HEADER = "common/di/UnitImpl.h"


def _reaches(graph: Graph, start: int, target: int) -> bool:
    seen = {start}
    queue = [start]
    while queue:
        n = queue.pop()
        if n == target:
            return True
        for d in graph.nodes[n].deps:
            if d not in seen:
                seen.add(d)
                queue.append(d)
    return False


def _unit_module(graph: Graph, k: int) -> str:
    unit = graph.units[k]
    binds = [
        f"di::Bind<{graph.nodes[i].iface}, {graph.nodes[i].impl}, di::Ctor<"
        + ", ".join(_param(graph, graph.nodes[d]) for d in graph.nodes[i].deps)
        + ">>"
        for i in unit
    ]
    for e in graph.exports[k]:
        export = graph.nodes[e]
        imported = graph.nodes[unit[0]].deps
        needs = (
            f", di::Needs<{graph.nodes[imported[0]].iface}>"
            if imported and _reaches(graph, e, unit[0])
            else ""
        )
        binds.append(f"di::Export<{export.iface}, {export.impl}{needs}>")
    return _module(f"Unit{k}", binds)


def _emit_units(graph: Graph, role: Role) -> str:
    """The root's owner TU (OWNER), its same-include baseline (BASELINE), or
    one unit's owner TU (UNIT). The root sees the units' modules and
    summaries, never their impls."""
    head = [
        "#include <memory>",
        f"#include <{ENGINE_HEADER}>",
        f"#include <{UNIT_HEADER}>",
    ]
    head.append(
        f"#include <{UNIT_IMPL_HEADER}>"
        if role == Role.UNIT
        else f"#include <{ENGINE_IMPL_HEADER}>"
    )
    body = ["namespace di = facebook::di;"]
    if role == Role.UNIT:
        k = 1 if len(graph.units) > 1 else 0
        unit = graph.units[k]
        needed = [unit[0] - 1] if k > 0 else []
        body += [
            f"struct {graph.nodes[i].iface} {_iface_body(graph.nodes[i].iface)};"
            for i in needed + list(unit)
        ]
        body += [
            _impl_def(graph, graph.nodes[i], graph.nodes[i].impl, graph.nodes[i].iface)
            for i in unit
        ]
        body.append(_unit_module(graph, k))
        body.append(f"template class facebook::di::Unit<Unit{k}>;")
        return "\n".join(head + body) + "\n"
    body += [f"struct {n.iface} {_iface_body(n.iface)};" for n in graph.nodes]
    body += [f"struct {graph.nodes[i].impl};" for u in graph.units for i in u]
    for k in range(len(graph.units)):
        body.append(_unit_module(graph, k))
        body.append(f"extern template class facebook::di::Unit<Unit{k}>;")
    own = [n for n in graph.nodes if n.unit is None]
    body += [_impl_def(graph, n, n.impl, n.iface) for n in own]
    root = graph.nodes[graph.root]
    entries = [f"Unit{k}" for k in range(len(graph.units))]
    entries += [
        f"di::Bind<{n.iface}, {n.impl}, di::Ctor<"
        + ", ".join(_param(graph, graph.nodes[d]) for d in n.deps)
        + ">>"
        for n in own
    ]
    entries += [f"di::Roots<{root.iface}>", "di::SyncOnly"]
    body.append(_module("Mod", entries))
    if role == Role.OWNER:
        body += [
            f"template class {CONTAINER};",
            f"int main() {{ {CONTAINER} c; c.build(); return c.get<{root.iface}>().f(); }}",
        ]
    return "\n".join(head + body) + "\n"


# The test base shape: interfaces with three mocked methods, half the keys
# real, node 1 sharing node 0's object.
TESTBASE_HEADER = "common/di/testing/TestContainer.h"
TESTBASE_IMPL_HEADER = "common/di/testing/TestContainerImpl.h"
TEST_CONTAINER = "facebook::di::testing::TestContainer<Base>"
# The test TU's overrides: the shared key per key, and four singletons.
TESTTU_PERKEY_KEY = 1
TESTTU_KEYS = (2, 4, 6, 8)


def _tb_real_keys(graph: Graph) -> list[int]:
    return sorted({k for k in range(3, len(graph.nodes), 2)} | {graph.root})


def _tb_declarations(graph: Graph, complete_impls: bool) -> str:
    out = [
        f"struct {n.iface} {{ virtual ~{n.iface}() = default; virtual int f() = 0; "
        "virtual int g() = 0; virtual int h() = 0; };"
        for n in graph.nodes
    ]
    sharers = {n.shares: n for n in graph.nodes if n.shares is not None}
    for n in graph.nodes:
        if n.shares is not None:
            continue
        if not complete_impls:
            out.append(f"struct {n.impl};")
            continue
        bases = n.iface + (f", {sharers[n.index].iface}" if n.index in sharers else "")
        params = ", ".join(f"std::shared_ptr<{graph.nodes[d].iface}>" for d in n.deps)
        out.append(
            f"struct {n.impl} final : {bases} {{ explicit {n.impl}({params}) {{}} "
            f"int f() override {{ return {n.index}; }} "
            "int g() override { return 0; } int h() override { return 0; } };"
        )
    for n in graph.nodes:
        out.append(
            f"struct Mock{n.index} : {n.iface} {{ MOCK_METHOD(int, f, (), (override)); "
            "MOCK_METHOD(int, g, (), (override)); MOCK_METHOD(int, h, (), (override)); };"
        )
        out.append(
            f"template <> struct facebook::di::testing::MockFor<{n.iface}> "
            f"{{ using type = Mock{n.index}; }};"
        )
    return "\n".join(out)


def _tb_base(graph: Graph) -> str:
    real = ", ".join(f"I{k}" for k in _tb_real_keys(graph))
    return (
        "struct Base : facebook::di::testing::TestBase<Mod, "
        f"facebook::di::testing::Real<{real}>> {{}};"
    )


def _emit_testbase(graph: Graph, variant: Variant, role: Role) -> str:
    if graph.storage == Storage.INLINE:
        raise NotImplementedError("test bases use shared storage")
    if variant == Variant.HAND and role == Role.OWNER:
        return _emit_testbase_hand(graph)
    if variant != Variant.ENGINE:
        raise NotImplementedError(f"{variant} has no test-base variant")
    root = graph.nodes[graph.root].iface
    owner = role == Role.OWNER
    head = [f"#include <{TESTBASE_HEADER}>"]
    if owner:
        head.append(f"#include <{TESTBASE_IMPL_HEADER}>")
    head += ["#include <memory>", "#include <folly/portability/GMock.h>"]
    body = [
        _tb_declarations(graph, complete_impls=owner),
        _engine_module(graph),
        _tb_base(graph),
    ]
    if owner:
        use = [
            f"template class {TEST_CONTAINER};",
            f"int main() {{ {TEST_CONTAINER} c; return c.get<{root}>().f(); }}",
        ]
        return "\n".join(head + body + use) + "\n"
    keys = (TESTTU_PERKEY_KEY, *TESTTU_KEYS)
    fakes = [
        f"struct Fake{k} final : I{k} {{ int f() override {{ return 0; }} "
        "int g() override { return 0; } int h() override { return 0; } };"
        for k in keys
    ]
    body += [f"extern template class {TEST_CONTAINER};", *fakes]
    if role == Role.BASELINE:
        use = ["int use() { return 0; }"]
    else:
        calls = [
            f"  c.override<I{TESTTU_PERKEY_KEY}, facebook::di::PerKey>("
            f"std::make_shared<Fake{TESTTU_PERKEY_KEY}>());"
        ] + [f"  c.override<I{k}>(std::make_shared<Fake{k}>());" for k in TESTTU_KEYS]
        use = [
            "int use() {",
            f"  {TEST_CONTAINER} c;",
            *calls,
            f"  return c.get<{root}>().f();",
            "}",
        ]
    return "\n".join(head + body + use) + "\n"


# The hand-built twin of a test base: a real object and a NiceMock per key,
# with the same conversions, one function per node.
def _emit_testbase_hand(graph: Graph) -> str:
    lines = [
        "#include <memory>",
        "#include <di/testing/MockFor.h>",
        "#include <folly/portability/GMock.h>",
        _tb_declarations(graph, complete_impls=True),
        "struct Graph {",
    ]
    lines += [f"  std::shared_ptr<{n.impl}> c{n.index};" for n in graph.nodes]
    lines += [f"  std::shared_ptr<{n.iface}> m{n.index};" for n in graph.nodes]
    lines.append("};")
    for n in graph.nodes:
        real = (
            f"g.c{n.index} = g.c{n.shares};"
            if n.shares is not None
            else f"g.c{n.index} = std::make_shared<{n.impl}>({_hand_args(graph, n, 'g.')});"
        )
        mock = (
            f"g.m{n.index} = std::shared_ptr<{n.iface}>("
            f"std::make_unique<testing::NiceMock<Mock{n.index}>>());"
        )
        lines.append(
            f"[[gnu::noinline]] static void build{n.index}(Graph& g) {{ {real} {mock} }}"
        )
    lines += ["int main() {", "  Graph g;"]
    lines += [f"  build{n.index}(g);" for n in graph.nodes]
    lines += [f"  return g.c{graph.root}->f();", "}"]
    return "\n".join(lines) + "\n"


# The scoped shape: the container binds the first half, and one di::Scope
# binds the second half, reading container keys. Every key of the scope is
# exported from it, so the container declares no Roots.
SCOPE_FACTORY = "facebook::di::ScopeFactory<Scoped()>"


def _emit_scoped(graph: Graph, variant: Variant, role: Role) -> str:
    if graph.storage == Storage.INLINE:
        raise NotImplementedError("scoped is a shared-storage shape")
    if role != Role.OWNER:
        raise NotImplementedError("scoped has an owner role only")
    if variant == Variant.HAND:
        return _emit_scoped_hand(graph)
    if variant != Variant.ENGINE:
        raise NotImplementedError(f"{variant} has no scoped variant")
    order = list(graph.nodes)
    random.Random(len(order)).shuffle(order)
    scope = [_engine_bind(graph, n) for n in order if n.scoped]
    parent = [_engine_bind(graph, n) for n in order if not n.scoped]
    root = graph.nodes[graph.root].iface
    lines = [
        f"#include <{ENGINE_HEADER}>",
        f"#include <{ENGINE_IMPL_HEADER}>",
        "#include <di/Scope.h>",
        *_includes(graph),
        _declarations(graph, complete_impls=True),
        "namespace di = facebook::di;",
        _module("Scoped", scope),
        _module("Mod", [*parent, "di::Scope<Scoped>", "di::SyncOnly"]),
        f"template class {CONTAINER};",
        f"int main() {{ {CONTAINER} c; c.build(); "
        f"auto s = c.get<{SCOPE_FACTORY}>().enter(); "
        f"return s.get<{root}>().f(); }}",
    ]
    return "\n".join(lines) + "\n"


# The hand twin: the container's nodes one function each, as in
# _emit_hand_shared, and the scope built in one function per enter.
def _emit_scoped_hand(graph: Graph) -> str:
    parent = [n for n in graph.nodes if not n.scoped]
    scoped = [n for n in graph.nodes if n.scoped]

    def arg(d: int) -> str:
        return f"s.c{d}" if graph.nodes[d].scoped else f"s.g.c{d}"

    lines = [
        *_includes(graph),
        _declarations(graph, complete_impls=True),
        "struct Graph {",
        *[f"  std::shared_ptr<{n.impl}> c{n.index};" for n in parent],
        "};",
        "struct Scope {",
        "  Graph& g;",
        *[f"  std::shared_ptr<{n.impl}> c{n.index};" for n in scoped],
        "};",
        *[
            f"[[gnu::noinline]] static void build{n.index}(Graph& g) "
            f"{{ g.c{n.index} = std::make_shared<{n.impl}>({_hand_args(graph, n, 'g.')}); }}"
            for n in parent
        ],
        "[[gnu::noinline]] static void enter(Scope& s) {",
        *[
            f"  s.c{n.index} = std::make_shared<{n.impl}>("
            + ", ".join(arg(d) for d in n.deps)
            + ");"
            for n in scoped
        ],
        "}",
        "int main() {",
        "  Graph g;",
        *[f"  build{n.index}(g);" for n in parent],
        "  Scope s{g};",
        "  enter(s);",
        f"  return s.c{graph.root}->f();",
        "}",
    ]
    return "\n".join(lines) + "\n"
