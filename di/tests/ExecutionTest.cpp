/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <vector>

#include <di/Errors.h>
#include <di/tests/ExecutionModules.h>
#include <folly/Executor.h>
#include <folly/ScopeGuard.h>
#include <folly/coro/Cleanup.h>
#include <folly/coro/GtestHelpers.h>
#include <folly/coro/Task.h>
#include <folly/coro/safe/NowTask.h>
#include <folly/executors/CPUThreadPoolExecutor.h>
#include <folly/portability/GMock.h>
#include <folly/portability/GTest.h>
#include <folly/synchronization/Baton.h>

namespace t = di_exec_test;
namespace di = facebook::di;

namespace {

std::size_t count(const t::Trace& trace, const std::string& event) {
  const auto& log = trace.state->log;
  return static_cast<std::size_t>(std::count(log.begin(), log.end(), event));
}

std::size_t at(const t::Trace& trace, const std::string& event) {
  const auto& log = trace.state->log;
  return static_cast<std::size_t>(
      std::find(log.begin(), log.end(), event) - log.begin());
}

folly::coro::now_task<void> buildAndTearDown(const t::Trace& trace) {
  di::Container<t::ExecModule> c{di::provide(trace)};
  co_await c.co_build();
  co_await folly::coro::co_cleanup(std::move(c));
}

} // namespace

CO_TEST(ExecutionTest, OnRunsTheWholeLifecycleOnItsExecutor) {
  t::Trace trace;
  co_await buildAndTearDown(trace);
  const auto io = trace.state->threads.at("io thread");
  EXPECT_EQ(trace.state->threads.at("+server"), io);
  EXPECT_EQ(trace.state->threads.at("cserver"), io);
  EXPECT_EQ(trace.state->threads.at("-server"), io);
}

CO_TEST(ExecutionTest, OnNodeIsTornDownBeforeItsExecutor) {
  t::Trace trace;
  co_await buildAndTearDown(trace);
  EXPECT_EQ(count(trace, "-server"), 1u);
  EXPECT_LT(at(trace, "-server"), at(trace, "-io"));
}

CO_TEST(ExecutionTest, ParallelRunsOffTheStrand) {
  t::Trace trace;
  co_await buildAndTearDown(trace);
  // Each Parallel constructor saw the other one inside at the same time.
  EXPECT_EQ(trace.state->parallelMet.load(), 2);
  EXPECT_LE(trace.state->maxActive.load(), 1);
}

CO_TEST(ExecutionTest, ParallelFailureRollsBack) {
  t::Trace trace;
  trace.state->failAt = 1;
  {
    di::Container<t::ExecModule> c{di::provide(trace)};
    auto result = co_await folly::coro::co_awaitTry(c.co_build());
    EXPECT_TRUE(result.hasException<di::StartupError>());
  }
  EXPECT_EQ(count(trace, "+1"), 0u);
  for (const std::string node : {"2", "3", "4", "5"}) {
    EXPECT_EQ(count(trace, "-" + node), count(trace, "+" + node)) << node;
  }
  EXPECT_EQ(count(trace, "-server"), count(trace, "+server"));
}

CO_TEST(ExecutionTest, BlockingRunsOnTheContainerPool) {
  t::Trace trace;
  co_await buildAndTearDown(trace);
  EXPECT_TRUE(trace.state->threadNames.at("+3").starts_with("di-blocking"))
      << trace.state->threadNames.at("+3");
}

CO_TEST(ExecutionTest, BackgroundRunsOnTheNodesExecutor) {
  t::Trace trace;
  co_await buildAndTearDown(trace);
  EXPECT_EQ(
      trace.state->threads.at("ticker task"),
      trace.state->threads.at("io thread"));
}

// Destroying the loop from its own thread would deadlock; the teardown is
// refused before anything is torn down, and works from another executor.
CO_TEST(ExecutionTest, TeardownOnAnOwnedExecutorIsRejected) {
  t::Trace trace;
  di::Container<t::ExecModule> c{di::provide(trace)};
  co_await c.co_build({.teardownDeadline = std::chrono::seconds(5)});
  auto& io = c.get<t::IoLoop>();
  // A refused teardown leaves the container intact, so it is torn down again.
  // NOLINTBEGIN(bugprone-use-after-move)
  auto result = co_await folly::coro::co_awaitTry(
      folly::coro::co_withExecutor(
          folly::getKeepAliveToken(io), folly::coro::co_cleanup(std::move(c))));
  const auto* error = result.tryGetExceptionObject<std::logic_error>();
  CO_ASSERT_NE(error, nullptr);
  EXPECT_THAT(error->what(), testing::HasSubstr("`di_exec_test::IoLoop`"));
  EXPECT_EQ(count(trace, "-server"), 0u);
  co_await folly::coro::co_cleanup(std::move(c));
  // NOLINTEND(bugprone-use-after-move)
  EXPECT_EQ(count(trace, "-io"), 1u);
}

// The parent has two threads and an unrelated task holds one: the blocking
// constructor takes the other, and the factory's sleep still overlaps it.
CO_TEST(ExecutionTest, BlockingConstructorDoesNotStallIo) {
  folly::CPUThreadPoolExecutor parent(2);
  folly::Baton<> release;
  parent.add([&] { release.wait(); });
  SCOPE_EXIT {
    release.post();
  };
  t::Trace trace;
  di::Container<t::LivenessModule> c{di::provide(trace)};
  const auto start = std::chrono::steady_clock::now();
  co_await c.co_build({.executor = folly::getKeepAliveToken(parent)});
  const auto elapsed = std::chrono::steady_clock::now() - start;
  co_await folly::coro::co_cleanup(std::move(c));
  EXPECT_LT(elapsed, std::chrono::milliseconds(300));
  EXPECT_LT(at(trace, "awaiting"), at(trace, "+slow"));
}
