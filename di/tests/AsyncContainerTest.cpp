/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

#include <di/Errors.h>
#include <di/tests/AsyncTestModules.h>
#include <folly/CancellationToken.h>
#include <folly/Executor.h>
#include <folly/coro/Baton.h>
#include <folly/coro/BlockingWait.h>
#include <folly/coro/Cleanup.h>
#include <folly/coro/Collect.h>
#include <folly/coro/CurrentExecutor.h>
#include <folly/coro/GtestHelpers.h>
#include <folly/coro/ScopeExit.h>
#include <folly/coro/Sleep.h>
#include <folly/coro/Task.h>
#include <folly/coro/WithCancellation.h>
#include <folly/coro/safe/AsyncClosure.h>
#include <folly/coro/safe/BindCaptures.h>
#include <folly/coro/safe/NowTask.h>
#include <folly/executors/CPUThreadPoolExecutor.h>
#include <folly/futures/Future.h>
#include <folly/portability/GMock.h>
#include <folly/portability/GTest.h>

namespace t = di_async_test;
namespace di = facebook::di;

namespace {

std::size_t count(const std::vector<std::string>& log, const std::string& e) {
  return static_cast<std::size_t>(std::count(log.begin(), log.end(), e));
}

std::size_t at(const std::vector<std::string>& log, const std::string& e) {
  return static_cast<std::size_t>(
      std::find(log.begin(), log.end(), e) - log.begin());
}

std::string plus(int k) {
  return "+" + std::to_string(k);
}
std::string minus(int k) {
  return "-" + std::to_string(k);
}

// For logs still being written by other threads.
std::size_t lockedCount(const t::Probe& probe, const std::string& e) {
  const std::lock_guard lock(probe.state->mutex);
  return count(probe.state->log, e);
}

bool isBuilt(const t::Probe& probe, int k) {
  return count(probe.state->log, plus(k)) == 1;
}

// The async nodes whose dependencies are all built, per the test's own copy
// of the graph.
std::set<int> expectedFrontier(const t::Probe& probe) {
  std::set<int> ready;
  for (int k = 0; k < static_cast<int>(t::kMixedDeps.size()); ++k) {
    const auto& deps = t::kMixedDeps[k];
    if (t::kMixedAsync[k] && !isBuilt(probe, k) &&
        std::all_of(deps.begin(), deps.end(), [&](int d) {
          return isBuilt(probe, d);
        })) {
      ready.insert(k);
    }
  }
  return ready;
}

bool isDestroyed(const t::Probe& probe, int k) {
  return count(probe.state->log, minus(k)) == 1;
}

// Alive nodes whose consumers are all destroyed, per the test's own copy of
// the graph.
std::set<int> expectedTeardownFrontier(
    const t::Probe& probe,
    const std::vector<std::vector<int>>& depsOf) {
  std::set<int> ready;
  for (int k = 0; k < static_cast<int>(depsOf.size()); ++k) {
    bool consumersGone = true;
    for (int c = 0; c < static_cast<int>(depsOf.size()); ++c) {
      const auto& deps = depsOf[c];
      if (std::find(deps.begin(), deps.end(), k) != deps.end()) {
        consumersGone = consumersGone && isDestroyed(probe, c);
      }
    }
    if (!isDestroyed(probe, k) && consumersGone) {
      ready.insert(k);
    }
  }
  return ready;
}

// Every node built exactly once was destroyed exactly once.
void expectEachDestroyedOnce(const t::Probe& probe, int nodes) {
  const auto& log = probe.state->log;
  for (int k = 0; k < nodes; ++k) {
    EXPECT_EQ(count(log, plus(k)), 1u) << k;
    EXPECT_EQ(count(log, minus(k)), 1u) << k;
  }
}

// Every resumption the scheduler triggers is queued once on the executor;
// this many rounds outlast the longest chain of resumptions in these graphs.
constexpr int kSettleRounds = 50;

folly::coro::now_task<void> settle() {
  for (int i = 0; i < kSettleRounds; ++i) {
    co_await folly::coro::co_reschedule_on_current_executor;
  }
}

folly::coro::now_task<di::BuildOptions> onCurrentExecutor() {
  co_return di::BuildOptions{
      .executor =
          folly::getKeepAliveToken(co_await folly::coro::co_current_executor)};
}

} // namespace

CO_TEST(AsyncContainerTest, CoBuildBuildsAll) {
  t::Probe probe;
  di::Container<t::MixedModule> c{di::provide(probe)};
  co_await c.co_build();
  for (int k = 0; k < 6; ++k) {
    EXPECT_TRUE(isBuilt(probe, k)) << k;
  }
  EXPECT_NE(dynamic_cast<t::AsyncNode<5>*>(&c.get<t::I<5>>()), nullptr);
  co_await folly::coro::co_cleanup(std::move(c));
}

CO_TEST(AsyncContainerTest, CoBuildOrderRespectsDependencies) {
  t::Probe probe;
  di::Container<t::MixedModule> c{di::provide(probe)};
  co_await c.co_build(co_await onCurrentExecutor());
  const auto& log = probe.state->log;
  for (int k = 0; k < 6; ++k) {
    for (const int d : t::kMixedDeps[k]) {
      EXPECT_LT(at(log, plus(d)), at(log, plus(k))) << d << " before " << k;
    }
  }
  co_await folly::coro::co_cleanup(std::move(c));
}

CO_TEST(AsyncContainerTest, RollbackAtEveryNode) {
  for (int k = 0; k < 6; ++k) {
    t::Probe probe;
    probe.state->failAt = k;
    {
      di::Container<t::MixedModule> c{di::provide(probe)};
      auto result = co_await folly::coro::co_awaitTry(c.co_build());
      const auto* error = result.tryGetExceptionObject<di::StartupError>();
      CO_ASSERT_NE(error, nullptr) << k;
      const auto* injected = error->primary.get_exception<t::Injected>();
      CO_ASSERT_NE(injected, nullptr) << k;
      EXPECT_EQ(injected->node, k);
    }
    const auto& log = probe.state->log;
    EXPECT_EQ(count(log, plus(k)), 0u) << k;
    EXPECT_EQ(count(log, "c4"), count(log, plus(4))) << k;
    for (int j = 0; j < 6; ++j) {
      EXPECT_EQ(count(log, minus(j)), count(log, plus(j))) << k << ": " << j;
      EXPECT_LE(count(log, minus(j)), 1u) << k << ": " << j;
      for (const int d : t::kMixedDeps[j]) {
        if (isBuilt(probe, j)) {
          EXPECT_LT(at(log, minus(j)), at(log, minus(d))) << k << ": " << j;
        }
      }
    }
  }
}

CO_TEST(AsyncContainerTest, BuildFrontier) {
  t::Probe probe;
  folly::coro::Baton gates[6];
  for (int k = 0; k < 6; ++k) {
    if (t::kMixedAsync[k]) {
      probe.state->gates[k] = &gates[k];
    }
  }
  di::Container<t::MixedModule> c{di::provide(probe)};
  auto release = [&]() -> folly::coro::now_task<void> {
    for (int step = 0; step < 6; ++step) {
      co_await settle();
      const std::set<int> frontier = expectedFrontier(probe);
      EXPECT_EQ(probe.state->inFlight, frontier) << "step " << step;
      if (frontier.empty()) {
        break;
      }
      gates[*frontier.begin()].post();
    }
    // A scheduler bug must fail the expectations above, not hang the build.
    for (auto& gate : gates) {
      gate.post();
    }
  };
  co_await folly::coro::collectAll(
      c.co_build(co_await onCurrentExecutor()), release());
  for (int k = 0; k < 6; ++k) {
    EXPECT_TRUE(isBuilt(probe, k)) << k;
  }
  co_await folly::coro::co_cleanup(std::move(c));
}

CO_TEST(AsyncContainerTest, StrandNeverOverlaps) {
  t::Probe probe;
  di::Container<t::MixedModule> c{di::provide(probe)};
  co_await c.co_build();
  co_await folly::coro::co_cleanup(std::move(c));
  EXPECT_EQ(probe.state->maxActive.load(), 1);
}

// One thread is sequenced, so it may replace the strand.
// (folly::coro::movable_task rejects InlineExecutor outright.)
CO_TEST(AsyncContainerTest, CustomExecutor) {
  t::Probe probe;
  folly::CPUThreadPoolExecutor pool(1);
  di::Container<t::MixedModule> c{di::provide(probe)};
  co_await c.co_build(
      {.executor = folly::getKeepAliveToken(pool),
       .serialize = di::Serialize::ByExecutor});
  for (int k = 0; k < 6; ++k) {
    EXPECT_TRUE(isBuilt(probe, k)) << k;
  }
  co_await folly::coro::co_cleanup(std::move(c));
}

namespace {

// Baton-scripted co_cleanups: before each release, the cleanups in flight
// are exactly the nodes whose consumers are all destroyed, up to the cap.
folly::coro::now_task<void> checkTeardownFrontier(
    std::optional<std::size_t> cap) {
  t::Probe probe;
  folly::coro::Baton gates[4];
  for (int k = 0; k < 4; ++k) {
    probe.state->cleanupGates[k] = &gates[k];
  }
  di::Container<t::CleanupDiamond> c{di::provide(probe)};
  auto options = co_await onCurrentExecutor();
  options.maxConcurrentAsync = cap;
  co_await c.co_build(std::move(options));
  auto release = [&]() -> folly::coro::now_task<void> {
    for (int step = 0; step < 4; ++step) {
      co_await settle();
      const std::set<int> frontier =
          expectedTeardownFrontier(probe, t::kDiamondDeps);
      const auto& cleaning = probe.state->cleaning;
      if (!cap) {
        EXPECT_EQ(cleaning, frontier) << "step " << step;
      } else {
        EXPECT_EQ(cleaning.size(), std::min(*cap, frontier.size()))
            << "step " << step;
        EXPECT_TRUE(
            std::includes(
                frontier.begin(),
                frontier.end(),
                cleaning.begin(),
                cleaning.end()))
            << "step " << step;
      }
      if (cleaning.empty()) {
        break;
      }
      gates[*cleaning.begin()].post();
    }
    // A scheduler bug must fail the expectations above, not hang teardown.
    for (auto& gate : gates) {
      gate.post();
    }
  };
  co_await folly::coro::collectAll(
      folly::coro::co_cleanup(std::move(c)), release());
  expectEachDestroyedOnce(probe, 4);
}

} // namespace

CO_TEST(AsyncContainerTest, TeardownFrontier) {
  co_await checkTeardownFrontier(std::nullopt);
}

CO_TEST(AsyncContainerTest, TeardownFrontierCapped) {
  co_await checkTeardownFrontier(1);
}

CO_TEST(AsyncContainerTest, TeardownSeesDependenciesAlive) {
  t::Probe probe;
  di::Container<t::MixedModule> c{di::provide(probe)};
  co_await c.co_build();
  co_await folly::coro::co_cleanup(std::move(c));
  const auto& log = probe.state->log;
  for (int k = 0; k < 6; ++k) {
    for (const int d : t::kMixedDeps[k]) {
      // k depends on d: k's teardown runs entirely while d is alive.
      EXPECT_LT(at(log, minus(k)), at(log, minus(d))) << k << " -> " << d;
    }
  }
  EXPECT_LT(at(log, minus(5)), at(log, "c4"));
  EXPECT_LT(at(log, "c4"), at(log, minus(4)));
  EXPECT_LT(at(log, "c4"), at(log, minus(2)));
  EXPECT_LT(at(log, "c4"), at(log, minus(3)));
  expectEachDestroyedOnce(probe, 6);
}

CO_TEST(AsyncContainerTest, AsyncClosureCapture) {
  t::Probe probe;
  co_await folly::coro::async_closure(
      folly::bind::capture_in_place<di::Container<t::MixedModule>>(
          di::provide(probe)),
      [](auto c) -> folly::coro::closure_task<void> {
        co_await c->co_build();
      });
  expectEachDestroyedOnce(probe, 6);
  EXPECT_EQ(count(probe.state->log, "c4"), 1u);
}

CO_TEST(AsyncContainerTest, CoScopeExit) {
  t::Probe probe;
  {
    di::Container<t::MixedModule> c{di::provide(probe)};
    auto body = [&]() -> folly::coro::movable_task<void> {
      co_await folly::coro::co_scope_exit(
          [](di::Container<t::MixedModule>* container)
              -> folly::coro::movable_task<void> {
            co_await folly::coro::co_cleanup(std::move(*container));
          },
          &c);
      co_await c.co_build();
    };
    co_await body();
  }
  expectEachDestroyedOnce(probe, 6);
  EXPECT_EQ(count(probe.state->log, "c4"), 1u);
}

CO_TEST(AsyncContainerTest, CoWithBuiltRethrowsAfterTeardown) {
  t::Probe probe;
  di::Container<t::MixedModule> c{di::provide(probe)};
  auto result = co_await folly::coro::co_awaitTry(
      di::co_withBuilt(
          c, di::BuildOptions{}, [&]() -> folly::coro::movable_task<void> {
            probe.add("body");
            co_yield folly::coro::co_error(std::runtime_error("body failed"));
          }));
  const auto* error = result.tryGetExceptionObject<std::runtime_error>();
  CO_ASSERT_NE(error, nullptr);
  EXPECT_STREQ(error->what(), "body failed");
  const auto& log = probe.state->log;
  for (int k = 0; k < 6; ++k) {
    EXPECT_LT(at(log, "body"), at(log, minus(k))) << k;
  }
  expectEachDestroyedOnce(probe, 6);
}

CO_TEST(AsyncContainerTest, CoWithBuiltReturnsBodyResult) {
  t::Probe probe;
  di::Container<t::MixedModule> c{di::provide(probe)};
  co_await c.co_build();
  const int answer = co_await di::co_withBuilt(
      c, [&]() -> folly::coro::movable_task<int> { co_return 42; });
  EXPECT_EQ(answer, 42);
  expectEachDestroyedOnce(probe, 6);
}

TEST(AsyncContainerDeathTest, DestroyingUncleanedAsyncContainerDies) {
  EXPECT_DEATH(
      {
        t::Probe probe;
        folly::CPUThreadPoolExecutor pool(1);
        di::Container<t::MixedModule> c{di::provide(probe)};
        folly::coro::blockingWait(c.co_build(
            {.executor = folly::getKeepAliveToken(pool),
             .serialize = di::Serialize::ByExecutor}));
      },
      "destroyed before its async teardown.*di_async_test::I<4>");
}

// Node steps run on the global pool concurrently; the scheduler keeps its own
// strand, so its state never races.
CO_TEST(AsyncContainerTest, UnserializedRunsOnTheGivenExecutor) {
  t::Probe probe;
  {
    di::Container<t::MixedModule> c{di::provide(probe)};
    co_await c.co_build({.serialize = di::Serialize::ByExecutor});
    for (int k = 0; k < 6; ++k) {
      EXPECT_TRUE(isBuilt(probe, k)) << k;
    }
    co_await folly::coro::co_cleanup(std::move(c));
  }
  expectEachDestroyedOnce(probe, 6);
}

CO_TEST(AsyncContainerTest, AsyncClosureBodyThrows) {
  t::Probe probe;
  auto result = co_await folly::coro::co_awaitTry(
      folly::coro::async_closure(
          folly::bind::capture_in_place<di::Container<t::MixedModule>>(
              di::provide(probe)),
          [](auto c) -> folly::coro::closure_task<void> {
            co_await c->co_build();
            co_yield folly::coro::co_error(std::runtime_error("body failed"));
          }));
  EXPECT_TRUE(result.hasException<std::runtime_error>());
  expectEachDestroyedOnce(probe, 6);
  EXPECT_EQ(count(probe.state->log, "c4"), 1u);
}

CO_TEST(AsyncContainerTest, AsyncClosureBuildFails) {
  t::Probe probe;
  probe.state->failAt = 5;
  auto result = co_await folly::coro::co_awaitTry(
      folly::coro::async_closure(
          folly::bind::capture_in_place<di::Container<t::MixedModule>>(
              di::provide(probe)),
          [](auto c) -> folly::coro::closure_task<void> {
            co_await c->co_build();
          }));
  EXPECT_TRUE(result.hasException<di::StartupError>());
  for (int k = 0; k < 5; ++k) {
    EXPECT_EQ(count(probe.state->log, minus(k)), 1u) << k;
  }
  EXPECT_EQ(count(probe.state->log, "c4"), 1u);
}

CO_TEST(AsyncContainerTest, CoScopeExitBodyThrows) {
  t::Probe probe;
  {
    di::Container<t::MixedModule> c{di::provide(probe)};
    auto body = [&]() -> folly::coro::movable_task<void> {
      co_await folly::coro::co_scope_exit(
          [](di::Container<t::MixedModule>* container)
              -> folly::coro::movable_task<void> {
            co_await folly::coro::co_cleanup(std::move(*container));
          },
          &c);
      co_await c.co_build();
      co_yield folly::coro::co_error(std::runtime_error("body failed"));
    };
    auto result = co_await folly::coro::co_awaitTry(body());
    EXPECT_TRUE(result.hasException<std::runtime_error>());
  }
  expectEachDestroyedOnce(probe, 6);
  EXPECT_EQ(count(probe.state->log, "c4"), 1u);
}

CO_TEST(AsyncContainerTest, OverlappingTeardownWaitsForTheFirst) {
  t::Probe probe;
  folly::coro::Baton gates[4];
  for (int k = 0; k < 4; ++k) {
    probe.state->cleanupGates[k] = &gates[k];
  }
  di::Container<t::CleanupDiamond> c{di::provide(probe)};
  co_await c.co_build(co_await onCurrentExecutor());
  auto first = [&]() -> folly::coro::now_task<void> {
    co_await folly::coro::co_cleanup(std::move(c));
  };
  auto second = [&]() -> folly::coro::now_task<void> {
    co_await folly::coro::co_cleanup(std::move(c));
    probe.add("second done");
  };
  auto release = [&]() -> folly::coro::now_task<void> {
    co_await settle();
    for (auto& gate : gates) {
      gate.post();
    }
  };
  co_await folly::coro::collectAll(first(), second(), release());
  const auto& log = probe.state->log;
  for (int k = 0; k < 4; ++k) {
    EXPECT_LT(at(log, minus(k)), at(log, "second done")) << k;
  }
  expectEachDestroyedOnce(probe, 4);
}

CO_TEST(AsyncContainerTest, CoWithBuiltSyncThrowingBody) {
  t::Probe probe;
  di::Container<t::MixedModule> c{di::provide(probe)};
  // Not a coroutine: it throws before any Task exists.
  auto body = []() -> folly::coro::movable_task<void> {
    throw std::runtime_error("sync");
  };
  auto result = co_await folly::coro::co_awaitTry(
      di::co_withBuilt(c, di::BuildOptions{}, body));
  const auto* error = result.tryGetExceptionObject<std::runtime_error>();
  CO_ASSERT_NE(error, nullptr);
  EXPECT_STREQ(error->what(), "sync");
  expectEachDestroyedOnce(probe, 6);
}

namespace {

// Builds AsyncBuildOnly with its two async factories finishing in `order`,
// destroys it, and returns the destructions in log order.
folly::coro::now_task<std::vector<std::string>> destructionsAfter(
    std::vector<int> order) {
  t::Probe probe;
  folly::coro::Baton gates[3];
  probe.state->gates = {{1, &gates[1]}, {2, &gates[2]}};
  {
    di::Container<t::AsyncBuildOnly> c{di::provide(probe)};
    auto release = [&]() -> folly::coro::now_task<void> {
      for (const int k : order) {
        co_await settle();
        gates[k].post();
      }
    };
    co_await folly::coro::collectAll(
        c.co_build(co_await onCurrentExecutor()), release());
  }
  std::vector<std::string> destroyed;
  std::copy_if(
      probe.state->log.begin(),
      probe.state->log.end(),
      std::back_inserter(destroyed),
      [](const std::string& line) { return line.starts_with("-"); });
  co_return destroyed;
}

} // namespace

CO_TEST(AsyncContainerTest, DestructionOrderIsStatic) {
  const auto oneThenTwo = co_await destructionsAfter({1, 2});
  const auto twoThenOne = co_await destructionsAfter({2, 1});
  EXPECT_EQ(oneThenTwo.size(), 4u);
  EXPECT_EQ(oneThenTwo, twoThenOne);
}

CO_TEST(AsyncContainerTest, StartupErrorNamesFailingKey) {
  t::Probe probe;
  probe.state->failAt = 3;
  di::Container<t::MixedModule> c{di::provide(probe)};
  auto result = co_await folly::coro::co_awaitTry(c.co_build());
  const auto* error = result.tryGetExceptionObject<di::StartupError>();
  CO_ASSERT_NE(error, nullptr);
  EXPECT_EQ(error->failingKey, "di_async_test::I<3>");
}

CO_TEST(AsyncContainerTest, CallerCancellationIsNotANodeFailure) {
  t::Probe probe;
  di::Container<t::CancellableModule> c{di::provide(probe)};
  folly::CancellationSource cancel;
  auto build = [&]() -> folly::coro::movable_task<folly::Try<void>> {
    co_return co_await folly::coro::co_awaitTry(
        folly::coro::co_withCancellation(
            cancel.getToken(), c.co_build(co_await onCurrentExecutor())));
  };
  auto cancelOnceSuspended = [&]() -> folly::coro::now_task<void> {
    co_await settle();
    cancel.requestCancellation();
  };
  auto [result, unused] =
      co_await folly::coro::collectAll(build(), cancelOnceSuspended());
  const auto* error = result.tryGetExceptionObject<di::StartupError>();
  CO_ASSERT_NE(error, nullptr);
  EXPECT_THAT(error->what(), testing::HasSubstr("building was cancelled"));
  EXPECT_EQ(error->failingKey, "");
  EXPECT_EQ(count(probe.state->log, "cancelled 1"), 1u);
  EXPECT_EQ(count(probe.state->log, minus(0)), 1u);
}

CO_TEST(AsyncContainerTest, ZeroConcurrencyIsRejected) {
  t::Probe probe;
  di::Container<t::MixedModule> c{di::provide(probe)};
  auto result =
      co_await folly::coro::co_awaitTry(c.co_build({.maxConcurrentAsync = 0}));
  EXPECT_TRUE(result.hasException<std::logic_error>());
  EXPECT_FALSE(isBuilt(probe, 0));
}

CO_TEST(AsyncContainerTest, CoWithBuiltSemiAwaitableBody) {
  t::Probe probe;
  di::Container<t::MixedModule> c{di::provide(probe)};
  const int answer = co_await di::co_withBuilt(
      c, di::BuildOptions{}, [] { return folly::makeSemiFuture(42); });
  EXPECT_EQ(answer, 42);
  expectEachDestroyedOnce(probe, 6);
}

namespace {

// Holds 20's co_cleanup until the inner container has torn down 10.
folly::coro::now_task<void> releaseAfterInnerTeardown(
    const t::Probe& probe,
    folly::coro::Baton& gate) {
  for (int i = 0; i < 5000 && !lockedCount(probe, minus(10)); ++i) {
    co_await folly::coro::sleep(std::chrono::milliseconds(1));
  }
  gate.post();
}

} // namespace

CO_TEST(AsyncContainerTest, NestedContainerTearsDownWithItsParent) {
  t::Probe probe;
  folly::coro::Baton gate;
  probe.state->cleanupGates[20] = &gate;
  di::Container<t::OuterModule> c{di::provide(probe)};
  co_await c.co_build();
  EXPECT_EQ(lockedCount(probe, minus(10)), 0u);
  co_await folly::coro::collectAll(
      folly::coro::co_cleanup(std::move(c)),
      releaseAfterInnerTeardown(probe, gate));
  const auto& log = probe.state->log;
  EXPECT_EQ(count(log, minus(10)), 1u);
  EXPECT_EQ(count(log, minus(11)), 1u);
  EXPECT_LT(at(log, "c20"), at(log, minus(10)));
  EXPECT_LT(at(log, minus(10)), at(log, minus(20)));
}
