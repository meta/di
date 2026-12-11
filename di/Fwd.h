/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Every header that relies on clang >= 21 includes this one, so on an older
// compiler this is the first error reported.
#if !defined(__clang__) || __clang_major__ < 21
#error \
    "facebook::di needs clang >= 21: it uses C++26 structured-binding packs (P1061), __builtin_structured_binding_size and computed static_assert messages (P2741)"
#endif

// Consumer vocabulary. Including this header instantiates nothing.

#include <cstddef>
#include <memory>
#include <utility>

#include <di/detail/FixedString.h>

namespace facebook::di {

// A node's own scope for long-running work; see Background.h. Request it as
// `di::Background&`.
class Background;

// A qualified key or request. As a key: `di::Bind<di::Named<IExecutor, "io">,
// IoPool>`. As a request (a constructor parameter or Deps field):
// `di::Named<IExecutor&, "io">`, which converts to the wrapped request.
template <class R, detail::FixedString Name>
struct Named {
  R value;

  constexpr operator R&() noexcept {
    return value;
  }
  constexpr R& get() noexcept {
    return value;
  }
};

// The choice a `di::Select` made for key I: the chosen alternative's index.
// It is the object of key `di::SelectorOf<I>`.
struct Choice {
  std::size_t index = 0;
};
template <class I>
struct SelectorOf {};

namespace detail {
template <class T>
struct ObjectOfImpl {
  using type = T;
};
template <class I>
struct ObjectOfImpl<SelectorOf<I>> {
  using type = Choice;
};
template <class T, FixedString Name>
struct ObjectOfImpl<Named<T, Name>> {
  using type = T;
};
// The object type a key names: `di::Named<IClock, "wall">` is an IClock.
template <class T>
using ObjectOf = typename ObjectOfImpl<T>::type;
struct OptionalAccess;
struct ProviderAccess;
struct LazyAccess;
struct FactoryAccess;
// Destroys a factory product, then lets its factory's teardown know. A
// default-constructed deleter (a hand-built Owned) only destroys.
struct OwnedDeleter {
  void* count = nullptr;
  void (*release)(void* count) noexcept = nullptr;
  template <class T>
  void operator()(T* product) const noexcept {
    delete product;
    if (release != nullptr) {
      release(count);
    }
  }
};
} // namespace detail

// A product of `di::Factory<di::Owned<I>(Args...)>`: its factory's teardown
// waits until every product is destroyed.
template <class I>
using Owned = std::unique_ptr<I, detail::OwnedDeleter>;

// Makes a new product per call from runtime arguments and the factory's own
// dependencies. Bind `di::Factory<R(Args...)>` to an impl with `using Deps =
// ...;` and a constructor `Impl(Impl::Deps, Args...)`; R is `di::Owned<I>`,
// or `std::unique_ptr<I>` for products that must not outlive the container.
// A call made once the factory's teardown started throws di::StoppedError.
template <class Sig>
class Factory;

// What enters a scope declared with `di::Scope<S>` (sync) or
// `di::AsyncScope<S>`: `di::ScopeFactory<S(Seeds...)>`, Seeds being S's
// di::Instances in order. Defined in Scope.h.
template <class Sig>
class ScopeFactory;
template <class Sig>
class AsyncScopeFactory;
namespace detail {
// Whether a scope is entered synchronously (di::Scope) or awaited
// (di::AsyncScope).
enum class ScopeKind { Sync, Async };
} // namespace detail
template <class R, class... Args>
class Factory<R(Args...)> {
 public:
  R operator()(Args... args) const {
    return make_(state_, std::forward<Args>(args)...);
  }

 private:
  friend struct detail::FactoryAccess;
  using Make = R (*)(void*, Args&&...);
  Factory(void* state, Make make) : state_(state), make_(make) {}

  void* state_;
  Make make_;
};

// A dependency the module may leave out: empty only when the module declares
// `di::Absent<T>`. Request it by value.
template <class T>
class Optional {
 public:
  Optional() = default;

  explicit operator bool() const noexcept {
    return object_ != nullptr;
  }
  detail::ObjectOf<T>& operator*() const {
    return *object_;
  }
  detail::ObjectOf<T>* operator->() const {
    return object_;
  }
  detail::ObjectOf<T>* get() const noexcept {
    return object_;
  }

 private:
  friend struct detail::OptionalAccess;
  explicit Optional(detail::ObjectOf<T>* object) : object_(object) {}

  detail::ObjectOf<T>* object_ = nullptr;
};

// A deferred accessor for T, which is built before the requester like any
// other dependency: a Provider edge does not break a cycle. Request it by
// value. `shared()` on a `di::Inline` key throws std::logic_error.
template <class T>
class Provider {
 public:
  detail::ObjectOf<T>& get() const {
    return ref_(slot_);
  }
  std::shared_ptr<detail::ObjectOf<T>> shared() const {
    return shared_(slot_);
  }

 private:
  friend struct detail::ProviderAccess;
  using Ref = detail::ObjectOf<T>& (*)(const void*);
  using Shared = std::shared_ptr<detail::ObjectOf<T>> (*)(const void*);
  Provider(const void* slot, Ref ref, Shared shared)
      : slot_(slot), ref_(ref), shared_(shared) {}

  const void* slot_;
  Ref ref_;
  Shared shared_;
};

// A deferred accessor for T that adds no ordering edge: T may be built after
// the requester, and the requester may be (transitively) a dependency of T. It
// is for graphs that are recursive at run time (a job that schedules the job
// that created it), where a construction-time edge would be a cycle. `get()`
// and `shared()` throw std::logic_error until T's node is built, so a Lazy must
// not be read during construction. T is still checked to be bound.
template <class T>
class Lazy {
 public:
  detail::ObjectOf<T>& get() const {
    return ref_(slot_);
  }
  std::shared_ptr<detail::ObjectOf<T>> shared() const {
    return shared_(slot_);
  }

 private:
  friend struct detail::LazyAccess;
  using Ref = detail::ObjectOf<T>& (*)(const void*);
  using Shared = std::shared_ptr<detail::ObjectOf<T>> (*)(const void*);
  Lazy(const void* slot, Ref ref, Shared shared)
      : slot_(slot), ref_(ref), shared_(shared) {}

  const void* slot_;
  Ref ref_;
  Shared shared_;
};

} // namespace facebook::di
