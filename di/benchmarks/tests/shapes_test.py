# Copyright (c) Meta Platforms, Inc. and affiliates.
#
# This source code is licensed under the MIT license found in the
# LICENSE file in the root directory of this source tree.

import unittest

from common.di.benchmarks.gen.shapes import make_graph, Shape, Storage


class ShapesTest(unittest.TestCase):
    def test_chain_is_linear(self) -> None:
        g = make_graph(Shape.CHAIN, 100, Storage.SHARED)
        self.assertEqual(g.nodes[0].deps, ())
        for k in range(1, 100):
            self.assertEqual(g.nodes[k].deps, (k - 1,))

    def test_fanin_bounds(self) -> None:
        for shape, fanin in ((Shape.FANIN4, 4), (Shape.FANIN16, 16)):
            g = make_graph(shape, 500, Storage.SHARED)
            for node in g.nodes:
                self.assertLessEqual(len(node.deps), fanin)
                self.assertTrue(all(d < node.index for d in node.deps))
            self.assertTrue(any(len(n.deps) == fanin for n in g.nodes))

    def test_fanout(self) -> None:
        g = make_graph(Shape.FANOUT, 500, Storage.SHARED)
        self.assertEqual(g.nodes[0].deps, ())
        self.assertTrue(all(n.deps == (0,) for n in g.nodes[1:]))

    def test_deterministic(self) -> None:
        self.assertEqual(
            make_graph(Shape.FANIN4, 300, Storage.SHARED),
            make_graph(Shape.FANIN4, 300, Storage.SHARED),
        )
        self.assertNotEqual(
            make_graph(Shape.FANIN4, 300, Storage.SHARED, seed=1),
            make_graph(Shape.FANIN4, 300, Storage.SHARED, seed=2),
        )

    def test_names_unique(self) -> None:
        for shape in Shape:
            g = make_graph(shape, 1000, Storage.SHARED)
            keys = [(n.iface, n.name) for n in g.nodes]
            impls = [n.impl for n in g.nodes if n.shares is None]
            self.assertEqual(len(set(keys)), len(keys), shape)
            self.assertEqual(len(set(impls)), len(impls), shape)

    def test_longnames_length(self) -> None:
        g = make_graph(Shape.LONGNAMES, 200, Storage.SHARED)
        for node in g.nodes:
            self.assertGreaterEqual(len(node.iface), 200)
            self.assertIn("::", node.iface)
            self.assertIn("<", node.iface)

    def test_deps57(self) -> None:
        g = make_graph(Shape.DEPS57, 58, Storage.SHARED)
        self.assertEqual(len(g.nodes[g.root].deps), 57)
        leaves = [n for n in g.nodes if n.index != g.root]
        self.assertTrue(all(n.deps == () for n in leaves))

    def test_scoped_puts_the_second_half_in_a_scope(self) -> None:
        g = make_graph(Shape.SCOPED, 200, Storage.SHARED)
        for n in g.nodes:
            self.assertEqual(n.scoped, n.index >= 100)
            if not n.scoped:
                self.assertTrue(all(not g.nodes[d].scoped for d in n.deps))
        self.assertTrue(g.nodes[g.root].scoped)
        self.assertTrue(
            any(not g.nodes[d].scoped for n in g.nodes if n.scoped for d in n.deps)
        )

    def test_merged_pairs_share_an_impl(self) -> None:
        g = make_graph(Shape.MERGED, 200, Storage.SHARED)
        for n in g.nodes:
            if n.index % 2 == 1:
                self.assertEqual(n.shares, n.index - 1)
                self.assertEqual(n.impl, g.nodes[n.index - 1].impl)
                self.assertEqual(n.deps, g.nodes[n.index - 1].deps)
            else:
                self.assertIsNone(n.shares)

    def test_messaging_is_the_exit_workload(self) -> None:
        g = make_graph(Shape.MESSAGING, 225, Storage.SHARED)
        self.assertEqual(len(g.nodes), 225)
        root = g.nodes[g.root]
        self.assertEqual(len(root.deps), 57)
        self.assertEqual(len(set(root.deps)), 57)
        others = [n for n in g.nodes if n.index != g.root]
        self.assertTrue(all(len(n.deps) <= 4 for n in others))
        self.assertTrue(all(d < n.index for n in g.nodes for d in n.deps))

    def test_select_and_multibind(self) -> None:
        g = make_graph(Shape.SELECT, 1000, Storage.SHARED)
        gated = sum(1 for n in g.nodes if n.select_group is not None)
        self.assertLessEqual(abs(gated - 200), 10)

        # Each gated node has a dependency nothing else consumes, so the
        # guard pass has nodes to skip.
        exclusive = [n for n in g.nodes if n.gated_by is not None]
        self.assertLessEqual(abs(len(exclusive) - 200), 10)
        for n in exclusive:
            consumers = [c for c in g.nodes if n.index in c.deps]
            self.assertEqual(len(consumers), 1)
            self.assertEqual(consumers[0].select_group, n.gated_by)
            self.assertNotEqual(n.index, g.root)

        m = make_graph(Shape.MULTIBIND, 1000, Storage.SHARED)
        targets = {n.contributes_to for n in m.nodes if n.contributes_to is not None}
        self.assertTrue(targets)
        for t in targets:
            consumers = [n for n in m.nodes if t in n.deps]
            self.assertGreaterEqual(len(consumers), 2)

    def test_units(self) -> None:
        g = make_graph(Shape.UNITS, 200, Storage.SHARED)
        self.assertEqual(len(g.units), 4)
        self.assertTrue(all(len(u) == 50 for u in g.units))
        unit_of = {i: k for k, u in enumerate(g.units) for i in u}
        exports = {i for e in g.exports for i in e}
        for k, unit in enumerate(g.units):
            self.assertIn(unit[-1], g.exports[k])
        for c in g.nodes:
            for d in c.deps:
                if c.index in unit_of and unit_of[c.index] != unit_of.get(d):
                    # A unit consumes only the previous unit's last export.
                    self.assertEqual(d, g.units[unit_of[c.index] - 1][-1])
                if c.index not in unit_of and d in unit_of:
                    self.assertIn(d, exports)
        consumed = {
            d
            for c in g.nodes
            for d in c.deps
            if d in unit_of and unit_of.get(c.index) != unit_of[d]
        }
        self.assertLessEqual(consumed, exports)

    def test_units_at_scale_export_many_keys(self) -> None:
        g = make_graph(Shape.UNITS, 5000, Storage.SHARED)
        self.assertEqual(len(g.units), 10)
        self.assertTrue(all(len(e) == 10 for e in g.exports))
        root_side = [n for n in g.nodes if n.unit is None]
        # Its own 500 bindings, one consumer per unit, and the root.
        self.assertEqual(len(root_side), 500 + 10 + 1)

    def test_async_fraction(self) -> None:
        g = make_graph(Shape.ASYNC, 1000, Storage.SHARED)
        self.assertLessEqual(abs(sum(n.is_async for n in g.nodes) - 500), 10)
        g10 = make_graph(Shape.ASYNC, 1000, Storage.SHARED, async_fraction=0.1)
        self.assertLessEqual(abs(sum(n.is_async for n in g10.nodes) - 100), 10)

    def test_named_shares_interfaces(self) -> None:
        g = make_graph(Shape.NAMED, 400, Storage.SHARED)
        self.assertTrue(all(n.name is not None for n in g.nodes))
        self.assertLess(len({n.iface for n in g.nodes}), 400)

    def test_inject_cycle_adds_back_edge(self) -> None:
        g = make_graph(Shape.CHAIN, 100, Storage.SHARED, inject_cycle=True)
        self.assertIn(99, g.nodes[0].deps)
        self.assertEqual(make_graph(Shape.CHAIN, 100, Storage.SHARED).nodes[0].deps, ())

    def test_rejects_bad_n(self) -> None:
        with self.assertRaisesRegex(ValueError, "n must be >= 1"):
            make_graph(Shape.CHAIN, 0, Storage.SHARED)
