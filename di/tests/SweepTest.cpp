/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <set>
#include <string>
#include <vector>

#include <di/Errors.h>
#include <di/tests/SweepModules.h>
#include <folly/coro/Cleanup.h>
#include <folly/coro/GtestHelpers.h>
#include <folly/coro/Task.h>
#include <folly/coro/safe/NowTask.h>
#include <folly/executors/CPUThreadPoolExecutor.h>
#include <folly/portability/GTest.h>

namespace t = di_sweep_test;
namespace di = facebook::di;

namespace {

std::size_t count(const t::Log& log, const std::string& line) {
  const std::lock_guard lock(log.state->mutex);
  const auto& lines = log.state->lines;
  return static_cast<std::size_t>(std::count(lines.begin(), lines.end(), line));
}

std::size_t at(const t::Log& log, const std::string& line) {
  const std::lock_guard lock(log.state->mutex);
  const auto& lines = log.state->lines;
  return static_cast<std::size_t>(
      std::find(lines.begin(), lines.end(), line) - lines.begin());
}

std::string plus(int k) {
  return "+" + std::to_string(k);
}
std::string minus(int k) {
  return "-" + std::to_string(k);
}

// Every built node was destroyed once, after each node depending on it.
void expectDependentsFirstTeardown(const t::Log& log, int failAt) {
  for (int j = 0; j < t::kNodes; ++j) {
    EXPECT_EQ(count(log, minus(j)), count(log, plus(j)))
        << "failAt " << failAt << ": " << j;
    EXPECT_LE(count(log, minus(j)), 1u) << "failAt " << failAt << ": " << j;
    if (count(log, plus(j)) == 0) {
      continue;
    }
    for (const int d : t::depsOf(j)) {
      EXPECT_LT(at(log, minus(j)), at(log, minus(d)))
          << "failAt " << failAt << ": " << j << " -> " << d;
    }
  }
}

folly::coro::now_task<void> failEveryNode(di::BuildOptions options) {
  for (int k = 0; k < t::kNodes; ++k) {
    t::Log log;
    log.state->failAt = k;
    {
      di::Container<t::SweepModule> c{di::provide(log)};
      auto result = co_await folly::coro::co_awaitTry(c.co_build(options));
      const auto* error = result.tryGetExceptionObject<di::StartupError>();
      CO_ASSERT_NE(error, nullptr) << k;
      const auto* injected = error->primary.get_exception<std::runtime_error>();
      CO_ASSERT_NE(injected, nullptr) << k;
      EXPECT_EQ(std::string(injected->what()), "node " + std::to_string(k));
    }
    EXPECT_EQ(count(log, plus(k)), 0u) << k;
    expectDependentsFirstTeardown(log, k);
  }
}

} // namespace

CO_TEST(SweepTest, FailureAtEveryNode) {
  co_await failEveryNode({});
}

CO_TEST(SweepTest, FailureAtEveryNodeOnOneThread) {
  folly::CPUThreadPoolExecutor one(1);
  co_await failEveryNode({.executor = folly::getKeepAliveToken(one)});
}

CO_TEST(SweepTest, ShuffledBuildsRespectDependencies) {
  for (std::uint64_t seed = 1; seed <= 20; ++seed) {
    t::Log log;
    {
      di::Container<t::SweepModule> c{di::provide(log)};
      co_await c.co_build({.shuffleSeed = seed});
      co_await folly::coro::co_cleanup(std::move(c));
    }
    for (int k = 0; k < t::kNodes; ++k) {
      for (const int d : t::depsOf(k)) {
        EXPECT_LT(at(log, plus(d)), at(log, plus(k))) << seed << ": " << k;
      }
    }
    expectDependentsFirstTeardown(log, -1);
  }
}

CO_TEST(SweepTest, ShuffleReordersIndependentNodes) {
  std::set<std::vector<std::string>> buildOrders;
  std::set<std::vector<std::string>> teardownOrders;
  for (std::uint64_t seed = 1; seed <= 20; ++seed) {
    t::Log log;
    {
      di::Container<t::WideModule> c{di::provide(log)};
      co_await c.co_build({.shuffleSeed = seed});
      co_await folly::coro::co_cleanup(std::move(c));
    }
    const auto& lines = log.state->lines;
    const auto half =
        lines.begin() + static_cast<std::ptrdiff_t>(lines.size() / 2);
    buildOrders.emplace(lines.begin(), half);
    teardownOrders.emplace(half, lines.end());
  }
  EXPECT_GE(buildOrders.size(), 2u);
  EXPECT_GE(teardownOrders.size(), 2u);
}
