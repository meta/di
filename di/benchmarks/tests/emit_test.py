# Copyright (c) Meta Platforms, Inc. and affiliates.
#
# This source code is licensed under the MIT license found in the
# LICENSE file in the root directory of this source tree.

import re
import unittest

from common.di.benchmarks.gen.emit import emit, Role, Variant
from common.di.benchmarks.gen.shapes import make_graph, Shape, Storage


class EmitTest(unittest.TestCase):
    def test_hand_constructs_in_topological_order(self) -> None:
        g = make_graph(Shape.FANIN4, 200, Storage.SHARED)
        main = emit(g, Variant.HAND).split("int main()", 1)[1]
        for node in g.nodes:
            at = main.find(f"build{node.index}(g);")
            self.assertGreaterEqual(at, 0)
            for d in node.deps:
                self.assertLess(main.find(f"build{d}(g);"), at)

    def test_hand_shared_builds_each_node_in_its_own_function(self) -> None:
        tu = emit(make_graph(Shape.FANIN4, 200, Storage.SHARED), Variant.HAND)
        self.assertEqual(
            len(re.findall(r"^\[\[gnu::noinline\]\] static void build\d+\(", tu, re.M)),
            200,
        )
        self.assertNotIn("make_shared", tu.split("int main()", 1)[1])

    def test_engine_emits_one_bind_per_node(self) -> None:
        tu = emit(make_graph(Shape.FANIN4, 300, Storage.SHARED), Variant.ENGINE)
        self.assertEqual(tu.count("di::Bind<"), 300)
        self.assertIn("#include <di/ContainerImpl.h>", tu)
        self.assertEqual(
            len(re.findall(r"^template class facebook::di::Container<Mod>;", tu, re.M)),
            1,
        )

    def test_scoped_engine_declares_the_scope_in_the_parent(self) -> None:
        tu = emit(make_graph(Shape.SCOPED, 300, Storage.SHARED), Variant.ENGINE)
        scope = tu.split("struct Scoped : di::Module<", 1)[1].split("> {};", 1)[0]
        self.assertEqual(scope.count("di::Bind<"), 150)
        self.assertEqual(tu.count("di::Bind<"), 300)
        self.assertIn("di::Scope<Scoped>", tu)
        self.assertIn("c.get<facebook::di::ScopeFactory<Scoped()>>().enter()", tu)
        self.assertEqual(
            len(re.findall(r"^template class facebook::di::Container<Mod>;", tu, re.M)),
            1,
        )

    def test_scoped_hand_builds_the_scope_in_one_enter(self) -> None:
        g = make_graph(Shape.SCOPED, 300, Storage.SHARED)
        tu = emit(g, Variant.HAND)
        enter = tu.split("static void enter(", 1)[1].split("\n}", 1)[0]
        for n in g.nodes:
            if n.scoped:
                self.assertIn(f"s.c{n.index} = std::make_shared<", enter)
        self.assertEqual(
            len(re.findall(r"^\[\[gnu::noinline\]\] static void build\d+\(", tu, re.M)),
            150,
        )

    def test_scoped_needs_shared_storage(self) -> None:
        g = make_graph(Shape.SCOPED, 100, Storage.INLINE)
        for variant in (Variant.HAND, Variant.ENGINE):
            with self.assertRaises(NotImplementedError):
                emit(g, variant)

    def test_engine_tu_has_no_binary_fold(self) -> None:
        tu = emit(make_graph(Shape.FANIN4, 3000, Storage.SHARED), Variant.ENGINE)
        fold = re.compile(r"\.\.\.\s*\+|\+\s*\.\.\.")
        self.assertIsNone(fold.search(tu))

    def test_holder_has_extern_template_and_no_definition(self) -> None:
        tu = emit(
            make_graph(Shape.HOLDER, 100, Storage.SHARED), Variant.ENGINE, Role.HOLDER
        )
        self.assertIn("extern template class facebook::di::Container<Mod>;", tu)
        self.assertIsNone(
            re.search(r"^template class facebook::di::Container<Mod>;", tu, re.M)
        )
        self.assertIn("#include <di/Container.h>", tu)
        self.assertNotIn("ContainerImpl.h", tu)

    def test_baseline_matches_holder_minus_di_calls(self) -> None:
        g = make_graph(Shape.HOLDER, 100, Storage.SHARED)
        holder = emit(g, Variant.ENGINE, Role.HOLDER)
        baseline = emit(g, Variant.ENGINE, Role.BASELINE)
        stripped = "\n".join(line for line in holder.splitlines() if "get<" not in line)
        self.assertEqual(stripped.strip(), baseline.strip())

    def test_lazy_instantiates_lazy_container_and_gets_the_root(self) -> None:
        g = make_graph(Shape.CHAIN, 3, Storage.SHARED)
        root = g.nodes[g.root].iface
        tu = emit(g, Variant.LAZY)
        self.assertIn("#include <di/LazyContainerImpl.h>", tu)
        self.assertEqual(
            len(
                re.findall(
                    r"^template class facebook::di::LazyContainer<Mod>;", tu, re.M
                )
            ),
            1,
        )
        self.assertIsNone(
            re.search(r"^template class facebook::di::Container<Mod>;", tu, re.M)
        )
        self.assertIn(f"c.get<{root}>()", tu)

    def test_lazy_async_awaits_co_get_and_tears_down(self) -> None:
        g = make_graph(Shape.ASYNC, 20, Storage.SHARED, async_fraction=0.5)
        root = g.nodes[g.root].iface
        tu = emit(g, Variant.LAZY)
        self.assertIn(f"co_await c.co_get<{root}>()", tu)
        self.assertIn("folly::coro::co_cleanup(std::move(c))", tu)

    def test_lazy_has_owner_role_only(self) -> None:
        with self.assertRaises(NotImplementedError):
            emit(
                make_graph(Shape.HOLDER, 10, Storage.SHARED), Variant.LAZY, Role.HOLDER
            )

    def test_boostdi_uses_shared_config(self) -> None:
        tu = emit(make_graph(Shape.FANIN4, 50, Storage.SHARED), Variant.BOOSTDI)
        self.assertIn("make_injector<boost::di::extension::shared_config>", tu)

    def test_testbase_owner_has_mockfor_and_instantiation(self) -> None:
        tu = emit(make_graph(Shape.TESTBASE, 20, Storage.SHARED), Variant.ENGINE)
        self.assertIn("#include <di/testing/TestContainerImpl.h>", tu)
        self.assertIn("template <> struct facebook::di::testing::MockFor<I0>", tu)
        self.assertEqual(
            tu.count("template class facebook::di::testing::TestContainer<Base>;"),
            1,
        )
        self.assertEqual(tu.count("MOCK_METHOD("), 3 * 20)

    def test_testbase_real_keys_are_odd_and_the_root(self) -> None:
        tu = emit(make_graph(Shape.TESTBASE, 20, Storage.SHARED), Variant.ENGINE)
        match = re.search(r"facebook::di::testing::Real<([^>]*)>", tu)
        assert match is not None
        real = match.group(1)
        self.assertEqual(
            [k.strip() for k in real.split(",")],
            [f"I{k}" for k in (3, 5, 7, 9, 11, 13, 15, 17, 19)],
        )

    def test_testtu_overrides_five_keys_with_one_perkey(self) -> None:
        g = make_graph(Shape.TESTBASE, 20, Storage.SHARED)
        tu = emit(g, Variant.ENGINE, Role.TEST)
        overrides = [line for line in tu.splitlines() if "c.override<" in line]
        self.assertEqual(len(overrides), 5)
        self.assertEqual(sum("facebook::di::PerKey" in o for o in overrides), 1)
        self.assertIn(
            "extern template class facebook::di::testing::TestContainer<Base>;", tu
        )
        self.assertNotIn("TestContainerImpl", tu)

    def test_testtu_baseline_matches_test_minus_container_use(self) -> None:
        g = make_graph(Shape.TESTBASE, 20, Storage.SHARED)
        test = emit(g, Variant.ENGINE, Role.TEST)
        baseline = emit(g, Variant.ENGINE, Role.BASELINE)
        self.assertEqual(test.split("int use(", 1)[0], baseline.split("int use(", 1)[0])
        self.assertNotIn("TestContainer<Base> c", baseline)

    def test_testbase_hand_builds_a_real_object_and_a_mock_per_key(self) -> None:
        tu = emit(make_graph(Shape.TESTBASE, 20, Storage.SHARED), Variant.HAND)
        self.assertEqual(tu.count("std::make_unique<testing::NiceMock<Mock"), 20)
        self.assertEqual(
            len(re.findall(r"std::make_shared<C\d+>", tu)), 19
        )  # node 1 shares node 0's object

    def test_probe_binds_with_probe_modifier(self) -> None:
        g = make_graph(Shape.PROBE, 100, Storage.SHARED)
        tu = emit(g, Variant.ENGINE)
        self.assertIn("#include <di/experimental/Probe.h>", tu)
        self.assertEqual(tu.count("di::Probe>"), len(g.nodes))
        self.assertNotIn("di::Ctor<", tu)

    def test_probe_hand_twin_matches_fanin4(self) -> None:
        probe = emit(make_graph(Shape.PROBE, 100, Storage.SHARED), Variant.HAND)
        fanin4 = emit(make_graph(Shape.FANIN4, 100, Storage.SHARED), Variant.HAND)
        self.assertEqual(probe, fanin4)

    def test_unsupported_engine_shape(self) -> None:
        with self.assertRaisesRegex(NotImplementedError, "Phase 5"):
            emit(make_graph(Shape.MULTIBIND, 10, Storage.SHARED), Variant.ENGINE)

    def test_select_engine_binds_gated_nodes_through_select(self) -> None:
        g = make_graph(Shape.SELECT, 200, Storage.SHARED)
        tu = emit(g, Variant.ENGINE)
        gated = [n for n in g.nodes if n.select_group is not None]
        self.assertGreater(len(gated), 0)
        self.assertEqual(tu.count("di::Select<"), len(gated))
        for n in gated:
            self.assertIn(f"struct Null{n.index} final : {n.iface}", tu)
        self.assertNotIn("di::MaySkip", tu)

    def test_select_hand_builds_gated_nodes_conditionally(self) -> None:
        g = make_graph(Shape.SELECT, 200, Storage.SHARED)
        tu = emit(g, Variant.HAND)
        for n in g.nodes:
            if n.select_group is None:
                continue
            self.assertIn(f"std::shared_ptr<{n.iface}> c{n.index};", tu)
            self.assertIn(f"std::make_shared<Null{n.index}>()", tu)
            self.assertIn(f"pick{n.select_group}() ?", tu)

    def test_select_hand_builds_exclusive_dependencies_conditionally(self) -> None:
        g = make_graph(Shape.SELECT, 200, Storage.SHARED)
        tu = emit(g, Variant.HAND)
        exclusive = [n for n in g.nodes if n.gated_by is not None]
        self.assertGreater(len(exclusive), 0)
        for n in exclusive:
            self.assertIn(
                f"{{ if (pick{n.gated_by}()) {{ g.c{n.index} = std::make_shared<{n.impl}>(",
                tu,
            )

    def test_units_root_tu_has_no_impls(self) -> None:
        g = make_graph(Shape.UNITS, 200, Storage.SHARED)
        tu = emit(g, Variant.ENGINE, Role.OWNER)
        self.assertEqual(tu.count("di::Export<"), sum(len(e) for e in g.exports))
        self.assertEqual(tu.count("extern template class facebook::di::Unit<"), 4)
        for unit in g.units:
            for i in unit:
                self.assertNotIn(f"struct {g.nodes[i].impl} final", tu)
        self.assertIn("template class facebook::di::Container<Mod>;", tu)

    def test_units_unit_tu_instantiates_unit(self) -> None:
        g = make_graph(Shape.UNITS, 200, Storage.SHARED)
        tu = emit(g, Variant.ENGINE, Role.UNIT)
        self.assertIn("#include <di/UnitImpl.h>", tu)
        self.assertIn("template class facebook::di::Unit<Unit1>;", tu)
        for i in g.units[1]:
            self.assertIn(f"struct {g.nodes[i].impl} final", tu)
        self.assertNotIn("facebook::di::Container<", tu)

    def test_engine_async_binds_cofn_per_async_node(self) -> None:
        g = make_graph(Shape.ASYNC, 200, Storage.SHARED, async_fraction=0.5)
        async_nodes = sum(n.is_async for n in g.nodes)
        tu = emit(g, Variant.ENGINE)
        self.assertEqual(tu.count("di::CoFn<&make"), async_nodes)
        self.assertEqual(tu.count("di::Bind<"), 200)
        self.assertIn("c.co_build()", tu)
        self.assertNotIn("di::SyncOnly", tu)

    def test_hand_async_awaits_each_async_factory(self) -> None:
        g = make_graph(Shape.ASYNC, 200, Storage.SHARED, async_fraction=0.1)
        async_nodes = sum(n.is_async for n in g.nodes)
        tu = emit(g, Variant.HAND)
        self.assertEqual(tu.count("co_await make"), async_nodes)
        self.assertIn("folly::coro::blockingWait(", tu)

    def test_hand_async_builds_in_topological_order(self) -> None:
        g = make_graph(Shape.ASYNC, 200, Storage.SHARED)
        body = emit(g, Variant.HAND).split("buildAll(Graph& g)", 1)[1]
        for node in g.nodes:
            at = body.find(f"build{node.index}(g);")
            self.assertGreaterEqual(at, 0)
            for d in node.deps:
                self.assertLess(body.find(f"build{d}(g);"), at)

    def test_async_needs_shared_storage(self) -> None:
        with self.assertRaises(NotImplementedError):
            emit(make_graph(Shape.ASYNC, 10, Storage.INLINE), Variant.ENGINE)
        with self.assertRaises(NotImplementedError):
            emit(make_graph(Shape.ASYNC, 10, Storage.SHARED), Variant.BOOSTDI)

    def test_inline_storage_uses_references(self) -> None:
        tu = emit(make_graph(Shape.CHAIN, 50, Storage.INLINE), Variant.ENGINE)
        self.assertNotIn("std::shared_ptr", tu)
        self.assertIn("explicit C7(I6&)", tu)

    def test_merged_binds_two_keys_per_impl(self) -> None:
        g = make_graph(Shape.MERGED, 200, Storage.SHARED)
        engine = emit(g, Variant.ENGINE)
        self.assertEqual(engine.count("di::Bind<"), 200)
        self.assertEqual(engine.count("di::Bind<I1, C0,"), 1)
        self.assertIn("struct C0 final : I0, I1 {", engine)
        hand = emit(g, Variant.HAND)
        self.assertEqual(hand.count("std::make_shared<"), 100)
        self.assertIn("g.c1 = g.c0;", hand)

    def test_messaging_root_has_57_not_null_fields(self) -> None:
        g = make_graph(Shape.MESSAGING, 225, Storage.SHARED)
        engine = emit(g, Variant.ENGINE)
        self.assertEqual(engine.count("di::Bind<"), 225)
        m = re.search(r"struct RootDeps \{(.*?)\};", engine, re.S)
        self.assertIsNotNone(m)
        self.assertEqual(m.group(1).count("folly::not_null_shared_ptr<"), 57)
        hand = emit(g, Variant.HAND)
        self.assertEqual(hand.count("folly::not_null_shared_ptr<"), 2 * 57)

    def test_deps57_aggregate(self) -> None:
        g = make_graph(Shape.DEPS57, 300, Storage.SHARED)
        for variant in (Variant.HAND, Variant.ENGINE):
            tu = emit(g, variant)
            m = re.search(r"struct RootDeps \{(.*?)\};", tu, re.S)
            self.assertIsNotNone(m)
            self.assertEqual(m.group(1).count(";"), 57)
        engine = emit(g, Variant.ENGINE)
        self.assertIn("using Deps = RootDeps;", engine)
        root = g.nodes[g.root]
        self.assertIn(f"di::Bind<{root.iface}, {root.impl}>", engine)
