/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

#include <di/GraphInfo.h>
#include <di/Observer.h>
#include <folly/Function.h>

namespace facebook::di {

// A node step in flight longer than the threshold.
struct HangStep {
  std::string module;
  std::string key;
  StepPhase phase = StepPhase::Build;
  std::chrono::milliseconds elapsed{0};
  // Where the step runs, when the container reports it; empty and 0 otherwise.
  std::string executor;
  std::uint64_t thread = 0;
  // The keys waiting for this step: its dependents while building, its
  // dependencies while tearing down.
  std::vector<std::string> blocked;
};

// The steps that became overdue since the last report, each reported once.
struct HangReport {
  std::vector<HangStep> steps;
  // folly::symbolizer::getSuspendedStackTraces(); debug builds only.
  std::vector<std::string> suspendedStacks;
};

// Reports node steps (build, Background drain, co_cleanup, destructor) in
// flight longer than `threshold`, from its own timer thread. Soft: it never
// steers; hard limits are BuildOptions deadlines. One detector may watch any
// number of containers.
class HangDetector final : public Observer {
 public:
  using Reporter = folly::Function<void(const HangReport&)>;

  // The default reporter logs a warning.
  explicit HangDetector(
      std::chrono::milliseconds threshold,
      Reporter report = logReport);
  HangDetector(const HangDetector&) = delete;
  HangDetector& operator=(const HangDetector&) = delete;
  HangDetector(HangDetector&&) = delete;
  HangDetector& operator=(HangDetector&&) = delete;
  ~HangDetector() override;

  void onBuildBegin(const GraphEvent& event) noexcept override;
  void onBuildEnd(
      const GraphEvent& event,
      const folly::exception_wrapper*) noexcept override;
  void onTeardownBegin(const GraphEvent& event) noexcept override;
  void onTeardownEnd(
      const GraphEvent& event,
      const folly::exception_wrapper*) noexcept override;
  void onNodeBuildStarted(const NodeEvent& event) noexcept override;
  void onNodeBuildFinished(const NodeEvent& event) noexcept override;
  void onNodeBuildFailed(
      const NodeEvent& event,
      const folly::exception_wrapper&) noexcept override;
  void onDrainStarted(const NodeEvent& event) noexcept override;
  void onBackgroundDrained(const NodeEvent& event) noexcept override;
  void onCleanupStarted(const NodeEvent& event) noexcept override;
  void onCleanupFinished(const NodeEvent& event) noexcept override;
  void onDestroyStarted(const NodeEvent& event) noexcept override;
  void onDestroyed(const NodeEvent& event) noexcept override;

 private:
  // One container's build or teardown, between its begin and end events.
  struct Run {
    const GraphInfo* graph = nullptr;
    const RunningSteps* running = nullptr;
  };
  struct Step {
    std::string module;
    std::string key;
    StepPhase phase = StepPhase::Build;
    std::chrono::steady_clock::time_point started;
    bool reported = false;
  };
  using StepId = std::pair<const void*, std::uint32_t>;

  static void logReport(const HangReport& report);
  void begin(const GraphEvent& event);
  void end(const GraphEvent& event);
  void start(const NodeEvent& event, StepPhase phase);
  void finish(const NodeEvent& event, StepPhase phase);
  void watch();
  // Fills the newly overdue steps of `report`. Called under the lock.
  void collectOverdue(HangReport& report);
  HangStep describe(const StepId& id, const Step& step) const;

  const std::chrono::milliseconds threshold_;
  Reporter report_;
  std::mutex mutex_;
  std::condition_variable stop_;
  bool stopping_ = false;
  std::map<const void*, Run> runs_;
  std::map<StepId, Step> inFlight_;
  std::thread thread_;
};

static_assert(!std::is_move_constructible_v<HangDetector>);
static_assert(!std::is_move_assignable_v<HangDetector>);

} // namespace facebook::di
