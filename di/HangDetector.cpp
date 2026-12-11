/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/HangDetector.h>

#include <algorithm>

#include <di/detail/Report.h>
#include <folly/Portability.h>
#include <folly/debugging/symbolizer/Symbolizer.h>

namespace facebook::di {
namespace {

std::string_view phaseName(StepPhase phase) {
  switch (phase) {
    case StepPhase::Build:
      return "build";
    case StepPhase::Drain:
      return "drain";
    case StepPhase::Cleanup:
      return "cleanup";
    case StepPhase::Destroy:
      break;
  }
  return "destroy";
}

std::vector<std::string>
blockedBy(const GraphInfo& graph, std::uint32_t node, StepPhase phase) {
  std::vector<std::string> keys;
  for (const GraphEdge& edge : graph.edges) {
    const bool building = phase == StepPhase::Build;
    const std::uint32_t self = building ? edge.dependency : edge.consumer;
    const std::uint32_t other = building ? edge.consumer : edge.dependency;
    if (self == node && other < graph.nodes.size()) {
      keys.emplace_back(graph.nodes[other].key);
    }
  }
  return keys;
}

} // namespace

HangDetector::HangDetector(std::chrono::milliseconds threshold, Reporter report)
    : threshold_(threshold),
      report_(std::move(report)),
      thread_([this] { watch(); }) {}

HangDetector::~HangDetector() {
  {
    const std::lock_guard lock(mutex_);
    stopping_ = true;
  }
  stop_.notify_one();
  thread_.join();
}

void HangDetector::logReport(const HangReport& report) {
  std::string message = "di: steps in flight too long:";
  for (const HangStep& step : report.steps) {
    message += "\n  `" + step.key + "` (" + std::string(phaseName(step.phase)) +
        ", " + std::to_string(step.elapsed.count()) + "ms, `" + step.module +
        "`";
    if (!step.executor.empty()) {
      message +=
          ", on " + step.executor + " thread " + std::to_string(step.thread);
    }
    message += ")";
    for (const std::string& key : step.blocked) {
      message += "\n    blocks `" + key + "`";
    }
  }
  for (const std::string& stack : report.suspendedStacks) {
    message += "\n" + stack;
  }
  detail::logHang(message);
}

void HangDetector::onBuildBegin(const GraphEvent& event) noexcept {
  begin(event);
}
void HangDetector::onBuildEnd(
    const GraphEvent& event,
    const folly::exception_wrapper*) noexcept {
  end(event);
}
void HangDetector::onTeardownBegin(const GraphEvent& event) noexcept {
  begin(event);
}
void HangDetector::onTeardownEnd(
    const GraphEvent& event,
    const folly::exception_wrapper*) noexcept {
  end(event);
}
void HangDetector::onNodeBuildStarted(const NodeEvent& event) noexcept {
  start(event, StepPhase::Build);
}
void HangDetector::onNodeBuildFinished(const NodeEvent& event) noexcept {
  finish(event, StepPhase::Build);
}
void HangDetector::onNodeBuildFailed(
    const NodeEvent& event,
    const folly::exception_wrapper&) noexcept {
  finish(event, StepPhase::Build);
}
void HangDetector::onDrainStarted(const NodeEvent& event) noexcept {
  start(event, StepPhase::Drain);
}
void HangDetector::onBackgroundDrained(const NodeEvent& event) noexcept {
  finish(event, StepPhase::Drain);
}
void HangDetector::onCleanupStarted(const NodeEvent& event) noexcept {
  start(event, StepPhase::Cleanup);
}
void HangDetector::onCleanupFinished(const NodeEvent& event) noexcept {
  finish(event, StepPhase::Cleanup);
}
void HangDetector::onDestroyStarted(const NodeEvent& event) noexcept {
  start(event, StepPhase::Destroy);
}
void HangDetector::onDestroyed(const NodeEvent& event) noexcept {
  finish(event, StepPhase::Destroy);
}

void HangDetector::begin(const GraphEvent& event) {
  const std::lock_guard lock(mutex_);
  runs_.insert_or_assign(event.instance, Run{event.graph, event.running});
}

// The run's graph and registry die with it, and so do any steps a failure
// left unfinished.
void HangDetector::end(const GraphEvent& event) {
  const std::lock_guard lock(mutex_);
  runs_.erase(event.instance);
  std::erase_if(inFlight_, [&](const auto& entry) {
    return entry.first.first == event.instance;
  });
}

void HangDetector::start(const NodeEvent& event, StepPhase phase) {
  const std::lock_guard lock(mutex_);
  inFlight_.insert_or_assign(
      StepId{event.instance, event.node},
      Step{std::string(event.module), std::string(event.key), phase, event.at});
}

void HangDetector::finish(const NodeEvent& event, StepPhase phase) {
  const std::lock_guard lock(mutex_);
  const auto it = inFlight_.find(StepId{event.instance, event.node});
  if (it != inFlight_.end() && it->second.phase == phase) {
    inFlight_.erase(it);
  }
}

// Checks twice per threshold and reports the newly overdue steps outside the
// lock.
void HangDetector::watch() {
  const auto period = std::max<std::chrono::milliseconds>(
      threshold_ / 2, std::chrono::milliseconds(1));
  std::unique_lock lock(mutex_);
  while (!stop_.wait_for(lock, period, [this] { return stopping_; })) {
    HangReport report;
    collectOverdue(report);
    if (report.steps.empty()) {
      continue;
    }
    lock.unlock();
    if constexpr (folly::kIsDebug) {
      report.suspendedStacks = folly::symbolizer::getSuspendedStackTraces();
    }
    report_(report);
    lock.lock();
  }
}

void HangDetector::collectOverdue(HangReport& report) {
  const auto now = std::chrono::steady_clock::now();
  for (auto& [id, step] : inFlight_) {
    if (step.reported || now - step.started <= threshold_) {
      continue;
    }
    step.reported = true;
    report.steps.push_back(describe(id, step));
    report.steps.back().elapsed =
        std::chrono::duration_cast<std::chrono::milliseconds>(
            now - step.started);
  }
}

HangStep HangDetector::describe(const StepId& id, const Step& step) const {
  HangStep hang{.module = step.module, .key = step.key, .phase = step.phase};
  const auto run = runs_.find(id.first);
  if (run == runs_.end()) {
    return hang;
  }
  if (run->second.running != nullptr) {
    for (const RunningStep& running : run->second.running->snapshot()) {
      if (running.node == id.second) {
        hang.executor = running.executor;
        hang.thread = running.thread;
      }
    }
  }
  if (run->second.graph != nullptr) {
    hang.blocked = blockedBy(*run->second.graph, id.second, step.phase);
  }
  return hang;
}

} // namespace facebook::di
