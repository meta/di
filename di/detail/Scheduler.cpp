/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/detail/Scheduler.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <map>
#include <memory>
#include <optional>
#include <queue>
#include <random>
#include <stdexcept>
#include <string>
#include <tuple>
#include <typeinfo>
#include <utility>

#include <di/Errors.h>
#include <di/Observer.h>
#include <di/detail/Report.h>
#include <di/detail/Trace.h>
#include <di/detail/Watchdog.h>
#include <folly/CancellationToken.h>
#include <folly/Demangle.h>
#include <folly/ExceptionWrapper.h>
#include <folly/OperationCancelled.h>
#include <folly/Synchronized.h>
#include <folly/coro/AsyncScope.h>
#include <folly/coro/Baton.h>
#include <folly/coro/CurrentExecutor.h>
#include <folly/coro/ViaIfAsync.h>
#include <folly/coro/WithCancellation.h>
#include <folly/coro/safe/NowTask.h>
#include <folly/system/ThreadId.h>

namespace facebook::di::detail {
namespace {

constexpr std::uint32_t kNoNode = ~std::uint32_t{0};

struct Failures {
  folly::exception_wrapper primary;
  // kNoNode: not attributable to a node (cancellation, scheduler failure).
  std::uint32_t node = kNoNode;
  std::vector<folly::exception_wrapper> secondary;

  void record(folly::exception_wrapper error, std::uint32_t failingNode) {
    if (!primary) {
      primary = std::move(error);
      node = failingNode;
    } else {
      secondary.push_back(std::move(error));
    }
  }
};

struct Csr {
  const std::uint32_t* begin;
  const std::uint32_t* items;
};

std::string nodeName(const NodeTable& table, std::uint32_t node) {
  if (table.names == nullptr) {
    return "node #" + std::to_string(node);
  }
  return std::string(table.names[node]);
}

std::string failingKey(const NodeTable& table, const Failures& failures) {
  return failures.node == kNoNode ? std::string()
                                  : nodeName(table, failures.node);
}

std::string describe(
    const NodeTable& table,
    std::string_view action,
    const Failures& failures) {
  std::string message = "di: " + std::string(action);
  if (failures.node != kNoNode) {
    message += " `" + nodeName(table, failures.node) +
        "` failed: " + failures.primary.what().toStdString();
  } else if (failures.primary.is_compatible_with<folly::OperationCancelled>()) {
    message += " was cancelled";
  } else if (
      const auto* expired =
          failures.primary.get_exception<DeadlineExceeded>()) {
    message = expired->what();
  } else {
    message += " failed: " + failures.primary.what().toStdString();
  }
  if (!failures.secondary.empty()) {
    message += " (and " + std::to_string(failures.secondary.size()) +
        " more error" + (failures.secondary.size() == 1 ? ")" : "s)");
  }
  return message;
}

folly::exception_wrapper
invoke(void (*step)(void*, NodeId), void* c, NodeId n) {
  try {
    if (step != nullptr) {
      step(c, n);
    }
  } catch (...) {
    return folly::exception_wrapper(std::current_exception());
  }
  return {};
}

// Build: a node waits for its dependencies and, once built, releases its
// consumers. The first failure stops it.
struct BuildPolicy {
  static constexpr bool kStopsAtFirstFailure = true;
  static Csr waits(const NodeTable& t) {
    return {t.depBegin, t.deps};
  }
  static Csr releases(const NodeTable& t) {
    return {t.consumerBegin, t.consumers};
  }
  static const std::uint32_t* priority(const NodeTable& t) {
    return t.depth;
  }
  static bool isAsync(const NodeSteps& s) {
    return s.buildAsync != nullptr;
  }
  static folly::exception_wrapper
  runSync(const NodeSteps& s, void* c, NodeId n) {
    return invoke(s.build, c, n);
  }
  static folly::coro::movable_task<void>
  runAsync(const NodeSteps& s, void* c, NodeId n) {
    return s.buildAsync(c, n);
  }
  static folly::exception_wrapper afterAsync(const NodeSteps&, void*, NodeId) {
    return {};
  }
};

// Teardown: a node waits for its consumers and, once destroyed, releases its
// dependencies. It continues past failures: every node is released.
struct TeardownPolicy {
  static constexpr bool kStopsAtFirstFailure = false;
  static Csr waits(const NodeTable& t) {
    return {t.consumerBegin, t.consumers};
  }
  static Csr releases(const NodeTable& t) {
    return {t.depBegin, t.deps};
  }
  static const std::uint32_t* priority(const NodeTable& t) {
    return t.height;
  }
  static bool isAsync(const NodeSteps& s) {
    return s.cleanupAsync != nullptr;
  }
  static folly::exception_wrapper
  runSync(const NodeSteps& s, void* c, NodeId n) {
    return invoke(s.destroy, c, n);
  }
  static folly::coro::movable_task<void>
  runAsync(const NodeSteps& s, void* c, NodeId n) {
    return s.cleanupAsync(c, n);
  }
  // The destructor runs after the awaited cleanup, whether or not it failed.
  static folly::exception_wrapper
  afterAsync(const NodeSteps& s, void* c, NodeId n) {
    return invoke(s.destroy, c, n);
  }
};

// Written once per step, read only when a deadline message or a snapshot is
// composed: the executor's type is demangled on read.
struct InFlight {
  // Null for a step that runs on no executor; `label` names where it runs.
  const std::type_info* executor;
  // A string literal, so the view outlives the step.
  std::string_view label;
  std::uint64_t thread = 0;
  std::chrono::steady_clock::time_point since;
};

std::string executorName(const InFlight& step) {
  return step.executor == nullptr
      ? std::string(step.label)
      : folly::demangle(*step.executor).toStdString();
}

// The steps running right now, readable from a watchdog's or an observer's
// thread.
struct InFlightRegistry final : RunningSteps {
  folly::Synchronized<std::map<std::uint32_t, InFlight>> running;

  // Demangles after releasing the lock, so steps starting and ending on
  // other threads never wait for it.
  std::vector<RunningStep> snapshot() const override {
    const std::map<std::uint32_t, InFlight> copy = *running.rlock();
    std::vector<RunningStep> steps;
    steps.reserve(copy.size());
    for (const auto& [node, step] : copy) {
      steps.push_back(
          RunningStep{node, executorName(step), step.thread, step.since});
    }
    return steps;
  }
};

// Marks node `n` as running on this thread for as long as it lives.
class Running {
 public:
  Running(
      InFlightRegistry& registry,
      std::uint32_t n,
      const folly::Executor& executor)
      : Running(registry, n, &typeid(executor), {}) {}
  template <std::size_t N>
  Running(InFlightRegistry& registry, std::uint32_t n, const char (&label)[N])
      : Running(registry, n, nullptr, std::string_view(label, N - 1)) {}
  Running(const Running&) = delete;
  Running& operator=(const Running&) = delete;
  ~Running() {
    registry_.running.wlock()->erase(n_);
  }

 private:
  Running(
      InFlightRegistry& registry,
      std::uint32_t n,
      const std::type_info* executor,
      std::string_view label)
      : registry_(registry), n_(n) {
    registry_.running.wlock()->insert_or_assign(
        n,
        InFlight{
            executor,
            label,
            folly::getOSThreadID(),
            std::chrono::steady_clock::now()});
  }

  InFlightRegistry& registry_;
  const std::uint32_t n_;
};

std::string deadlineMessage(
    const NodeTable& table,
    std::string_view action,
    std::string_view module,
    std::chrono::milliseconds deadline,
    const InFlightRegistry& registry) {
  std::string message = "di: " + std::string(action) + " `" +
      std::string(module) + "` exceeded its " +
      std::to_string(deadline.count()) + "ms deadline";
  const auto running = registry.running.rlock();
  const char* separator = "; still running: ";
  for (const auto& [node, step] : *running) {
    message += separator;
    message += "`" + nodeName(table, node) + "` on `" + executorName(step) +
        "` (thread " + std::to_string(step.thread) + ")";
    separator = ", ";
  }
  return message;
}

// One phase over the dependency graph: a node starts once every active node
// it waits for completed. All state is touched from the (sequenced) executor
// only.
template <class Policy>
class PhaseRun {
 public:
  PhaseRun(
      const NodeTable& table,
      std::span<const NodeSteps> steps,
      void* container,
      const ScheduleOptions& options,
      const bool* active,
      const folly::CancellationToken& callerToken,
      std::string_view action,
      InFlightRegistry& registry)
      : table_(table),
        action_(action),
        module_(options.module),
        deadline_(options.deadline),
        rollbackDeadline_(options.rollbackDeadline),
        tracksSteps_(
            deadline_.has_value() || rollbackDeadline_.has_value() ||
            options.observer != nullptr),
        observer_(options.observer),
        instance_(options.instance),
        registry_(registry),
        activeCount_(countActive(table.nodes, active)),
        steps_(steps),
        container_(container),
        control_(options.control),
        cap_(options.maxConcurrentAsync),
        active_(active),
        callerToken_(callerToken),
        scope_(folly::CancellationToken(callerToken)),
        releases_(Policy::releases(table)),
        priority_(Policy::priority(table)),
        shuffle_(
            options.shuffleSeed ? std::optional<std::mt19937_64>(
                                      std::in_place,
                                      *options.shuffleSeed)
                                : std::nullopt),
        pending_(std::make_unique<std::uint32_t[]>(table.nodes)),
        stepExecutors_(
            std::make_unique<folly::Executor::KeepAlive<>[]>(table.nodes)) {
    const Csr waits = Policy::waits(table);
    for (std::uint32_t n = 0; n < table.nodes; ++n) {
      if (!active_[n]) {
        continue;
      }
      for (auto e = waits.begin[n]; e < waits.begin[n + 1]; ++e) {
        pending_[n] += active_[waits.items[e]] ? 1 : 0;
      }
      if (pending_[n] == 0) {
        makeReady(n);
      }
    }
  }

  // Always joins every started step, even if driving the phase itself throws.
  folly::coro::movable_task<void> run() {
    std::optional<Watchdog> watchdog;
    if (deadline_) {
      watchdog.emplace(*deadline_, onDeadline());
    }
    auto driven = co_await folly::coro::co_awaitTry(drive());
    if (driven.hasException()) {
      record(std::move(driven.exception()), kNoNode);
      scope_.requestCancellation();
    }
    co_await scope_.joinAsync();
    // Nodes made ready but never launched (the build stopped, or the cap was
    // full) still hold their step executors; the rollback that follows may
    // destroy an executor node that waits for its KeepAlives.
    stepExecutors_.reset();
    // A phase that ends without a failure has run every active node; anything
    // else is a scheduler bug, never a silently partial graph.
    if (!failures.primary && completed.size() + skipped_ != activeCount_) {
      failures.record(
          folly::make_exception_wrapper<std::logic_error>(
              "di: internal error: the phase ended with " +
              std::to_string(activeCount_ - completed.size() - skipped_) +
              " nodes never run"),
          kNoNode);
    }
  }

  std::vector<NodeId> completed;
  Failures failures;
  // Armed at the build's first failure; covers joining the in-flight steps
  // and the rollback that follows, so the caller keeps it until then.
  std::unique_ptr<Watchdog> rollbackWatchdog;

 private:
  // Build: fail it, like a caller cancellation. Teardown and rollback: abort,
  // because sync destructors and steps ignoring their token cannot be stopped.
  folly::Function<void()> onDeadline() {
    if constexpr (Policy::kStopsAtFirstFailure) {
      return [this] {
        deadlineExpired_.store(true);
        scope_.requestCancellation();
        wake_.post();
      };
    } else {
      return [this] {
        fatalDeadlineExceeded(
            deadlineMessage(table_, action_, module_, *deadline_, registry_));
      };
    }
  }

  NodeEvent event(std::uint32_t n) const {
    return {
        n,
        table_.names != nullptr ? table_.names[n] : std::string_view(),
        std::chrono::steady_clock::now(),
        instance_,
        module_};
  }
  // With no observer, an event costs this one branch.
  template <class F>
  void notify(F&& f) const {
    if (observer_ != nullptr) {
      f(*observer_);
    }
  }

  void record(folly::exception_wrapper error, std::uint32_t n) {
    const bool first = !failures.primary;
    failures.record(std::move(error), n);
    if constexpr (Policy::kStopsAtFirstFailure) {
      if (first && rollbackDeadline_) {
        rollbackWatchdog = std::make_unique<Watchdog>(
            *rollbackDeadline_,
            [&table = table_,
             module = module_,
             deadline = *rollbackDeadline_,
             &registry = registry_] {
              fatalDeadlineExceeded(deadlineMessage(
                  table, "rolling back", module, deadline, registry));
            });
      }
    }
  }
  // (priority, tie-break, node)
  using Ready = std::priority_queue<
      std::tuple<std::uint32_t, std::uint64_t, std::uint32_t>>;

  static std::size_t countActive(std::size_t nodes, const bool* active) {
    return static_cast<std::size_t>(std::count(active, active + nodes, true));
  }

  folly::coro::now_task<void> drive() {
    while (true) {
      noteExternalStop();
      if (launchReadyAsync()) {
        // The executor runs queued work in order: the factories just launched
        // reach their first suspension, where their I/O starts, before any
        // ready sync step runs. Steps that finished meanwhile may have
        // made more async work ready, so launch again before anything else.
        co_await folly::coro::co_reschedule_on_current_executor;
        continue;
      }
      if (!stopped() && !syncReady_.empty()) {
        runSync(pop(syncReady_));
        continue;
      }
      if (inFlight_ == 0) {
        co_return;
      }
      co_await wake_;
      wake_.reset();
    }
  }

  // Steps that run on another executor, or that may need awaited cleanup
  // after a failure, are launched as tasks like async steps.
  void makeReady(std::uint32_t n) {
    const NodeSteps& step = steps_[n];
    if (step.skipped != nullptr && step.skipped(container_, NodeId{n})) {
      ++skipped_;
      release(n);
      return;
    }
    if (step.executor != nullptr) {
      stepExecutors_[n] = step.executor(container_, NodeId{n});
    }
    const bool launched =
        Policy::isAsync(step) || stepExecutors_[n] || step.drain != nullptr;
    const std::uint64_t tieBreak = shuffle_ ? (*shuffle_)() : n;
    (launched ? asyncReady_ : syncReady_).emplace(priority_[n], tieBreak, n);
  }

  template <class T>
  folly::coro::movable_task<T> onStepExecutor(
      std::uint32_t n,
      folly::coro::movable_task<T> task) {
    if (!stepExecutors_[n]) {
      co_return co_await tracked(n, *control_, std::move(task));
    }
    co_return co_await folly::coro::co_withExecutor(
        stepExecutors_[n], tracked(n, *stepExecutors_[n], std::move(task)));
  }

  // Runs on the step's executor, so the registry records its thread.
  template <class T>
  folly::coro::movable_task<T> tracked(
      std::uint32_t n,
      const folly::Executor& executor,
      folly::coro::movable_task<T> task) {
    std::optional<Running> running;
    if (tracksSteps_) {
      running.emplace(registry_, n, executor);
    }
    co_return co_await std::move(task);
  }

  static folly::coro::movable_task<folly::exception_wrapper> stepTask(
      folly::exception_wrapper (*run)(const NodeSteps&, void*, NodeId),
      const NodeSteps* step,
      void* container,
      NodeId n) {
    co_return run(*step, container, n);
  }

  static std::uint32_t pop(Ready& ready) {
    const std::uint32_t n = std::get<2>(ready.top());
    ready.pop();
    return n;
  }

  bool stopped() const {
    return Policy::kStopsAtFirstFailure && static_cast<bool>(failures.primary);
  }

  // The build stops for its deadline or its caller, not for a node.
  void noteExternalStop() {
    if (!Policy::kStopsAtFirstFailure || failures.primary) {
      return;
    }
    if (deadlineExpired_.load()) {
      record(
          folly::make_exception_wrapper<DeadlineExceeded>(
              "di: " + std::string(action_) + " `" + std::string(module_) +
              "` exceeded its " + std::to_string(deadline_->count()) +
              "ms deadline"),
          kNoNode);
      scope_.requestCancellation();
    } else if (callerToken_.isCancellationRequested()) {
      record(
          folly::make_exception_wrapper<folly::OperationCancelled>(), kNoNode);
      scope_.requestCancellation();
    }
  }

  bool launchReadyAsync() {
    bool launched = false;
    while (!stopped() && !asyncReady_.empty() && (!cap_ || inFlight_ < *cap_)) {
      const std::uint32_t n = pop(asyncReady_);
      if constexpr (Policy::kStopsAtFirstFailure) {
        traceNodeStart(module_, n, StepPhase::Build);
        notify([&](Observer& o) { o.onNodeBuildStarted(event(n)); });
      }
      ++inFlight_;
      scope_.add(folly::coro::co_withExecutor(control_, runAsync(n)));
      launched = true;
    }
    return launched;
  }

  // A node runs through exactly one of runSync (the sync ready queue) and
  // runAsync (launched), so each announces its destructor once.
  void runSync(std::uint32_t n) {
    if constexpr (Policy::kStopsAtFirstFailure) {
      traceNodeStart(module_, n, StepPhase::Build);
      notify([&](Observer& o) { o.onNodeBuildStarted(event(n)); });
    } else {
      traceNodeStart(module_, n, StepPhase::Destroy);
      notify([&](Observer& o) { o.onDestroyStarted(event(n)); });
    }
    std::optional<Running> running;
    if (tracksSteps_) {
      running.emplace(registry_, n, *control_);
    }
    auto error = Policy::runSync(steps_[n], container_, NodeId{n});
    running.reset();
    const bool failed = static_cast<bool>(error);
    if (failed) {
      fail(std::move(error), n);
      if (Policy::kStopsAtFirstFailure) {
        return;
      }
    }
    complete(n, failed);
  }

  // Runs on the control executor between steps; the steps themselves run on
  // the node's executor. Catches its own failures: nothing escapes into the
  // scope.
  folly::coro::movable_task<void> runAsync(std::uint32_t n) {
    const NodeSteps& step = steps_[n];
    const NodeId id{n};
    bool failed = false;
    bool destroyFailed = false;
    if constexpr (!Policy::kStopsAtFirstFailure) {
      if (step.drain != nullptr) {
        co_await drain(n);
      }
    }
    if (Policy::isAsync(step)) {
      if constexpr (!Policy::kStopsAtFirstFailure) {
        traceNodeStart(module_, n, StepPhase::Cleanup);
        notify([&](Observer& o) { o.onCleanupStarted(event(n)); });
      }
      auto result = co_await folly::coro::co_awaitTry(
          onStepExecutor(n, Policy::runAsync(step, container_, id)));
      if constexpr (!Policy::kStopsAtFirstFailure) {
        traceNodeEnd(module_, n, StepPhase::Cleanup, result.hasException());
        notify([&](Observer& o) { o.onCleanupFinished(event(n)); });
        traceNodeStart(module_, n, StepPhase::Destroy);
        notify([&](Observer& o) { o.onDestroyStarted(event(n)); });
      }
      if (result.hasException()) {
        failed = true;
        fail(std::move(result.exception()), n);
      }
      if (auto error = co_await onStepExecutor(
              n, stepTask(&Policy::afterAsync, &step, container_, id))) {
        destroyFailed = true;
        fail(std::move(error), n);
      }
    } else if (auto error = co_await destroyThenRun(n, step, id)) {
      failed = true;
      destroyFailed = true;
      fail(std::move(error), n);
    }
    if constexpr (Policy::kStopsAtFirstFailure) {
      if (failed && step.drain != nullptr) {
        co_await drain(n);
      }
    }
    if (!failed || !Policy::kStopsAtFirstFailure) {
      complete(n, destroyFailed);
    }
    stepExecutors_[n].reset();
    --inFlight_;
    wake_.post();
  }

  // The sync step of a launched node; a teardown announces its destructor.
  folly::coro::now_task<folly::exception_wrapper>
  destroyThenRun(std::uint32_t n, const NodeSteps& step, NodeId id) {
    if constexpr (!Policy::kStopsAtFirstFailure) {
      traceNodeStart(module_, n, StepPhase::Destroy);
      notify([&](Observer& o) { o.onDestroyStarted(event(n)); });
    }
    co_return co_await onStepExecutor(
        n, stepTask(&Policy::runSync, &step, container_, id));
  }

  folly::coro::movable_task<void> drain(std::uint32_t n) {
    traceNodeStart(module_, n, StepPhase::Drain);
    notify([&](Observer& o) { o.onDrainStarted(event(n)); });
    auto drained = co_await folly::coro::co_awaitTry(
        onStepExecutor(n, steps_[n].drain(container_, NodeId{n})));
    traceNodeEnd(module_, n, StepPhase::Drain, drained.hasException());
    if (drained.hasException()) {
      failures.record(std::move(drained.exception()), n);
    }
    notify([&](Observer& o) { o.onBackgroundDrained(event(n)); });
  }

  void fail(folly::exception_wrapper error, std::uint32_t n) {
    if constexpr (Policy::kStopsAtFirstFailure) {
      traceNodeEnd(module_, n, StepPhase::Build, true);
      notify([&](Observer& o) { o.onNodeBuildFailed(event(n), error); });
    }
    if (Policy::kStopsAtFirstFailure &&
        error.is_compatible_with<folly::OperationCancelled>() &&
        (failures.primary || callerToken_.isCancellationRequested() ||
         deadlineExpired_.load())) {
      // A factory cancelled because of an earlier failure is a consequence,
      // not news; one cancelled by the caller or the deadline is that stop.
      noteExternalStop();
      return;
    }
    record(std::move(error), n);
    if (Policy::kStopsAtFirstFailure) {
      scope_.requestCancellation();
    }
  }

  // `destroyFailed` is the destructor's own failure, for a teardown's trace.
  void complete(std::uint32_t n, bool destroyFailed) {
    if constexpr (Policy::kStopsAtFirstFailure) {
      traceNodeEnd(module_, n, StepPhase::Build, false);
      notify([&](Observer& o) { o.onNodeBuildFinished(event(n)); });
    } else {
      traceNodeEnd(module_, n, StepPhase::Destroy, destroyFailed);
      notify([&](Observer& o) { o.onDestroyed(event(n)); });
    }
    completed.push_back(NodeId{n});
    release(n);
  }

  // The nodes waiting on n may proceed.
  void release(std::uint32_t n) {
    for (auto e = releases_.begin[n]; e < releases_.begin[n + 1]; ++e) {
      const std::uint32_t next = releases_.items[e];
      if (active_[next] && --pending_[next] == 0) {
        makeReady(next);
      }
    }
  }

  const NodeTable& table_;
  const std::string_view action_;
  const std::string_view module_;
  const std::optional<std::chrono::milliseconds> deadline_;
  const std::optional<std::chrono::milliseconds> rollbackDeadline_;
  // Only a deadline's message or an observer reads the registry.
  const bool tracksSteps_;
  Observer* const observer_;
  const void* const instance_;
  InFlightRegistry& registry_;
  std::atomic<bool> deadlineExpired_{false};
  const std::size_t activeCount_;
  // Active nodes a di::Select left unbuilt: done, though never run.
  std::size_t skipped_ = 0;
  const std::span<const NodeSteps> steps_;
  void* const container_;
  const folly::Executor::KeepAlive<> control_;
  const std::optional<std::size_t> cap_;
  const bool* const active_;
  const folly::CancellationToken callerToken_;
  folly::coro::CancellableAsyncScope scope_;
  const Csr releases_;
  const std::uint32_t* const priority_;
  std::optional<std::mt19937_64> shuffle_;
  std::unique_ptr<std::uint32_t[]> pending_;
  std::unique_ptr<folly::Executor::KeepAlive<>[]> stepExecutors_;
  Ready asyncReady_;
  Ready syncReady_;
  std::size_t inFlight_ = 0;
  folly::coro::Baton wake_;
};

} // namespace

namespace {

folly::coro::now_task<void> runTeardownAs(
    NodeTable table,
    std::span<const NodeSteps> steps,
    void* container,
    ScheduleOptions options,
    std::vector<NodeId> built,
    std::string_view action,
    InFlightRegistry& registry) {
  if (options.maxConcurrentAsync == std::size_t{0}) {
    throw std::logic_error("di: maxConcurrentAsync must be at least 1");
  }
  auto alive = std::make_unique<bool[]>(table.nodes);
  for (const NodeId n : built) {
    alive[n.value] = true;
  }
  PhaseRun<TeardownPolicy> teardown(
      table,
      steps,
      container,
      options,
      alive.get(),
      folly::CancellationToken{},
      action,
      registry);
  co_await folly::coro::co_withCancellation(
      folly::CancellationToken{},
      folly::coro::co_withExecutor(options.control, teardown.run()));
  if (!teardown.failures.primary) {
    co_return;
  }
  auto& failures = teardown.failures;
  co_yield folly::coro::co_error(ShutdownError(
      describe(table, action, failures),
      failingKey(table, failures),
      std::move(failures.primary),
      std::move(failures.secondary)));
}

} // namespace

folly::coro::now_task<std::vector<NodeId>> runBuild(
    NodeTable table,
    std::span<const NodeSteps> steps,
    void* container,
    ScheduleOptions options) {
  if (options.maxConcurrentAsync == std::size_t{0}) {
    throw std::logic_error("di: maxConcurrentAsync must be at least 1");
  }
  const auto& callerToken = co_await folly::coro::co_current_cancellation_token;
  InFlightRegistry registry;
  const auto graphEvent = [&] {
    return GraphEvent{
        options.module,
        std::chrono::steady_clock::now(),
        options.instance,
        options.graph,
        &registry};
  };
  traceBuildBegin(options.module);
  if (options.observer != nullptr) {
    options.observer->onBuildBegin(graphEvent());
  }
  // An expired build deadline acts on the strand, which a blocked step can
  // hold forever; this bound on the build and its rollback needs nothing from
  // the strand.
  std::optional<Watchdog> buildAndRollbackWatchdog;
  if (options.deadline && options.rollbackDeadline) {
    const auto bound = *options.deadline + *options.rollbackDeadline;
    buildAndRollbackWatchdog.emplace(
        bound, [&table, module = options.module, bound, &registry] {
          fatalDeadlineExceeded(deadlineMessage(
              table, "building and rolling back", module, bound, registry));
        });
  }
  PhaseRun<BuildPolicy> build(
      table,
      steps,
      container,
      options,
      table.reachable,
      callerToken,
      "building",
      registry);
  co_await folly::coro::co_withExecutor(options.control, build.run());
  if (!build.failures.primary) {
    traceBuildEnd(options.module, false);
    if (options.observer != nullptr) {
      options.observer->onBuildEnd(graphEvent(), nullptr);
    }
    co_return std::move(build.completed);
  }
  const auto rollbackWatchdog = std::move(build.rollbackWatchdog);
  ScheduleOptions rollbackOptions = options;
  rollbackOptions.deadline.reset();
  auto rollback = co_await folly::coro::co_awaitTry(runTeardownAs(
      table,
      steps,
      container,
      std::move(rollbackOptions),
      std::move(build.completed),
      "rolling back",
      registry));
  auto& failures = build.failures;
  if (const auto* shutdown = rollback.tryGetExceptionObject<ShutdownError>()) {
    failures.secondary.push_back(shutdown->primary);
    failures.secondary.insert(
        failures.secondary.end(),
        shutdown->secondary.begin(),
        shutdown->secondary.end());
  } else if (rollback.hasException()) {
    failures.secondary.push_back(std::move(rollback.exception()));
  }
  traceBuildEnd(options.module, true);
  if (options.observer != nullptr) {
    options.observer->onBuildEnd(graphEvent(), &failures.primary);
  }
  co_yield folly::coro::co_error(StartupError(
      describe(table, "building", failures),
      failingKey(table, failures),
      std::move(failures.primary),
      std::move(failures.secondary)));
}

folly::coro::now_task<void> runTeardown(
    NodeTable table,
    std::span<const NodeSteps> steps,
    void* container,
    ScheduleOptions options,
    std::vector<NodeId> built) {
  Observer* const observer = options.observer;
  const std::string_view module = options.module;
  InFlightRegistry registry;
  const auto graphEvent = [&,
                           instance = options.instance,
                           graph = options.graph] {
    return GraphEvent{
        module, std::chrono::steady_clock::now(), instance, graph, &registry};
  };
  traceTeardownBegin(module);
  if (observer != nullptr) {
    observer->onTeardownBegin(graphEvent());
  }
  auto result = co_await folly::coro::co_awaitTry(runTeardownAs(
      table,
      steps,
      container,
      std::move(options),
      std::move(built),
      "tearing down",
      registry));
  traceTeardownEnd(module, result.hasException());
  if (observer != nullptr) {
    observer->onTeardownEnd(
        graphEvent(), result.hasException() ? &result.exception() : nullptr);
  }
  if (result.hasException()) {
    co_yield folly::coro::co_error(std::move(result.exception()));
  }
}

void runSyncTeardown(const SyncTeardown& run) noexcept {
  InFlightRegistry registry;
  const auto now = [] { return std::chrono::steady_clock::now(); };
  const auto nodeEvent = [&](std::uint32_t n) {
    return NodeEvent{
        n,
        run.table.names != nullptr ? run.table.names[n] : std::string_view(),
        now(),
        run.instance,
        run.module};
  };
  traceTeardownBegin(run.module);
  if (run.observer != nullptr) {
    run.observer->onTeardownBegin(
        {run.module, now(), run.instance, run.graph, &registry});
  }
  for (const NodeId node : run.order) {
    const std::uint32_t n = node.value;
    traceNodeStart(run.module, n, StepPhase::Destroy);
    if (run.observer != nullptr) {
      run.observer->onDestroyStarted(nodeEvent(n));
    }
    {
      // A sync teardown has no deadline, so only an observer can read the
      // registry.
      std::optional<Running> running;
      if (run.observer != nullptr) {
        running.emplace(registry, n, "the destroying thread");
      }
      run.destroy(run.context, node);
    }
    traceNodeEnd(run.module, n, StepPhase::Destroy, false);
    if (run.observer != nullptr) {
      run.observer->onDestroyed(nodeEvent(n));
    }
  }
  traceTeardownEnd(run.module, false);
  if (run.observer != nullptr) {
    run.observer->onTeardownEnd(
        {run.module, now(), run.instance, run.graph, &registry}, nullptr);
  }
}

} // namespace facebook::di::detail
