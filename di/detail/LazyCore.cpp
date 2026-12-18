/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/detail/LazyCore.h>

#include <algorithm>
#include <chrono>
#include <stdexcept>
#include <string>
#include <utility>

#include <di/Errors.h>
#include <di/Observer.h>
#include <di/detail/Report.h>
#include <di/detail/Trace.h>
#include <di/detail/Watchdog.h>
#include <folly/CancellationToken.h>
#include <folly/OperationCancelled.h>
#include <folly/Try.h>
#include <folly/coro/Collect.h>
#include <folly/coro/CurrentExecutor.h>
#include <folly/coro/ViaIfAsync.h>
#include <folly/coro/WithCancellation.h>
#include <folly/coro/safe/NowTask.h>

namespace facebook::di::detail {
namespace {

constexpr std::uint32_t kNoVia = 0xffffffffu;

std::string_view reasonOf(SyncBuild why) {
  switch (why) {
    case SyncBuild::CoFn:
      return "is built by a di::CoFn";
    case SyncBuild::Placed:
      return "runs on another executor (di::On, di::Parallel or di::Blocking)";
    case SyncBuild::UsesBackground:
      return "requests di::Background&";
    case SyncBuild::Ok:
      break;
  }
  return "";
}

folly::coro::now_task<void> onExecutor(
    const folly::Executor::KeepAlive<>& executor,
    folly::coro::movable_task<void> task) {
  if (!executor) {
    co_await std::move(task);
    co_return;
  }
  co_await folly::coro::co_withExecutor(executor, std::move(task));
}

folly::coro::movable_task<void>
syncStep(void (*build)(void*, NodeId), void* container, NodeId n) {
  build(container, n);
  co_return;
}

} // namespace

LazyCore::LazyCore(
    NodeTable table,
    std::span<const NodeSteps> steps,
    const SyncBuild* syncBuild,
    void* container,
    LazyCoreOptions options)
    : table_(table),
      steps_(steps),
      syncBuild_(syncBuild),
      container_(container),
      options_(std::move(options)),
      state_(std::make_unique<std::atomic<State>[]>(table.nodes)),
      errors_(std::make_unique<folly::exception_wrapper[]>(table.nodes)),
      launched_(std::make_unique<bool[]>(table.nodes)),
      waiters_(
          std::make_unique<std::vector<folly::coro::Promise<void>>[]>(
              table.nodes)) {}

LazyCore::~LazyCore() = default;

bool LazyCore::isReady(NodeId n) const noexcept {
  return state_[n.value].load(std::memory_order_acquire) == State::Ready;
}

void LazyCore::markReady(NodeId n) {
  const std::lock_guard lock(mutex_);
  if (state_[n.value].load(std::memory_order_relaxed) != State::Unbuilt) {
    throw std::logic_error(
        "di: `" + name(n.value) + "` in `" + std::string(options_.module) +
        "` was already built; it can no longer be replaced");
  }
  state_[n.value].store(State::Ready, std::memory_order_release);
}

void LazyCore::ensureSync(NodeId n) {
  refuseIfStopped(n.value);
  if (isReady(n)) {
    return;
  }
  const Closure walk = closure(n.value);
  requireSyncBuildable(n.value, walk);
  for (const std::uint32_t k : walk.order) {
    const std::lock_guard lock(mutex_);
    refuseIfStopped(n.value);
    switch (state_[k].load(std::memory_order_relaxed)) {
      case State::Ready:
        continue;
      case State::Failed:
        throwFailed(n.value, k);
      case State::Building:
        throw std::logic_error(
            "di: internal error: `" + name(k) +
            "` is being built outside the build mutex");
      case State::Unbuilt:
        if (buildLocked(k)) {
          throwFailed(n.value, k);
        }
    }
  }
}

folly::coro::movable_task<void> LazyCore::co_ensure(NodeId id) {
  const std::uint32_t n = id.value;
  served_.store(true);
  refuseIfStopped(n);
  if (isReady(id)) {
    co_return;
  }
  folly::coro::Future<void> done;
  bool launch = false;
  {
    const std::lock_guard lock(mutex_);
    refuseIfStopped(n);
    switch (state_[n].load(std::memory_order_relaxed)) {
      case State::Ready:
        co_return;
      case State::Failed:
        throwFailed(n, n);
      case State::Unbuilt:
      case State::Building:
        break;
    }
    auto [promise, future] = folly::coro::makePromiseContract<void>();
    waiters_[n].push_back(std::move(promise));
    done = std::move(future);
    launch = !std::exchange(launched_[n], true);
    pendingLaunches_ += launch ? 1 : 0;
  }
  if (launch) {
    scope_.add(folly::coro::co_withExecutor(options_.control, buildTask(n)));
    const std::lock_guard lock(mutex_);
    if (--pendingLaunches_ == 0 && stopped_.load()) {
      launchesAdded_.post();
    }
  }
  co_await std::move(done);
}

folly::coro::movable_task<void> LazyCore::co_stop(
    std::optional<std::chrono::milliseconds> deadline) {
  if (joined_.load()) {
    co_return;
  }
  std::optional<Watchdog> watchdog;
  if (deadline) {
    watchdog.emplace(*deadline, [this, deadline] {
      fatalDeadlineExceeded(
          "di: stopping `" + std::string(options_.module) + "` exceeded its " +
          std::to_string(deadline->count()) +
          "ms teardown deadline; still building: " + building());
    });
  }
  {
    const std::lock_guard lock(mutex_);
    stopped_.store(true);
    if (pendingLaunches_ == 0) {
      launchesAdded_.post();
    }
  }
  co_await launchesAdded_;
  scope_.requestCancellation();
  co_await scope_.joinAsync();
  joined_.store(true);
}

// Called from the watchdog thread; reads only the atomic states.
std::string LazyCore::building() const {
  std::string nodes;
  for (std::uint32_t n = 0; n < table_.nodes; ++n) {
    if (state_[n].load() == State::Building) {
      nodes += (nodes.empty() ? "`" : ", `") + name(n) + "`";
    }
  }
  return nodes.empty() ? "(none)" : nodes;
}

void LazyCore::refuseIfStopped(std::uint32_t requested) const {
  if (stopped_.load()) {
    throw StoppedError(
        "di: `" + name(requested) + "` requested from `" +
        std::string(options_.module) + "` after its teardown started");
  }
}

bool LazyCore::needsJoin() const noexcept {
  return served_.load() && !joined_.load();
}

folly::coro::movable_task<void> LazyCore::buildTask(std::uint32_t n) {
  folly::exception_wrapper error = co_await buildDependencies(n);
  if (!error) {
    error = co_await runStep(n);
  }
  // Anything but a node's own failure is the build being cancelled: a
  // dependency wait cancelled by teardown, or a dependency request refused
  // after it started.
  if (error && !error.is_compatible_with<StartupError>()) {
    error = folly::make_exception_wrapper<StartupError>(
        "di: building `" + name(n) + "` in `" + std::string(options_.module) +
            "` was cancelled by its teardown",
        std::string(),
        folly::make_exception_wrapper<folly::OperationCancelled>(),
        std::vector<folly::exception_wrapper>{});
  }
  std::vector<folly::coro::Promise<void>> waiters;
  {
    const std::lock_guard lock(mutex_);
    launched_[n] = false;
    waiters = std::exchange(waiters_[n], {});
  }
  for (auto& waiter : waiters) {
    if (error) {
      waiter.setException(error);
    } else {
      waiter.setValue();
    }
  }
}

// A failed dependency fails this request but leaves the node unbuilt: only
// its own build step can poison it. The first failure ends the wait for the
// others, whose builds go on in the scope for their next requester.
folly::coro::now_task<folly::exception_wrapper> LazyCore::buildDependencies(
    std::uint32_t n) {
  folly::CancellationSource firstFailure;
  const auto token = folly::cancellation_token_merge(
      co_await folly::coro::co_current_cancellation_token,
      firstFailure.getToken());
  folly::exception_wrapper error;
  std::vector<folly::coro::movable_task<void>> dependencies;
  for (auto e = table_.depBegin[n]; e < table_.depBegin[n + 1]; ++e) {
    dependencies.push_back(
        awaitDependency(NodeId{table_.deps[e]}, token, firstFailure, error));
  }
  co_await folly::coro::collectAllRange(std::move(dependencies));
  co_return error;
}

// Runs on the control executor like its caller, so `error` needs no lock.
folly::coro::movable_task<void> LazyCore::awaitDependency(
    NodeId d,
    folly::CancellationToken token,
    folly::CancellationSource& firstFailure,
    folly::exception_wrapper& error) {
  auto result = co_await folly::coro::co_awaitTry(
      folly::coro::co_withCancellation(std::move(token), co_ensure(d)));
  if (result.hasException() && !error) {
    error = std::move(result.exception());
    firstFailure.requestCancellation();
  }
}

folly::coro::now_task<folly::exception_wrapper> LazyCore::runStep(
    std::uint32_t n) {
  const NodeSteps& step = steps_[n];
  {
    const std::lock_guard lock(mutex_);
    switch (state_[n].load(std::memory_order_relaxed)) {
      case State::Ready:
        co_return folly::exception_wrapper{};
      case State::Failed:
        co_return failure(n, n);
      case State::Unbuilt:
      case State::Building:
        break;
    }
    // A get<T>() may need the same node; building it under the mutex, as
    // get<T>() does, keeps the two from overlapping.
    if (syncBuild_[n] == SyncBuild::Ok) {
      co_return buildLocked(n) ? failure(n, n) : folly::exception_wrapper{};
    }
    if (skippedLocked(n)) {
      co_return folly::exception_wrapper{};
    }
    state_[n].store(State::Building, std::memory_order_relaxed);
    traceNodeStart(options_.module, n, StepPhase::Build);
    if (options_.observer != nullptr) {
      options_.observer->onNodeBuildStarted(event(n));
    }
  }
  const auto executor = step.executor != nullptr
      ? step.executor(container_, NodeId{n})
      : folly::Executor::KeepAlive<>{};
  auto result = co_await folly::coro::co_awaitTry(onExecutor(
      executor,
      step.buildAsync != nullptr
          ? step.buildAsync(container_, NodeId{n})
          : syncStep(step.build, container_, NodeId{n})));
  if (result.hasException()) {
    if (step.drain != nullptr) {
      traceNodeStart(options_.module, n, StepPhase::Drain);
      if (options_.observer != nullptr) {
        const std::lock_guard lock(mutex_);
        options_.observer->onDrainStarted(event(n));
      }
      const auto drained = co_await folly::coro::co_awaitTry(
          onExecutor(executor, step.drain(container_, NodeId{n})));
      traceNodeEnd(
          options_.module, n, StepPhase::Drain, drained.hasException());
    }
    const std::lock_guard lock(mutex_);
    if (step.drain != nullptr && options_.observer != nullptr) {
      options_.observer->onBackgroundDrained(event(n));
    }
    errors_[n] = std::move(result.exception());
    state_[n].store(State::Failed, std::memory_order_relaxed);
    traceNodeEnd(options_.module, n, StepPhase::Build, true);
    if (options_.observer != nullptr) {
      options_.observer->onNodeBuildFailed(event(n), errors_[n]);
    }
    co_return failure(n, n);
  }
  const std::lock_guard lock(mutex_);
  built_.push_back(NodeId{n});
  state_[n].store(State::Ready, std::memory_order_release);
  traceNodeEnd(options_.module, n, StepPhase::Build, false);
  if (options_.observer != nullptr) {
    options_.observer->onNodeBuildFinished(event(n));
  }
  co_return folly::exception_wrapper{};
}

std::vector<NodeId> LazyCore::takeBuilt() {
  const std::lock_guard lock(mutex_);
  return std::exchange(built_, {});
}

std::vector<NodeId> LazyCore::built() const {
  const std::lock_guard lock(mutex_);
  return built_;
}

// Iterative post-order walk over the dependency edges (no recursion along
// chains, rule R1).
LazyCore::Closure LazyCore::closure(std::uint32_t n) const {
  Closure walk{{}, std::vector<std::uint32_t>(table_.nodes, kNoVia)};
  std::vector<bool> seen(table_.nodes);
  std::vector<std::pair<std::uint32_t, std::uint32_t>> stack{
      {n, table_.depBegin[n]}};
  seen[n] = true;
  while (!stack.empty()) {
    const auto [k, e] = stack.back();
    if (e == table_.depBegin[k + 1]) {
      walk.order.push_back(k);
      stack.pop_back();
      continue;
    }
    ++stack.back().second;
    const std::uint32_t d = table_.deps[e];
    if (!seen[d]) {
      seen[d] = true;
      walk.via[d] = k;
      stack.emplace_back(d, table_.depBegin[d]);
    }
  }
  return walk;
}

void LazyCore::requireSyncBuildable(std::uint32_t n, const Closure& walk)
    const {
  const auto blocker =
      std::find_if(walk.order.begin(), walk.order.end(), [&](std::uint32_t k) {
        return syncBuild_[k] != SyncBuild::Ok;
      });
  if (blocker == walk.order.end()) {
    return;
  }
  std::vector<std::uint32_t> path{*blocker};
  while (walk.via[path.back()] != kNoVia) {
    path.push_back(walk.via[path.back()]);
  }
  std::string message = "di: `" + name(n) + "` cannot be built by get<T>(): `" +
      name(*blocker) + "` " + std::string(reasonOf(syncBuild_[*blocker])) +
      "\n  path: ";
  for (auto it = path.rbegin(); it != path.rend(); ++it) {
    message += (it == path.rbegin() ? "`" : " -> `") + name(*it) + "`";
  }
  message += "\n  fix:  use co_get<T>() for `" + name(n) + "`";
  throw std::logic_error(message);
}

folly::exception_wrapper LazyCore::buildLocked(std::uint32_t k) {
  if (skippedLocked(k)) {
    return {};
  }
  state_[k].store(State::Building, std::memory_order_relaxed);
  traceNodeStart(options_.module, k, StepPhase::Build);
  if (options_.observer != nullptr) {
    options_.observer->onNodeBuildStarted(event(k));
  }
  try {
    steps_[k].build(container_, NodeId{k});
  } catch (...) {
    errors_[k] = folly::exception_wrapper(std::current_exception());
    state_[k].store(State::Failed, std::memory_order_relaxed);
    traceNodeEnd(options_.module, k, StepPhase::Build, true);
    if (options_.observer != nullptr) {
      options_.observer->onNodeBuildFailed(event(k), errors_[k]);
    }
    return errors_[k];
  }
  built_.push_back(NodeId{k});
  state_[k].store(State::Ready, std::memory_order_release);
  traceNodeEnd(options_.module, k, StepPhase::Build, false);
  if (options_.observer != nullptr) {
    options_.observer->onNodeBuildFinished(event(k));
  }
  return {};
}

// A node its di::Select skipped is ready without being built: nothing to tear
// down, nothing for observers.
bool LazyCore::skippedLocked(std::uint32_t k) {
  const NodeSteps& step = steps_[k];
  if (step.skipped == nullptr || !step.skipped(container_, NodeId{k})) {
    return false;
  }
  state_[k].store(State::Ready, std::memory_order_release);
  return true;
}

folly::exception_wrapper LazyCore::failure(
    std::uint32_t requested,
    std::uint32_t failed) const {
  return folly::make_exception_wrapper<StartupError>(
      "di: building `" + name(requested) + "` in `" +
          std::string(options_.module) + "` failed: `" + name(failed) +
          "` threw " + errors_[failed].what().toStdString(),
      name(failed),
      errors_[failed],
      std::vector<folly::exception_wrapper>{});
}

void LazyCore::throwFailed(std::uint32_t requested, std::uint32_t failed)
    const {
  failure(requested, failed).throw_exception();
}

NodeEvent LazyCore::event(std::uint32_t n) const {
  return {
      n,
      table_.names != nullptr ? table_.names[n] : std::string_view(),
      std::chrono::steady_clock::now(),
      options_.instance,
      options_.module};
}

std::string LazyCore::name(std::uint32_t n) const {
  return table_.names != nullptr ? std::string(table_.names[n])
                                 : "node " + std::to_string(n);
}

} // namespace facebook::di::detail
