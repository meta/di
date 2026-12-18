/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Producer-only: the owner TU of a LazyContainer<M> includes this and writes
// `template class facebook::di::LazyContainer<M>;`.

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include <di/ContainerImpl.h>
#include <di/LazyContainer.h>
#include <di/detail/LazyCore.h>
#include <folly/ExceptionWrapper.h>
#include <folly/Try.h>
#include <folly/coro/Baton.h>
#include <folly/coro/safe/NowTask.h>

namespace facebook::di::detail {

template <class Node>
constexpr SyncBuild syncBuildOf() {
  using Info = NodeInfo<Node>;
  return Info::asyncBuild                    ? SyncBuild::CoFn
      : Info::placement != Placement::Strand ? SyncBuild::Placed
      : Info::usesBackground                 ? SyncBuild::UsesBackground
                                             : SyncBuild::Ok;
}
template <std::size_t N>
struct SyncBuildTable {
  SyncBuild v[N + 1];
};
template <class... Node>
consteval SyncBuildTable<sizeof...(Node)> makeSyncBuild(List<Node...>) {
  return {{syncBuildOf<Node>()..., SyncBuild::Ok}};
}
template <class M>
struct SyncBuildFor {
  static constexpr auto table = detail::makeSyncBuild(ResolvedNodesOf<M>{});
};

// Everything a LazyContainer runs: its executors, the view its node steps
// read, and the core that tracks what is built. Heap-allocated and never
// moved, so the core can keep a pointer to `view`.
struct LazyRuntime {
  LazyRuntime(
      std::shared_ptr<Execution> executionIn,
      Slot* slots,
      std::byte* arena,
      NodeTable table,
      std::span<const NodeSteps> steps,
      const SyncBuild* syncBuild,
      std::string_view module,
      const void* instance)
      : execution(std::move(executionIn)),
        view{slots, arena, execution.get()},
        core(
            table,
            steps,
            syncBuild,
            &view,
            {.control = execution->control,
             .module = module,
             .observer = execution->observer.get(),
             .instance = instance}) {}
  LazyRuntime(const LazyRuntime&) = delete;
  LazyRuntime& operator=(const LazyRuntime&) = delete;
  LazyRuntime(LazyRuntime&&) = delete;
  LazyRuntime& operator=(LazyRuntime&&) = delete;
  ~LazyRuntime() = default;

  std::shared_ptr<Execution> execution;
  RuntimeView view;
  LazyCore core;
  // A teardown awaited while another runs completes when that one does, with
  // its error.
  bool tearingDown = false;
  bool tornDown = false;
  folly::coro::Baton teardownDone;
  folly::exception_wrapper teardownError;
};

static_assert(!std::is_move_constructible_v<LazyRuntime>);
static_assert(!std::is_move_assignable_v<LazyRuntime>);

} // namespace facebook::di::detail

namespace facebook::di {

template <class M>
void LazyContainer<M>::initialize(LazyOptions options) {
  if constexpr (detail::Flatten<M>::hasUnits) {
    FOLLY_PUSH_WARNING
    FOLLY_CLANG_DISABLE_WARNING("-Wc++26-extensions")
    static_assert(
        false,
        detail::unitsUnsupportedMessage_v<M, detail::UnitsForm::LazyContainer>.view());
    FOLLY_POP_WARNING
  } else if constexpr (!detail::ok_v<M>) {
    FOLLY_PUSH_WARNING
    FOLLY_CLANG_DISABLE_WARNING("-Wc++26-extensions")
    static_assert(false, detail::message_v<M>.view());
    FOLLY_POP_WARNING
  } else {
    using S = detail::SchedulerTablesFor<M>;
    storage_.allocateArena();
    runtime_ = std::make_shared<detail::LazyRuntime>(
        detail::makeExecution<M>(
            {.executor = std::move(options.executor),
             .serialize = options.serialize,
             .blockingThreads = options.blockingThreads,
             .teardownDeadline = options.teardownDeadline,
             .observer = std::move(options.observer)}),
        storage_.slots(),
        storage_.arena(),
        S::table,
        S::steps.steps,
        detail::SyncBuildFor<M>::table.v,
        detail::typeName<M>(),
        this);
  }
}

template <class M>
void LazyContainer<M>::ensure(std::uint32_t node) {
  runtime_->core.ensureSync(detail::NodeId{node});
}

template <class M>
folly::coro::movable_task<void> LazyContainer<M>::co_ensure(
    std::uint32_t node) {
  return runtime_->core.co_ensure(detail::NodeId{node});
}

// Stops building, then screens the builds that finished while stopping too.
template <class M>
folly::coro::now_task<void> LazyContainer<M>::co_stopBuilds(
    const folly::Executor* current) {
  auto& runtime = *runtime_;
  co_await runtime.core.co_stop(runtime.execution->teardownDeadline);
  detail::rejectTeardownOnOwnedExecutor<M>(
      storage_.slots(), runtime.core.built(), current);
}

template <class M>
folly::coro::movable_task<void> LazyContainer<M>::co_teardown() {
  if constexpr (detail::ok_v<M>) {
    using S = detail::SchedulerTablesFor<M>;
    auto& runtime = *runtime_;
    if (runtime.tornDown) {
      co_return;
    }
    if (runtime.tearingDown) {
      co_await runtime.teardownDone;
      if (runtime.teardownError) {
        co_yield folly::coro::co_error(runtime.teardownError);
      }
      co_return;
    }
    const folly::Executor* current = co_await folly::coro::co_current_executor;
    detail::rejectTeardownOnOwnedExecutor<M>(
        storage_.slots(), runtime.core.built(), current);
    runtime.tearingDown = true;
    runtime.teardownError = {};
    runtime.teardownDone.reset();
    const auto& execution = *runtime.execution;
    auto stopped = co_await folly::coro::co_awaitTry(co_stopBuilds(current));
    if (stopped.hasException()) {
      // Nothing was torn down; a later teardown may run it.
      runtime.tearingDown = false;
      runtime.teardownError = stopped.exception();
      runtime.teardownDone.post();
      co_yield folly::coro::co_error(std::move(stopped.exception()));
    }
    auto result = co_await folly::coro::co_awaitTry(
        detail::runTeardown(
            S::table,
            S::steps.steps,
            &runtime.view,
            {.control = execution.control,
             .deadline = execution.teardownDeadline,
             .module = detail::typeName<M>(),
             .observer = execution.observer.get(),
             .graph = &detail::GraphInfoFor<M>::info,
             .instance = this},
            runtime.core.takeBuilt()));
    runtime.tearingDown = false;
    runtime.tornDown = true;
    if (result.hasException()) {
      runtime.teardownError = result.exception();
    }
    runtime.teardownDone.post();
    if (result.hasException()) {
      co_yield folly::coro::co_error(std::move(result.exception()));
    }
  }
}

template <class M>
folly::coro::
    value_or_fatal<folly::coro::movable_task<>, folly::coro::on_stopped_void>
    LazyContainer<M>::co_cleanup(
        folly::coro::async_closure_private_t,
        const folly::exception_wrapper*) {
  auto result = co_await folly::coro::co_awaitTry(co_teardown());
  if (result.hasException()) {
    detail::fatalTeardownWithoutErrorChannel(result.exception());
  }
}

template <class M>
LazyContainer<M>::~LazyContainer() {
  if constexpr (detail::ok_v<M>) {
    using S = detail::SchedulerTablesFor<M>;
    if (runtime_ && runtime_->core.needsJoin()) {
      detail::fatalLazyNotTornDown(detail::typeName<M>());
    }
    if (runtime_) {
      const std::vector<detail::NodeId> built = runtime_->core.takeBuilt();
      const auto& asyncTeardown = detail::PlanFor<M>::schedule.asyncTeardown;
      std::string pending;
      for (const detail::NodeId n : built) {
        if (asyncTeardown[n.value]) {
          pending += " `";
          pending += S::names.names[n.value];
          pending += "`";
        }
      }
      if (!pending.empty()) {
        detail::fatalAsyncTeardownPending(detail::typeName<M>(), pending);
      }
      // Dependencies were built before their consumers.
      const std::vector<detail::NodeId> order(built.rbegin(), built.rend());
      if (!order.empty()) {
        detail::runSyncTeardown(
            {.table = S::table,
             .module = detail::typeName<M>(),
             .observer = runtime_->execution->observer.get(),
             .graph = &detail::GraphInfoFor<M>::info,
             .instance = this,
             .order = order,
             .destroy =
                 [](void* view, detail::NodeId n) noexcept {
                   detail::SchedulerTablesFor<M>::steps.steps[n.value].destroy(
                       view, n);
                 },
             .context = &runtime_->view});
      }
    }
  }
  storage_.destroyInstances();
}

} // namespace facebook::di
