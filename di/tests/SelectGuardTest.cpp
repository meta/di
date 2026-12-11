/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <algorithm>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <di/Graph.h>
#include <di/Observer.h>
#include <di/tests/SelectModules.h>
#include <folly/coro/Cleanup.h>
#include <folly/coro/GtestHelpers.h>
#include <folly/portability/GTest.h>

namespace di = facebook::di;
namespace t = di_select_test;

namespace {

std::size_t count(const t::Log& log, const std::string& line) {
  return std::count(log.lines->begin(), log.lines->end(), line);
}

std::uint32_t nodeKeyed(const di::GraphInfo& g, std::string_view key) {
  const auto it = std::find_if(
      g.nodes.begin(), g.nodes.end(), [&](auto& n) { return n.key == key; });
  return static_cast<std::uint32_t>(it - g.nodes.begin());
}

class BuildRecorder final : public di::Observer {
 public:
  std::vector<std::string> built;

  void onBuildBegin(const di::GraphEvent&) noexcept override {}
  void onBuildEnd(
      const di::GraphEvent&,
      const folly::exception_wrapper*) noexcept override {}
  void onTeardownBegin(const di::GraphEvent&) noexcept override {}
  void onTeardownEnd(
      const di::GraphEvent&,
      const folly::exception_wrapper*) noexcept override {}
  void onNodeBuildStarted(const di::NodeEvent& e) noexcept override {
    built.emplace_back(e.key);
  }
  void onNodeBuildFinished(const di::NodeEvent&) noexcept override {}
  void onNodeBuildFailed(
      const di::NodeEvent&,
      const folly::exception_wrapper&) noexcept override {}
  void onDrainStarted(const di::NodeEvent&) noexcept override {}
  void onBackgroundDrained(const di::NodeEvent&) noexcept override {}
  void onCleanupStarted(const di::NodeEvent&) noexcept override {}
  void onCleanupFinished(const di::NodeEvent&) noexcept override {}
  void onDestroyStarted(const di::NodeEvent&) noexcept override {}
  void onDestroyed(const di::NodeEvent&) noexcept override {}
};

} // namespace

TEST(SelectGuardTest, GatedOffDependenciesAreNeverBuilt) {
  t::Log log;
  {
    di::Container<t::GatedApp> c{
        di::provide(log), di::provide(t::Flags{.fast = false})};
    c.build();
    EXPECT_FALSE(c.get<t::IFeature>().real());
    EXPECT_EQ(c.tryGet<t::IImplDep>(), nullptr);
  }
  EXPECT_EQ(count(log, "+ImplDep"), 0u);
  EXPECT_EQ(count(log, "-ImplDep"), 0u);
}

TEST(SelectGuardTest, GatedOnDependenciesAreBuilt) {
  t::Log log;
  {
    di::Container<t::GatedApp> c{
        di::provide(log), di::provide(t::Flags{.fast = true})};
    c.build();
    EXPECT_TRUE(c.get<t::IFeature>().real());
    EXPECT_NE(c.tryGet<t::IImplDep>(), nullptr);
  }
  EXPECT_EQ(count(log, "+ImplDep"), 1u);
  EXPECT_EQ(count(log, "-ImplDep"), 1u);
}

CO_TEST(SelectGuardTest, AsyncGatedOffNeverAwaited) {
  t::Log log;
  di::Container<t::AsyncGatedApp> c{
      di::provide(log), di::provide(t::Flags{.fast = false})};
  co_await c.co_build();
  EXPECT_FALSE(c.get<t::IFeature>().real());
  EXPECT_EQ(c.tryGet<t::IAsyncDep>(), nullptr);
  co_await folly::coro::co_cleanup(std::move(c));
  EXPECT_EQ(count(log, "make AsyncDep"), 0u);
  EXPECT_EQ(count(log, "cleanup AsyncDep"), 0u);
  EXPECT_EQ(count(log, "-AsyncDep"), 0u);
}

TEST(SelectGuardTest, SharedDependencyBuiltOnce) {
  t::Log log;
  {
    // Neither IFeature's first alternative nor IOther's first alternative
    // (the two readers of IShared2) is chosen.
    di::Container<t::SharedApp> c{
        di::provide(log), di::provide(t::Flags{.fast = false, .mode = 0})};
    c.build();
    EXPECT_FALSE(c.get<t::IFeature>().real());
  }
  EXPECT_EQ(count(log, "+Shared"), 1u);
  EXPECT_EQ(count(log, "-Shared"), 1u);
  EXPECT_EQ(count(log, "+Shared2"), 1u);
  EXPECT_EQ(count(log, "-Shared2"), 1u);
}

TEST(SelectGuardTest, NestedSelectSkipsInnerWhenOuterSkips) {
  t::Log log;
  di::Container<t::NestedApp> c{
      di::provide(log), di::provide(t::Flags{.fast = false})};
  c.build();
  EXPECT_FALSE(c.get<t::IFeature>().real());
  EXPECT_EQ(c.tryGet<t::IInner>(), nullptr);
  EXPECT_EQ(c.tryGet<di::SelectorOf<t::IInner>>(), nullptr);
  EXPECT_EQ(c.tryGet<t::IInnerDep>(), nullptr);
  EXPECT_EQ(count(log, "pick inner"), 0u);
  EXPECT_EQ(count(log, "+InnerDep"), 0u);
}

TEST(SelectGuardTest, SelectInsideAScope) {
  t::Log log;
  di::Container<t::ScopedApp> c{di::provide(log)};
  c.build();
  auto& factory = c.get<t::FeatureScopeFactory>();
  {
    auto off = factory.enter(t::Request{.fast = false});
    EXPECT_FALSE(off.get<t::IFeature>().real());
    EXPECT_EQ(off.tryGet<t::IImplDep>(), nullptr);
  }
  EXPECT_EQ(count(log, "+ImplDep"), 0u);
  auto on = factory.enter(t::Request{.fast = true});
  EXPECT_TRUE(on.get<t::IFeature>().real());
  EXPECT_NE(on.tryGet<t::IImplDep>(), nullptr);
}

TEST(SelectGuardTest, LazyTryGet) {
  t::Log log;
  di::LazyContainer<t::GatedApp> c{
      di::provide(log), di::provide(t::Flags{.fast = false})};
  EXPECT_EQ(c.tryGet<t::IImplDep>(), nullptr);
  EXPECT_FALSE(c.get<t::IFeature>().real());
  EXPECT_EQ(count(log, "+ImplDep"), 0u);
}

TEST(SelectGuardTest, GraphInfoListsGuards) {
  const di::GraphInfo& g = di::graphInfo<t::GatedApp>();
  const std::uint32_t dep = nodeKeyed(g, "di_select_test::IImplDep");
  const std::uint32_t selector =
      nodeKeyed(g, "di::SelectorOf<di_select_test::IFeature>");
  ASSERT_LT(dep, g.nodes.size());
  ASSERT_LT(selector, g.nodes.size());
  EXPECT_EQ(g.nodes[dep].guardSelector, selector);
  EXPECT_EQ(g.nodes[dep].guardAlternatives, 1u);
  // The guarded node's edge on its selector is marked as a guard edge.
  for (const auto& e : g.edges) {
    EXPECT_EQ(e.guard, e.consumer == dep && e.dependency == selector);
  }
  EXPECT_EQ(
      g.nodes[nodeKeyed(g, "di_select_test::IFeature")].guardSelector,
      di::kNoGuard);
}

CO_TEST(SelectGuardTest, GatedOffNodeOnItsOwnExecutor) {
  t::Log log;
  di::Container<t::OnGatedApp> c{
      di::provide(log), di::provide(t::Flags{.fast = false})};
  co_await c.co_build();
  EXPECT_FALSE(c.get<t::IFeature>().real());
  EXPECT_EQ(c.tryGet<t::IOnDep>(), nullptr);
  EXPECT_EQ(c.tryGet<t::Loop>(), nullptr);
  co_await folly::coro::co_cleanup(std::move(c));
  EXPECT_EQ(count(log, "+OnDep"), 0u);
}

CO_TEST(SelectGuardTest, SelectOnItsOwnExecutor) {
  di::Container<t::SelectOnApp> c{
      di::provide(t::Log{}), di::provide(t::Flags{.fast = true})};
  co_await c.co_build();
  EXPECT_EQ(c.get<t::IFoo>().name(), "FooA");
  co_await folly::coro::co_cleanup(std::move(c));
}

TEST(SelectGuardTest, GatedTransientKeyIsCreatedOnlyWhenChosen) {
  di::Container<t::TransientGatedApp> off{di::provide(t::Flags{.fast = false})};
  off.build();
  EXPECT_EQ(off.tryCreate<t::IToken>(), nullptr);
  di::Container<t::TransientGatedApp> on{di::provide(t::Flags{.fast = true})};
  on.build();
  EXPECT_NE(on.tryCreate<t::IToken>(), nullptr);
}

TEST(SelectGuardTest, HarnessOverModuleDeclaringMaySkip) {
  t::Log log;
  di::Container<t::GatedHarness> c{
      di::provide(log), di::provide(t::Flags{.fast = true})};
  c.build();
  EXPECT_FALSE(c.get<t::IFeature>().real());
}

CO_TEST(SelectGuardTest, ObserversSeeNoSkippedNode) {
  auto recorder = std::make_shared<BuildRecorder>();
  di::Container<t::AsyncGatedApp> c{
      di::provide(t::Log{}), di::provide(t::Flags{.fast = false})};
  co_await c.co_build({.observer = recorder});
  EXPECT_EQ(
      std::count(
          recorder->built.begin(),
          recorder->built.end(),
          "di_select_test::IAsyncDep"),
      0);
  EXPECT_EQ(
      std::count(
          recorder->built.begin(),
          recorder->built.end(),
          "di_select_test::IFeature"),
      1);
  co_await folly::coro::co_cleanup(std::move(c));
}

CO_TEST(SelectGuardTest, LazyCoTryGet) {
  di::LazyContainer<t::AsyncGatedApp> c{
      di::provide(t::Log{}), di::provide(t::Flags{.fast = false})};
  EXPECT_EQ(co_await c.co_tryGet<t::IAsyncDep>(), nullptr);
  co_await folly::coro::co_cleanup(std::move(c));
}

TEST(SelectGuardTest, AbsentKeyBehindAGateNeedsNoDeclaration) {
  di::Container<t::AbsentGatedApp> c{di::provide(t::Flags{.fast = true})};
  c.build();
  EXPECT_TRUE(c.get<t::IFeature>().real());
}
