/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <string>

#include <di/Errors.h>
#include <di/tests/AsyncTestModules.h>
#include <folly/coro/Cleanup.h>
#include <folly/coro/GtestHelpers.h>
#include <folly/coro/Sleep.h>
#include <folly/coro/Task.h>
#include <folly/portability/GTest.h>

namespace t = di_async_test;
namespace di = facebook::di;

namespace {

std::size_t count(const t::Probe& probe, const std::string& line) {
  const auto& log = probe.state->log;
  return static_cast<std::size_t>(std::count(log.begin(), log.end(), line));
}

std::size_t at(const t::Probe& probe, const std::string& line) {
  const auto& log = probe.state->log;
  return static_cast<std::size_t>(
      std::find(log.begin(), log.end(), line) - log.begin());
}

} // namespace

CO_TEST(BackgroundTest, BackgroundLoopRunsUntilTeardown) {
  t::Probe probe;
  di::Container<t::BackgroundModule> c{di::provide(probe)};
  co_await c.co_build();
  co_await folly::coro::sleep(std::chrono::milliseconds(20));
  EXPECT_GT(probe.state->ticks.load(), 0);
  EXPECT_EQ(count(probe, "loop 1 exit"), 0u);
  co_await folly::coro::co_cleanup(std::move(c));
  EXPECT_EQ(count(probe, "loop 1 exit"), 1u);
  EXPECT_LT(at(probe, "loop 1 exit"), at(probe, "-1"));
}

CO_TEST(BackgroundTest, FailedNodeBackgroundIsJoined) {
  t::Probe probe;
  di::Container<t::FailingBackgroundModule> c{di::provide(probe)};
  auto result = co_await folly::coro::co_awaitTry(c.co_build());
  EXPECT_TRUE(result.hasException<di::StartupError>());
  EXPECT_EQ(count(probe, "loop 2 exit"), 1u);
}

// The drain cancels and joins the Background, then refuses new work; the
// object stays valid for the node's co_cleanup and destructor.
CO_TEST(BackgroundTest, BackgroundStaysValidUntilItsNodeIsDestroyed) {
  t::Probe probe;
  {
    di::Container<t::KeepsBackgroundModule> c{di::provide(probe)};
    co_await c.co_build();
    co_await folly::coro::co_cleanup(std::move(c));
  }
  const std::vector<std::string> expected{"refused", "-6 cancelled"};
  EXPECT_EQ(probe.state->log, expected);
}

CO_TEST(BackgroundTest, NamedBackgroundIsTheNodesOwn) {
  t::Probe probe;
  {
    di::Container<t::NamedBackgroundModule> c{di::provide(probe)};
    co_await c.co_build();
    co_await folly::coro::co_cleanup(std::move(c));
  }
  const std::vector<std::string> expected{"loop 7 exit"};
  EXPECT_EQ(probe.state->log, expected);
}
