/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include <di/ContainerImpl.h>
#include <di/Errors.h>
#include <di/Graph.h>
#include <di/GraphInfo.h>
#include <di/Observer.h>
#include <di/tests/AsyncTestModules.h>
#include <di/tests/ExecutionModules.h>
#include <folly/coro/Baton.h>
#include <folly/coro/Cleanup.h>
#include <folly/coro/Collect.h>
#include <folly/coro/GtestHelpers.h>
#include <folly/coro/Sleep.h>
#include <folly/coro/Task.h>
#include <folly/portability/GTest.h>
#include <folly/synchronization/Baton.h>

namespace t = di_async_test;
namespace di = facebook::di;

namespace di_observer_test {
// Posted by a watcher once it has seen the destructor running.
struct Seen {
  std::shared_ptr<folly::Baton<>> baton = std::make_shared<folly::Baton<>>();
};
// A destructor that waits until another thread has seen it running.
struct WaitsToBeSeen {
  explicit WaitsToBeSeen(const Seen& seen) : seen_(seen) {}
  ~WaitsToBeSeen() {
    seen_.baton->try_wait_for(std::chrono::seconds(10));
  }

 private:
  Seen seen_;
};
struct SlowTeardownModule
    : di::Module<
          di::Instance<Seen>,
          di::Bind<WaitsToBeSeen, WaitsToBeSeen, di::Ctor<const Seen&>>> {};
} // namespace di_observer_test

template class facebook::di::Container<di_observer_test::SlowTeardownModule>;

namespace {

// Records every event as text; counts overlapping calls.
class Recorder final : public di::Observer {
 public:
  struct Shared {
    std::mutex mutex;
    std::vector<std::string> events;
    std::atomic<int> inside{0};
    std::atomic<int> maxInside{0};
  };

  Recorder(std::shared_ptr<Shared> shared, std::string tag)
      : shared_(std::move(shared)), tag_(std::move(tag)) {}

  void onBuildBegin(const di::GraphEvent&) noexcept override {
    add("build begin");
  }
  void onBuildEnd(
      const di::GraphEvent&,
      const folly::exception_wrapper* error) noexcept override {
    add(error == nullptr ? "build end" : "build failed");
  }
  void onTeardownBegin(const di::GraphEvent&) noexcept override {
    add("teardown begin");
  }
  void onTeardownEnd(
      const di::GraphEvent&,
      const folly::exception_wrapper*) noexcept override {
    add("teardown end");
  }
  void onNodeBuildStarted(const di::NodeEvent& e) noexcept override {
    add("start " + std::string(e.key));
  }
  void onNodeBuildFinished(const di::NodeEvent& e) noexcept override {
    add("done " + std::string(e.key));
  }
  void onNodeBuildFailed(
      const di::NodeEvent& e,
      const folly::exception_wrapper& error) noexcept override {
    add("failed " + std::string(e.key) + ": " + error.what().toStdString());
  }
  void onDrainStarted(const di::NodeEvent& e) noexcept override {
    add("drain start " + std::string(e.key));
  }
  void onBackgroundDrained(const di::NodeEvent& e) noexcept override {
    add("drained " + std::string(e.key));
  }
  void onCleanupStarted(const di::NodeEvent& e) noexcept override {
    add("cleanup start " + std::string(e.key));
  }
  void onCleanupFinished(const di::NodeEvent& e) noexcept override {
    add("cleanup done " + std::string(e.key));
  }
  void onDestroyStarted(const di::NodeEvent& e) noexcept override {
    add("destroy start " + std::string(e.key));
  }
  void onDestroyed(const di::NodeEvent& e) noexcept override {
    add("destroyed " + std::string(e.key));
  }

 private:
  void add(const std::string& event) {
    const int now = ++shared_->inside;
    int seen = shared_->maxInside.load();
    while (now > seen && !shared_->maxInside.compare_exchange_weak(seen, now)) {
    }
    {
      const std::lock_guard lock(shared_->mutex);
      shared_->events.push_back(tag_.empty() ? event : tag_ + " " + event);
    }
    --shared_->inside;
  }

  std::shared_ptr<Shared> shared_;
  std::string tag_;
};

// Records which run every event belongs to, and the graph events' payload.
class RunRecorder final : public di::Observer {
 public:
  std::mutex mutex;
  std::vector<const void*> instances;
  std::vector<std::string> modules;
  const di::GraphInfo* graph = nullptr;
  const di::RunningSteps* running = nullptr;

  void onBuildBegin(const di::GraphEvent& e) noexcept override {
    graph = e.graph;
    running = e.running;
    add(e.instance, e.module);
  }
  void onBuildEnd(
      const di::GraphEvent& e,
      const folly::exception_wrapper*) noexcept override {
    add(e.instance, e.module);
  }
  void onTeardownBegin(const di::GraphEvent& e) noexcept override {
    add(e.instance, e.module);
  }
  void onTeardownEnd(
      const di::GraphEvent& e,
      const folly::exception_wrapper*) noexcept override {
    add(e.instance, e.module);
  }
  void onNodeBuildStarted(const di::NodeEvent& e) noexcept override {
    add(e.instance, e.module);
  }
  void onNodeBuildFinished(const di::NodeEvent& e) noexcept override {
    add(e.instance, e.module);
  }
  void onNodeBuildFailed(
      const di::NodeEvent& e,
      const folly::exception_wrapper&) noexcept override {
    add(e.instance, e.module);
  }
  void onDrainStarted(const di::NodeEvent& e) noexcept override {
    add(e.instance, e.module);
  }
  void onBackgroundDrained(const di::NodeEvent& e) noexcept override {
    add(e.instance, e.module);
  }
  void onCleanupStarted(const di::NodeEvent& e) noexcept override {
    add(e.instance, e.module);
  }
  void onCleanupFinished(const di::NodeEvent& e) noexcept override {
    add(e.instance, e.module);
  }
  void onDestroyStarted(const di::NodeEvent& e) noexcept override {
    add(e.instance, e.module);
  }
  void onDestroyed(const di::NodeEvent& e) noexcept override {
    add(e.instance, e.module);
  }

 private:
  void add(const void* instance, std::string_view module) {
    const std::lock_guard lock(mutex);
    instances.push_back(instance);
    modules.emplace_back(module);
  }
};

std::size_t at(const std::vector<std::string>& events, const std::string& e) {
  return static_cast<std::size_t>(
      std::find(events.begin(), events.end(), e) - events.begin());
}

std::string key(int k) {
  return "di_async_test::I<" + std::to_string(k) + ">";
}

} // namespace

CO_TEST(ObserverTest, EventsArriveInLifecycleOrder) {
  auto shared = std::make_shared<Recorder::Shared>();
  t::Probe probe;
  di::Container<t::MixedModule> c{di::provide(probe)};
  co_await c.co_build(
      {.observer = std::make_shared<Recorder>(shared, std::string())});
  co_await folly::coro::co_cleanup(std::move(c));
  const auto& events = shared->events;
  EXPECT_EQ(events.front(), "build begin");
  for (int k = 0; k < 6; ++k) {
    EXPECT_LT(at(events, "start " + key(k)), at(events, "done " + key(k)));
    EXPECT_LT(at(events, "done " + key(k)), at(events, "build end"));
    for (const int d : t::kMixedDeps[k]) {
      EXPECT_LT(at(events, "done " + key(d)), at(events, "start " + key(k)));
    }
  }
  EXPECT_LT(at(events, "build end"), at(events, "teardown begin"));
  EXPECT_LT(
      at(events, "cleanup start " + key(4)),
      at(events, "cleanup done " + key(4)));
  EXPECT_LT(
      at(events, "cleanup done " + key(4)), at(events, "destroyed " + key(4)));
  EXPECT_LT(
      at(events, "destroyed " + key(5)), at(events, "cleanup start " + key(4)));
  EXPECT_EQ(events.back(), "teardown end");
}

CO_TEST(ObserverTest, ThreeObserversComposeInOrder) {
  auto shared = std::make_shared<Recorder::Shared>();
  di_exec_test::Trace trace;
  di::Container<di_exec_test::ExecModule> c{di::provide(trace)};
  co_await c.co_build(
      {.observer = std::make_shared<di::Observers>(
           std::vector<std::shared_ptr<di::Observer>>{
               std::make_shared<Recorder>(shared, "a"),
               std::make_shared<Recorder>(shared, "b"),
               std::make_shared<Recorder>(shared, "c")})});
  co_await folly::coro::co_cleanup(std::move(c));
  const auto& events = shared->events;
  CO_ASSERT_EQ(events.size() % 3, 0u);
  for (std::size_t i = 0; i < events.size(); i += 3) {
    EXPECT_EQ(events[i].substr(2), events[i + 1].substr(2)) << i;
    EXPECT_EQ(events[i + 1].substr(2), events[i + 2].substr(2)) << i;
    EXPECT_EQ(events[i][0], 'a');
    EXPECT_EQ(events[i + 1][0], 'b');
    EXPECT_EQ(events[i + 2][0], 'c');
  }
  EXPECT_EQ(shared->maxInside.load(), 1);
}

CO_TEST(ObserverTest, FailedNodeReportsItsError) {
  auto shared = std::make_shared<Recorder::Shared>();
  t::Probe probe;
  probe.state->failAt = 3;
  di::Container<t::MixedModule> c{di::provide(probe)};
  auto result = co_await folly::coro::co_awaitTry(c.co_build(
      {.observer = std::make_shared<Recorder>(shared, std::string())}));
  EXPECT_TRUE(result.hasException<di::StartupError>());
  const auto& events = shared->events;
  EXPECT_LT(
      at(events, "failed " + key(3) + ": di_async_test::Injected: injected 3"),
      events.size());
  EXPECT_EQ(events.back(), "build failed");
}

CO_TEST(ObserverTest, EventsCarryTheirRun) {
  auto recorder = std::make_shared<RunRecorder>();
  t::Probe probe;
  di::Container<t::MixedModule> first{di::provide(probe)};
  di::Container<t::MixedModule> second{di::provide(probe)};
  const void* const firstRun = &first;
  const void* const secondRun = &second;
  co_await first.co_build({.observer = recorder});
  co_await folly::coro::co_cleanup(std::move(first));
  const std::size_t split = recorder->instances.size();
  co_await second.co_build({.observer = recorder});
  co_await folly::coro::co_cleanup(std::move(second));
  for (std::size_t i = 0; i < recorder->instances.size(); ++i) {
    EXPECT_EQ(recorder->instances[i], i < split ? firstRun : secondRun) << i;
    EXPECT_EQ(recorder->modules[i], "di_async_test::MixedModule") << i;
  }
}

CO_TEST(ObserverTest, GraphEventsCarryGraphAndRunningSteps) {
  auto recorder = std::make_shared<RunRecorder>();
  t::Probe probe;
  folly::coro::Baton gate;
  probe.state->gates[1] = &gate;
  di::Container<t::MixedModule> c{di::provide(probe)};
  std::vector<di::RunningStep> running;
  co_await folly::coro::collectAll(
      c.co_build({.observer = recorder}),
      [&]() -> folly::coro::movable_task<void> {
        for (int i = 0; i < 5000; ++i) {
          {
            const std::lock_guard lock(probe.state->mutex);
            if (probe.state->inFlight.contains(1)) {
              break;
            }
          }
          co_await folly::coro::sleep(std::chrono::milliseconds(1));
        }
        running = recorder->running->snapshot();
        gate.post();
      }());
  EXPECT_EQ(recorder->graph, &di::graphInfo<t::MixedModule>());
  std::uint32_t node = 0;
  for (std::uint32_t n = 0; n < recorder->graph->nodes.size(); ++n) {
    if (recorder->graph->nodes[n].key == key(1)) {
      node = n;
    }
  }
  const auto step = std::find_if(
      running.begin(), running.end(), [&](auto& s) { return s.node == node; });
  CO_ASSERT_NE(step, running.end());
  EXPECT_NE(step->thread, 0u);
  co_await folly::coro::co_cleanup(std::move(c));
}

namespace {

// Snapshots the running steps from its own thread for as long as teardown
// runs.
class TeardownWatcher final : public di::Observer {
 public:
  explicit TeardownWatcher(di_observer_test::Seen signal)
      : signal_(std::move(signal)) {}
  void onBuildBegin(const di::GraphEvent&) noexcept override {}
  void onBuildEnd(
      const di::GraphEvent&,
      const folly::exception_wrapper*) noexcept override {}
  void onNodeBuildStarted(const di::NodeEvent&) noexcept override {}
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
  void onTeardownBegin(const di::GraphEvent& e) noexcept override {
    poller_ = std::thread([this, running = e.running] {
      bool posted = false;
      while (!done_) {
        for (const di::RunningStep& step : running->snapshot()) {
          const std::lock_guard lock(mutex_);
          seen_.insert(step.executor);
        }
        if (!posted && !seen().empty()) {
          signal_.baton->post();
          posted = true;
        }
        std::this_thread::yield();
      }
    });
  }
  void onTeardownEnd(
      const di::GraphEvent&,
      const folly::exception_wrapper*) noexcept override {
    done_ = true;
    poller_.join();
  }
  std::set<std::string> seen() {
    const std::lock_guard lock(mutex_);
    return seen_;
  }

 private:
  di_observer_test::Seen signal_;
  std::thread poller_;
  std::atomic<bool> done_{false};
  std::mutex mutex_;
  std::set<std::string> seen_;
};

} // namespace

CO_TEST(ObserverTest, DestructorTeardownShowsTheDestroyingStep) {
  di_observer_test::Seen seen;
  auto watcher = std::make_shared<TeardownWatcher>(seen);
  {
    di::Container<di_observer_test::SlowTeardownModule> c{di::provide(seen)};
    co_await c.co_build({.observer = watcher});
  }
  const std::set<std::string> expected{"the destroying thread"};
  EXPECT_EQ(watcher->seen(), expected);
}

// A graph with no async teardown step may be torn down by its destructor.
CO_TEST(ObserverTest, DestructorTeardownEmitsEvents) {
  auto shared = std::make_shared<Recorder::Shared>();
  t::Probe probe;
  {
    di::Container<t::AsyncBuildOnly> c{di::provide(probe)};
    co_await c.co_build(
        {.observer = std::make_shared<Recorder>(shared, std::string())});
  }
  const auto& events = shared->events;
  EXPECT_LT(at(events, "build end"), at(events, "teardown begin"));
  for (int k = 0; k < 4; ++k) {
    EXPECT_LT(
        at(events, "teardown begin"), at(events, "destroy start " + key(k)));
    EXPECT_LT(
        at(events, "destroy start " + key(k)),
        at(events, "destroyed " + key(k)));
  }
  for (const int d : {0, 1, 2}) {
    EXPECT_LT(
        at(events, "destroyed " + key(3)),
        at(events, "destroy start " + key(d)));
  }
  EXPECT_EQ(events.back(), "teardown end");
}

CO_TEST(ObserverTest, TeardownEmitsDrainAndDestroyStarts) {
  auto shared = std::make_shared<Recorder::Shared>();
  t::Probe probe;
  {
    di::Container<t::BackgroundModule> c{di::provide(probe)};
    co_await c.co_build(
        {.observer = std::make_shared<Recorder>(shared, std::string())});
    co_await folly::coro::co_cleanup(std::move(c));
  }
  {
    di::Container<t::MixedModule> c{di::provide(probe)};
    co_await c.co_build(
        {.observer = std::make_shared<Recorder>(shared, std::string())});
    co_await folly::coro::co_cleanup(std::move(c));
  }
  const auto& events = shared->events;
  EXPECT_LT(
      at(events, "drain start " + key(1)), at(events, "drained " + key(1)));
  EXPECT_LT(
      at(events, "drained " + key(1)), at(events, "destroy start " + key(1)));
  EXPECT_LT(
      at(events, "destroy start " + key(0)), at(events, "destroyed " + key(0)));
  EXPECT_LT(
      at(events, "cleanup done " + key(4)),
      at(events, "destroy start " + key(4)));
  EXPECT_LT(
      at(events, "destroy start " + key(4)), at(events, "destroyed " + key(4)));
}

// Drain, async cleanup and plain destructor nodes each announce their
// destructor exactly once in an awaited teardown.
template <class Module>
folly::coro::movable_task<void> expectOneDestroyStartPerNode() {
  auto shared = std::make_shared<Recorder::Shared>();
  t::Probe probe;
  {
    di::Container<Module> c{di::provide(probe)};
    co_await c.co_build(
        {.observer = std::make_shared<Recorder>(shared, std::string())});
    co_await folly::coro::co_cleanup(std::move(c));
  }
  const auto& events = shared->events;
  const std::string destroyed = "destroyed ";
  std::size_t nodes = 0;
  for (const auto& e : events) {
    if (e.starts_with(destroyed)) {
      ++nodes;
      const std::string started = "destroy start " + e.substr(destroyed.size());
      EXPECT_EQ(std::count(events.begin(), events.end(), started), 1)
          << started;
    }
  }
  EXPECT_GT(nodes, 0u);
}

CO_TEST(ObserverTest, AwaitedTeardownAnnouncesEachDestructorOnce) {
  co_await expectOneDestroyStartPerNode<t::BackgroundModule>();
  co_await expectOneDestroyStartPerNode<t::MixedModule>();
}
