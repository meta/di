/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// The non-template scheduler core (rule R8): compiled once, driven by tables
// the owner TU computes at compile time. It only decrements counters and
// dispatches node operations.

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include <di/detail/NodeId.h>
#include <folly/Executor.h>
#include <folly/coro/Task.h>
#include <folly/coro/safe/NowTask.h>

namespace facebook::di {
class Observer;
struct GraphInfo;
} // namespace facebook::di

namespace facebook::di::detail {

// Views over a module's consteval Plan, Exposure and Schedule.
struct NodeTable {
  std::size_t nodes = 0;
  // Build: a node waits for its dependencies.
  const std::uint32_t* depBegin = nullptr;
  const std::uint32_t* deps = nullptr;
  // Teardown: a node waits for its consumers.
  const std::uint32_t* consumerBegin = nullptr;
  const std::uint32_t* consumers = nullptr;
  // Nodes outside this set are never built.
  const bool* reachable = nullptr;
  // Tie-breaks: the longest chain still to run after the node.
  const std::uint32_t* height = nullptr; // teardown: dependencies below
  const std::uint32_t* depth = nullptr; // build: consumers above
  // Key names for error messages; may be null.
  const std::string_view* names = nullptr;
};

// One entry per node, emitted by the owner TU. A node is async in a phase
// exactly when its async operation for that phase is set.
struct NodeSteps {
  void (*build)(void* container, NodeId node) = nullptr;
  folly::coro::movable_task<void> (*buildAsync)(void* container, NodeId node) =
      nullptr;
  folly::coro::movable_task<void> (
      *cleanupAsync)(void* container, NodeId node) = nullptr;
  void (*destroy)(void* container, NodeId node) = nullptr;
  // Where the node's steps run; an empty KeepAlive (or no function) runs them
  // inline on the control executor.
  folly::Executor::KeepAlive<> (*executor)(void* container, NodeId node) =
      nullptr;
  // Joins the node's Background: after a failed build step, before rollback
  // continues, and first in its teardown.
  folly::coro::movable_task<void> (*drain)(void* container, NodeId node) =
      nullptr;
  // Set for a node a di::Select may skip: true when its selector chose
  // another alternative. A skipped node is neither built nor torn down, and
  // observers never hear of it.
  bool (*skipped)(void* container, NodeId node) = nullptr;
};

// The scheduler's state is touched only from `control`, which must be
// sequenced (a strand), without locks. Steps that run elsewhere complete back
// on it.
struct ScheduleOptions {
  folly::Executor::KeepAlive<> control;
  // At most this many async steps in flight; unlimited when empty.
  std::optional<std::size_t> maxConcurrentAsync;
  // An expired build deadline fails the build (di::DeadlineExceeded); an
  // expired teardown deadline aborts, listing the steps still running.
  std::optional<std::chrono::milliseconds> deadline;
  // Build only: the rollback after a failure, from the failure on, must
  // finish within this or abort.
  std::optional<std::chrono::milliseconds> rollbackDeadline;
  // Names the graph in deadline messages and events.
  std::string_view module;
  // Receives lifecycle events on `control`; none when null.
  Observer* observer = nullptr;
  // Handed to observers with the graph events; may be null.
  const GraphInfo* graph = nullptr;
  // Identifies the container in every event.
  const void* instance = nullptr;
  // Breaks ties between equally ranked ready nodes with this seed instead of
  // by node index.
  std::optional<std::uint64_t> shuffleSeed;
};

// Builds every reachable node once its dependencies are built; async work
// starts first. Returns the built nodes in completion order. On the first
// failure, or when the caller cancels, it stops launching, cancels and joins
// in-flight factories, tears down what was built and throws di::StartupError.
folly::coro::now_task<std::vector<NodeId>> runBuild(
    NodeTable table,
    std::span<const NodeSteps> steps,
    void* container,
    ScheduleOptions options);

// Releases each node of `built` once all its built consumers are destroyed:
// awaits its cleanupAsync, if any, then destroys it. Shielded from caller
// cancellation; continues past failures and throws di::ShutdownError after
// every node was released.
folly::coro::now_task<void> runTeardown(
    NodeTable table,
    std::span<const NodeSteps> steps,
    void* container,
    ScheduleOptions options,
    std::vector<NodeId> built);

// A container destructor's teardown: destroys `order` (consumers first) on the
// calling thread, with the same events as runTeardown.
struct SyncTeardown {
  NodeTable table;
  std::string_view module;
  Observer* observer = nullptr;
  const GraphInfo* graph = nullptr;
  const void* instance = nullptr;
  std::span<const NodeId> order;
  // Destructors cannot fail, so a sync teardown has no error to report.
  void (*destroy)(void* context, NodeId node) noexcept = nullptr;
  void* context = nullptr;
};
void runSyncTeardown(const SyncTeardown& run) noexcept;

} // namespace facebook::di::detail
