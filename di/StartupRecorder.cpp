/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/StartupRecorder.h>

#include <algorithm>
#include <optional>

namespace facebook::di {

std::shared_ptr<StartupRecorder> StartupRecorder::make() {
  return std::shared_ptr<StartupRecorder>(new StartupRecorder());
}

std::vector<TimelineEntry> StartupRecorder::timeline() const {
  std::vector<TimelineEntry> entries;
  {
    const std::lock_guard lock(mutex_);
    entries = entries_;
  }
  std::stable_sort(
      entries.begin(), entries.end(), [](const auto& a, const auto& b) {
        return a.start < b.start;
      });
  return entries;
}

CriticalPath StartupRecorder::criticalPath() const {
  const std::lock_guard lock(mutex_);
  std::map<std::uint32_t, const TimelineEntry*> builds;
  for (const TimelineEntry& entry : entries_) {
    if (entry.phase == StepPhase::Build) {
      builds[entry.node] = &entry;
    }
  }
  const auto latest = [](const TimelineEntry* a, const TimelineEntry* b) {
    return a == nullptr || (b != nullptr && b->end > a->end);
  };
  const TimelineEntry* step = nullptr;
  for (const auto& [node, entry] : builds) {
    if (latest(step, entry)) {
      step = entry;
    }
  }
  CriticalPath path;
  path.wall = buildEnd_ - buildBegin_;
  while (step != nullptr) {
    path.keys.push_back(step->key);
    const bool async =
        step->node < asyncBuild_.size() && asyncBuild_[step->node];
    if (!async) {
      path.serializedSync += step->end - step->start;
    }
    const TimelineEntry* next = nullptr;
    for (const GraphEdge& edge : edges_) {
      if (edge.consumer != step->node) {
        continue;
      }
      if (auto it = builds.find(edge.dependency);
          it != builds.end() && latest(next, it->second)) {
        next = it->second;
      }
    }
    step = next;
  }
  std::reverse(path.keys.begin(), path.keys.end());
  return path;
}

bool StartupRecorder::mine(const void* instance) {
  if (instance_ == nullptr) {
    instance_ = instance;
  }
  return instance_ == instance;
}

void StartupRecorder::start(const NodeEvent& event, StepPhase phase) {
  const std::lock_guard lock(mutex_);
  if (!mine(event.instance)) {
    return;
  }
  open_[{event.node, phase}] = entries_.size();
  entries_.push_back(
      {event.node, std::string(event.key), phase, event.at, event.at, false});
}

void StartupRecorder::finish(
    const NodeEvent& event,
    StepPhase phase,
    bool failed) {
  const std::lock_guard lock(mutex_);
  if (!mine(event.instance)) {
    return;
  }
  const auto it = open_.find({event.node, phase});
  if (it == open_.end()) {
    entries_.push_back(
        {event.node,
         std::string(event.key),
         phase,
         event.at,
         event.at,
         failed});
    return;
  }
  TimelineEntry& entry = entries_[it->second];
  entry.end = event.at;
  entry.failed = failed;
  open_.erase(it);
}

void StartupRecorder::onBuildBegin(const GraphEvent& event) noexcept {
  const std::lock_guard lock(mutex_);
  if (!mine(event.instance)) {
    return;
  }
  buildBegin_ = event.at;
  buildEnd_ = event.at;
  if (event.graph != nullptr) {
    edges_.assign(event.graph->edges.begin(), event.graph->edges.end());
    asyncBuild_.clear();
    for (const GraphNode& node : event.graph->nodes) {
      asyncBuild_.push_back(node.asyncBuild);
    }
  }
}

void StartupRecorder::onBuildEnd(
    const GraphEvent& event,
    const folly::exception_wrapper*) noexcept {
  const std::lock_guard lock(mutex_);
  if (mine(event.instance)) {
    buildEnd_ = event.at;
  }
}

void StartupRecorder::onTeardownBegin(const GraphEvent&) noexcept {}

void StartupRecorder::onTeardownEnd(
    const GraphEvent&,
    const folly::exception_wrapper*) noexcept {}

void StartupRecorder::onNodeBuildStarted(const NodeEvent& event) noexcept {
  start(event, StepPhase::Build);
}

void StartupRecorder::onNodeBuildFinished(const NodeEvent& event) noexcept {
  finish(event, StepPhase::Build, false);
}

void StartupRecorder::onNodeBuildFailed(
    const NodeEvent& event,
    const folly::exception_wrapper&) noexcept {
  finish(event, StepPhase::Build, true);
}

void StartupRecorder::onDrainStarted(const NodeEvent& event) noexcept {
  start(event, StepPhase::Drain);
}

void StartupRecorder::onBackgroundDrained(const NodeEvent& event) noexcept {
  finish(event, StepPhase::Drain, false);
}

void StartupRecorder::onCleanupStarted(const NodeEvent& event) noexcept {
  start(event, StepPhase::Cleanup);
}

void StartupRecorder::onCleanupFinished(const NodeEvent& event) noexcept {
  finish(event, StepPhase::Cleanup, false);
}

void StartupRecorder::onDestroyStarted(const NodeEvent& event) noexcept {
  start(event, StepPhase::Destroy);
}

void StartupRecorder::onDestroyed(const NodeEvent& event) noexcept {
  finish(event, StepPhase::Destroy, false);
}

} // namespace facebook::di
