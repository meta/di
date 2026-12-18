/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Names-only (rule R7): everything a TU holding a LazyContainer<M> needs, and
// no analysis. The owner TU includes LazyContainerImpl.h and writes
// `template class facebook::di::LazyContainer<M>;`; module headers declare
// the matching `extern template`.

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <utility>

#include <di/Container.h>
#include <di/detail/Storage.h>
#include <folly/Executor.h>
#include <folly/Portability.h>
#include <folly/coro/Cleanup.h>
#include <folly/coro/Task.h>
#include <folly/coro/safe/NowTask.h>

namespace facebook::di {

namespace detail {
struct LazyRuntime;
} // namespace detail

// How a LazyContainer runs what it builds; the same meanings as in
// BuildOptions.
struct LazyOptions {
  folly::Executor::KeepAlive<> executor = {};
  Serialize serialize = Serialize::OnStrand;
  std::size_t blockingThreads = 4;
  std::optional<std::chrono::milliseconds> teardownDeadline;
  std::shared_ptr<Observer> observer;
};

// Builds a node, and whatever of its dependencies is missing, on its first
// request; nodes nobody requested are never built. Requests may come from any
// thread. Synchronous constructors never overlap one another; an async
// factory, or a step placed with di::On, di::Parallel or di::Blocking, may run
// while a get<T>() constructor runs on another thread.
template <class M>
class LazyContainer {
 public:
  template <class... P>
  explicit LazyContainer(detail::Provided<P>... provided)
      : LazyContainer(LazyOptions{}, std::move(provided)...) {}

  template <class... P>
  explicit LazyContainer(LazyOptions options, detail::Provided<P>... provided) {
    if constexpr (!detail::instancesOk_v<M, P...>) {
      FOLLY_PUSH_WARNING
      FOLLY_CLANG_DISABLE_WARNING("-Wc++26-extensions")
      static_assert(false, detail::instancesMessage_v<M, P...>.view());
      FOLLY_POP_WARNING
    } else {
      initialize(std::move(options));
      storage_.storeInstances(std::move(provided.value)...);
    }
  }

  // Destroys the built nodes, consumers first, then the provided Instances.
  // A built node with an async teardown step (co_cleanup), or a container
  // that served co_get, cannot be torn down here: destroying it before
  // awaiting its teardown is fatal.
  ~LazyContainer();

  LazyContainer(const LazyContainer&) = delete;
  LazyContainer& operator=(const LazyContainer&) = delete;
  LazyContainer(LazyContainer&&) = delete;
  LazyContainer& operator=(LazyContainer&&) = delete;

  // A key declared di::MaySkip, its closure built like get(): nullptr when
  // the di::Select that needs it chose another alternative.
  template <class T>
  detail::KeyObject<T>* tryGet() {
    detail::checkTryGet<M, T>();
    const detail::Slot& s = readySlot<T>();
    if (s.obj == nullptr) {
      return nullptr;
    }
    return &reinterpret_cast<detail::RefGetter<detail::KeyObject<T>>>(
        s.refGetter)(s);
  }

  // Builds T's closure on the calling thread if needed. Throws
  // std::logic_error when the closure needs the async forms (a di::CoFn, an
  // execution modifier, di::Background&), and di::StartupError when a node of
  // it fails; a node whose own build failed rethrows that failure from then
  // on.
  template <class T>
  detail::KeyObject<T>& get() {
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
    const detail::Slot& s = readySlot<T>();
    return reinterpret_cast<detail::RefGetter<detail::KeyObject<T>>>(
        s.refGetter)(s);
  }

  template <class T>
  std::shared_ptr<detail::KeyObject<T>> shared() {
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
    const detail::Slot& s = readySlot<T>();
    return reinterpret_cast<detail::SharedGetter<detail::KeyObject<T>>>(
        s.sharedGetter)(s);
  }

  // Builds T's closure if needed, async factories and execution modifiers
  // included. The build runs under the container's own token: cancelling
  // the caller abandons only its wait (folly::OperationCancelled). Throws
  // di::StartupError when a node of the closure fails.
  template <class T>
  folly::coro::movable_task<detail::KeyObject<T>&> co_get() {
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
    constexpr std::uint32_t i = Storage::template nodeOf<T>();
    co_await co_ensure(i);
    const detail::Slot& s = storage_.slots()[i];
    co_return reinterpret_cast<detail::RefGetter<detail::KeyObject<T>>>(
        s.refGetter)(s);
  }

  // tryGet() with co_get()'s build: nullptr when the di::Select that needs T
  // chose another alternative.
  template <class T>
  folly::coro::now_task<detail::KeyObject<T>*> co_tryGet() {
    detail::checkTryGet<M, T>();
    constexpr std::uint32_t i = Storage::template nodeOf<T>();
    co_await co_ensure(i);
    const detail::Slot& s = storage_.slots()[i];
    if (s.obj == nullptr) {
      co_return nullptr;
    }
    co_return &reinterpret_cast<detail::RefGetter<detail::KeyObject<T>>>(
        s.refGetter)(s);
  }

  template <class T>
  folly::coro::now_task<std::shared_ptr<detail::KeyObject<T>>> co_shared() {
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
    constexpr std::uint32_t i = Storage::template nodeOf<T>();
    co_await co_ensure(i);
    const detail::Slot& s = storage_.slots()[i];
    co_return reinterpret_cast<detail::SharedGetter<detail::KeyObject<T>>>(
        s.sharedGetter)(s);
  }

  // A new object of di::Transient key T; builds the dependencies of its
  // recipe first if needed, like get(). It must not outlive the container.
  template <class T>
  std::unique_ptr<detail::KeyObject<T>> create() {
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
    return detail::makeFrom<detail::KeyObject<T>>(readySlot<T>());
  }

  // tryCreate() for a di::Transient key declared di::MaySkip; builds the
  // recipe's dependencies first if needed, like create().
  template <class T>
  std::unique_ptr<detail::KeyObject<T>> tryCreate() {
    detail::checkTryCreate<M, T>();
    const detail::Slot& s = readySlot<T>();
    if (s.maker == nullptr) {
      return nullptr;
    }
    return detail::makeFrom<detail::KeyObject<T>>(s);
  }

  // folly's async-RAII CPO: waits for the builds co_get started, then tears
  // down what was built, each node after all its consumers. Throws
  // di::ShutdownError after releasing every node.
  friend folly::coro::movable_task<void> tag_invoke(
      folly::coro::co_cleanup_fn,
      LazyContainer&& c) {
    return c.co_teardown();
  }

  // async_closure's capture protocol, so a LazyContainer can be captured with
  // `folly::bind::capture_in_place<LazyContainer<M>>(...)`. The protocol has
  // no error channel: a teardown failure there is fatal.
  folly::coro::
      value_or_fatal<folly::coro::movable_task<>, folly::coro::on_stopped_void>
      co_cleanup(
          folly::coro::async_closure_private_t,
          const folly::exception_wrapper*);

 private:
  using Storage = detail::Storage<M>;

  template <class T>
  const detail::Slot& readySlot() {
    constexpr std::uint32_t i = Storage::template nodeOf<T>();
    ensure(i);
    return storage_.slots()[i];
  }

  // Out of line in LazyContainerImpl.h.
  void initialize(LazyOptions options);
  void ensure(std::uint32_t node);
  folly::coro::movable_task<void> co_ensure(std::uint32_t node);
  folly::coro::now_task<void> co_stopBuilds(const folly::Executor* current);
  folly::coro::movable_task<void> co_teardown();

  Storage storage_;
  // A shared_ptr, so TUs that only hold a container never need the type.
  std::shared_ptr<detail::LazyRuntime> runtime_;
};

} // namespace facebook::di
