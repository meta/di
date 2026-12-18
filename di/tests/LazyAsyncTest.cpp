/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <functional>
#include <latch>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include <di/Errors.h>
#include <di/Observer.h>
#include <di/tests/LazyModules.h>
#include <folly/CancellationToken.h>
#include <folly/Executor.h>
#include <folly/OperationCancelled.h>
#include <folly/coro/Baton.h>
#include <folly/coro/BlockingWait.h>
#include <folly/coro/Cleanup.h>
#include <folly/coro/Collect.h>
#include <folly/coro/GtestHelpers.h>
#include <folly/coro/Sleep.h>
#include <folly/coro/Task.h>
#include <folly/coro/Timeout.h>
#include <folly/coro/WithCancellation.h>
#include <folly/coro/safe/AsyncClosure.h>
#include <folly/coro/safe/BindCaptures.h>
#include <folly/coro/safe/NowTask.h>
#include <folly/portability/GMock.h>
#include <folly/portability/GTest.h>

namespace t = di_lazy_test;
namespace di = facebook::di;

namespace {

std::size_t count(const std::vector<std::string>& log, const std::string& e) {
  return static_cast<std::size_t>(std::count(log.begin(), log.end(), e));
}

std::size_t at(const std::vector<std::string>& log, const std::string& e) {
  return static_cast<std::size_t>(
      std::find(log.begin(), log.end(), e) - log.begin());
}

// Bounded wait for something another task logs.
folly::coro::movable_task<void> until(std::function<bool()> done) {
  for (int i = 0; i < 5000 && !done(); ++i) {
    co_await folly::coro::sleep(std::chrono::milliseconds(1));
  }
}

class RecordingObserver final : public di::Observer {
 public:
  std::vector<std::string> events;

  void onBuildBegin(const di::GraphEvent&) noexcept override {}
  void onBuildEnd(
      const di::GraphEvent&,
      const folly::exception_wrapper*) noexcept override {}
  void onTeardownBegin(const di::GraphEvent&) noexcept override {
    events.emplace_back("teardown begin");
  }
  void onTeardownEnd(
      const di::GraphEvent&,
      const folly::exception_wrapper*) noexcept override {
    events.emplace_back("teardown end");
  }
  void onNodeBuildStarted(const di::NodeEvent& e) noexcept override {
    events.push_back("started " + std::string(e.key));
  }
  void onNodeBuildFinished(const di::NodeEvent& e) noexcept override {
    events.push_back("finished " + std::string(e.key));
  }
  void onNodeBuildFailed(
      const di::NodeEvent& e,
      const folly::exception_wrapper&) noexcept override {
    events.push_back("failed " + std::string(e.key));
  }
  void onDrainStarted(const di::NodeEvent&) noexcept override {}
  void onBackgroundDrained(const di::NodeEvent&) noexcept override {}
  void onCleanupStarted(const di::NodeEvent&) noexcept override {}
  void onCleanupFinished(const di::NodeEvent&) noexcept override {}
  void onDestroyStarted(const di::NodeEvent&) noexcept override {}
  void onDestroyed(const di::NodeEvent& e) noexcept override {
    events.push_back("destroyed " + std::string(e.key));
  }
};

} // namespace

CO_TEST(LazyAsyncTest, CoGetBuildsAsyncClosure) {
  t::Probe probe;
  di::LazyContainer<t::LazyMixed> c{di::provide(probe)};
  co_await c.co_get<t::I<1>>();
  const std::vector<std::string> expected{"+0", "+1"};
  EXPECT_EQ(probe.log(), expected);
  co_await folly::coro::co_cleanup(std::move(c));
}

CO_TEST(LazyAsyncTest, IndependentFactoriesOverlap) {
  t::Probe probe;
  folly::coro::Baton gate2;
  folly::coro::Baton gate3;
  probe.state->gates = {{2, &gate2}, {3, &gate3}};
  di::LazyContainer<t::LazyAsync> c{di::provide(probe)};
  co_await folly::coro::collectAll(
      c.co_get<t::I<4>>(), [&]() -> folly::coro::now_task<void> {
        co_await until([&] {
          const auto log = probe.log();
          return count(log, "start 2") == 1 && count(log, "start 3") == 1;
        });
        gate2.post();
        gate3.post();
      }());
  const auto log = probe.log();
  EXPECT_LT(at(log, "start 2"), at(log, "+2"));
  EXPECT_LT(at(log, "start 3"), at(log, "+2"));
  EXPECT_LT(at(log, "start 2"), at(log, "+3"));
  EXPECT_LT(at(log, "start 3"), at(log, "+3"));
  co_await folly::coro::co_cleanup(std::move(c));
}

CO_TEST(LazyAsyncTest, ConcurrentRequestersShareOneBuild) {
  t::Probe probe;
  folly::coro::Baton gate;
  probe.state->gates = {{2, &gate}};
  di::LazyContainer<t::LazyAsync> c{di::provide(probe)};
  auto [a, b, d, released] = co_await folly::coro::collectAll(
      c.co_get<t::I<2>>(),
      c.co_get<t::I<2>>(),
      c.co_get<t::I<2>>(),
      [&]() -> folly::coro::now_task<void> {
        co_await until([&] { return count(probe.log(), "start 2") == 1; });
        gate.post();
      }());
  EXPECT_EQ(&a, &b);
  EXPECT_EQ(&a, &d);
  EXPECT_EQ(count(probe.log(), "start 2"), 1u);
  EXPECT_EQ(probe.attempts(2), 1);
  co_await folly::coro::co_cleanup(std::move(c));
}

CO_TEST(LazyAsyncTest, CancelledRequesterLeavesTheBuildRunning) {
  t::Probe probe;
  folly::coro::Baton gate;
  probe.state->gates = {{2, &gate}};
  di::LazyContainer<t::LazyAsync> c{di::provide(probe)};
  folly::CancellationSource requester;
  auto [cancelled, released] = co_await folly::coro::collectAll(
      folly::coro::co_awaitTry(
          folly::coro::co_withCancellation(
              requester.getToken(), c.co_get<t::I<2>>())),
      [&]() -> folly::coro::now_task<void> {
        co_await until([&] { return count(probe.log(), "start 2") == 1; });
        requester.requestCancellation();
        gate.post();
      }());
  EXPECT_TRUE(cancelled.hasException<folly::OperationCancelled>());
  co_await c.co_get<t::I<2>>();
  const auto log = probe.log();
  EXPECT_EQ(count(log, "+2"), 1u);
  EXPECT_EQ(count(log, "cancelled 2"), 0u);
  EXPECT_EQ(probe.attempts(2), 1);
  co_await folly::coro::co_cleanup(std::move(c));
}

CO_TEST(LazyAsyncTest, FailedFactoryIsPoisoned) {
  t::Probe probe;
  probe.state->failAt = 3;
  di::LazyContainer<t::LazyAsync> c{di::provide(probe)};
  for (int i = 0; i < 2; ++i) {
    auto result = co_await folly::coro::co_awaitTry(c.co_get<t::I<3>>());
    const auto* error = result.tryGetExceptionObject<di::StartupError>();
    CO_ASSERT_NE(error, nullptr);
    EXPECT_EQ(error->failingKey, "di_lazy_test::I<3>");
  }
  EXPECT_EQ(probe.attempts(3), 1);
  co_await folly::coro::co_cleanup(std::move(c));
}

CO_TEST(LazyAsyncTest, SiblingOfAFailedDependencyStaysBuilt) {
  t::Probe probe;
  probe.state->failAt = 3;
  folly::coro::Baton gate;
  probe.state->gates = {{2, &gate}};
  di::LazyContainer<t::LazyAsync> c{di::provide(probe)};
  auto [root, released] = co_await folly::coro::collectAll(
      folly::coro::co_awaitTry(c.co_get<t::I<4>>()),
      [&]() -> folly::coro::now_task<void> {
        co_await until([&] {
          return probe.attempts(3) == 1 && count(probe.log(), "start 2") == 1;
        });
        gate.post();
      }());
  const auto* error = root.tryGetExceptionObject<di::StartupError>();
  CO_ASSERT_NE(error, nullptr);
  EXPECT_EQ(error->failingKey, "di_lazy_test::I<3>");
  co_await c.co_get<t::I<2>>();
  EXPECT_EQ(probe.attempts(2), 1);
  EXPECT_EQ(count(probe.log(), "+4"), 0u);
  co_await folly::coro::co_cleanup(std::move(c));
}

CO_TEST(LazyAsyncTest, SyncAndAsyncRequestersShareNodes) {
  t::Probe probe;
  di::LazyContainer<t::LazySync> c{di::provide(probe)};
  std::vector<std::thread> threads;
  for (int i = 0; i < 8; ++i) {
    threads.emplace_back([&] { c.get<t::I<2>>(); });
  }
  std::vector<folly::coro::movable_task<t::I<2>&>> requests;
  for (int i = 0; i < 8; ++i) {
    requests.push_back(c.co_get<t::I<2>>());
  }
  co_await folly::coro::collectAllRange(std::move(requests));
  for (auto& thread : threads) {
    thread.join();
  }
  const auto log = probe.log();
  for (const std::string node : {"+0", "+1", "+2"}) {
    EXPECT_EQ(count(log, node), 1u) << node;
  }
  EXPECT_EQ(probe.state->maxActive.load(), 1);
  co_await folly::coro::co_cleanup(std::move(c));
}

CO_TEST(LazyAsyncTest, OnNodeBuiltLazilyRunsOnItsExecutor) {
  di_exec_test::Trace trace;
  di::LazyContainer<t::LazyOn> c{di::provide(trace)};
  co_await c.co_get<di_exec_test::IServer>();
  EXPECT_EQ(
      trace.state->threads.at("+server"), trace.state->threads.at("io thread"));
  co_await folly::coro::co_cleanup(std::move(c));
  const auto& log = trace.state->log;
  EXPECT_LT(at(log, "-server"), at(log, "-io"));
  EXPECT_EQ(count(log, "-server"), 1u);
}

CO_TEST(LazyAsyncTest, FailedNodeBackgroundIsDrained) {
  t::Probe probe;
  di::LazyContainer<t::LazyBackground> c{di::provide(probe)};
  auto result = co_await folly::coro::co_awaitTry(c.co_get<t::I<5>>());
  EXPECT_TRUE(result.hasException<di::StartupError>());
  const std::vector<std::string> expected{"loop 5 exit"};
  EXPECT_EQ(probe.log(), expected);
  co_await folly::coro::co_cleanup(std::move(c));
}

CO_TEST(LazyAsyncTest, EmitsNodeEvents) {
  t::Probe probe;
  probe.state->failAt = 3;
  auto observer = std::make_shared<RecordingObserver>();
  di::LazyContainer<t::LazyAsync> c{
      di::LazyOptions{.observer = observer}, di::provide(probe)};
  co_await c.co_get<t::I<1>>();
  co_await folly::coro::co_awaitTry(c.co_get<t::I<3>>());
  co_await folly::coro::co_cleanup(std::move(c));
  for (const std::string event :
       {"started di_lazy_test::I<0>",
        "finished di_lazy_test::I<0>",
        "started di_lazy_test::I<1>",
        "finished di_lazy_test::I<1>",
        "started di_lazy_test::I<3>",
        "failed di_lazy_test::I<3>"}) {
    EXPECT_EQ(count(observer->events, event), 1u) << event;
  }
  EXPECT_LT(
      at(observer->events, "finished di_lazy_test::I<0>"),
      at(observer->events, "started di_lazy_test::I<1>"));
}

// 3 fails at once while 2 waits on a gate nobody posts until the request has
// failed.
CO_TEST(LazyAsyncTest, DependencyFailureIsSeenWithoutWaitingForSiblings) {
  t::Probe probe;
  probe.state->failAt = 3;
  folly::coro::Baton gate;
  probe.state->gates = {{2, &gate}};
  di::LazyContainer<t::LazyAsync> c{di::provide(probe)};
  auto result = co_await folly::coro::co_awaitTry(
      folly::coro::timeout(c.co_get<t::I<4>>(), std::chrono::seconds(2)));
  const auto* error = result.tryGetExceptionObject<di::StartupError>();
  EXPECT_NE(error, nullptr);
  if (error != nullptr) {
    EXPECT_EQ(error->failingKey, "di_lazy_test::I<3>");
  }
  gate.post();
  co_await folly::coro::co_cleanup(std::move(c));
  EXPECT_EQ(count(probe.log(), "+2"), 1u);
}

// Whether a co_get found its node ready or built it, the container needs its
// teardown awaited.
TEST(LazyAsyncDeathTest, DestroyingAfterCoGetWithoutTeardownDies) {
  EXPECT_DEATH(
      {
        t::Probe probe;
        di::LazyContainer<t::LazySync> c{di::provide(probe)};
        c.get<t::I<2>>();
        folly::coro::blockingWait(c.co_get<t::I<2>>());
      },
      "served co_get");
}

CO_TEST(LazyAsyncTest, TeardownDestroysOnlyBuiltNodesDependentsFirst) {
  t::Probe probe;
  di::LazyContainer<t::LazyStop> c{di::provide(probe)};
  co_await c.co_get<t::I<1>>();
  // Teardown is idempotent: the second one finds nothing left to destroy.
  // NOLINTBEGIN(bugprone-use-after-move)
  co_await folly::coro::co_cleanup(std::move(c));
  co_await folly::coro::co_cleanup(std::move(c));
  // NOLINTEND(bugprone-use-after-move)
  const std::vector<std::string> expected{"+0", "+1", "-1", "c0", "-0"};
  EXPECT_EQ(probe.log(), expected);
}

CO_TEST(LazyAsyncTest, RequestsAfterTeardownStartsAreRefused) {
  t::Probe probe;
  di::LazyContainer<t::LazyStop> c{di::provide(probe)};
  co_await c.co_get<t::I<1>>();
  auto [inFlight, stopped] = co_await folly::coro::collectAll(
      folly::coro::co_awaitTry(c.co_get<t::I<6>>()),
      [&]() -> folly::coro::now_task<void> {
        co_await until([&] { return count(probe.log(), "waiting 6") == 1; });
        co_await folly::coro::co_cleanup(std::move(c));
      }());
  const auto* error = inFlight.tryGetExceptionObject<di::StartupError>();
  CO_ASSERT_NE(error, nullptr);
  EXPECT_NE(error->primary.get_exception<folly::OperationCancelled>(), nullptr);
  auto late = co_await folly::coro::co_awaitTry(c.co_get<t::I<2>>());
  const auto* refused = late.tryGetExceptionObject<di::StoppedError>();
  CO_ASSERT_NE(refused, nullptr);
  EXPECT_THAT(
      refused->what(),
      testing::HasSubstr("`di_lazy_test::I<2>` requested from"));
  EXPECT_THROW(c.get<t::I<1>>(), di::StoppedError);
  EXPECT_EQ(count(probe.log(), "-0"), 1u);
}

// A failed teardown fails every caller that was waiting on it, not only the
// one that ran it.
CO_TEST(LazyAsyncTest, ConcurrentTeardownCallersShareItsFailure) {
  t::Probe probe;
  folly::coro::Baton gate;
  probe.state->cleanupGates[0] = &gate;
  probe.state->failCleanupAt = 0;
  di::LazyContainer<t::LazyStop> c{di::provide(probe)};
  co_await c.co_get<t::I<1>>();
  bool secondStarted = false;
  // Both callers tear down the same container.
  // NOLINTBEGIN(bugprone-use-after-move)
  auto [first, second, unused] = co_await folly::coro::collectAll(
      folly::coro::co_awaitTry(folly::coro::co_cleanup(std::move(c))),
      [&]() -> folly::coro::now_task<folly::Try<void>> {
        co_await until([&] { return count(probe.log(), "c0") == 1; });
        secondStarted = true;
        co_return co_await folly::coro::co_awaitTry(
            folly::coro::co_cleanup(std::move(c)));
      }(),
      [&]() -> folly::coro::now_task<void> {
        co_await until([&] { return secondStarted; });
        gate.post();
      }());
  // NOLINTEND(bugprone-use-after-move)
  CO_ASSERT_TRUE(first.hasException<di::ShutdownError>());
  CO_ASSERT_TRUE(second.hasException<di::ShutdownError>());
  EXPECT_EQ(
      first.exception().get_exception(), second.exception().get_exception());
}

TEST(LazyAsyncDeathTest, DestroyingWithBuiltAsyncTeardownNodesDies) {
  EXPECT_DEATH(
      {
        t::Probe probe;
        di::LazyContainer<t::LazyStop> c{di::provide(probe)};
        c.get<t::I<0>>();
      },
      "destroyed before its async teardown.*di_lazy_test::I<0>");
}

CO_TEST(LazyAsyncTest, AsyncClosureCapture) {
  t::Probe probe;
  co_await folly::coro::async_closure(
      folly::bind::capture_in_place<di::LazyContainer<t::LazyStop>>(
          di::provide(probe)),
      [](auto c) -> folly::coro::closure_task<void> {
        co_await c->template co_get<t::I<1>>();
      });
  const std::vector<std::string> expected{"+0", "+1", "-1", "c0", "-0"};
  EXPECT_EQ(probe.log(), expected);
}

// For a sync LazyContainer the destructor is the teardown.
TEST(LazyAsyncTest, DestructorTeardownEmitsEvents) {
  t::Probe probe;
  auto observer = std::make_shared<RecordingObserver>();
  {
    di::LazyContainer<t::LazySync> c{
        di::LazyOptions{.observer = observer}, di::provide(probe)};
    c.get<t::I<2>>();
  }
  const auto& events = observer->events;
  const std::vector<std::string> teardown(
      events.begin() + at(events, "teardown begin"), events.end());
  const std::vector<std::string> expected{
      "teardown begin",
      "destroyed di_lazy_test::I<2>",
      "destroyed di_lazy_test::I<1>",
      "destroyed di_lazy_test::I<0>",
      "destroyed di_lazy_test::Probe",
      "teardown end"};
  EXPECT_EQ(teardown, expected);
}

// A request admitted just before teardown is joined by it, whatever the
// interleaving: nothing is built after teardown took the built nodes.
TEST(LazyAsyncTest, RequestRacingTeardownIsJoined) {
  for (int i = 0; i < 2000; ++i) {
    t::Probe probe;
    {
      di::LazyContainer<t::LazySync> c{di::provide(probe)};
      std::latch go{2};
      std::thread requester([&] {
        go.arrive_and_wait();
        folly::coro::blockingWait(
            folly::coro::co_awaitTry(c.co_get<t::I<0>>()));
      });
      go.arrive_and_wait();
      folly::coro::blockingWait(folly::coro::co_cleanup(std::move(c)));
      requester.join();
      ASSERT_EQ(count(probe.log(), "+0"), count(probe.log(), "-0")) << i;
    }
  }
}

// 7 waits on 6, which waits for cancellation: teardown cancels both.
CO_TEST(LazyAsyncTest, RequesterWaitingOnADependencyGetsStartupErrorOnStop) {
  t::Probe probe;
  di::LazyContainer<t::LazyStop> c{di::provide(probe)};
  auto [inFlight, stopped] = co_await folly::coro::collectAll(
      folly::coro::co_awaitTry(c.co_get<t::I<7>>()),
      [&]() -> folly::coro::now_task<void> {
        co_await until([&] { return count(probe.log(), "waiting 6") == 1; });
        co_await folly::coro::co_cleanup(std::move(c));
      }());
  const auto* error = inFlight.tryGetExceptionObject<di::StartupError>();
  CO_ASSERT_NE(error, nullptr);
  EXPECT_NE(error->primary.get_exception<folly::OperationCancelled>(), nullptr);
}

CO_TEST(LazyAsyncTest, TeardownOnAnOwnedExecutorIsRejected) {
  di_exec_test::Trace trace;
  di::LazyContainer<t::LazyOn> c{
      di::LazyOptions{.teardownDeadline = std::chrono::seconds(5)},
      di::provide(trace)};
  co_await c.co_get<di_exec_test::IServer>();
  auto& io = c.get<di_exec_test::IoLoop>();
  // A refused teardown leaves the container intact, so it is torn down again.
  // NOLINTBEGIN(bugprone-use-after-move)
  auto result = co_await folly::coro::co_awaitTry(
      folly::coro::co_withExecutor(
          folly::getKeepAliveToken(io), folly::coro::co_cleanup(std::move(c))));
  const auto* error = result.tryGetExceptionObject<std::logic_error>();
  CO_ASSERT_NE(error, nullptr);
  EXPECT_THAT(error->what(), testing::HasSubstr("`di_exec_test::IoLoop`"));
  EXPECT_EQ(count(trace.state->log, "-server"), 0u);
  co_await folly::coro::co_cleanup(std::move(c));
  // NOLINTEND(bugprone-use-after-move)
  EXPECT_EQ(count(trace.state->log, "-io"), 1u);
}

TEST(LazyAsyncDeathTest, TeardownDeadlineBoundsBuildsInFlight) {
  EXPECT_DEATH(
      ({
        t::Probe probe;
        di::LazyContainer<t::LazyStubborn> c{
            di::LazyOptions{.teardownDeadline = std::chrono::milliseconds(50)},
            di::provide(probe)};
        folly::coro::blockingWait(
            folly::coro::collectAll(
                folly::coro::co_awaitTry(c.co_get<t::I<8>>()),
                [&]() -> folly::coro::now_task<void> {
                  co_await until(
                      [&] { return count(probe.log(), "stubborn 8") == 1; });
                  co_await folly::coro::co_cleanup(std::move(c));
                }()));
      }),
      "50ms teardown deadline; still building: `di_lazy_test::I<8>`");
}
