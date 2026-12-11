/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

#include <chrono>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <di/GraphInfo.h>
#include <folly/ExceptionWrapper.h>

namespace facebook::di {

// The phase a node step belongs to.
enum class StepPhase : std::uint8_t { Build, Drain, Cleanup, Destroy };

// A step running right now: where, and since when.
struct RunningStep {
  std::uint32_t node = 0;
  std::string executor;
  std::uint64_t thread = 0;
  std::chrono::steady_clock::time_point since;
};
// The steps of one build or teardown that are running right now. Readable from
// any thread between the phase's begin and end events.
class RunningSteps {
 public:
  virtual ~RunningSteps() = default;
  virtual std::vector<RunningStep> snapshot() const = 0;
};

// The graph an event is about. `instance` identifies the container: the same
// for every event of one container's build and teardown.
struct GraphEvent {
  std::string_view module;
  std::chrono::steady_clock::time_point at;
  const void* instance = nullptr;
  // Valid from the phase's begin event to its end event; may be null.
  const GraphInfo* graph = nullptr;
  const RunningSteps* running = nullptr;
};

// The node an event is about, by index (into GraphInfo::nodes) and key.
struct NodeEvent {
  std::uint32_t node = 0;
  std::string_view key;
  std::chrono::steady_clock::time_point at;
  const void* instance = nullptr;
  std::string_view module;
};

// Lifecycle events of a container, for metrics, logging, diagrams and hang
// detection. Observers observe and never steer: they get read-only records,
// and bound objects never see them. Calls arrive one at a time on the
// container's control strand; completions of steps that ran elsewhere are
// marshalled back first. Members are noexcept: an observer cannot throw into
// the scheduler.
class Observer {
 public:
  virtual ~Observer() = default;
  virtual void onBuildBegin(const GraphEvent& event) noexcept = 0;
  // `error` is the build's primary failure, null when it succeeded.
  virtual void onBuildEnd(
      const GraphEvent& event,
      const folly::exception_wrapper* error) noexcept = 0;
  virtual void onTeardownBegin(const GraphEvent& event) noexcept = 0;
  virtual void onTeardownEnd(
      const GraphEvent& event,
      const folly::exception_wrapper* error) noexcept = 0;
  virtual void onNodeBuildStarted(const NodeEvent& event) noexcept = 0;
  virtual void onNodeBuildFinished(const NodeEvent& event) noexcept = 0;
  virtual void onNodeBuildFailed(
      const NodeEvent& event,
      const folly::exception_wrapper& error) noexcept = 0;
  virtual void onDrainStarted(const NodeEvent& event) noexcept = 0;
  virtual void onBackgroundDrained(const NodeEvent& event) noexcept = 0;
  virtual void onCleanupStarted(const NodeEvent& event) noexcept = 0;
  virtual void onCleanupFinished(const NodeEvent& event) noexcept = 0;
  virtual void onDestroyStarted(const NodeEvent& event) noexcept = 0;
  virtual void onDestroyed(const NodeEvent& event) noexcept = 0;
};

// Ignores every event.
class NoopObserver final : public Observer {
 public:
  void onBuildBegin(const GraphEvent&) noexcept override {}
  void onBuildEnd(const GraphEvent&, const folly::exception_wrapper*) noexcept
      override {}
  void onTeardownBegin(const GraphEvent&) noexcept override {}
  void onTeardownEnd(
      const GraphEvent&,
      const folly::exception_wrapper*) noexcept override {}
  void onNodeBuildStarted(const NodeEvent&) noexcept override {}
  void onNodeBuildFinished(const NodeEvent&) noexcept override {}
  void onNodeBuildFailed(
      const NodeEvent&,
      const folly::exception_wrapper&) noexcept override {}
  void onDrainStarted(const NodeEvent&) noexcept override {}
  void onBackgroundDrained(const NodeEvent&) noexcept override {}
  void onCleanupStarted(const NodeEvent&) noexcept override {}
  void onCleanupFinished(const NodeEvent&) noexcept override {}
  void onDestroyStarted(const NodeEvent&) noexcept override {}
  void onDestroyed(const NodeEvent&) noexcept override {}
};

// Delivers every event to each observer in order. A container takes one
// observer, so composing several is explicit at the composition root.
class Observers final : public Observer {
 public:
  explicit Observers(std::vector<std::shared_ptr<Observer>> observers);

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
  template <class F>
  void each(F&& f) noexcept;

  std::vector<std::shared_ptr<Observer>> observers_;
};

} // namespace facebook::di
