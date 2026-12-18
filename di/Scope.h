/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// What code that enters scopes uses: `di::ScopeFactory<S(Seeds...)>` and
// `di::AsyncScopeFactory<S(Seeds...)>`, and the entered scopes they return,
// `di::Entered<S>` and `di::AsyncEntered<S>`. Names-only: reading an entered
// scope needs S's keys, never its recipes.

#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>

#include <di/Fwd.h>
#include <di/detail/Checks.h>
#include <di/detail/Keys.h>
#include <di/detail/Report.h>
#include <di/detail/ScopeRuntime.h>
#include <di/detail/TypeName.h>
#include <folly/Portability.h>
#include <folly/coro/Cleanup.h>
#include <folly/coro/Task.h>
#include <folly/coro/Traits.h>
#include <folly/coro/safe/NowTask.h>

namespace facebook::di {

namespace detail {

struct EnteredAccess;
struct ScopeFactoryAccess;

template <class S, class T>
consteval bool isSeedKey() {
  constexpr std::uint32_t i = detail::findKey<Keys<S>::N, T>(Keys<S>::table.e);
  return i != kNone && i >= detail::size(typename Flatten<S>::nodes{});
}

template <class S, class T>
consteval Message seedSharedGetMessage() {
  Message m;
  m << "di: ";
  m.quoted(displayName<T>()) << " is a seed of scope ";
  m.quoted(typeName<S>()) << ": it has no shared owner\n";
  m << "  fix:  use `get<" << displayName<T>() << ">()`\n";
  return m;
}
template <class S, class T>
inline constexpr Message seedSharedGetMessage_v = seedSharedGetMessage<S, T>();

// What Entered<S> and AsyncEntered<S> read: S's slots, by S's key table.
template <class S>
struct ScopedAccess {
  template <class T>
  static constexpr void rejectDynamic() {
    FOLLY_PUSH_WARNING
    FOLLY_CLANG_DISABLE_WARNING("-Wc++26-extensions")
    if constexpr (detail::absentKey_v<S, T>) {
      static_assert(false, detail::absentGetMessage_v<S, T>.view());
    } else if constexpr (detail::transientKey_v<S, T>) {
      static_assert(false, detail::transientGetMessage_v<S, T>.view());
    }
    FOLLY_POP_WARNING
  }

  // `getter` is the slot member the call reads: S's key table decides which
  // calls compile, and a slot without that getter is a library bug.
  template <class T>
  static const Slot&
  slotOf(const Slot* slots, const char* call, ErasedFn Slot::* getter) {
    constexpr std::uint32_t i =
        detail::findKey<Keys<S>::N, T>(Keys<S>::table.e);
    if constexpr (i == kNone) {
      FOLLY_PUSH_WARNING
      FOLLY_CLANG_DISABLE_WARNING("-Wc++26-extensions")
      static_assert(false, detail::unboundGetMessage_v<S, T>.view());
      FOLLY_POP_WARNING
    }
    if (slots == nullptr) {
      throw std::logic_error(
          std::string("di: ") + call + "<" + std::string(displayName<T>()) +
          ">() on an empty scope handle of `" + std::string(typeName<S>()) +
          "`");
    }
    const Slot& s = slots[i];
    if (s.*getter == nullptr) {
      throw std::logic_error(
          std::string("di: ") + call + "<" + std::string(displayName<T>()) +
          ">() on a scope handle of `" + std::string(typeName<S>()) +
          "`: its slot cannot serve this access");
    }
    return s;
  }

  template <class T>
  static constexpr void rejectMaySkip() {
    if constexpr (maySkip_v<S, T>) {
      FOLLY_PUSH_WARNING
      FOLLY_CLANG_DISABLE_WARNING("-Wc++26-extensions")
      static_assert(false, detail::maySkipGetMessage_v<S, T>.view());
      FOLLY_POP_WARNING
    }
  }

  // A skipped key's slot is empty, so the getter check of slotOf would
  // reject it: the getter is checked only once the slot holds an object.
  template <class T>
  static const Slot& maySkipSlotOf(const Slot* slots, const char* call) {
    constexpr std::uint32_t i =
        detail::findKey<Keys<S>::N, T>(Keys<S>::table.e);
    if constexpr (i == kNone) {
      FOLLY_PUSH_WARNING
      FOLLY_CLANG_DISABLE_WARNING("-Wc++26-extensions")
      static_assert(false, detail::unboundGetMessage_v<S, T>.view());
      FOLLY_POP_WARNING
    }
    if (slots == nullptr) {
      throw std::logic_error(
          std::string("di: ") + call + "<" + std::string(displayName<T>()) +
          ">() on an empty scope handle of `" + std::string(typeName<S>()) +
          "`");
    }
    return slots[i];
  }

  template <class T>
  static KeyObject<T>* tryGet(const Slot* slots) {
    checkTryGet<S, T>();
    if (maySkipSlotOf<T>(slots, "tryGet").obj == nullptr) {
      return nullptr;
    }
    const Slot& s = slotOf<T>(slots, "tryGet", &Slot::refGetter);
    return &reinterpret_cast<RefGetter<KeyObject<T>>>(s.refGetter)(s);
  }

  template <class T>
  static std::unique_ptr<KeyObject<T>> tryCreate(const Slot* slots) {
    checkTryCreate<S, T>();
    const Slot& s = maySkipSlotOf<T>(slots, "tryCreate");
    if (s.maker == nullptr) {
      return nullptr;
    }
    return makeFrom<KeyObject<T>>(s);
  }

  template <class T>
  static KeyObject<T>& get(const Slot* slots) {
    rejectMaySkip<T>();
    rejectDynamic<T>();
    const Slot& s = slotOf<T>(slots, "get", &Slot::refGetter);
    return reinterpret_cast<RefGetter<KeyObject<T>>>(s.refGetter)(s);
  }

  template <class T>
  static std::shared_ptr<KeyObject<T>> shared(const Slot* slots) {
    rejectMaySkip<T>();
    rejectDynamic<T>();
    FOLLY_PUSH_WARNING
    FOLLY_CLANG_DISABLE_WARNING("-Wc++26-extensions")
    if constexpr (detail::inlineKey_v<S, T>) {
      static_assert(false, detail::inlineSharedGetMessage_v<S, T>.view());
    } else if constexpr (detail::isSeedKey<S, T>()) {
      static_assert(false, detail::seedSharedGetMessage_v<S, T>.view());
    }
    FOLLY_POP_WARNING
    const Slot& s = slotOf<T>(slots, "shared", &Slot::sharedGetter);
    return reinterpret_cast<SharedGetter<KeyObject<T>>>(s.sharedGetter)(s);
  }

  template <class T>
  static std::unique_ptr<KeyObject<T>> create(const Slot* slots) {
    FOLLY_PUSH_WARNING
    FOLLY_CLANG_DISABLE_WARNING("-Wc++26-extensions")
    if constexpr (detail::absentKey_v<S, T>) {
      static_assert(false, detail::absentGetMessage_v<S, T>.view());
    } else if constexpr (
        detail::boundKey_v<S, T> && !detail::transientKey_v<S, T>) {
      static_assert(false, detail::createOfNodeMessage_v<S, T>.view());
    }
    FOLLY_POP_WARNING
    return makeFrom<KeyObject<T>>(slotOf<T>(slots, "create", &Slot::maker));
  }
};

// What an async scope factory and its handles call, compiled in the
// enclosing owner TU. `run` is one entered scope's state.
struct AsyncScopeOps {
  folly::coro::movable_task<void*> (*enter)(void* node, void* seeds) = nullptr;
  folly::coro::movable_task<void> (*teardown)(void* run) = nullptr;
  // A handle destroyed without its teardown: fatal when the scope has an
  // async teardown step, a synchronous teardown otherwise.
  void (*drop)(void* run) noexcept = nullptr;
  Slot* (*slots)(void* run) noexcept = nullptr;
};

} // namespace detail

// An entered sync scope: the owner of the scope's objects. Leaving it (its
// destructor) tears them down, consumers first. Move-only; a moved-from or
// default-constructed handle is empty. Its owner must be torn down before
// the container (or enclosing scope) that made it.
template <class S>
class Entered {
 public:
  Entered() = default;
  Entered(Entered&& other) noexcept
      : arena_(std::exchange(other.arena_, nullptr)) {}
  Entered& operator=(Entered&& other) noexcept {
    if (this != &other) {
      reset();
      arena_ = std::exchange(other.arena_, nullptr);
    }
    return *this;
  }
  Entered(const Entered&) = delete;
  Entered& operator=(const Entered&) = delete;
  ~Entered() {
    reset();
  }

  explicit operator bool() const noexcept {
    return arena_ != nullptr;
  }

  // A key S declares di::MaySkip: nullptr when it was skipped.
  template <class T>
  detail::KeyObject<T>* tryGet() const {
    return detail::ScopedAccess<S>::template tryGet<T>(slots());
  }
  template <class T>
  detail::KeyObject<T>& get() const {
    return detail::ScopedAccess<S>::template get<T>(slots());
  }
  template <class T>
  std::shared_ptr<detail::KeyObject<T>> shared() const {
    return detail::ScopedAccess<S>::template shared<T>(slots());
  }
  template <class T>
  std::unique_ptr<detail::KeyObject<T>> create() const {
    return detail::ScopedAccess<S>::template create<T>(slots());
  }

  template <class T>
  std::unique_ptr<detail::KeyObject<T>> tryCreate() const {
    return detail::ScopedAccess<S>::template tryCreate<T>(slots());
  }

 private:
  friend struct detail::EnteredAccess;
  explicit Entered(detail::ScopeArena* arena) noexcept : arena_(arena) {}

  void reset() noexcept {
    if (arena_ != nullptr) {
      detail::ScopeState::leave(std::exchange(arena_, nullptr));
    }
  }
  const detail::Slot* slots() const noexcept {
    return arena_ != nullptr ? detail::scopeSlots(arena_) : nullptr;
  }

  detail::ScopeArena* arena_ = nullptr;
};

// An entered async scope: like Entered<S>, an owner of the scope's objects,
// but torn down by awaiting `folly::coro::co_cleanup(std::move(handle))`.
// Destroying a non-empty handle without that is fatal when the scope has an
// async teardown step.
template <class S>
class AsyncEntered {
 public:
  AsyncEntered() = default;
  AsyncEntered(AsyncEntered&& other) noexcept
      : run_(std::exchange(other.run_, nullptr)), ops_(other.ops_) {}
  AsyncEntered& operator=(AsyncEntered&& other) noexcept {
    if (this != &other) {
      drop();
      run_ = std::exchange(other.run_, nullptr);
      ops_ = other.ops_;
    }
    return *this;
  }
  AsyncEntered(const AsyncEntered&) = delete;
  AsyncEntered& operator=(const AsyncEntered&) = delete;
  ~AsyncEntered() {
    drop();
  }

  explicit operator bool() const noexcept {
    return run_ != nullptr;
  }

  // A key S declares di::MaySkip: nullptr when it was skipped.
  template <class T>
  detail::KeyObject<T>* tryGet() const {
    return detail::ScopedAccess<S>::template tryGet<T>(slots());
  }
  template <class T>
  detail::KeyObject<T>& get() const {
    return detail::ScopedAccess<S>::template get<T>(slots());
  }
  template <class T>
  std::shared_ptr<detail::KeyObject<T>> shared() const {
    return detail::ScopedAccess<S>::template shared<T>(slots());
  }
  template <class T>
  std::unique_ptr<detail::KeyObject<T>> create() const {
    return detail::ScopedAccess<S>::template create<T>(slots());
  }

  template <class T>
  std::unique_ptr<detail::KeyObject<T>> tryCreate() const {
    return detail::ScopedAccess<S>::template tryCreate<T>(slots());
  }

  // Tears the scope down, each object after all its consumers, awaiting
  // co_cleanup steps; throws di::ShutdownError after releasing every object.
  friend folly::coro::movable_task<void> tag_invoke(
      folly::coro::co_cleanup_fn,
      AsyncEntered&& scope) {
    return teardown(scope.ops_, std::exchange(scope.run_, nullptr));
  }

 private:
  friend struct detail::EnteredAccess;
  AsyncEntered(void* run, const detail::AsyncScopeOps* ops) noexcept
      : run_(run), ops_(ops) {}

  static folly::coro::movable_task<void> teardown(
      const detail::AsyncScopeOps* ops,
      void* run) {
    if (run != nullptr) {
      co_await ops->teardown(run);
    }
  }
  void drop() noexcept {
    if (run_ != nullptr) {
      ops_->drop(std::exchange(run_, nullptr));
    }
  }
  const detail::Slot* slots() const noexcept {
    return run_ != nullptr ? ops_->slots(run_) : nullptr;
  }

  void* run_ = nullptr;
  const detail::AsyncScopeOps* ops_ = nullptr;
};

// Enters scope S declared with `di::Scope<S>`: builds S's objects from
// `seeds` and the objects of the enclosing container or scope. Throws what a
// scoped recipe throws, after destroying what it built; throws
// di::StoppedError once the factory's own node is torn down.
template <class S, class... Seeds>
class ScopeFactory<S(Seeds...)> {
 public:
  Entered<S> enter(Seeds... seeds) const;

 private:
  friend struct detail::ScopeFactoryAccess;
  explicit ScopeFactory(detail::ScopeState* state) noexcept : state_(state) {}

  detail::ScopeState* state_;
};

// Enters scope S declared with `di::AsyncScope<S>`. Async recipes and
// co_cleanup steps are allowed inside; the scope runs on a strand over the
// caller's executor. The container's teardown waits for its live scopes.
template <class S, class... Seeds>
class AsyncScopeFactory<S(Seeds...)> {
 public:
  // Builds the scope; on failure it has rolled back and throws
  // di::StartupError. Throws di::StoppedError once the container's
  // teardown started.
  folly::coro::movable_task<AsyncEntered<S>> co_enter(Seeds... seeds) const;

  // Enters the scope, runs `body` on it, and awaits the scope's teardown on
  // every exit path. A failure of `body` is rethrown after teardown.
  template <class F>
  auto co_withScope(Seeds... seeds, F body) const
      -> folly::coro::now_task<folly::coro::semi_await_result_t<
          std::invoke_result_t<F&, AsyncEntered<S>&>>>;

 private:
  friend struct detail::ScopeFactoryAccess;
  AsyncScopeFactory(void* node, const detail::AsyncScopeOps* ops) noexcept
      : node_(node), ops_(ops) {}

  void* node_;
  const detail::AsyncScopeOps* ops_;
};

namespace detail {

struct EnteredAccess {
  template <class S>
  static Entered<S> make(ScopeArena* arena) noexcept {
    return Entered<S>(arena);
  }
  template <class S>
  static AsyncEntered<S> makeAsync(
      void* run,
      const AsyncScopeOps* ops) noexcept {
    return AsyncEntered<S>(run, ops);
  }
};
struct ScopeFactoryAccess {
  template <class Factory>
  static Factory make(ScopeState* state) noexcept {
    return Factory(state);
  }
  template <class Factory>
  static Factory makeAsync(void* node, const AsyncScopeOps* ops) noexcept {
    return Factory(node, ops);
  }
};

} // namespace detail

template <class S, class... Seeds>
Entered<S> ScopeFactory<S(Seeds...)>::enter(Seeds... seeds) const {
  std::tuple<Seeds&&...> refs{std::move(seeds)...};
  return detail::EnteredAccess::make<S>(state_->enter(&refs));
}

template <class S, class... Seeds>
folly::coro::movable_task<AsyncEntered<S>>
AsyncScopeFactory<S(Seeds...)>::co_enter(Seeds... seeds) const {
  std::tuple<Seeds&&...> refs{std::move(seeds)...};
  void* run = co_await ops_->enter(node_, &refs);
  co_return detail::EnteredAccess::makeAsync<S>(run, ops_);
}

template <class S, class... Seeds>
template <class F>
auto AsyncScopeFactory<S(Seeds...)>::co_withScope(Seeds... seeds, F body) const
    -> folly::coro::now_task<folly::coro::semi_await_result_t<
        std::invoke_result_t<F&, AsyncEntered<S>&>>> {
  using Result = folly::coro::semi_await_result_t<
      std::invoke_result_t<F&, AsyncEntered<S>&>>;
  AsyncEntered<S> scope = co_await co_enter(std::move(seeds)...);
  // Calling the body inside a coroutine turns a body that throws before
  // returning its awaitable into a failed Task, so teardown still runs.
  auto invokeBody = [](F& f,
                       AsyncEntered<S>& s) -> folly::coro::now_task<Result> {
    co_return co_await f(s);
  };
  auto result = co_await folly::coro::co_awaitTry(invokeBody(body, scope));
  auto teardown = co_await folly::coro::co_awaitTry(
      folly::coro::co_cleanup(std::move(scope)));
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

} // namespace facebook::di
