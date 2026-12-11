/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <chrono>
#include <memory>
#include <string>
#include <vector>

#include <di/GraphInfo.h>
#include <di/StartupRecorder.h>
#include <di/tests/AsyncTestModules.h>
#include <folly/coro/Cleanup.h>
#include <folly/coro/GtestHelpers.h>
#include <folly/portability/GTest.h>

namespace di = facebook::di;
namespace t = di_async_test;
using std::chrono::milliseconds;

namespace {

// 0 <- {1, 2} <- 3; 2 is built asynchronously.
const di::GraphNode kNodes[] = {
    {di::NodeKind::Binding, "K0", "C0", false, false, {}, 0, 0},
    {di::NodeKind::Binding, "K1", "C1", false, false, {}, 1, 1},
    {di::NodeKind::Binding, "K2", "C2", true, false, {}, 1, 2},
    {di::NodeKind::Binding, "K3", "C3", false, false, {}, 2, 3},
};
const di::GraphEdge kEdges[] = {{1, 0}, {2, 0}, {3, 1}, {3, 2}};
const std::uint32_t kOrder[] = {0, 1, 2, 3};
const di::GraphInfo kGraph{"M", kNodes, kEdges, kOrder};

// Feeds a recorder events at chosen times: the fake clock.
class Driver {
 public:
  explicit Driver(di::StartupRecorder& recorder) : recorder_(recorder) {}

  di::GraphEvent graph(int ms) const {
    return {"M", at(ms), &instance_, &kGraph, nullptr};
  }
  di::NodeEvent node(std::uint32_t n, int ms) const {
    return {n, kNodes[n].key, at(ms), &instance_, "M"};
  }
  void build(std::uint32_t n, int from, int to) {
    recorder_.onNodeBuildStarted(node(n, from));
    recorder_.onNodeBuildFinished(node(n, to));
  }

 private:
  std::chrono::steady_clock::time_point at(int ms) const {
    return base_ + milliseconds(ms);
  }
  di::StartupRecorder& recorder_;
  const int instance_ = 0;
  const std::chrono::steady_clock::time_point base_ =
      std::chrono::steady_clock::now();
};

} // namespace

TEST(StartupRecorderTest, CriticalPathFollowsTheLatestDependency) {
  auto recorder = di::StartupRecorder::make();
  Driver d(*recorder);
  recorder->onBuildBegin(d.graph(0));
  d.build(0, 0, 10);
  d.build(1, 10, 40);
  d.build(2, 10, 25);
  d.build(3, 40, 50);
  recorder->onBuildEnd(d.graph(55), nullptr);
  const di::CriticalPath path = recorder->criticalPath();
  const std::vector<std::string> expected{"K0", "K1", "K3"};
  EXPECT_EQ(path.keys, expected);
  EXPECT_EQ(path.wall, milliseconds(55));
  EXPECT_EQ(path.serializedSync, milliseconds(10 + 30 + 10));
}

TEST(StartupRecorderTest, TimelineHasEveryPhase) {
  auto recorder = di::StartupRecorder::make();
  Driver d(*recorder);
  recorder->onBuildBegin(d.graph(0));
  d.build(0, 0, 1);
  recorder->onBuildEnd(d.graph(2), nullptr);
  recorder->onTeardownBegin(d.graph(4));
  recorder->onDrainStarted(d.node(0, 5));
  recorder->onBackgroundDrained(d.node(0, 6));
  recorder->onCleanupStarted(d.node(0, 6));
  recorder->onCleanupFinished(d.node(0, 8));
  recorder->onDestroyStarted(d.node(0, 8));
  recorder->onDestroyed(d.node(0, 9));
  recorder->onTeardownEnd(d.graph(10), nullptr);
  const auto timeline = recorder->timeline();
  ASSERT_EQ(timeline.size(), 4u);
  const di::StepPhase phases[] = {
      di::StepPhase::Build,
      di::StepPhase::Drain,
      di::StepPhase::Cleanup,
      di::StepPhase::Destroy};
  const int ends[] = {1, 6, 8, 9};
  for (std::size_t i = 0; i < 4; ++i) {
    EXPECT_EQ(timeline[i].phase, phases[i]) << i;
    EXPECT_EQ(timeline[i].key, "K0");
    EXPECT_EQ(timeline[i].end - timeline[0].start, milliseconds(ends[i])) << i;
  }
}

TEST(StartupRecorderTest, FailedBuildKeepsATimeline) {
  auto recorder = di::StartupRecorder::make();
  Driver d(*recorder);
  recorder->onBuildBegin(d.graph(0));
  d.build(0, 0, 10);
  recorder->onNodeBuildStarted(d.node(1, 10));
  const auto error = folly::make_exception_wrapper<std::runtime_error>("boom");
  recorder->onNodeBuildFailed(d.node(1, 20), error);
  recorder->onBuildEnd(d.graph(30), &error);
  const auto timeline = recorder->timeline();
  ASSERT_EQ(timeline.size(), 2u);
  EXPECT_FALSE(timeline[0].failed);
  EXPECT_TRUE(timeline[1].failed);
  const std::vector<std::string> expected{"K0", "K1"};
  EXPECT_EQ(recorder->criticalPath().keys, expected);
}

TEST(StartupRecorderTest, IgnoresOtherContainers) {
  auto recorder = di::StartupRecorder::make();
  Driver mine(*recorder);
  Driver other(*recorder);
  recorder->onBuildBegin(mine.graph(0));
  mine.build(0, 0, 10);
  other.build(1, 0, 10);
  EXPECT_EQ(recorder->timeline().size(), 1u);
}

CO_TEST(StartupRecorderTest, RecordsARealBuild) {
  auto recorder = di::StartupRecorder::make();
  t::Probe probe;
  di::Container<t::MixedModule> c{di::provide(probe)};
  co_await c.co_build({.observer = recorder});
  co_await folly::coro::co_cleanup(std::move(c));
  std::size_t builds = 0;
  for (const auto& entry : recorder->timeline()) {
    builds += entry.phase == di::StepPhase::Build &&
        entry.key.starts_with("di_async_test::I<");
  }
  EXPECT_EQ(builds, 6u);
  EXPECT_EQ(recorder->criticalPath().keys.back(), "di_async_test::I<5>");
}
