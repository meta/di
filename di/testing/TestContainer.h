/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Names-only (rule R7): what a test TU needs to use a TestContainer<Base>.
// The base's owner TU includes TestContainerImpl.h, its impl and MockFor
// headers, and writes `template class di::testing::TestContainer<Base>;`; the
// keys-only base header declares the matching `extern template`.

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <new>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include <di/Bind.h>
#include <di/Errors.h>
#include <di/Observer.h>
#include <di/detail/Args.h>
#include <di/detail/Checks.h>
#include <di/detail/Diagnostics.h>
#include <di/detail/FactoryNode.h>
#include <di/detail/Keys.h>
#include <di/detail/Slots.h>
#include <di/detail/Storage.h>
#include <di/detail/TypeName.h>
#include <di/testing/TestBase.h>
#include <folly/Executor.h>
#include <folly/Portability.h>
#include <folly/coro/Cleanup.h>
#include <folly/coro/Task.h>
#include <folly/portability/GMock.h>

namespace facebook::di::testing {

struct TestOptions {
  // Where nodes run. Empty: on the thread that drives the first resolution;
  // see TestContainer.
  folly::Executor::KeepAlive<> executor;
  // Steps in flight longer than this fail the test; none when empty.
  std::optional<std::chrono::milliseconds> hangThreshold =
      std::chrono::seconds(10);
  std::shared_ptr<Observer> observer;
};

// The production default: steps serialized on a strand over
// folly::getGlobalCPUExecutor().
folly::Executor::KeepAlive<> productionExecutor();

enum class MockStrictness : std::uint8_t { Nice, Strict };

namespace detail {
class TestState;

template <class K>
consteval di::detail::Message noMockForMessage() {
  di::detail::Message m;
  m << "di: no `di::testing::MockFor<" << di::detail::displayName<K>()
    << ">` is visible\n";
  m << "  fix:  include the header that specializes it\n";
  return m;
}
template <class Base, class V, class... I>
consteval di::detail::Message notAnInstanceMessage(di::detail::List<I...>) {
  di::detail::Message m;
  m << "di: ";
  m.quoted(di::detail::displayName<V>()) << " is not a `di::Instance` of ";
  m.quoted(di::detail::typeName<Base>()) << "\n";
  m << "  fix:  provide one of its Instances:";
  ((m << " `" << di::detail::displayName<I>() << "`"), ...);
  m << "\n";
  return m;
}
// Whether an override replaces its keys' whole object (every sibling must be
// covered) or splits it deliberately (di::PerKey).
enum class OverrideScope : std::uint8_t { Group, PerKey };

template <class... A>
struct OverrideArgs {
  using keys = typename di::detail::Concat<
      di::detail::List<>,
      std::conditional_t<
          std::is_same_v<A, PerKey>,
          di::detail::List<>,
          di::detail::List<A>>...>::type;
  static constexpr OverrideScope scope =
      (false || ... || std::is_same_v<A, PerKey>) ? OverrideScope::PerKey
                                                  : OverrideScope::Group;
};

template <class L, std::size_t I>
struct NodeAt;
template <class... X, std::size_t I>
struct NodeAt<di::detail::List<X...>, I> {
  using type = __type_pack_element<I, X...>;
};

enum class OverrideError : std::uint8_t {
  None,
  NoKeys,
  Unbound,
  Instance,
  Splits
};

// The nodes one override serves: its keys and, unless it is per key, every
// alias that follows one of them.
template <std::size_t N>
struct Coverage {
  bool covered[N + 1];
  std::uint32_t node[N + 1];
  std::size_t count = 0;
  OverrideError error = OverrideError::None;
  std::uint32_t errorNode = 0;
  // For Unbound: the position of the key in the override's key list.
  std::size_t errorKey = 0;
};

template <class M, OverrideScope Scope, class... Ks>
consteval auto coverage(di::detail::List<Ks...>) {
  constexpr std::size_t N = di::detail::size(di::detail::NodesOf<M>{});
  const auto& t = di::detail::IdentitiesFor<M>::table;
  Coverage<N> c{};
  const std::uint32_t keys[] = {keyNode<M, Ks>()..., di::detail::kNone};
  constexpr std::size_t K = sizeof...(Ks);
  if (K == 0) {
    c.error = OverrideError::NoKeys;
    return c;
  }
  for (std::size_t i = 0; i < K; ++i) {
    if (keys[i] == di::detail::kNone) {
      c.error = OverrideError::Unbound;
      c.errorKey = i;
      return c;
    }
  }
  for (std::size_t i = 0; i < K; ++i) {
    if (keys[i] >= di::detail::Storage<M>::kBindings) {
      c.error = OverrideError::Instance;
      c.errorNode = keys[i];
      return c;
    }
    c.covered[keys[i]] = true;
  }
  if (Scope == OverrideScope::Group) {
    for (std::uint32_t n = 0; n < N; ++n) {
      for (std::size_t i = 0; i < K; ++i) {
        c.covered[n] = c.covered[n] || di::detail::followsKey(t, n, keys[i]);
      }
    }
    for (std::size_t i = 0; i < K; ++i) {
      for (std::uint32_t n = 0; n < N; ++n) {
        if (!t.unresolved[n] && t.owner[n] == t.owner[keys[i]] &&
            !c.covered[n]) {
          c.error = OverrideError::Splits;
          c.errorNode = keys[i];
          return c;
        }
      }
    }
  }
  for (std::uint32_t n = 0; n < N; ++n) {
    if (c.covered[n]) {
      c.node[c.count++] = n;
    }
  }
  return c;
}

template <class Base, class... Node>
consteval di::detail::Message overrideInstanceMessage(
    std::uint32_t node,
    di::detail::List<Node...>) {
  const std::string_view keys[] = {di::detail::nodeKeyNameOf<Node>()..., {}};
  di::detail::Message m;
  m << "di: ";
  m.quoted(keys[node]) << " is a `di::Instance` of ";
  m.quoted(di::detail::typeName<Base>())
      << "; override replaces bindings only\n";
  m << "  fix:  `c.provide(" << keys[node] << "{...})`\n";
  return m;
}

template <class Base, class K>
consteval di::detail::Message overrideUnboundMessage() {
  di::detail::Message m;
  m << "di: ";
  m.quoted(di::detail::displayName<K>()) << " is not bound in ";
  m.quoted(di::detail::typeName<Base>())
      << "; override replaces bindings only\n";
  m << "  fix:  bind `" << di::detail::displayName<K>() << "` in the base\n";
  return m;
}

template <class M, std::size_t N, class... Node>
consteval di::detail::Message overrideSplitsMessage(
    const Coverage<N>& c,
    di::detail::List<Node...>) {
  const std::string_view keys[] = {di::detail::nodeKeyNameOf<Node>()..., {}};
  const std::string_view impls[] = {di::detail::nodeImplNameOf<Node>()..., {}};
  const auto& t = di::detail::IdentitiesFor<M>::table;
  di::detail::Message m;
  m << "di: overriding ";
  m.quoted(keys[c.errorNode]) << " alone splits ";
  m.quoted(impls[t.owner[c.errorNode]]) << ", which also serves ";
  const char* separator = "";
  for (std::uint32_t n = 0; n < N; ++n) {
    if (!t.unresolved[n] && t.owner[n] == t.owner[c.errorNode] &&
        !c.covered[n]) {
      m << separator;
      m.quoted(keys[n]);
      separator = ", ";
    }
  }
  m << "\n";
  m << "  fix:  override those keys too, or add `di::PerKey` to the override "
       "to split the object deliberately\n";
  return m;
}

consteval di::detail::Message overrideNoKeysMessage() {
  di::detail::Message m;
  m << "di: override<...>() names no key\n";
  m << "  fix:  name the keys the instance serves: "
       "`c.override<IFoo>(instance)`\n";
  return m;
}

// Whether an override serves a node because it names its key, or because the
// node is an alias that follows one.
enum class Served : std::uint8_t { Key, Follower };

template <class M, class... Ks>
consteval bool isKeyOf(std::uint32_t node, di::detail::List<Ks...>) {
  const std::uint32_t keys[] = {keyNode<M, Ks>()..., di::detail::kNone};
  for (const std::uint32_t k : keys) {
    if (k == node) {
      return true;
    }
  }
  return false;
}

template <class T, class K>
consteval di::detail::Message followerNotConvertibleMessage() {
  di::detail::Message m;
  m << "di: ";
  m.quoted(di::detail::displayName<T>()) << " does not implement ";
  m.quoted(di::detail::displayName<K>())
      << ", which follows an overridden key\n";
  m << "  fix:  override with an object that implements `"
    << di::detail::displayName<K>() << "`, or add `di::PerKey` so `"
    << di::detail::displayName<K>() << "` keeps its own object\n";
  return m;
}

template <class T, class K>
consteval di::detail::Message overrideNotConvertibleMessage() {
  di::detail::Message m;
  m << "di: ";
  m.quoted(di::detail::displayName<T>()) << " does not implement ";
  m.quoted(di::detail::displayName<K>()) << "\n";
  m << "  fix:  override ";
  m.quoted(di::detail::displayName<K>())
      << " with an object that implements it\n";
  return m;
}

// One slot's copy of an override, read as key K.
template <class K, class T>
void fillPreset(di::detail::Slot& s, const std::shared_ptr<T>& instance) {
  using P = std::shared_ptr<T>;
  P* p = ::new (static_cast<void*>(s.owner)) P(instance);
  s.obj = p->get();
  s.refGetter = reinterpret_cast<di::detail::ErasedFn>(
      &di::detail::refAs<T, di::detail::KeyObject<K>>);
  s.sharedGetter = reinterpret_cast<di::detail::ErasedFn>(
      &di::detail::sharedAs<T, di::detail::KeyObject<K>>);
}
template <class T>
void releasePreset(di::detail::Slot& s) {
  using P = std::shared_ptr<T>;
  __builtin_launder(reinterpret_cast<P*>(s.owner))->~P();
}

template <class Base, class K>
consteval di::detail::Message inlineSharedMessage() {
  di::detail::Message m;
  m << "di: ";
  m.quoted(di::detail::displayName<K>()) << " is `di::Inline` in ";
  m.quoted(di::detail::typeName<Base>()) << ": it has no shared getter\n";
  m << "  fix:  use `get<" << di::detail::displayName<K>() << ">()`\n";
  return m;
}
template <class K>
consteval di::detail::Message mockForNotAMockMessage() {
  using Mock = typename MockFor<K>::type;
  di::detail::Message m;
  m << "di: `di::testing::MockFor<" << di::detail::displayName<K>()
    << ">::type` is ";
  m.quoted(di::detail::displayName<Mock>()) << ", which does not implement ";
  m.quoted(di::detail::displayName<K>()) << "\n";
  m << "  fix:  derive `" << di::detail::displayName<Mock>() << "` from `"
    << di::detail::displayName<K>() << "`\n";
  return m;
}

// The first key of Base's Real<...> that shares K's object, other than K;
// the list's size when there is none.
template <class Base, class K, class... R>
consteval std::size_t firstRealSibling(di::detail::List<R...>) {
  using M = typename Base::module;
  constexpr auto siblings = siblingsOf_v<Base, K>;
  const bool shares[] = {
      (!std::is_same_v<R, K> && siblings.contains(keyNode<M, R>()))..., true};
  std::size_t i = 0;
  while (!shares[i]) {
    ++i;
  }
  return i;
}
template <class Base, class K, class... R>
consteval di::detail::Message mockOfRealSiblingMessage(
    std::size_t sibling,
    di::detail::List<R...>) {
  const std::string_view names[] = {di::detail::displayName<R>()..., {}};
  di::detail::Message m;
  m << "di: ";
  m.quoted(di::detail::displayName<K>()) << " shares its object with ";
  m.quoted(names[sibling]) << ", which is real in ";
  m.quoted(di::detail::typeName<Base>()) << " (`di::testing::Real`)\n";
  m << "  fix:  remove `" << names[sibling]
    << "` from `di::testing::Real<...>` to mock them\n";
  return m;
}

// R6: the mock is owned through shared_ptr<Key>, never shared_ptr<Mock>.
template <class K>
void* makeMock(di::detail::Slot& s, MockStrictness strictness) {
  using Mock = typename MockFor<K>::type;
  using Key = di::detail::KeyObject<K>;
  using P = std::shared_ptr<Key>;
  Mock* raw = nullptr;
  P made;
  if (strictness == MockStrictness::Strict) {
    auto mock = std::make_unique<::testing::StrictMock<Mock>>();
    raw = mock.get();
    made = P(std::move(mock));
  } else {
    auto mock = std::make_unique<::testing::NiceMock<Mock>>();
    raw = mock.get();
    made = P(std::move(mock));
  }
  P* p = ::new (static_cast<void*>(s.owner)) P(std::move(made));
  s.obj = p->get();
  s.refGetter =
      reinterpret_cast<di::detail::ErasedFn>(&di::detail::refAs<Key, Key>);
  s.sharedGetter =
      reinterpret_cast<di::detail::ErasedFn>(&di::detail::sharedAs<Key, Key>);
  return static_cast<void*>(raw);
}

template <class K>
void releaseMock(di::detail::Slot& s) {
  using P = std::shared_ptr<di::detail::KeyObject<K>>;
  __builtin_launder(reinterpret_cast<P*>(s.owner))->~P();
}

// A test-local recipe for one key (overrideType), built by the container like
// any node: `requests` holds one slot per recipe request.
struct FakeRecipe {
  void (*build)(
      di::detail::Slot& self,
      const std::vector<di::detail::Slot*>& requests) = nullptr;
  folly::coro::movable_task<void> (*buildAsync)(
      di::detail::Slot& self,
      std::vector<di::detail::Slot*> requests) = nullptr;
  void (*release)(di::detail::Slot& self) = nullptr;
  // A counted factory fake's teardown step.
  folly::coro::movable_task<void> (*cleanupAsync)(di::detail::Slot& self) =
      nullptr;
  // The base nodes it requests: edges of the test's graph.
  std::vector<std::uint32_t> deps;
  std::vector<di::detail::Slot*> requests;
};

template <class K, class Impl, class Bind>
struct FakeOps {
  using Recipe = di::detail::RecipeOf<Bind>;
  using Requests = typename di::detail::NodeInfo<Bind>::requests;

  static void publish(di::detail::Slot& self, std::shared_ptr<Impl>&& made) {
    fillPreset<K>(self, made);
  }
  template <class... R, std::size_t... I>
  static void buildWith(
      di::detail::Slot& self,
      const std::vector<di::detail::Slot*>& r,
      di::detail::List<R...>,
      std::index_sequence<I...>) {
    publish(self, Recipe::make(di::detail::Arg<R>{r[I]}...));
  }
  static void build(
      di::detail::Slot& self,
      const std::vector<di::detail::Slot*>& requests) {
    buildWith(
        self,
        requests,
        Requests{},
        std::make_index_sequence<di::detail::size(Requests{})>{});
  }
  // The frame owns `requests`, so the proxies outlive the factory's await.
  template <class... R, std::size_t... I>
  static folly::coro::movable_task<void> buildAsyncWith(
      di::detail::Slot* self,
      std::vector<di::detail::Slot*> r,
      di::detail::List<R...>,
      std::index_sequence<I...>) {
    publish(
        *self,
        Recipe::adopt(co_await Recipe::factory(di::detail::Arg<R>{r[I]}...)));
  }
  static folly::coro::movable_task<void> buildAsync(
      di::detail::Slot& self,
      std::vector<di::detail::Slot*> requests) {
    return buildAsyncWith(
        &self,
        std::move(requests),
        Requests{},
        std::make_index_sequence<di::detail::size(Requests{})>{});
  }
};

// An alias that follows a faked key: served the fake K's node built.
template <class FollowerKey, class Impl>
struct FollowerOps {
  static void build(
      di::detail::Slot& self,
      const std::vector<di::detail::Slot*>& requests) {
    using P = std::shared_ptr<Impl>;
    fillPreset<FollowerKey>(
        self,
        *__builtin_launder(reinterpret_cast<const P*>(requests[0]->owner)));
  }
};

// A di::Transient fake: every request makes a new Impl from the fake's
// requests, which outlive the node (the container's fake table).
template <class Impl, class Bind>
struct TransientFakeOps {
  using Recipe = di::detail::RecipeOf<Bind>;
  using Requests = typename di::detail::NodeInfo<Bind>::requests;
  using Requested = const std::vector<di::detail::Slot*>*;

  template <class As>
  static void publish(di::detail::Slot& self, Requested requests) {
    static_assert(sizeof(Requested) <= sizeof(self.owner));
    ::new (static_cast<void*>(self.owner)) Requested(requests);
    self.maker = reinterpret_cast<di::detail::ErasedFn>(&make<As>);
    self.sharedGetter = reinterpret_cast<di::detail::ErasedFn>(&makeShared<As>);
  }
  template <class K>
  static void build(
      di::detail::Slot& self,
      const std::vector<di::detail::Slot*>& requests) {
    publish<di::detail::KeyObject<K>>(self, &requests);
  }
  // A key that shares the faked node's recipe: products from its requests.
  template <class FollowerKey>
  static void buildFollower(
      di::detail::Slot& self,
      const std::vector<di::detail::Slot*>& requests) {
    publish<di::detail::KeyObject<FollowerKey>>(
        self,
        *__builtin_launder(
            reinterpret_cast<const Requested*>(requests[0]->owner)));
  }
  static void release(di::detail::Slot&) {}

 private:
  template <class As>
  static std::unique_ptr<As> make(const di::detail::Slot& self) {
    const auto& r =
        **__builtin_launder(reinterpret_cast<const Requested*>(self.owner));
    return makeWith<As>(
        r,
        Requests{},
        std::make_index_sequence<di::detail::size(Requests{})>{});
  }
  template <class As>
  static std::shared_ptr<As> makeShared(const di::detail::Slot& self) {
    return make<As>(self);
  }
  template <class As, class... R, std::size_t... I>
  static std::unique_ptr<As> makeWith(
      const std::vector<di::detail::Slot*>& r,
      di::detail::List<R...>,
      std::index_sequence<I...>) {
    return Recipe::makeUnique(di::detail::Arg<R>{r[I]}...);
  }
};

// A factory fake: the faked key's di::Factory builds the fake product.
template <class K, class Bind>
struct FactoryFakeOps {
  using Requests = typename di::detail::NodeInfo<Bind>::requests;
  using Node = typename di::detail::FactoryNodeFor<
      true,
      di::detail::KeyObject<K>,
      di::detail::RecipeOf<Bind>,
      Requests,
      std::make_index_sequence<di::detail::size(Requests{})>>::type;

  static void build(
      di::detail::Slot& self,
      const std::vector<di::detail::Slot*>& requests) {
    Node::publish(self, requests.data());
  }
};

enum class DynamicKind : std::uint8_t { None, Absent, Transient, Factory };

template <class M, class K>
consteval DynamicKind dynamicKindOf() {
  constexpr std::uint32_t n = keyNode<M, K>();
  if constexpr (n == di::detail::kNone) {
    return DynamicKind::None;
  } else {
    using Node = typename NodeAt<di::detail::NodesOf<M>, n>::type;
    if constexpr (di::detail::IsAbsentEntry<Node>::value) {
      return DynamicKind::Absent;
    } else if constexpr (di::detail::NodeKey<Node>::isTransient) {
      return DynamicKind::Transient;
    } else if constexpr (di::detail::FactoryKey<
                             di::detail::KeyObject<K>>::value) {
      return DynamicKind::Factory;
    } else {
      return DynamicKind::None;
    }
  }
}

template <class Base, class K>
consteval di::detail::Message mockOfDynamicMessage() {
  const std::string_view key = di::detail::displayName<K>();
  di::detail::Message m;
  m << "di: ";
  m.quoted(key);
  switch (dynamicKindOf<typename Base::module, K>()) {
    case DynamicKind::Absent:
      m << " is `di::Absent` in ";
      m.quoted(di::detail::typeName<Base>()) << ": it starts absent, not "
                                                "mocked\n";
      m << "  fix:  `c.override<" << key << ">(instance)`\n";
      break;
    case DynamicKind::Transient:
      m << " is `di::Transient` in ";
      m.quoted(di::detail::typeName<Base>()) << ": there is no single "
                                                "auto-mock to hand out\n";
      m << "  fix:  `c.overrideType<" << key << ", Fake, di::Transient>()`\n";
      break;
    case DynamicKind::Factory:
      m << " is a `di::Factory` in ";
      m.quoted(di::detail::typeName<Base>()) << ": there is no single "
                                                "auto-mock to hand out\n";
      m << "  fix:  `c.overrideType<" << key << ", FakeProduct>()`\n";
      break;
    case DynamicKind::None:
      break;
  }
  return m;
}

template <class K>
struct IsSelectorKey : std::false_type {};
template <class I>
struct IsSelectorKey<SelectorOf<I>> : std::true_type {};
template <class K>
consteval di::detail::Message mockOfSelectorMessage() {
  const std::string_view key = di::detail::displayName<K>();
  di::detail::Message m;
  m << "di: ";
  m.quoted(key) << " is a selector: there is no auto-mock\n";
  m << "  fix:  `c.override<" << key
    << ">(std::make_shared<di::Choice>(di::Choice{index}))`\n";
  return m;
}

template <class Base, class K>
consteval di::detail::Message overrideOfTransientMessage() {
  const std::string_view key = di::detail::displayName<K>();
  di::detail::Message m;
  m << "di: ";
  m.quoted(key) << " is `di::Transient` in ";
  m.quoted(di::detail::typeName<Base>()) << ": one instance cannot serve "
                                            "every request\n";
  m << "  fix:  `c.overrideType<" << key << ", Fake, di::Transient>()`\n";
  return m;
}

template <class Base, class K, bool BaseTransient>
consteval di::detail::Message fakeTransientMismatchMessage() {
  const std::string_view key = di::detail::displayName<K>();
  di::detail::Message m;
  m << "di: ";
  if constexpr (BaseTransient) {
    m.quoted(key) << " is `di::Transient` in ";
    m.quoted(di::detail::typeName<Base>()) << ", but its overrideType is not\n";
    m << "  fix:  add `di::Transient` to `overrideType<" << key
      << ", ...>()`\n";
  } else {
    m.quoted(key) << " is one object in ";
    m.quoted(di::detail::typeName<Base>())
        << ", but its overrideType is `di::Transient`\n";
    m << "  fix:  remove `di::Transient` from `overrideType<" << key
      << ", ...>()`\n";
  }
  return m;
}

// The node serving K in M; only named for keys M binds.
template <class M, class K>
using KeyNodeOf =
    typename NodeAt<di::detail::NodesOf<M>, keyNode<M, K>()>::type;

// A fake's request that its key's kind cannot serve, checked like the base's
// own requests: a transient key gives new objects only, an Absent key is read
// through di::Optional, only a transient key gives a unique_ptr, and only a
// transient key whose binding makes the key type itself gives a value.
template <class M, class R>
consteval di::detail::ErrorKind fakeRequestError() {
  using K = typename di::detail::RequestTraits<R>::key;
  constexpr di::detail::Shape shape = di::detail::RequestTraits<R>::shape;
  if constexpr (shape == di::detail::Shape::Background) {
    return di::detail::ErrorKind::None;
  } else {
    constexpr DynamicKind kind = dynamicKindOf<M, K>();
    if constexpr (kind == DynamicKind::Transient) {
      if (!di::detail::transientShape(shape)) {
        return di::detail::ErrorKind::TransientShape;
      }
      if (shape == di::detail::Shape::Value &&
          !di::detail::nodeValueProducible<KeyNodeOf<M, K>>()) {
        return di::detail::ErrorKind::ValueOfInterface;
      }
      return di::detail::ErrorKind::None;
    }
    if (kind == DynamicKind::Absent && shape != di::detail::Shape::Optional) {
      return di::detail::ErrorKind::AbsentRequired;
    }
    if (shape == di::detail::Shape::Unique) {
      return di::detail::ErrorKind::UniqueFromNode;
    }
    if (shape == di::detail::Shape::Value) {
      return di::detail::ErrorKind::ValueFromNode;
    }
    return di::detail::ErrorKind::None;
  }
}
// The first such request; the request count when there is none.
template <class M, class... R>
consteval std::size_t firstFakeRequestError(di::detail::List<R...>) {
  const bool bad[] = {
      (fakeRequestError<M, R>() != di::detail::ErrorKind::None)..., true};
  std::size_t i = 0;
  while (!bad[i]) {
    ++i;
  }
  return i;
}
template <class Base, class Fake, class R>
consteval di::detail::Message fakeRequestMessage() {
  using K = typename di::detail::RequestTraits<R>::key;
  const std::string_view key = di::detail::displayName<K>();
  di::detail::Message m;
  m << "di: ";
  m.quoted(di::detail::displayName<Fake>()) << " requests ";
  m.quoted(di::detail::typeName<R>());
  switch (fakeRequestError<typename Base::module, R>()) {
    case di::detail::ErrorKind::TransientShape:
      m << " from ";
      m.quoted(key) << ", which is `di::Transient`\n";
      m << "  fix:  request `std::unique_ptr<" << key << ">`\n";
      break;
    case di::detail::ErrorKind::ValueFromNode:
      m << " by value, but ";
      m.quoted(key) << " is one object of ";
      m.quoted(di::detail::typeName<Base>()) << "\n";
      m << "  fix:  request `const " << key
        << "&`, or bind it with `di::Transient`\n";
      break;
    case di::detail::ErrorKind::ValueOfInterface:
      if constexpr (
          dynamicKindOf<typename Base::module, K>() == DynamicKind::Transient) {
        m << " by value, but its `di::Transient` binding makes a ";
        m.quoted(
            di::detail::nodeImplNameOf<KeyNodeOf<typename Base::module, K>>())
            << "\n";
        m << "  fix:  request `std::unique_ptr<" << key << ">`\n";
      }
      break;
    case di::detail::ErrorKind::AbsentRequired:
      m << ", but ";
      m.quoted(key) << " is `di::Absent` in ";
      m.quoted(di::detail::typeName<Base>()) << "\n";
      m << "  fix:  request `di::Optional<" << key << ">`\n";
      break;
    default:
      m << ", but ";
      m.quoted(key) << " is one object of ";
      m.quoted(di::detail::typeName<Base>()) << "\n";
      m << "  fix:  request `" << key
        << "&`, or bind it with `di::Transient`\n";
      break;
  }
  return m;
}

template <class Base, class K>
consteval di::detail::Message absentGetMessage() {
  const std::string_view key = di::detail::displayName<K>();
  di::detail::Message m;
  m << "di: `" << key << "` is `di::Absent` in `"
    << di::detail::typeName<Base>() << "` and this test does not override it\n";
  m << "  fix:  `c.override<" << key
    << ">(instance)`, or read it through "
       "`di::Optional<"
    << key << ">`\n";
  return m;
}

// The first key of an override that is di::Transient in the base; the key
// count when there is none.
template <class M, class... Ks>
consteval std::size_t firstTransientKey(di::detail::List<Ks...>) {
  const bool transient[] = {
      (dynamicKindOf<M, Ks>() == DynamicKind::Transient)..., true};
  std::size_t i = 0;
  while (!transient[i]) {
    ++i;
  }
  return i;
}

template <class K, class Impl, class Bind>
consteval di::detail::Message fakeRecipeMessage() {
  di::detail::Message m;
  if constexpr (
      di::detail::NodeInfo<Bind>::modError != di::detail::ModError::None) {
    di::detail::renderModError<Bind>(
        m, di::detail::displayName<K>(), di::detail::displayName<Impl>());
  } else {
    di::detail::renderRecipeError<Bind>(
        m, di::detail::displayName<K>(), di::detail::displayName<Impl>());
  }
  return m;
}

template <class Base, class Impl, class K>
consteval di::detail::Message fakeInlineSharedMessage() {
  di::detail::Message m;
  m << "di: ";
  m.quoted(di::detail::displayName<Impl>()) << " requests shared ownership of ";
  m.quoted(di::detail::displayName<K>()) << ", which is `di::Inline` in ";
  m.quoted(di::detail::typeName<Base>()) << "\n";
  m << "  fix:  request `" << di::detail::displayName<K>() << "&`\n";
  return m;
}

// The first request of a fake that needs a shared getter from a di::Inline
// key; the request count when there is none.
template <class M, class... R>
consteval std::size_t firstSharedOfInline(di::detail::List<R...>) {
  const bool bad[] = {
      (!di::detail::isReferenceShape(di::detail::RequestTraits<R>::shape) &&
       di::detail::RequestTraits<R>::shape != di::detail::Shape::Background &&
       keyNode<M, typename di::detail::RequestTraits<R>::key>() !=
           di::detail::kNone &&
       di::detail::
           inlineKey_v<M, typename di::detail::RequestTraits<R>::key>)...,
      true};
  std::size_t i = 0;
  while (!bad[i]) {
    ++i;
  }
  return i;
}

template <class Impl>
consteval di::detail::Message fakePlacedMessage() {
  di::detail::Message m;
  m << "di: ";
  m.quoted(di::detail::displayName<Impl>())
      << " is placed with an execution modifier; a test fake runs where the "
         "TestContainer runs its nodes\n";
  m << "  fix:  drop `di::On`, `di::Parallel` and `di::Blocking` from its "
       "overrideType\n";
  return m;
}

template <class K, class Impl>
consteval di::detail::Message fakeBackgroundMessage() {
  di::detail::Message m;
  m << "di: ";
  m.quoted(di::detail::displayName<Impl>())
      << " requests `di::Background&`, which test fakes cannot\n";
  m << "  fix:  start background work from the test, or keep the real "
       "binding with `real<"
    << di::detail::displayName<K>() << ">()`\n";
  return m;
}

template <class Base, class K>
consteval di::detail::Message absentKeyMessage() {
  di::detail::Message m;
  m << "di: ";
  m.quoted(di::detail::displayName<K>()) << " is not bound in ";
  m.quoted(di::detail::typeName<Base>())
      << " and has no `di::testing::MockFor`\n";
  m << "  fix:  bind it in the base, or include the header that specializes "
       "`di::testing::MockFor<"
    << di::detail::displayName<K>() << ">`\n";
  return m;
}

// The first request of a fake that the base does not bind and no MockFor
// covers; the request count when there is none.
template <class M, class... R>
consteval std::size_t firstUnmockableAbsent(di::detail::List<R...>) {
  const bool bad[] = {
      (keyNode<M, typename di::detail::RequestTraits<R>::key>() ==
           di::detail::kNone &&
       !Mockable<typename di::detail::RequestTraits<R>::key>)...,
      true};
  std::size_t i = 0;
  while (!bad[i]) {
    ++i;
  }
  return i;
}

template <class Base, class K>
consteval di::detail::Message mockOfRealMessage() {
  di::detail::Message m;
  m << "di: ";
  m.quoted(di::detail::displayName<K>()) << " is real in ";
  m.quoted(di::detail::typeName<Base>()) << " (`di::testing::Real`)\n";
  m << "  fix:  remove it from `di::testing::Real<...>` to mock it\n";
  return m;
}
} // namespace detail

// A fresh graph per test over a precompiled test base: every key starts as its
// auto-mock (a NiceMock) unless the base lists it in Real<...> or it has no
// visible MockFor. Configure with real/strict/override/overrideType/provide
// before the first get/shared/co_get; mock<K>() works at any time and never
// ends configuration.
//
// Nodes run where the first resolution came from: a get/shared/mock resolution
// runs them on the calling thread, a co_get on the awaiting coroutine's
// executor. After a co_get, use co_get only, tear down with
// `co_await folly::coro::co_cleanup(std::move(c))`, and destroy the container
// inside the coroutine that drove it (a CO_TEST body): it keeps that
// executor alive until its teardown, and folly::coro::blockingWait does not
// return while it does. Configure on one thread. With the default executor,
// resolve from one thread at a time; with TestOptions::executor (e.g.
// productionExecutor()), from any number.
// Otherwise the destructor tears down the built nodes exactly once, consumers
// first, and reports teardown errors as test failures.
template <class Base>
class TestContainer {
  using Module = typename Base::module;
  using Storage = di::detail::Storage<Module>;

 public:
  explicit TestContainer(TestOptions options = {});
  ~TestContainer();
  TestContainer(const TestContainer&) = delete;
  TestContainer& operator=(const TestContainer&) = delete;
  TestContainer(TestContainer&&) = delete;
  TestContainer& operator=(TestContainer&&) = delete;

  // K's node, and every key sharing its object, builds from its real recipe.
  template <class K>
  void real() {
    realNode(Storage::template nodeOf<K>());
  }

  // K's auto-mock is a StrictMock; for a key the base does not bind, the
  // test-local auto-mock a fake requests.
  template <class K>
  void strict() {
    if constexpr (
        detail::keyNode<Module, K>() == di::detail::kNone && Mockable<K>) {
      strictExtra(di::detail::hash_v<K>);
    } else if constexpr (requireMockable<K>()) {
      strictNode(Storage::template nodeOf<K>());
    }
  }

  // The auto-mock K's consumers receive, as its MockFor type. For a key the
  // base does not bind: the test-local auto-mock a fake requests.
  template <class K>
  decltype(auto) mock() {
    if constexpr (
        detail::keyNode<Module, K>() == di::detail::kNone && Mockable<K>) {
      using Mock = typename MockFor<K>::type;
      return *static_cast<Mock*>(
          extraMock(di::detail::hash_v<K>, di::detail::hash_v<Mock>));
    } else if constexpr (requireMockable<K>()) {
      using Mock = typename MockFor<K>::type;
      return *static_cast<Mock*>(
          mockNode(Storage::template nodeOf<K>(), di::detail::hash_v<Mock>));
    }
  }

  // Serves `instance` to every consumer of Keys, direct or transitive. Keys
  // must cover every key sharing their object, unless they end with
  // di::PerKey; aliases that follow a key are served `instance` too.
  template <class... Args, class T>
  void override(std::shared_ptr<T> instance) {
    using A = detail::OverrideArgs<Args...>;
    using Nodes = di::detail::NodesOf<Module>;
    static constexpr auto c =
        detail::coverage<Module, A::scope>(typename A::keys{});
    constexpr std::size_t transient =
        detail::firstTransientKey<Module>(typename A::keys{});
    FOLLY_PUSH_WARNING
    FOLLY_CLANG_DISABLE_WARNING("-Wc++26-extensions")
    if constexpr (c.error == detail::OverrideError::NoKeys) {
      static_assert(false, detail::overrideNoKeysMessage().view());
    } else if constexpr (transient < di::detail::size(typename A::keys{})) {
      static_assert(
          false,
          detail::overrideOfTransientMessage<
              Base,
              typename detail::NodeAt<typename A::keys, transient>::type>()
              .view());
    } else if constexpr (c.error == detail::OverrideError::Unbound) {
      static_assert(
          false,
          detail::overrideUnboundMessage<
              Base,
              typename detail::NodeAt<typename A::keys, c.errorKey>::type>()
              .view());
    } else if constexpr (c.error == detail::OverrideError::Instance) {
      static_assert(
          false,
          detail::overrideInstanceMessage<Base>(c.errorNode, Nodes{}).view());
    } else if constexpr (c.error == detail::OverrideError::Splits) {
      static_assert(
          false, detail::overrideSplitsMessage<Module>(c, Nodes{}).view());
    } else {
      if (!instance) {
        throw std::logic_error(
            "di: override<" +
            std::string(
                di::detail::displayName<
                    typename detail::NodeAt<typename A::keys, 0>::type>()) +
            ">() with a null instance");
      }
      [&]<std::size_t... I>(std::index_sequence<I...>) {
        (presetKey<
             typename di::detail::NodeKey<
                 typename detail::NodeAt<Nodes, c.node[I]>::type>::type,
             detail::isKeyOf<Module>(c.node[I], typename A::keys{})
                 ? detail::Served::Key
                 : detail::Served::Follower>(c.node[I], instance),
         ...);
      }(std::make_index_sequence<c.count>{});
    }
    FOLLY_POP_WARNING
  }

  // Builds K from Fake's recipe, compiled in this TU: Mods are recipe
  // modifiers (di::Ctor<...>, di::Fn<&f>, di::CoFn<&f>) and di::PerKey.
  // Requests read the base's keys; a key the base does not bind is served
  // a test-local auto-mock (see mock<K>()).
  template <class K, class Fake, class... Mods>
  void overrideType() {
    using A = detail::OverrideArgs<Mods...>;
    using B = typename di::detail::BindOfList<K, Fake, typename A::keys>::type;
    using Info = di::detail::NodeInfo<B>;
    using Nodes = di::detail::NodesOf<Module>;
    using Requests = typename Info::requests;
    static constexpr auto c =
        detail::coverage<Module, A::scope>(di::detail::List<K>{});
    constexpr bool recipeOk =
        Info::recipeError == di::detail::RecipeError::None &&
        Info::modError == di::detail::ModError::None;
    constexpr std::size_t absent =
        detail::firstUnmockableAbsent<Module>(Requests{});
    constexpr std::size_t sharedOfInline =
        detail::firstSharedOfInline<Module>(Requests{});
    constexpr std::size_t badRequest =
        detail::firstFakeRequestError<Module>(Requests{});
    FOLLY_PUSH_WARNING
    FOLLY_CLANG_DISABLE_WARNING("-Wc++26-extensions")
    if constexpr (c.error == detail::OverrideError::Unbound) {
      static_assert(false, detail::overrideUnboundMessage<Base, K>().view());
    } else if constexpr (c.error == detail::OverrideError::Instance) {
      static_assert(
          false,
          detail::overrideInstanceMessage<Base>(c.errorNode, Nodes{}).view());
    } else if constexpr (c.error == detail::OverrideError::Splits) {
      static_assert(
          false, detail::overrideSplitsMessage<Module>(c, Nodes{}).view());
    } else if constexpr (!recipeOk) {
      static_assert(false, detail::fakeRecipeMessage<K, Fake, B>().view());
    } else if constexpr (
        di::detail::transientKey_v<Module, K> != Info::isTransient) {
      static_assert(
          false,
          detail::fakeTransientMismatchMessage<
              Base,
              K,
              di::detail::transientKey_v<Module, K>>()
              .view());
    } else if constexpr (Info::placement != di::detail::Placement::Strand) {
      static_assert(false, detail::fakePlacedMessage<Fake>().view());
    } else if constexpr (Info::usesBackground) {
      static_assert(false, detail::fakeBackgroundMessage<K, Fake>().view());
    } else if constexpr (absent < di::detail::size(Requests{})) {
      static_assert(
          false,
          detail::absentKeyMessage<
              Base,
              typename di::detail::RequestTraits<
                  typename detail::NodeAt<Requests, absent>::type>::key>()
              .view());
    } else if constexpr (badRequest < di::detail::size(Requests{})) {
      static_assert(
          false,
          detail::fakeRequestMessage<
              Base,
              Fake,
              typename detail::NodeAt<Requests, badRequest>::type>()
              .view());
    } else if constexpr (sharedOfInline < di::detail::size(Requests{})) {
      static_assert(
          false,
          detail::fakeInlineSharedMessage<
              Base,
              Fake,
              typename di::detail::RequestTraits<
                  typename detail::NodeAt<Requests, sharedOfInline>::type>::
                  key>()
              .view());
    } else {
      detail::FakeRecipe recipe;
      if constexpr (Info::isTransient) {
        using Ops = detail::TransientFakeOps<Fake, B>;
        recipe.build = &Ops::template build<K>;
        recipe.release = &Ops::release;
      } else if constexpr (Info::isFactory) {
        using Ops = detail::FactoryFakeOps<K, B>;
        recipe.build = &Ops::build;
        recipe.release = &Ops::Node::destroy;
        if constexpr (Info::hasCleanup) {
          recipe.cleanupAsync = &Ops::Node::stop;
        }
      } else if constexpr (Info::asyncBuild) {
        recipe.buildAsync = &detail::FakeOps<K, Fake, B>::buildAsync;
        recipe.release = &detail::releasePreset<Fake>;
      } else {
        recipe.build = &detail::FakeOps<K, Fake, B>::build;
        recipe.release = &detail::releasePreset<Fake>;
      }
      addRequests(recipe, Requests{});
      constexpr std::uint32_t node = Storage::template nodeOf<K>();
      fakeNode(node, std::move(recipe));
      [&]<std::size_t... I>(std::index_sequence<I...>) {
        (fakeFollower<
             typename di::detail::NodeKey<
                 typename detail::NodeAt<Nodes, c.node[I]>::type>::type,
             Fake,
             B>(c.node[I], node),
         ...);
      }(std::make_index_sequence<c.count>{});
    }
    FOLLY_POP_WARNING
  }

  // The value of one of the module's Instances, replacing its Defaults<>.
  template <class V>
  void provide(V value) {
    using Instances = typename di::detail::Flatten<Module>::instances;
    if constexpr (!di::detail::Contains<V, Instances>::value) {
      FOLLY_PUSH_WARNING
      FOLLY_CLANG_DISABLE_WARNING("-Wc++26-extensions")
      static_assert(
          false, detail::notAnInstanceMessage<Base, V>(Instances{}).view());
      FOLLY_POP_WARNING
    } else {
      constexpr auto node = static_cast<std::uint32_t>(
          Storage::kBindings + di::detail::indexIn<V>(Instances{}));
      provideNode(node);
      storage_.storeInstance(std::move(value));
      providedNode(node);
    }
  }

  template <class T>
  di::detail::KeyObject<T>& get() {
    rejectTransient<T>();
    const di::detail::Slot& s = presentSlot<T>(Storage::template nodeOf<T>());
    return reinterpret_cast<di::detail::RefGetter<di::detail::KeyObject<T>>>(
        s.refGetter)(s);
  }

  template <class T>
  std::shared_ptr<di::detail::KeyObject<T>> shared() {
    rejectTransient<T>();
    if constexpr (di::detail::inlineKey_v<Module, T>) {
      FOLLY_PUSH_WARNING
      FOLLY_CLANG_DISABLE_WARNING("-Wc++26-extensions")
      static_assert(false, detail::inlineSharedMessage<Base, T>().view());
      FOLLY_POP_WARNING
    }
    const di::detail::Slot& s = presentSlot<T>(Storage::template nodeOf<T>());
    return reinterpret_cast<di::detail::SharedGetter<di::detail::KeyObject<T>>>(
        s.sharedGetter)(s);
  }

  template <class T>
  folly::coro::movable_task<di::detail::KeyObject<T>&> co_get() {
    rejectTransient<T>();
    constexpr std::uint32_t i = Storage::template nodeOf<T>();
    co_await co_ensure(i);
    const di::detail::Slot& s = storage_.slots()[i];
    if (s.obj == nullptr) {
      requirePresent<T>(s);
      rejectSkipped(i);
    }
    co_return reinterpret_cast<di::detail::RefGetter<di::detail::KeyObject<T>>>(
        s.refGetter)(s);
  }

  // T's object, or nullptr when a di::Select skipped it (any key: a test base
  // exports every key).
  template <class T>
  di::detail::KeyObject<T>* tryGet() {
    rejectTransient<T>();
    const di::detail::Slot& s = readySlot(Storage::template nodeOf<T>());
    if (s.obj == nullptr) {
      return nullptr;
    }
    return &reinterpret_cast<di::detail::RefGetter<di::detail::KeyObject<T>>>(
        s.refGetter)(s);
  }

  // A new object of di::Transient key T (the base's recipe, or this test's
  // overrideType fake). It must not outlive the container.
  template <class T>
  std::unique_ptr<di::detail::KeyObject<T>> create() {
    if constexpr (di::detail::absentKey_v<Module, T>) {
      FOLLY_PUSH_WARNING
      FOLLY_CLANG_DISABLE_WARNING("-Wc++26-extensions")
      static_assert(false, di::detail::absentGetMessage_v<Module, T>.view());
      FOLLY_POP_WARNING
    } else if constexpr (
        di::detail::boundKey_v<Module, T> &&
        !di::detail::transientKey_v<Module, T>) {
      FOLLY_PUSH_WARNING
      FOLLY_CLANG_DISABLE_WARNING("-Wc++26-extensions")
      static_assert(false, di::detail::createOfNodeMessage_v<Module, T>.view());
      FOLLY_POP_WARNING
    }
    constexpr std::uint32_t node = Storage::template nodeOf<T>();
    const di::detail::Slot& s = readySlot(node);
    if (s.maker == nullptr) {
      rejectSkipped(node);
    }
    return di::detail::makeFrom<di::detail::KeyObject<T>>(s);
  }

  // create() for a di::Transient key, or nullptr when a di::Select skipped it.
  template <class T>
  std::unique_ptr<di::detail::KeyObject<T>> tryCreate() {
    if constexpr (!di::detail::transientKey_v<Module, T>) {
      FOLLY_PUSH_WARNING
      FOLLY_CLANG_DISABLE_WARNING("-Wc++26-extensions")
      static_assert(
          false, di::detail::tryCreateOfNodeMessage_v<Module, T>.view());
      FOLLY_POP_WARNING
    }
    const di::detail::Slot& s = readySlot(Storage::template nodeOf<T>());
    if (s.maker == nullptr) {
      return nullptr;
    }
    return di::detail::makeFrom<di::detail::KeyObject<T>>(s);
  }

  friend folly::coro::movable_task<void> tag_invoke(
      folly::coro::co_cleanup_fn,
      TestContainer&& c) {
    return c.co_teardown();
  }

 private:
  // An Absent key has an object only when this test overrides it.
  template <class T>
  static void requirePresent(const di::detail::Slot& s) {
    if constexpr (di::detail::absentKey_v<Module, T>) {
      if (s.obj == nullptr) {
        throw std::logic_error(
            std::string(detail::absentGetMessage<Base, T>().view()));
      }
    }
  }
  template <class T>
  const di::detail::Slot& presentSlot(std::uint32_t node) {
    const di::detail::Slot& s = readySlot(node);
    if (s.obj == nullptr) {
      requirePresent<T>(s);
      rejectSkipped(node);
    }
    return s;
  }

  template <class T>
  static constexpr void rejectTransient() {
    if constexpr (di::detail::transientKey_v<Module, T>) {
      FOLLY_PUSH_WARNING
      FOLLY_CLANG_DISABLE_WARNING("-Wc++26-extensions")
      static_assert(false, di::detail::transientGetMessage_v<Module, T>.view());
      FOLLY_POP_WARNING
    }
  }

  template <class K>
  static constexpr bool requireMockable() {
    FOLLY_PUSH_WARNING
    FOLLY_CLANG_DISABLE_WARNING("-Wc++26-extensions")
    if constexpr (detail::IsSelectorKey<K>::value) {
      static_assert(false, detail::mockOfSelectorMessage<K>().view());
      return false;
    } else if constexpr (
        detail::dynamicKindOf<Module, K>() != detail::DynamicKind::None) {
      static_assert(false, detail::mockOfDynamicMessage<Base, K>().view());
      return false;
    } else if constexpr (!requires { typename MockFor<K>::type; }) {
      static_assert(false, detail::noMockForMessage<K>().view());
      return false;
    } else if constexpr (!Mockable<K>) {
      static_assert(false, detail::mockForNotAMockMessage<K>().view());
      return false;
    } else if constexpr (realInBase_v<Base, K>) {
      static_assert(false, detail::mockOfRealMessage<Base, K>().view());
      return false;
    } else if constexpr (constexpr std::size_t sibling =
                             detail::firstRealSibling<Base, K>(
                                 typename Base::real{});
                         sibling < di::detail::size(typename Base::real{})) {
      static_assert(
          false,
          detail::mockOfRealSiblingMessage<Base, K>(
              sibling, typename Base::real{})
              .view());
      return false;
    } else {
      return true;
    }
    FOLLY_POP_WARNING
  }

  template <class K, detail::Served How, class T>
  void presetKey(std::uint32_t node, const std::shared_ptr<T>& instance) {
    if constexpr (!std::is_convertible_v<T*, di::detail::KeyObject<K>*>) {
      FOLLY_PUSH_WARNING
      FOLLY_CLANG_DISABLE_WARNING("-Wc++26-extensions")
      if constexpr (How == detail::Served::Key) {
        static_assert(
            false, detail::overrideNotConvertibleMessage<T, K>().view());
      } else {
        static_assert(
            false, detail::followerNotConvertibleMessage<T, K>().view());
      }
      FOLLY_POP_WARNING
    } else {
      presetNode(node, &detail::releasePreset<T>);
      detail::fillPreset<K>(storage_.slots()[node], instance);
    }
  }

  // Serves the fake K's node builds to an alias that follows K.
  template <class FollowerKey, class Impl, class FakeBind>
  void fakeFollower(std::uint32_t follower, std::uint32_t node) {
    if (follower == node) {
      return;
    }
    // A factory binding is its own identity group: nothing follows it.
    if constexpr (di::detail::NodeInfo<FakeBind>::isFactory) {
      return;
    } else if constexpr (!std::is_convertible_v<
                             Impl*,
                             di::detail::KeyObject<FollowerKey>*>) {
      FOLLY_PUSH_WARNING
      FOLLY_CLANG_DISABLE_WARNING("-Wc++26-extensions")
      static_assert(
          false,
          detail::overrideNotConvertibleMessage<Impl, FollowerKey>().view());
      FOLLY_POP_WARNING
    } else {
      detail::FakeRecipe recipe;
      if constexpr (di::detail::NodeInfo<FakeBind>::isTransient) {
        using Ops = detail::TransientFakeOps<Impl, FakeBind>;
        recipe.build = &Ops::template buildFollower<FollowerKey>;
        recipe.release = &Ops::release;
      } else {
        recipe.build = &detail::FollowerOps<FollowerKey, Impl>::build;
        recipe.release = &detail::releasePreset<Impl>;
      }
      recipe.deps.push_back(node);
      recipe.requests.push_back(storage_.slots() + node);
      fakeNode(follower, std::move(recipe));
    }
  }

  template <class... R>
  void addRequests(detail::FakeRecipe& recipe, di::detail::List<R...>) {
    (addRequest<R>(recipe), ...);
  }
  template <class R>
  void addRequest(detail::FakeRecipe& recipe) {
    using Key = typename di::detail::RequestTraits<R>::key;
    constexpr std::uint32_t n = detail::keyNode<Module, Key>();
    if constexpr (n == di::detail::kNone) {
      using Mock = typename MockFor<Key>::type;
      recipe.requests.push_back(extraMockSlot(
          di::detail::hash_v<Key>,
          di::detail::hash_v<Mock>,
          &detail::makeMock<Key>,
          &detail::releaseMock<Key>));
    } else {
      recipe.requests.push_back(storage_.slots() + n);
      recipe.deps.push_back(n);
    }
  }

  // Out of line in TestContainerImpl.h.
  void realNode(std::uint32_t node);
  void strictNode(std::uint32_t node);
  // Checks that Instance `node` may be provided now; marks it once stored.
  void provideNode(std::uint32_t node);
  void providedNode(std::uint32_t node);
  void presetNode(std::uint32_t node, void (*release)(di::detail::Slot&));
  void fakeNode(std::uint32_t node, detail::FakeRecipe recipe);
  di::detail::Slot* extraMockSlot(
      std::uint64_t key,
      std::uint64_t mockType,
      void* (*make)(di::detail::Slot&, MockStrictness),
      void (*release)(di::detail::Slot&));
  void* extraMock(std::uint64_t key, std::uint64_t mockType);
  void strictExtra(std::uint64_t key);
  void* mockNode(std::uint32_t node, std::uint64_t mockType);
  const di::detail::Slot& readySlot(std::uint32_t node);
  void rejectSkipped(std::uint32_t node) const;
  folly::coro::movable_task<void> co_ensure(std::uint32_t node);
  folly::coro::movable_task<void> co_teardown();

  Storage storage_;
  // A unique_ptr, so test TUs never need the type.
  std::unique_ptr<detail::TestState> state_;
};

} // namespace facebook::di::testing
