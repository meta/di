/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <algorithm>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <di/Bind.h>
#include <di/Graph.h>
#include <di/Module.h>
#include <di/detail/TypeName.h>
#include <folly/Executor.h>
#include <folly/coro/Cleanup.h>
#include <folly/coro/Task.h>
#include <folly/portability/GTest.h>

namespace di = facebook::di;

namespace di_graph_test {
template <int K>
struct I {
  virtual ~I() = default;
};
template <int K>
struct Leaf : I<K> {};
template <int K, int D>
struct Dep : I<K> {
  explicit Dep(I<D>&) {}
};
template <int K, int D1, int D2>
struct Dep2 : I<K> {
  Dep2(I<D1>&, I<D2>&) {}
};
template <int K>
using LeafBind = di::Bind<I<K>, Leaf<K>, di::Ctor<>>;
template <int K, int D>
using DepBind = di::Bind<I<K>, Dep<K, D>, di::Ctor<I<D>&>>;

// Declared out of order: the build order is computed, not declared.
struct Chain
    : di::Module<DepBind<2, 1>, LeafBind<0>, DepBind<1, 0>, di::SyncOnly> {};
// 0 <- {1, 2} <- 3
struct Diamond : di::Module<
                     LeafBind<0>,
                     DepBind<1, 0>,
                     DepBind<2, 0>,
                     di::Bind<I<3>, Dep2<3, 1, 2>, di::Ctor<I<1>&, I<2>&>>> {};

struct IClock {
  virtual ~IClock() = default;
};
struct Clock : IClock {};
struct IConn {
  virtual ~IConn() = default;
};
// Opts into awaited teardown through folly's co_cleanup CPO.
struct Conn : IConn {
  friend folly::coro::movable_task<void> tag_invoke(
      folly::coro::co_cleanup_fn,
      Conn&&) {
    co_return;
  }
};
struct ICache {
  virtual ~ICache() = default;
};
struct Cache : ICache {
  explicit Cache(IConn&) {}
};
inline folly::coro::movable_task<std::unique_ptr<Cache>> makeCache(
    IConn& conn) {
  co_return std::make_unique<Cache>(conn);
}
struct AsyncModule : di::Module<
                         di::Bind<IClock, Clock, di::Ctor<>>,
                         di::Bind<IConn, Conn, di::Ctor<>>,
                         di::Bind<ICache, Cache, di::CoFn<&makeCache>>> {};
struct Port {
  int value = 0;
};
struct NamedPort : di::Module<di::Instance<di::Named<Port, "port">>> {};
struct Both : I<0>, I<1> {};
struct Aliased : di::Module<
                     di::Bind<I<0>, Both, di::Ctor<>>,
                     di::Alias<I<1>, I<0>>,
                     di::Instance<Port>> {};
// A listener placed on the loop it also asks for: two graph edges to one node.
struct Loop : folly::Executor {
  void add(folly::Func) override {}
};
struct Listener {
  explicit Listener(Loop&) {}
};
struct OnModule
    : di::Module<
          di::Bind<Loop, Loop, di::Ctor<>>,
          di::Bind<Listener, Listener, di::Ctor<Loop&>, di::On<Loop>>> {};
// Two requests of one key.
struct Pair {
  Pair(I<0>&, std::shared_ptr<I<0>>) {}
};
struct PairModule
    : di::Module<
          LeafBind<0>,
          di::Bind<Pair, Pair, di::Ctor<I<0>&, std::shared_ptr<I<0>>>>> {};
// A runtime choice between two paths.
struct Flags {
  bool fast = true;
};
inline bool pickFast(const Flags& flags) {
  return flags.fast;
}
struct IPath {
  virtual ~IPath() = default;
};
struct FastPath : IPath {};
struct SlowPath : IPath {};
struct SelectModule : di::Module<
                          di::Instance<Flags>,
                          di::Bind<
                              IPath,
                              di::Select<
                                  &pickFast,
                                  di::Alt<FastPath, di::Ctor<>>,
                                  di::Alt<SlowPath, di::Ctor<>>>>> {};
} // namespace di_graph_test

namespace t = di_graph_test;

static_assert(di::nodeCount<t::Chain>() == 3);
static_assert(di::buildsBefore<t::Chain, t::I<0>, t::I<2>>());
static_assert(di::buildsBefore<t::Chain, t::I<1>, t::I<2>>());
static_assert(!di::buildsBefore<t::Chain, t::I<2>, t::I<0>>());
static_assert(di::reaches<t::Diamond, t::I<3>, t::I<0>>());
static_assert(di::reaches<t::Diamond, t::I<1>, t::I<0>>());
static_assert(!di::reaches<t::Diamond, t::I<1>, t::I<2>>());
static_assert(!di::reaches<t::Diamond, t::I<0>, t::I<3>>());
static_assert(di::buildOrder<t::Chain>()[0] == di::detail::typeName<t::I<0>>());
static_assert(di::buildOrder<t::Chain>()[2] == di::detail::typeName<t::I<2>>());
static_assert(!di::isAsync<t::Chain, t::I<1>>());

TEST(GraphTest, QueriesAreConstantExpressions) {
  constexpr bool before = di::buildsBefore<t::Diamond, t::I<1>, t::I<3>>();
  constexpr auto order = di::buildOrder<t::Diamond>();
  EXPECT_TRUE(before);
  EXPECT_EQ(order.size(), 4u);
  EXPECT_EQ(order[0], di::detail::typeName<t::I<0>>());
}

static_assert(di::isAsync<t::AsyncModule, t::ICache>());
static_assert(di::isAsync<t::AsyncModule, t::IConn>());
static_assert(!di::isAsync<t::AsyncModule, t::IClock>());
static_assert(di::isAsyncModule<t::AsyncModule>());
static_assert(!di::isAsyncModule<t::Diamond>());
static_assert(di::maxBuildDepth<t::Diamond>() == 2);
static_assert(di::maxBuildDepth<t::AsyncModule>() == 1);

static_assert(
    di::buildOrder<t::NamedPort>()[0] ==
    "di::Named<di_graph_test::Port, \"port\">");

namespace {

std::string name(const auto& info, std::uint32_t n) {
  return std::string(info.nodes[n].key);
}

} // namespace

TEST(GraphTest, GraphInfoListsNodesEdgesAndOrder) {
  const di::GraphInfo& info = di::graphInfo<t::Diamond>();
  EXPECT_EQ(info.module, di::detail::typeName<t::Diamond>());
  std::set<std::string> keys;
  for (const auto& node : info.nodes) {
    if (node.kind != di::NodeKind::Inert) {
      keys.insert(std::string(node.key));
    }
  }
  const std::set<std::string> expected{
      "di_graph_test::I<0>",
      "di_graph_test::I<1>",
      "di_graph_test::I<2>",
      "di_graph_test::I<3>"};
  EXPECT_EQ(keys, expected);
  std::set<std::pair<std::string, std::string>> edges;
  for (const auto& edge : info.edges) {
    edges.emplace(name(info, edge.consumer), name(info, edge.dependency));
  }
  const std::set<std::pair<std::string, std::string>> expectedEdges{
      {"di_graph_test::I<1>", "di_graph_test::I<0>"},
      {"di_graph_test::I<2>", "di_graph_test::I<0>"},
      {"di_graph_test::I<3>", "di_graph_test::I<1>"},
      {"di_graph_test::I<3>", "di_graph_test::I<2>"}};
  EXPECT_EQ(edges, expectedEdges);
  for (const auto& edge : info.edges) {
    const auto at = [&](std::uint32_t n) {
      return std::find(info.order.begin(), info.order.end(), n) -
          info.order.begin();
    };
    EXPECT_LT(at(edge.dependency), at(edge.consumer));
  }
  for (const auto& node : info.nodes) {
    if (node.key == "di_graph_test::I<3>") {
      EXPECT_EQ(node.impl, (di::detail::typeName<t::Dep2<3, 1, 2>>()));
      EXPECT_EQ(node.level, 2u);
    }
  }
}

TEST(GraphTest, GraphInfoMarksAliases) {
  const di::GraphInfo& info = di::graphInfo<t::Aliased>();
  std::uint32_t owner = 0;
  std::uint32_t alias = 0;
  for (std::uint32_t n = 0; n < info.nodes.size(); ++n) {
    if (info.nodes[n].key == "di_graph_test::I<0>") {
      owner = n;
    }
    if (info.nodes[n].key == "di_graph_test::I<1>") {
      alias = n;
    }
  }
  EXPECT_EQ(info.nodes[alias].kind, di::NodeKind::Alias);
  EXPECT_EQ(info.nodes[alias].owner, owner);
  EXPECT_EQ(info.nodes[owner].kind, di::NodeKind::Binding);
  EXPECT_EQ(info.nodes[owner].owner, owner);
}

static_assert([] {
  int count = 0;
  di::forEachBinding<t::Aliased>([&](auto) { ++count; });
  return count;
}() == 3);

TEST(GraphTest, ForEachBindingVisitsEveryEntry) {
  std::vector<std::string> keys;
  di::forEachBinding<t::Aliased>([&](auto entry) {
    using Entry = typename decltype(entry)::type;
    keys.emplace_back(di::detail::typeName<typename Entry::key>());
  });
  const std::vector<std::string> expected{
      "di_graph_test::I<0>", "di_graph_test::I<1>", "di_graph_test::Port"};
  EXPECT_EQ(keys, expected);
}

namespace {

std::vector<std::pair<std::string, std::string>> edgeNames(
    const di::GraphInfo& info) {
  std::vector<std::pair<std::string, std::string>> edges;
  for (const auto& edge : info.edges) {
    edges.emplace_back(name(info, edge.consumer), name(info, edge.dependency));
  }
  return edges;
}

} // namespace

TEST(GraphTest, OnPlusRequestIsOneEdge) {
  const di::GraphInfo& info = di::graphInfo<t::OnModule>();
  const std::vector<std::pair<std::string, std::string>> expected{
      {"di_graph_test::Listener", "di_graph_test::Loop"}};
  EXPECT_EQ(edgeNames(info), expected);
}

TEST(GraphTest, TwoRequestsOfOneKeyAreOneEdge) {
  const di::GraphInfo& info = di::graphInfo<t::PairModule>();
  const std::vector<std::pair<std::string, std::string>> expected{
      {"di_graph_test::Pair", "di_graph_test::I<0>"}};
  EXPECT_EQ(edgeNames(info), expected);
}

TEST(GraphTest, SelectorImplIsItsKey) {
  const di::GraphInfo& info = di::graphInfo<t::SelectModule>();
  const auto selector =
      std::find_if(info.nodes.begin(), info.nodes.end(), [](const auto& node) {
        return node.key.starts_with("di::SelectorOf");
      });
  ASSERT_NE(selector, info.nodes.end());
  EXPECT_EQ(selector->impl, selector->key);
}
