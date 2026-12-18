/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <algorithm>
#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include <di/Errors.h>
#include <di/Observer.h>
#include <di/tests/TestBaseModules.h>
#include <folly/coro/Baton.h>
#include <folly/coro/BlockingWait.h>
#include <folly/coro/Cleanup.h>
#include <folly/coro/GtestHelpers.h>
#include <folly/coro/Task.h>
#include <folly/coro/safe/NowTask.h>
#include <folly/portability/GTest.h>
#include <gtest/gtest-spi.h>

namespace di = facebook::di;
namespace t = di_testc;
using di::testing::TestContainer;

namespace {

// Counts co_cleanup steps by key.
class CleanupLog final : public di::Observer {
 public:
  std::size_t count(std::string_view key) const {
    const std::lock_guard lock(mutex_);
    return static_cast<std::size_t>(
        std::count(cleaned_.begin(), cleaned_.end(), key));
  }

  void onBuildBegin(const di::GraphEvent&) noexcept override {}
  void onBuildEnd(
      const di::GraphEvent&,
      const folly::exception_wrapper*) noexcept override {}
  void onTeardownBegin(const di::GraphEvent&) noexcept override {}
  void onTeardownEnd(
      const di::GraphEvent&,
      const folly::exception_wrapper*) noexcept override {}
  void onNodeBuildStarted(const di::NodeEvent&) noexcept override {}
  void onNodeBuildFinished(const di::NodeEvent&) noexcept override {}
  void onNodeBuildFailed(
      const di::NodeEvent&,
      const folly::exception_wrapper&) noexcept override {}
  void onDrainStarted(const di::NodeEvent&) noexcept override {}
  void onBackgroundDrained(const di::NodeEvent&) noexcept override {}
  void onCleanupStarted(const di::NodeEvent& e) noexcept override {
    const std::lock_guard lock(mutex_);
    cleaned_.emplace_back(e.key);
  }
  void onCleanupFinished(const di::NodeEvent&) noexcept override {}
  void onDestroyStarted(const di::NodeEvent&) noexcept override {}
  void onDestroyed(const di::NodeEvent&) noexcept override {}

 private:
  mutable std::mutex mutex_;
  std::vector<std::string> cleaned_;
};

std::thread::id fetcherThread(const t::AsyncProbe& probe) {
  const std::lock_guard lock(probe.state->mutex);
  return probe.state->fetcherThread;
}

} // namespace

TEST(TestContainerLifecycleTest, SyncGetRunsAsyncFactoriesOnTheTestThread) {
  t::AsyncProbe probe;
  TestContainer<t::AsyncBase> c;
  c.provide(probe);
  EXPECT_EQ(c.get<t::IFetcher>().fetch(), 7);
  EXPECT_EQ(fetcherThread(probe), std::this_thread::get_id());
}

CO_TEST(TestContainerLifecycleTest, CoGetUsesTheCoTestExecutor) {
  t::AsyncProbe probe;
  auto log = std::make_shared<CleanupLog>();
  TestContainer<t::AsyncBase> c{{.observer = log}};
  c.provide(probe);
  EXPECT_EQ((co_await c.co_get<t::IFetcher>()).fetch(), 7);
  EXPECT_EQ(fetcherThread(probe), std::this_thread::get_id());
  co_await folly::coro::co_cleanup(std::move(c));
  EXPECT_EQ(log->count("di_testc::ICache"), 1u);
}

TEST(TestContainerLifecycleTest, ProductionExecutorRunsOffTheTestThread) {
  t::AsyncProbe probe;
  TestContainer<t::AsyncBase> c{
      {.executor = di::testing::productionExecutor()}};
  c.provide(probe);
  EXPECT_EQ(c.get<t::IFetcher>().fetch(), 7);
  EXPECT_NE(fetcherThread(probe), std::this_thread::get_id());
}

CO_TEST(TestContainerLifecycleTest, MixingSyncAndAsyncFirstUseThrows) {
  t::AsyncProbe probe;
  TestContainer<t::AsyncBase> c;
  c.provide(probe);
  co_await c.co_get<t::IFetcher>();
  try {
    c.get<t::IFetcher>();
    ADD_FAILURE() << "get<>() after co_get<>() must throw";
  } catch (const std::logic_error& e) {
    const std::string what = e.what();
    EXPECT_NE(what.find("di: get<"), std::string::npos) << what;
    EXPECT_NE(what.find("co_get"), std::string::npos) << what;
  }
  co_await folly::coro::co_cleanup(std::move(c));
}

TEST(TestContainerLifecycleTest, HangIsReportedAsATestFailure) {
  EXPECT_NONFATAL_FAILURE_ON_ALL_THREADS(
      {
        t::AsyncProbe probe;
        folly::coro::Baton gate;
        probe.state->gate = &gate;
        TestContainer<t::AsyncBase> c{
            {.hangThreshold = std::chrono::milliseconds(5)}};
        c.provide(probe);
        std::thread release([&] {
          std::this_thread::sleep_for(std::chrono::milliseconds(50));
          gate.post();
        });
        c.get<t::IFetcher>();
        release.join();
      },
      "di: steps in flight too long");
}

TEST(
    TestContainerLifecycleDeathTest,
    CoGetContainerDestroyedWithoutCleanupDies) {
  EXPECT_DEATH(
      folly::coro::blockingWait([]() -> folly::coro::now_task<void> {
        t::AsyncProbe probe;
        TestContainer<t::AsyncBase> c;
        c.provide(probe);
        co_await c.co_get<t::IFetcher>();
      }()),
      "destroyed without its teardown");
}

// A container a synchronous get resolved can still be torn down with
// co_cleanup from a coroutine.
CO_TEST(TestContainerLifecycleTest, CoCleanupAfterSyncGetTearsDown) {
  t::AsyncProbe probe;
  auto log = std::make_shared<CleanupLog>();
  TestContainer<t::AsyncBase> c{{.observer = log}};
  c.provide(probe);
  EXPECT_EQ(c.get<t::IFetcher>().fetch(), 7);
  co_await folly::coro::co_cleanup(std::move(c));
  EXPECT_EQ(log->count("di_testc::ICache"), 1u);
}

// Nothing was built, so there is nothing to tear down.
CO_TEST(TestContainerLifecycleTest, CoGetThatBuiltNothingDestroysQuietly) {
  TestContainer<t::NoDefaultBase> c;
  EXPECT_THROW(co_await c.co_get<t::IUser>(), std::logic_error);
}

TEST(TestContainerLifecycleTest, ResolvingAfterTeardownThrowsStoppedError) {
  t::AsyncProbe probe;
  TestContainer<t::AsyncBase> c;
  c.provide(probe);
  c.get<t::IFetcher>();
  // co_cleanup tears the container down in place; the object stays valid.
  // NOLINTBEGIN(bugprone-use-after-move)
  folly::coro::blockingWait(folly::coro::co_cleanup(std::move(c)));
  EXPECT_THROW(c.get<t::IFetcher>(), di::StoppedError);
  // NOLINTEND(bugprone-use-after-move)
}

TEST(TestContainerLifecycleTest, ConcurrentFirstResolutionWithAnExecutor) {
  t::AsyncProbe probe;
  TestContainer<t::AsyncBase> c{
      {.executor = di::testing::productionExecutor()}};
  c.provide(probe);
  std::vector<std::thread> threads;
  std::atomic<int> sevens{0};
  for (int i = 0; i < 8; ++i) {
    threads.emplace_back([&] { sevens += c.get<t::IFetcher>().fetch() == 7; });
  }
  for (auto& thread : threads) {
    thread.join();
  }
  EXPECT_EQ(sevens, 8);
}

// A fixture member co_get resolved and the body tore down.
class TestContainerFixtureTest : public testing::Test {
 protected:
  t::AsyncProbe probe_;
  TestContainer<t::AsyncBase> c_;
};

CO_TEST_F(TestContainerFixtureTest, MemberTornDownInTheBody) {
  c_.provide(probe_);
  EXPECT_EQ((co_await c_.co_get<t::IFetcher>()).fetch(), 7);
  co_await folly::coro::co_cleanup(std::move(c_));
}
