/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string_view>
#include <type_traits>
#include <vector>

#include <di/detail/NodeId.h>
#include <di/detail/Scheduler.h>
#include <folly/CancellationToken.h>
#include <folly/ExceptionWrapper.h>
#include <folly/Executor.h>
#include <folly/coro/AsyncScope.h>
#include <folly/coro/Baton.h>
#include <folly/coro/Promise.h>
#include <folly/coro/Task.h>
#include <folly/coro/safe/NowTask.h>

namespace facebook::di {
class Observer;
struct NodeEvent;
} // namespace facebook::di

namespace facebook::di::detail {

// Whether a synchronous request can build a node, and if not, why.
enum class SyncBuild : std::uint8_t {
  Ok,
  CoFn,
  Placed,
  UsesBackground,
};

struct LazyCoreOptions {
  folly::Executor::KeepAlive<> control;
  // Names the graph in error messages.
  std::string_view module;
  // Receives node events; none when null.
  Observer* observer = nullptr;
  // Identifies the container in every event.
  const void* instance = nullptr;
};

// Builds nodes on request, each at most once, dependencies first; a node
// whose own build step failed stays failed and rethrows that failure to every
// later request. Non-template: one copy serves every module.
class LazyCore {
 public:
  LazyCore(
      NodeTable table,
      std::span<const NodeSteps> steps,
      const SyncBuild* syncBuild,
      void* container,
      LazyCoreOptions options);
  LazyCore(const LazyCore&) = delete;
  LazyCore& operator=(const LazyCore&) = delete;
  LazyCore(LazyCore&&) = delete;
  LazyCore& operator=(LazyCore&&) = delete;
  ~LazyCore();

  bool isReady(NodeId n) const noexcept;
  // Marks a node whose slot the caller filled as built, so requests read it
  // and never run its recipe. Throws std::logic_error unless the node is
  // still unbuilt.
  void markReady(NodeId n);
  // Builds `n` and whatever of its closure is missing on the calling thread.
  // Throws std::logic_error when the closure needs the async forms, and
  // di::StartupError when a node of it fails.
  void ensureSync(NodeId n);
  // Builds `n` and whatever of its closure is missing, in the
  // container-owned scope under the container's own token. Cancelling the
  // caller abandons only its own wait (folly::OperationCancelled); the build
  // goes on for the next requester.
  folly::coro::movable_task<void> co_ensure(NodeId n);
  // Refuses every later request (di::StoppedError), cancels the builds in
  // flight and waits for them; past `deadline` it aborts, naming the nodes
  // still building.
  folly::coro::movable_task<void> co_stop(
      std::optional<std::chrono::milliseconds> deadline);
  // co_ensure was called and co_stop has not run since.
  bool needsJoin() const noexcept;
  // The built nodes, dependencies before their consumers; the caller tears
  // them down.
  std::vector<NodeId> takeBuilt();
  std::vector<NodeId> built() const;

 private:
  enum class State : std::uint8_t { Unbuilt, Building, Ready, Failed };

  struct Closure {
    // Dependencies before consumers, ending with the requested node.
    std::vector<std::uint32_t> order;
    // How the walk reached each node, for error paths.
    std::vector<std::uint32_t> via;
  };
  Closure closure(std::uint32_t n) const;
  void requireSyncBuildable(std::uint32_t n, const Closure& closure) const;
  // With mutex_ held. Returns the node's own failure.
  folly::exception_wrapper buildLocked(std::uint32_t k);
  bool skippedLocked(std::uint32_t k);
  folly::exception_wrapper failure(
      std::uint32_t requested,
      std::uint32_t failed) const;
  [[noreturn]] void throwFailed(std::uint32_t requested, std::uint32_t failed)
      const;
  void refuseIfStopped(std::uint32_t requested) const;
  // Runs on the control executor, inside scope_; settles every waiter of n.
  folly::coro::movable_task<void> buildTask(std::uint32_t n);
  folly::coro::now_task<folly::exception_wrapper> buildDependencies(
      std::uint32_t n);
  folly::coro::movable_task<void> awaitDependency(
      NodeId d,
      folly::CancellationToken token,
      folly::CancellationSource& firstFailure,
      folly::exception_wrapper& error);
  folly::coro::now_task<folly::exception_wrapper> runStep(std::uint32_t n);
  std::string building() const;
  NodeEvent event(std::uint32_t n) const;
  std::string name(std::uint32_t n) const;

  const NodeTable table_;
  const std::span<const NodeSteps> steps_;
  const SyncBuild* const syncBuild_;
  void* const container_;
  const LazyCoreOptions options_;
  std::unique_ptr<std::atomic<State>[]> state_;
  // Held while a node's state changes and while a synchronous build step
  // runs, so constructors never overlap whichever thread requested them.
  mutable std::mutex mutex_;
  std::unique_ptr<folly::exception_wrapper[]> errors_;
  std::vector<NodeId> built_;
  // Per node: a build task is running, and who waits for it.
  std::unique_ptr<bool[]> launched_;
  std::unique_ptr<std::vector<folly::coro::Promise<void>>[]> waiters_;
  folly::coro::CancellableAsyncScope scope_;
  std::atomic<bool> served_{false};
  // Set under mutex_: no request is admitted after it.
  std::atomic<bool> stopped_{false};
  // Builds admitted under mutex_ but not yet added to scope_; co_stop waits
  // for them so its join covers every admitted build.
  std::uint32_t pendingLaunches_ = 0;
  folly::coro::Baton launchesAdded_;
  std::atomic<bool> joined_{false};
};

static_assert(!std::is_move_constructible_v<LazyCore>);
static_assert(!std::is_move_assignable_v<LazyCore>);

} // namespace facebook::di::detail
