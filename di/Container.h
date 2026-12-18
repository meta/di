/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Names-only (rule R7): everything a TU holding a Container<M> needs, and no
// analysis. The owner TU includes ContainerImpl.h and writes
// `template class facebook::di::Container<M>;`; module headers declare the
// matching `extern template`.

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <new>
#include <optional>
#include <stdexcept>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include <di/Bind.h>
#include <di/Errors.h>
#include <di/Fwd.h>
#include <di/Module.h>
#include <di/detail/Checks.h>
#include <di/detail/Keys.h>
#include <di/detail/List.h>
#include <di/detail/NodeId.h>
#include <di/detail/Report.h>
#include <di/detail/Slots.h>
#include <di/detail/Storage.h>
#include <di/detail/TypeName.h>
#include <folly/ExceptionWrapper.h>
#include <folly/Executor.h>
#include <folly/Portability.h>
#include <folly/coro/Baton.h>
#include <folly/coro/Cleanup.h>
#include <folly/coro/Task.h>
#include <folly/coro/Traits.h>
#include <folly/coro/ValueOrFatal.h>
#include <folly/coro/ViaIfAsync.h>
#include <folly/coro/safe/AsyncClosure-fwd.h>
#include <folly/coro/safe/NowTask.h>

namespace facebook::di {

class Observer;

namespace detail {
struct Execution;
struct UnitRuntime;
} // namespace detail

// Who keeps construction and teardown code from overlapping.
enum class Serialize {
  // A strand the container creates over `BuildOptions::executor`.
  OnStrand,
  // Nobody: steps run on `BuildOptions::executor` concurrently, and the
  // constructors must be thread-safe. The scheduler still keeps its own
  // strand.
  ByExecutor,
};

struct BuildOptions {
  // The parent of the container's strand; folly::getGlobalCPUExecutor() when
  // empty. The container holds it until teardown finishes, so a
  // blockingWait-driven executor passed here must see teardown complete
  // inside the same blockingWait, or that blockingWait never returns.
  folly::Executor::KeepAlive<> executor = {};
  // Who keeps construction and teardown code from overlapping; see
  // Serialize.
  Serialize serialize = Serialize::OnStrand;
  // At most this many async factories or cleanups in flight; unlimited when
  // empty.
  std::optional<std::size_t> maxConcurrentAsync = 64;
  // Threads of the pool that runs di::Blocking steps; created only for a
  // module that has one.
  std::size_t blockingThreads = 4;
  // Enforced off-thread. An expired build deadline is a build failure
  // (di::DeadlineExceeded) and rolls back; an expired rollback or teardown
  // deadline aborts the process, listing the steps still running, because
  // sync destructors and steps ignoring cancellation cannot be stopped. A
  // build step blocking the strand delays the rollback; with both build and
  // rollback deadlines set, their sum bounds startup regardless.
  std::optional<std::chrono::milliseconds> buildDeadline;
  std::optional<std::chrono::milliseconds> rollbackDeadline;
  std::optional<std::chrono::milliseconds> teardownDeadline;
  // Receives this container's lifecycle events (Observer.h); none when null.
  // Kept until teardown finishes.
  std::shared_ptr<Observer> observer;
  // For tests: runs equally ranked ready nodes in an order drawn from this
  // seed, in build and teardown, to expose undeclared order dependencies.
  std::optional<std::uint64_t> shuffleSeed;
};

template <class M>
class Container {
 public:
  template <class... P>
  explicit Container(detail::Provided<P>... provided) {
    if constexpr (!detail::instancesOk_v<M, P...>) {
      FOLLY_PUSH_WARNING
      FOLLY_CLANG_DISABLE_WARNING("-Wc++26-extensions")
      static_assert(false, detail::instancesMessage_v<M, P...>.view());
      FOLLY_POP_WARNING
    } else {
      storage_.storeInstances(std::move(provided.value)...);
      initialize();
    }
  }

  // Destroys the built nodes in reverse build order, then the provided
  // Instances. A built node with an async teardown step (co_cleanup) cannot
  // be torn down here: destroying the container before awaiting its teardown
  // is fatal and names those nodes.
  ~Container();

  Container(const Container&) = delete;
  Container& operator=(const Container&) = delete;
  Container(Container&&) = delete;
  Container& operator=(Container&&) = delete;

  // Builds every node the Roots reach (all nodes without Roots) in
  // topological order. If a recipe throws, the nodes built so far are
  // destroyed in reverse order and the exception propagates; build() may then
  // be called again.
  void build()
    requires IsSyncOnly<M>;

  // Builds every node the Roots reach, starting each once its dependencies
  // are built; async factories overlap while suspended. If any recipe fails,
  // the nodes built so far are torn down and di::StartupError is thrown.
  folly::coro::movable_task<void> co_build(BuildOptions options = {});

  // folly's async-RAII CPO: `co_await folly::coro::co_cleanup(std::move(c))`
  // tears the built graph down, each node after all its consumers, awaiting
  // co_cleanup steps concurrently where the graph allows. Throws
  // di::ShutdownError after releasing every node. Idempotent: a call made
  // while another teardown is in flight completes when that one does (the
  // first caller receives any ShutdownError).
  friend folly::coro::movable_task<void> tag_invoke(
      folly::coro::co_cleanup_fn,
      Container&& c) {
    return c.co_teardown();
  }

  // async_closure's capture protocol, so a Container can be captured with
  // `folly::bind::capture_in_place<Container<M>>(...)`. The protocol has no
  // error channel: a teardown failure there is fatal.
  folly::coro::
      value_or_fatal<folly::coro::movable_task<>, folly::coro::on_stopped_void>
      co_cleanup(
          folly::coro::async_closure_private_t,
          const folly::exception_wrapper*);

  // A key declared di::MaySkip: nullptr when the di::Select that needs it
  // chose another alternative.
  template <class T>
  detail::KeyObject<T>* tryGet() const {
    detail::checkTryGet<M, T>();
    const detail::Slot& s = exportedSlot<T>();
    if (s.obj == nullptr) {
      return nullptr;
    }
    return &reinterpret_cast<detail::RefGetter<detail::KeyObject<T>>>(
        s.refGetter)(s);
  }

  template <class T>
  detail::KeyObject<T>& get() const {
    if constexpr (detail::maySkip_v<M, T>) {
      FOLLY_PUSH_WARNING
      FOLLY_CLANG_DISABLE_WARNING("-Wc++26-extensions")
      static_assert(false, detail::maySkipGetMessage_v<M, T>.view());
      FOLLY_POP_WARNING
    }
    if constexpr (detail::absentKey_v<M, T>) {
      FOLLY_PUSH_WARNING
      FOLLY_CLANG_DISABLE_WARNING("-Wc++26-extensions")
      static_assert(false, detail::absentGetMessage_v<M, T>.view());
      FOLLY_POP_WARNING
    }
    if constexpr (detail::transientKey_v<M, T>) {
      FOLLY_PUSH_WARNING
      FOLLY_CLANG_DISABLE_WARNING("-Wc++26-extensions")
      static_assert(false, detail::transientGetMessage_v<M, T>.view());
      FOLLY_POP_WARNING
    }
    const detail::Slot& s = exportedSlot<T>();
    return reinterpret_cast<detail::RefGetter<detail::KeyObject<T>>>(
        s.refGetter)(s);
  }

  template <class T>
  std::shared_ptr<detail::KeyObject<T>> shared() const {
    if constexpr (detail::maySkip_v<M, T>) {
      FOLLY_PUSH_WARNING
      FOLLY_CLANG_DISABLE_WARNING("-Wc++26-extensions")
      static_assert(false, detail::maySkipGetMessage_v<M, T>.view());
      FOLLY_POP_WARNING
    }
    if constexpr (detail::absentKey_v<M, T>) {
      FOLLY_PUSH_WARNING
      FOLLY_CLANG_DISABLE_WARNING("-Wc++26-extensions")
      static_assert(false, detail::absentGetMessage_v<M, T>.view());
      FOLLY_POP_WARNING
    }
    if constexpr (detail::transientKey_v<M, T>) {
      FOLLY_PUSH_WARNING
      FOLLY_CLANG_DISABLE_WARNING("-Wc++26-extensions")
      static_assert(false, detail::transientGetMessage_v<M, T>.view());
      FOLLY_POP_WARNING
    }
    if constexpr (detail::inlineKey_v<M, T>) {
      FOLLY_PUSH_WARNING
      FOLLY_CLANG_DISABLE_WARNING("-Wc++26-extensions")
      static_assert(false, detail::inlineSharedGetMessage_v<M, T>.view());
      FOLLY_POP_WARNING
    }
    const detail::Slot& s = exportedSlot<T>();
    return reinterpret_cast<detail::SharedGetter<detail::KeyObject<T>>>(
        s.sharedGetter)(s);
  }

  // A new object of di::Transient key T, built from its dependencies. It
  // must not outlive the container.
  template <class T>
  std::unique_ptr<detail::KeyObject<T>> create() const {
    if constexpr (detail::maySkip_v<M, T>) {
      FOLLY_PUSH_WARNING
      FOLLY_CLANG_DISABLE_WARNING("-Wc++26-extensions")
      static_assert(false, detail::maySkipGetMessage_v<M, T>.view());
      FOLLY_POP_WARNING
    }
    if constexpr (detail::absentKey_v<M, T>) {
      FOLLY_PUSH_WARNING
      FOLLY_CLANG_DISABLE_WARNING("-Wc++26-extensions")
      static_assert(false, detail::absentGetMessage_v<M, T>.view());
      FOLLY_POP_WARNING
    } else if constexpr (
        detail::boundKey_v<M, T> && !detail::transientKey_v<M, T>) {
      FOLLY_PUSH_WARNING
      FOLLY_CLANG_DISABLE_WARNING("-Wc++26-extensions")
      static_assert(false, detail::createOfNodeMessage_v<M, T>.view());
      FOLLY_POP_WARNING
    }
    return detail::makeFrom<detail::KeyObject<T>>(exportedSlot<T>());
  }

  // A new object of a di::Transient key declared di::MaySkip; nullptr when
  // the di::Select that needs it chose another alternative.
  template <class T>
  std::unique_ptr<detail::KeyObject<T>> tryCreate() const {
    detail::checkTryCreate<M, T>();
    const detail::Slot& s = exportedSlot<T>();
    if (s.maker == nullptr) {
      return nullptr;
    }
    return detail::makeFrom<detail::KeyObject<T>>(s);
  }

 private:
  using Storage = detail::Storage<M>;

  template <class T>
  const detail::Slot& exportedSlot() const {
    constexpr std::uint32_t i = Storage::template nodeOf<T>();
    if (!built_) {
      throw std::logic_error(
          std::string("di: get<") + std::string(detail::typeName<T>()) +
          ">() before build()");
    }
    return storage_.slots()[i];
  }

  // Out of line in ContainerImpl.h: fires the graph's di: diagnostics when the
  // owner TU instantiates the container.
  void initialize();
  folly::coro::movable_task<void> co_teardown();
  void failIfAsyncTeardownPending() const;
  void unwind() noexcept;
  // Roots that compose separately compiled modules (units) build and tear
  // down the spliced graph instead of their own.
  void buildSpliced();
  void unwindSpliced() noexcept;

  Storage storage_;
  // In build order (topological), so unwinding runs it backwards.
  std::vector<detail::NodeId> builtNodes_;
  bool built_ = false;
  // The executors co_build ran on, kept until teardown finishes. A
  // shared_ptr, so TUs that only hold a container never need the type.
  std::shared_ptr<detail::Execution> execution_;
  std::optional<std::size_t> maxConcurrentAsync_;
  // The units' state and the spliced graph, for one build; only modules
  // with units have one.
  std::shared_ptr<detail::UnitRuntime> units_;
  bool tearingDown_ = false;
  folly::coro::Baton teardownDone_;
};

// Runs `body` over the built container `c`, then awaits its teardown on every
// exit path. A failure of `body` is rethrown after teardown.
template <class M, class F>
auto co_withBuilt(Container<M>& c, F body) -> folly::coro::now_task<
    folly::coro::semi_await_result_t<std::invoke_result_t<F&>>> {
  using Result = folly::coro::semi_await_result_t<std::invoke_result_t<F&>>;
  // Calling the body inside a coroutine turns a body that throws before
  // returning its awaitable into a failed Task, so teardown still runs.
  auto invokeBody = [](F& f) -> folly::coro::now_task<Result> {
    co_return co_await f();
  };
  auto result = co_await folly::coro::co_awaitTry(invokeBody(body));
  auto teardown =
      co_await folly::coro::co_awaitTry(folly::coro::co_cleanup(std::move(c)));
  if (result.hasException()) {
    if (teardown.hasException()) {
      detail::logDroppedTeardownError(teardown.exception());
    }
    co_yield folly::coro::co_error(std::move(result.exception()));
  }
  if (teardown.hasException()) {
    co_yield folly::coro::co_error(std::move(teardown.exception()));
  }
  co_return std::move(result).value();
}

// Builds `c` first; if the build fails it has already rolled back.
template <class M, class F>
auto co_withBuilt(Container<M>& c, BuildOptions options, F body)
    -> folly::coro::now_task<
        folly::coro::semi_await_result_t<std::invoke_result_t<F&>>> {
  co_await c.co_build(std::move(options));
  co_return co_await di::co_withBuilt(c, std::move(body));
}

} // namespace facebook::di
