/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include <di/Errors.h>
#include <di/detail/Scheduler.h>
#include <folly/CancellationToken.h>
#include <folly/Executor.h>
#include <folly/Function.h>
#include <folly/OperationCancelled.h>
#include <folly/coro/Baton.h>
#include <folly/coro/Collect.h>
#include <folly/coro/CurrentExecutor.h>
#include <folly/coro/GtestHelpers.h>
#include <folly/coro/Sleep.h>
#include <folly/coro/Task.h>
#include <folly/coro/safe/NowTask.h>
#include <folly/executors/CPUThreadPoolExecutor.h>
#include <folly/portability/GMock.h>
#include <folly/portability/GTest.h>
#include <folly/synchronization/Baton.h>
#include <folly/system/ThreadId.h>

namespace di = facebook::di;
using di::detail::NodeId;
using di::detail::NodeSteps;
using di::detail::NodeTable;
using di::detail::ScheduleOptions;

namespace {

// A hand-built graph: depsOf[n] lists the nodes n depends on.
class TestGraph {
 public:
  explicit TestGraph(const std::vector<std::vector<std::uint32_t>>& depsOf)
      : reachable_(std::make_unique<bool[]>(depsOf.size())),
        height_(depsOf.size()),
        depth_(depsOf.size()) {
    const auto n = depsOf.size();
    std::vector<std::vector<std::uint32_t>> consumersOf(n);
    for (std::uint32_t node = 0; node < n; ++node) {
      depBegin_.push_back(static_cast<std::uint32_t>(deps_.size()));
      for (const std::uint32_t d : depsOf[node]) {
        deps_.push_back(d);
        consumersOf[d].push_back(node);
      }
      reachable_[node] = true;
      names_.push_back("n" + std::to_string(node));
    }
    depBegin_.push_back(static_cast<std::uint32_t>(deps_.size()));
    for (const auto& consumers : consumersOf) {
      consumerBegin_.push_back(static_cast<std::uint32_t>(consumers_.size()));
      consumers_.insert(consumers_.end(), consumers.begin(), consumers.end());
    }
    consumerBegin_.push_back(static_cast<std::uint32_t>(consumers_.size()));
    for (const auto& name : names_) {
      nameViews_.push_back(name);
    }
  }

  NodeTable table() const {
    return {
        .nodes = height_.size(),
        .depBegin = depBegin_.data(),
        .deps = deps_.data(),
        .consumerBegin = consumerBegin_.data(),
        .consumers = consumers_.data(),
        .reachable = reachable_.get(),
        .height = height_.data(),
        .depth = depth_.data(),
        .names = nameViews_.data(),
    };
  }

 private:
  std::vector<std::uint32_t> depBegin_;
  std::vector<std::uint32_t> deps_;
  std::vector<std::uint32_t> consumerBegin_;
  std::vector<std::uint32_t> consumers_;
  std::unique_ptr<bool[]> reachable_;
  std::vector<std::uint32_t> height_;
  std::vector<std::uint32_t> depth_;
  std::vector<std::string> names_;
  std::vector<std::string_view> nameViews_;
};

struct Fake {
  std::mutex mutex;
  // Nodes whose steps run on `pool` instead of the control executor.
  std::set<std::uint32_t> offloaded;
  folly::Executor* pool = nullptr;
  std::map<std::uint32_t, std::uint64_t> threads;
  std::map<std::uint32_t, folly::Baton<>*> blockingGates;
  std::atomic<int> blockingInFlight{0};
  std::atomic<int> maxBlockingInFlight{0};
  folly::coro::Baton* firstStarted = nullptr;
  std::vector<std::string> log;
  std::set<std::uint32_t> failBuild;
  std::set<std::uint32_t> failDestroy;
  std::map<std::uint32_t, folly::coro::Baton*> gates;
  int inFlight = 0;
  int maxInFlight = 0;
  // Posted when an offloaded node takes its executor.
  folly::coro::Baton* routed = nullptr;
  folly::Function<void(std::uint32_t)> onDestroy;
};

Fake& fake(void* container) {
  return *static_cast<Fake*>(container);
}

void syncBuild(void* container, NodeId id) {
  const std::uint32_t node = id.value;
  {
    auto& f = fake(container);
    const std::lock_guard lock(f.mutex);
    f.threads[node] = folly::getOSThreadID();
  }
  if (auto gate = fake(container).blockingGates.find(node);
      gate != fake(container).blockingGates.end()) {
    auto& f = fake(container);
    const int now = ++f.blockingInFlight;
    int seen = f.maxBlockingInFlight.load();
    while (now > seen &&
           !f.maxBlockingInFlight.compare_exchange_weak(seen, now)) {
    }
    if (f.firstStarted != nullptr) {
      f.firstStarted->post();
    }
    gate->second->wait();
    --f.blockingInFlight;
  }
  if (fake(container).failBuild.contains(node)) {
    throw std::runtime_error("boom " + std::to_string(node));
  }
  fake(container).log.push_back("build " + std::to_string(node));
}

folly::coro::movable_task<void> asyncBuild(void* container, NodeId id) {
  const std::uint32_t node = id.value;
  auto& f = fake(container);
  f.log.push_back("start " + std::to_string(node));
  f.maxInFlight = std::max(f.maxInFlight, ++f.inFlight);
  if (auto gate = f.gates.find(node); gate != f.gates.end()) {
    co_await *gate->second;
  }
  --f.inFlight;
  if (f.failBuild.contains(node)) {
    throw std::runtime_error("boom " + std::to_string(node));
  }
  f.log.push_back("build " + std::to_string(node));
}

// Suspends until the build is cancelled.
folly::coro::movable_task<void> awaitCancellation(void* container, NodeId id) {
  const std::uint32_t node = id.value;
  folly::coro::Baton cancelled;
  const folly::CancellationCallback onCancel(
      co_await folly::coro::co_current_cancellation_token,
      [&] { cancelled.post(); });
  co_await cancelled;
  fake(container).log.push_back("cancelled " + std::to_string(node));
  throw folly::OperationCancelled{};
}

folly::coro::movable_task<void> cleanup(void* container, NodeId id) {
  const std::uint32_t node = id.value;
  fake(container).log.push_back("cleanup " + std::to_string(node));
  co_return;
}

void destroy(void* container, NodeId id) {
  const std::uint32_t node = id.value;
  if (fake(container).failDestroy.contains(node)) {
    throw std::runtime_error("boom destroy " + std::to_string(node));
  }
  fake(container).log.push_back("destroy " + std::to_string(node));
  if (fake(container).onDestroy) {
    fake(container).onDestroy(node);
  }
}

folly::Executor::KeepAlive<> routeToPool(void* container, NodeId id) {
  auto& f = fake(container);
  if (!f.offloaded.contains(id.value)) {
    return {};
  }
  if (f.routed != nullptr) {
    f.routed->post();
  }
  return folly::getKeepAliveToken(f.pool);
}

constexpr NodeSteps kSync{.build = &syncBuild, .destroy = &destroy};
constexpr NodeSteps kRouted{
    .build = &syncBuild,
    .destroy = &destroy,
    .executor = &routeToPool};
constexpr NodeSteps kAsync{.buildAsync = &asyncBuild, .destroy = &destroy};
constexpr NodeSteps kAwaitCancellation{
    .buildAsync = &awaitCancellation,
    .destroy = &destroy};
constexpr NodeSteps kCleanup{
    .build = &syncBuild,
    .cleanupAsync = &cleanup,
    .destroy = &destroy};

// Counts the KeepAlives held on it; never runs anything.
class CountingExecutor : public folly::Executor {
 public:
  void add(folly::Func) override {}
  int held() const {
    return held_.load();
  }

 protected:
  bool keepAliveAcquire() noexcept override {
    ++held_;
    return true;
  }
  void keepAliveRelease() noexcept override {
    --held_;
  }

 private:
  std::atomic<int> held_{0};
};

folly::coro::now_task<ScheduleOptions> currentOptions(
    std::optional<std::size_t> cap = std::nullopt) {
  co_return ScheduleOptions{
      .control =
          folly::getKeepAliveToken(co_await folly::coro::co_current_executor),
      .maxConcurrentAsync = cap};
}

std::size_t at(const std::vector<std::string>& log, std::string_view entry) {
  return static_cast<std::size_t>(
      std::find(log.begin(), log.end(), entry) - log.begin());
}

// 0 <- {1, 2} <- 3
const std::vector<std::vector<std::uint32_t>> kDiamond{{}, {0}, {0}, {1, 2}};

} // namespace

CO_TEST(SchedulerTest, BuildRespectsDependencies) {
  const TestGraph graph(kDiamond);
  const std::vector<NodeSteps> ops{kSync, kAsync, kSync, kSync};
  Fake f;
  const auto built = co_await di::detail::runBuild(
      graph.table(), ops, &f, co_await currentOptions());
  EXPECT_EQ(built.size(), 4u);
  EXPECT_LT(at(f.log, "build 0"), at(f.log, "build 1"));
  EXPECT_LT(at(f.log, "build 0"), at(f.log, "build 2"));
  EXPECT_LT(at(f.log, "build 1"), at(f.log, "build 3"));
  EXPECT_LT(at(f.log, "build 2"), at(f.log, "build 3"));
}

CO_TEST(SchedulerTest, TeardownRespectsDependents) {
  const TestGraph graph(kDiamond);
  const std::vector<NodeSteps> ops{kCleanup, kSync, kSync, kCleanup};
  Fake f;
  const auto built = co_await di::detail::runBuild(
      graph.table(), ops, &f, co_await currentOptions());
  f.log.clear();
  co_await di::detail::runTeardown(
      graph.table(), ops, &f, co_await currentOptions(), built);
  EXPECT_EQ(f.log.size(), 6u);
  EXPECT_LT(at(f.log, "cleanup 3"), at(f.log, "destroy 3"));
  EXPECT_LT(at(f.log, "destroy 3"), at(f.log, "destroy 1"));
  EXPECT_LT(at(f.log, "destroy 3"), at(f.log, "destroy 2"));
  EXPECT_LT(at(f.log, "destroy 1"), at(f.log, "cleanup 0"));
  EXPECT_LT(at(f.log, "destroy 2"), at(f.log, "cleanup 0"));
  EXPECT_LT(at(f.log, "cleanup 0"), at(f.log, "destroy 0"));
}

CO_TEST(SchedulerTest, FailureRollsBackBuiltNodes) {
  const TestGraph graph({{}, {0}, {1}, {2}});
  const std::vector<NodeSteps> ops(4, kSync);
  Fake f;
  f.failBuild = {2};
  auto result = co_await folly::coro::co_awaitTry(
      di::detail::runBuild(graph.table(), ops, &f, co_await currentOptions()));
  const auto* error = result.tryGetExceptionObject<di::StartupError>();
  CO_ASSERT_NE(error, nullptr);
  EXPECT_THAT(error->what(), testing::HasSubstr("`n2`"));
  EXPECT_STREQ(
      error->primary.get_exception<std::runtime_error>()->what(), "boom 2");
  EXPECT_TRUE(error->secondary.empty());
  const std::vector<std::string> expected{
      "build 0", "build 1", "destroy 1", "destroy 0"};
  EXPECT_EQ(f.log, expected);
}

CO_TEST(SchedulerTest, TeardownContinuesPastFailures) {
  const TestGraph graph({{}, {0}, {1}});
  const std::vector<NodeSteps> ops(3, kSync);
  Fake f;
  f.failDestroy = {1};
  const auto built = co_await di::detail::runBuild(
      graph.table(), ops, &f, co_await currentOptions());
  f.log.clear();
  auto result = co_await folly::coro::co_awaitTry(
      di::detail::runTeardown(
          graph.table(), ops, &f, co_await currentOptions(), built));
  const auto* error = result.tryGetExceptionObject<di::ShutdownError>();
  CO_ASSERT_NE(error, nullptr);
  EXPECT_STREQ(
      error->primary.get_exception<std::runtime_error>()->what(),
      "boom destroy 1");
  const std::vector<std::string> expected{"destroy 2", "destroy 0"};
  EXPECT_EQ(f.log, expected);
}

CO_TEST(SchedulerTest, AsyncNodesRunConcurrently) {
  const TestGraph graph({{}, {}});
  const std::vector<NodeSteps> ops{kAsync, kAsync};
  Fake f;
  folly::coro::Baton gate0;
  folly::coro::Baton gate1;
  f.gates = {{0, &gate0}, {1, &gate1}};
  auto releaseWhenBothStarted = [&]() -> folly::coro::now_task<void> {
    for (int i = 0; i < 100 && f.inFlight < 2; ++i) {
      co_await folly::coro::co_reschedule_on_current_executor;
    }
    EXPECT_EQ(f.inFlight, 2);
    gate0.post();
    gate1.post();
  };
  auto [built, unused] = co_await folly::coro::collectAll(
      di::detail::runBuild(graph.table(), ops, &f, co_await currentOptions()),
      releaseWhenBothStarted());
  EXPECT_EQ(built.size(), 2u);
  EXPECT_EQ(f.maxInFlight, 2);
}

CO_TEST(SchedulerTest, MaxConcurrencyCap) {
  const TestGraph graph({{}, {}});
  const std::vector<NodeSteps> ops{kAsync, kAsync};
  Fake f;
  folly::coro::Baton gate0;
  folly::coro::Baton gate1;
  f.gates = {{0, &gate0}, {1, &gate1}};
  auto releaseAfterSettling = [&]() -> folly::coro::now_task<void> {
    for (int i = 0; i < 100; ++i) {
      co_await folly::coro::co_reschedule_on_current_executor;
    }
    EXPECT_EQ(f.inFlight, 1);
    gate0.post();
    gate1.post();
  };
  auto [built, unused] = co_await folly::coro::collectAll(
      di::detail::runBuild(graph.table(), ops, &f, co_await currentOptions(1)),
      releaseAfterSettling());
  EXPECT_EQ(built.size(), 2u);
  EXPECT_EQ(f.maxInFlight, 1);
}

// A factory's first segment (where its I/O starts) runs before sync work that
// became ready in the same pass.
CO_TEST(SchedulerTest, AsyncWorkStartsBeforeReadySyncWork) {
  const TestGraph graph({{}, {}});
  const std::vector<NodeSteps> ops{kAsync, kSync};
  Fake f;
  const auto built = co_await di::detail::runBuild(
      graph.table(), ops, &f, co_await currentOptions());
  EXPECT_LT(at(f.log, "start 0"), at(f.log, "build 1"));
}

// Each step finishes before the scheduler resumes from launching it.
CO_TEST(SchedulerTest, AsyncChainThatNeverSuspends) {
  const TestGraph graph({{}, {0}, {1}});
  const std::vector<NodeSteps> ops(
      3,
      {.buildAsync = &asyncBuild,
       .cleanupAsync = &cleanup,
       .destroy = &destroy});
  Fake f;
  const auto built = co_await di::detail::runBuild(
      graph.table(), ops, &f, co_await currentOptions());
  EXPECT_EQ(built.size(), 3u);
  co_await di::detail::runTeardown(
      graph.table(), ops, &f, co_await currentOptions(), built);
  for (const std::string node : {"0", "1", "2"}) {
    EXPECT_EQ(std::count(f.log.begin(), f.log.end(), "destroy " + node), 1)
        << node;
  }
}

CO_TEST(SchedulerTest, FailureCancelsInFlightFactories) {
  const TestGraph graph({{}, {}});
  const std::vector<NodeSteps> ops{kAwaitCancellation, kSync};
  Fake f;
  f.failBuild = {1};
  auto result = co_await folly::coro::co_awaitTry(
      di::detail::runBuild(graph.table(), ops, &f, co_await currentOptions()));
  const auto* error = result.tryGetExceptionObject<di::StartupError>();
  CO_ASSERT_NE(error, nullptr);
  EXPECT_STREQ(
      error->primary.get_exception<std::runtime_error>()->what(), "boom 1");
  EXPECT_TRUE(error->secondary.empty());
  const std::vector<std::string> expected{"cancelled 0"};
  EXPECT_EQ(f.log, expected);
}

CO_TEST(SchedulerTest, StepsRunOnTheirExecutorAndCompleteOnControl) {
  const TestGraph graph({{}, {0}, {1}});
  const std::vector<NodeSteps> ops(3, kRouted);
  folly::CPUThreadPoolExecutor pool(1);
  Fake f;
  f.pool = &pool;
  f.offloaded = {1};
  co_await di::detail::runBuild(
      graph.table(), ops, &f, co_await currentOptions());
  EXPECT_NE(f.threads.at(1), f.threads.at(0));
  EXPECT_EQ(f.threads.at(2), f.threads.at(0));
}

CO_TEST(SchedulerTest, OffloadedStepsRespectTheCap) {
  const TestGraph graph({{}, {}});
  const std::vector<NodeSteps> ops(2, kRouted);
  folly::CPUThreadPoolExecutor pool(2);
  folly::Baton<> gate0;
  folly::Baton<> gate1;
  folly::coro::Baton started;
  Fake f;
  f.pool = &pool;
  f.offloaded = {0, 1};
  f.blockingGates = {{0, &gate0}, {1, &gate1}};
  f.firstStarted = &started;
  auto releaseAfterOneStarted = [&]() -> folly::coro::now_task<void> {
    co_await started;
    // Time for a second step to start, if the cap let it.
    co_await folly::coro::sleep(std::chrono::milliseconds(50));
    EXPECT_EQ(f.blockingInFlight.load(), 1);
    gate0.post();
    gate1.post();
  };
  co_await folly::coro::collectAll(
      di::detail::runBuild(graph.table(), ops, &f, co_await currentOptions(1)),
      releaseAfterOneStarted());
  EXPECT_EQ(f.maxBlockingInFlight.load(), 1);
}

// 2 runs on an executor that 1 stands for (as an event loop node would). 2 is
// ready, holding its executor, when 0 fails; the cap kept it from launching.
// The rollback destroys 1, which must not wait on 2's KeepAlive.
CO_TEST(SchedulerTest, RollbackReleasesExecutorsOfNodesNeverLaunched) {
  const TestGraph graph({{}, {}, {1}});
  const std::vector<NodeSteps> ops{kAsync, kSync, kRouted};
  CountingExecutor executor;
  folly::coro::Baton routed;
  Fake f;
  f.pool = &executor;
  f.offloaded = {2};
  f.routed = &routed;
  f.gates = {{0, &routed}};
  f.failBuild = {0};
  int heldAtDestroy = -1;
  f.onDestroy = [&](std::uint32_t node) {
    if (node == 1) {
      heldAtDestroy = executor.held();
    }
  };
  auto result = co_await folly::coro::co_awaitTry(
      di::detail::runBuild(graph.table(), ops, &f, co_await currentOptions(1)));
  EXPECT_TRUE(result.hasException<di::StartupError>());
  EXPECT_EQ(heldAtDestroy, 0);
}
