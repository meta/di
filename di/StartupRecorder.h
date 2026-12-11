/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

#include <chrono>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include <di/GraphInfo.h>
#include <di/Observer.h>

namespace facebook::di {

// One node step: built, drained, cleaned up or destroyed. A step that has not
// finished yet ends where it started.
struct TimelineEntry {
  std::uint32_t node = 0;
  std::string key;
  StepPhase phase = StepPhase::Build;
  std::chrono::steady_clock::time_point start;
  std::chrono::steady_clock::time_point end;
  bool failed = false;
};

// The chain of build steps that decided when the build finished.
struct CriticalPath {
  // Dependencies first.
  std::vector<std::string> keys;
  // Build end minus build begin.
  std::chrono::nanoseconds wall{0};
  // The summed durations of the path's synchronous build steps: the time the
  // path spent in constructors rather than awaiting I/O.
  std::chrono::nanoseconds serializedSync{0};
};

// Records the timeline of one container's build and teardown, and the
// measured critical path of its build. Events of any other container are
// ignored: attach one recorder per container. Readable from any thread.
class StartupRecorder final : public Observer {
 public:
  static std::shared_ptr<StartupRecorder> make();

  // Ordered by start.
  std::vector<TimelineEntry> timeline() const;
  // Starts from the build step that ended last, then repeatedly prepends the
  // dependency whose build step ended last.
  CriticalPath criticalPath() const;

  void onBuildBegin(const GraphEvent& event) noexcept override;
  void onBuildEnd(
      const GraphEvent& event,
      const folly::exception_wrapper* error) noexcept override;
  void onTeardownBegin(const GraphEvent& event) noexcept override;
  void onTeardownEnd(
      const GraphEvent& event,
      const folly::exception_wrapper* error) noexcept override;
  void onNodeBuildStarted(const NodeEvent& event) noexcept override;
  void onNodeBuildFinished(const NodeEvent& event) noexcept override;
  void onNodeBuildFailed(
      const NodeEvent& event,
      const folly::exception_wrapper& error) noexcept override;
  void onDrainStarted(const NodeEvent& event) noexcept override;
  void onBackgroundDrained(const NodeEvent& event) noexcept override;
  void onCleanupStarted(const NodeEvent& event) noexcept override;
  void onCleanupFinished(const NodeEvent& event) noexcept override;
  void onDestroyStarted(const NodeEvent& event) noexcept override;
  void onDestroyed(const NodeEvent& event) noexcept override;

 private:
  StartupRecorder() = default;

  // Claims the recorder for the first container it hears from.
  bool mine(const void* instance);
  void start(const NodeEvent& event, StepPhase phase);
  void finish(const NodeEvent& event, StepPhase phase, bool failed);

  mutable std::mutex mutex_;
  const void* instance_ = nullptr;
  // Copied at build begin: GraphInfo is valid only until build end.
  std::vector<GraphEdge> edges_;
  std::vector<bool> asyncBuild_;
  std::chrono::steady_clock::time_point buildBegin_;
  std::chrono::steady_clock::time_point buildEnd_;
  std::vector<TimelineEntry> entries_;
  // Steps that started and have not finished, by (node, phase).
  std::map<std::pair<std::uint32_t, StepPhase>, std::size_t> open_;
};

} // namespace facebook::di
