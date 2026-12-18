/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <algorithm>
#include <chrono>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include <di/HangDetector.h>
#include <di/tests/AsyncTestModules.h>
#include <folly/coro/Baton.h>
#include <folly/coro/Cleanup.h>
#include <folly/coro/Collect.h>
#include <folly/coro/GtestHelpers.h>
#include <folly/coro/Sleep.h>
#include <folly/coro/Task.h>
#include <folly/coro/safe/NowTask.h>
#include <folly/portability/GTest.h>

namespace t = di_async_test;
namespace di = facebook::di;
using std::chrono::milliseconds;

namespace {

class Collected {
 public:
  void add(const di::HangReport& report) {
    const std::lock_guard lock(mutex_);
    steps_.insert(steps_.end(), report.steps.begin(), report.steps.end());
  }
  std::vector<di::HangStep> steps() const {
    const std::lock_guard lock(mutex_);
    return steps_;
  }
  std::vector<di::HangStep> stepsFor(const std::string& key) const {
    std::vector<di::HangStep> matching;
    std::ranges::copy_if(
        steps(), std::back_inserter(matching), [&](const auto& step) {
          return step.key == key;
        });
    return matching;
  }

 private:
  mutable std::mutex mutex_;
  std::vector<di::HangStep> steps_;
};

std::shared_ptr<di::HangDetector> detectorFor(
    milliseconds threshold,
    const std::shared_ptr<Collected>& collected) {
  return std::make_shared<di::HangDetector>(
      threshold,
      [collected](const di::HangReport& report) { collected->add(report); });
}

folly::coro::now_task<void> postAfter(
    milliseconds delay,
    folly::coro::Baton& gate) {
  co_await folly::coro::sleep(delay);
  gate.post();
}

// Builds MixedModule with its factory 1 gated for `gated`, then tears it down.
folly::coro::now_task<void> buildGated(
    std::shared_ptr<di::Observer> observer,
    milliseconds gated) {
  t::Probe probe;
  folly::coro::Baton gate;
  probe.state->gates = {{1, &gate}};
  di::Container<t::MixedModule> c{di::provide(probe)};
  co_await folly::coro::collectAll(
      c.co_build({.observer = std::move(observer)}), postAfter(gated, gate));
  co_await folly::coro::co_cleanup(std::move(c));
}

} // namespace

CO_TEST(HangDetectorTest, ReportsAStuckFactory) {
  auto collected = std::make_shared<Collected>();
  co_await buildGated(
      detectorFor(milliseconds(20), collected), milliseconds(200));
  std::vector<std::pair<di::StepPhase, std::string>> stuck;
  for (const auto& step : collected->steps()) {
    stuck.emplace_back(step.phase, step.key);
  }
  const std::vector<std::pair<di::StepPhase, std::string>> expected{
      {di::StepPhase::Build, "di_async_test::I<1>"}};
  EXPECT_EQ(stuck, expected);
}

CO_TEST(HangDetectorTest, BlockedDependentsAreListed) {
  auto collected = std::make_shared<Collected>();
  co_await buildGated(
      detectorFor(milliseconds(20), collected), milliseconds(200));
  const auto steps = collected->stepsFor("di_async_test::I<1>");
  CO_ASSERT_EQ(steps.size(), 1u);
  const std::vector<std::string> blocked{"di_async_test::I<2>"};
  EXPECT_EQ(steps[0].blocked, blocked);
  EXPECT_NE(steps[0].thread, 0u);
  EXPECT_FALSE(steps[0].executor.empty());
  EXPECT_EQ(steps[0].module, "di_async_test::MixedModule");
  EXPECT_GT(steps[0].elapsed, milliseconds(20));
}

CO_TEST(HangDetectorTest, StuckDestructorIsReported) {
  auto collected = std::make_shared<Collected>();
  t::Probe probe;
  di::Container<t::SleepyModule> c{di::provide(probe)};
  co_await c.co_build({.observer = detectorFor(milliseconds(20), collected)});
  co_await folly::coro::co_cleanup(std::move(c));
  const auto steps = collected->stepsFor("di_async_test::I<1>");
  CO_ASSERT_EQ(steps.size(), 1u);
  EXPECT_EQ(steps[0].phase, di::StepPhase::Destroy);
}

// A graph with no async teardown step may be torn down by its destructor.
CO_TEST(HangDetectorTest, StuckDestructorWithoutCleanupIsReported) {
  auto collected = std::make_shared<Collected>();
  {
    t::Probe probe;
    di::Container<t::SleepyModule> c{di::provide(probe)};
    co_await c.co_build({.observer = detectorFor(milliseconds(20), collected)});
  }
  const auto steps = collected->stepsFor("di_async_test::I<1>");
  CO_ASSERT_EQ(steps.size(), 1u);
  EXPECT_EQ(steps[0].phase, di::StepPhase::Destroy);
  EXPECT_NE(steps[0].thread, 0u);
}

CO_TEST(HangDetectorTest, TwoContainersAreReportedApart) {
  auto collected = std::make_shared<Collected>();
  auto detector = detectorFor(milliseconds(20), collected);
  co_await folly::coro::collectAll(
      buildGated(detector, milliseconds(200)),
      buildGated(detector, milliseconds(200)));
  EXPECT_EQ(collected->stepsFor("di_async_test::I<1>").size(), 2u);
}

CO_TEST(HangDetectorTest, TinyThresholdReportsOnce) {
  auto collected = std::make_shared<Collected>();
  co_await buildGated(
      detectorFor(milliseconds(1), collected), milliseconds(30));
  const auto steps = collected->stepsFor("di_async_test::I<1>");
  EXPECT_EQ(
      std::ranges::count(steps, di::StepPhase::Build, &di::HangStep::phase), 1);
}
