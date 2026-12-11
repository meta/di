/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// The proxies that feed one request to a recipe from a slot. Owner TUs use
// them for module bindings; test TUs for test-local fakes (di::testing).

#include <memory>
#include <optional>
#include <type_traits>

#include <di/Fwd.h>
#include <di/detail/FixedString.h>
#include <di/detail/Slots.h>
#include <folly/Executor.h>
#include <folly/memory/not_null.h>

namespace facebook::di::detail {

struct NotNullAccess : folly::guaranteed_not_null_provider {
  template <class K>
  static folly::not_null_shared_ptr<K> wrap(std::shared_ptr<K>&& p) {
    return folly::not_null_shared_ptr<K>(std::move(p), guaranteed_not_null{});
  }
  template <class K>
  static folly::not_null_unique_ptr<K> wrap(std::unique_ptr<K>&& p) {
    return folly::not_null_unique_ptr<K>(std::move(p), guaranteed_not_null{});
  }
};

template <class K>
K& refFrom(const Slot& s) {
  return reinterpret_cast<RefGetter<K>>(s.refGetter)(s);
}
template <class K>
std::shared_ptr<K> sharedFrom(const Slot& s) {
  return reinterpret_cast<SharedGetter<K>>(s.sharedGetter)(s);
}

// Recipes receive one conversion per edge through these proxies, never a
// shared_ptr lvalue (rule R6).
// A class by value: moved out of a di::Transient node's new product.
template <class R>
struct Arg {
  const Slot* s;
  operator R() const {
    return R(std::move(*makeFrom<std::remove_cv_t<R>>(*s)));
  }
};
template <class K>
struct Arg<K&> {
  const Slot* s;
  operator K&() const {
    return refFrom<K>(*s);
  }
};
template <class K>
struct Arg<const K&> {
  const Slot* s;
  operator const K&() const {
    return refFrom<K>(*s);
  }
};
// Getters are registered for the unqualified key; `const T*` and
// `shared_ptr<const T>` convert from them.
template <class K>
struct Arg<K*> {
  const Slot* s;
  operator K*() const {
    return &refFrom<std::remove_cv_t<K>>(*s);
  }
};
template <class K>
struct Arg<std::shared_ptr<K>> {
  const Slot* s;
  operator std::shared_ptr<K>() const {
    return sharedFrom<std::remove_cv_t<K>>(*s);
  }
};
template <class K>
struct Arg<std::weak_ptr<K>> {
  const Slot* s;
  operator std::weak_ptr<K>() const {
    return sharedFrom<std::remove_cv_t<K>>(*s);
  }
};
template <class K>
struct Arg<folly::not_null_shared_ptr<K>> {
  const Slot* s;
  operator folly::not_null_shared_ptr<K>() const {
    return NotNullAccess::wrap(
        std::shared_ptr<K>(sharedFrom<std::remove_cv_t<K>>(*s)));
  }
};
template <class E>
struct Arg<folly::Executor::KeepAlive<E>> {
  const Slot* s;
  operator folly::Executor::KeepAlive<E>() const {
    return folly::getKeepAliveToken(refFrom<std::remove_cv_t<E>>(*s));
  }
};
template <class E>
struct Arg<const folly::Executor::KeepAlive<E>&>
    : Arg<folly::Executor::KeepAlive<E>> {};
// A di::Transient node's maker, which null-checks what a factory returns.
template <class K>
struct Arg<std::unique_ptr<K>> {
  const Slot* s;
  operator std::unique_ptr<K>() const {
    return makeFrom<std::remove_cv_t<K>>(*s);
  }
};
template <class K>
struct Arg<folly::not_null_unique_ptr<K>> {
  const Slot* s;
  operator folly::not_null_unique_ptr<K>() const {
    return NotNullAccess::wrap(
        std::unique_ptr<K>(makeFrom<std::remove_cv_t<K>>(*s)));
  }
};
template <class K>
struct Arg<const std::shared_ptr<K>&> : Arg<std::shared_ptr<K>> {};
template <class K>
struct Arg<const std::weak_ptr<K>&> : Arg<std::weak_ptr<K>> {};
template <class K>
struct Arg<const folly::not_null_shared_ptr<K>&>
    : Arg<folly::not_null_shared_ptr<K>> {};
// A Named const reference to an owning shape refers to a value the proxy
// holds. The proxy lives until the end of the full expression that builds
// the node, so the reference outlives the constructor or factory call.
template <class K, FixedString Name>
struct Arg<Named<const std::shared_ptr<K>&, Name>> {
  const Slot* s;
  mutable std::shared_ptr<K> held{};
  operator Named<const std::shared_ptr<K>&, Name>() const {
    held = Arg<std::shared_ptr<K>>{s};
    return {held};
  }
};
template <class K, FixedString Name>
struct Arg<Named<const std::weak_ptr<K>&, Name>> {
  const Slot* s;
  mutable std::weak_ptr<K> held{};
  operator Named<const std::weak_ptr<K>&, Name>() const {
    held = Arg<std::weak_ptr<K>>{s};
    return {held};
  }
};
template <class K, FixedString Name>
struct Arg<Named<const folly::not_null_shared_ptr<K>&, Name>> {
  const Slot* s;
  mutable std::optional<folly::not_null_shared_ptr<K>> held{};
  operator Named<const folly::not_null_shared_ptr<K>&, Name>() const {
    held.emplace(Arg<folly::not_null_shared_ptr<K>>{s});
    return {*held};
  }
};
template <>
struct Arg<Background&> {
  const Slot* s;
  operator Background&() const {
    return *s->background;
  }
};
struct FactoryAccess {
  template <class F, class Make>
  static F make(void* state, Make make) {
    return F(state, make);
  }
};
struct OptionalAccess {
  template <class T>
  static Optional<T> of(ObjectOf<T>* object) {
    return Optional<T>(object);
  }
};
// An Absent node never sets its slot's object.
template <class T>
struct Arg<Optional<T>> {
  const Slot* s;
  operator Optional<T>() const {
    if (s->obj == nullptr) {
      return Optional<T>();
    }
    return OptionalAccess::of<T>(&refFrom<std::remove_cv_t<ObjectOf<T>>>(*s));
  }
};
// The selector request of a di::Select key's node: its object is the Choice.
template <class I>
struct Arg<SelectorOf<I>&> {
  const Slot* s;
  operator Choice&() const {
    return refFrom<Choice>(*s);
  }
};
struct ProviderAccess {
  template <class K>
  static K& ref(const void* slot) {
    return refFrom<std::remove_cv_t<K>>(*static_cast<const Slot*>(slot));
  }
  template <class K>
  static std::shared_ptr<K> shared(const void* slot) {
    const Slot& s = *static_cast<const Slot*>(slot);
    if (s.sharedGetter == nullptr) {
      throwInlineShared();
    }
    return sharedFrom<std::remove_cv_t<K>>(s);
  }
  [[noreturn]] static void throwInlineShared();
  template <class T>
  static Provider<T> of(const Slot* s) {
    return Provider<T>(s, &ref<ObjectOf<T>>, &shared<ObjectOf<T>>);
  }
};
template <class T>
struct Arg<Provider<T>> {
  const Slot* s;
  operator Provider<T>() const {
    return ProviderAccess::of<T>(s);
  }
};
struct LazyAccess {
  [[noreturn]] static void throwNotBuilt();
  template <class K>
  static K& ref(const void* slot) {
    const Slot& s = *static_cast<const Slot*>(slot);
    if (s.obj == nullptr) {
      throwNotBuilt();
    }
    return refFrom<std::remove_cv_t<K>>(s);
  }
  template <class K>
  static std::shared_ptr<K> shared(const void* slot) {
    const Slot& s = *static_cast<const Slot*>(slot);
    if (s.obj == nullptr) {
      throwNotBuilt();
    }
    if (s.sharedGetter == nullptr) {
      ProviderAccess::throwInlineShared();
    }
    return sharedFrom<std::remove_cv_t<K>>(s);
  }
  template <class T>
  static Lazy<T> of(const Slot* s) {
    return Lazy<T>(s, &ref<ObjectOf<T>>, &shared<ObjectOf<T>>);
  }
};
template <class T>
struct Arg<Lazy<T>> {
  const Slot* s;
  operator Lazy<T>() const {
    return LazyAccess::of<T>(s);
  }
};
template <class R, FixedString Name>
struct Arg<Named<R, Name>> {
  const Slot* s;
  operator Named<R, Name>() const {
    return Named<R, Name>{Arg<R>{s}};
  }
};

} // namespace facebook::di::detail
