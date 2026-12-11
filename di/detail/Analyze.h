/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Graph analysis for one module, as constexpr data. Included only by the owner
// TU, through ContainerImpl.h (rule R7).
//
// Split into separate constant evaluations (design "B2", rules R4/R5): one per
// key hash, one for the sorted key table, one per node for its dependency
// indices, and a single whole-graph evaluation doing only CSR, Kahn, cycle
// extraction and reachability.

#include <bit>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <type_traits>
#include <utility>

#include <di/Bind.h>
#include <di/Module.h>
#include <di/Policy.h>
#include <di/detail/Keys.h>
#include <di/detail/Lifecycle.h>
#include <di/detail/List.h>
#include <di/detail/Recipe.h>
#include <di/detail/Request.h>
#include <di/detail/TypeName.h>
#include <folly/Executor.h>

namespace facebook::di::detail {

// Where a node's steps run (see the execution modifiers in Bind.h).
enum class Placement : std::uint8_t { Strand, On, Parallel, Blocking };

template <class... Mods>
struct PlacementOf {
  static constexpr Placement value = Placement::Strand;
  using onKey = void;
};
template <class M0, class... Mods>
struct PlacementOf<M0, Mods...> : PlacementOf<Mods...> {};
template <class E, class... Mods>
struct PlacementOf<On<E>, Mods...> {
  static constexpr Placement value = Placement::On;
  using onKey = E;
};
template <class... Mods>
struct PlacementOf<Parallel, Mods...> {
  static constexpr Placement value = Placement::Parallel;
  using onKey = void;
};
template <class... Mods>
struct PlacementOf<Blocking, Mods...> {
  static constexpr Placement value = Placement::Blocking;
  using onKey = void;
};

// The edge `On<E>` adds: E is built before the node and destroyed after it.
template <class E>
struct EdgeTo {
  using type = E&;
};
template <class K, FixedString Name>
struct EdgeTo<Named<K, Name>> {
  using type = Named<K&, Name>;
};

template <class... R>
consteval bool anyBackground(List<R...>) {
  const bool background[] = {
      (RequestTraits<R>::shape == Shape::Background)..., false};
  for (const bool b : background) {
    if (b) {
      return true;
    }
  }
  return false;
}

template <class Requests, class E>
struct EdgesOf {
  using type = typename Append<Requests, typename EdgeTo<E>::type>::type;
};
template <class Requests>
struct EdgesOf<Requests, void> {
  using type = Requests;
};

// A product held as `unique_ptr<Key>` is deleted through Key.
template <class Impl, class Key>
consteval bool deletableAs() {
  return std::is_same_v<Impl, Key> || std::has_virtual_destructor_v<Key>;
}

template <class I, class Impl>
consteval bool factoryProductDeletable() {
  if constexpr (FactoryKey<KeyObject<I>>::value) {
    return detail::
        deletableAs<Impl, typename FactoryKey<KeyObject<I>>::product>();
  } else {
    return true;
  }
}

// Inert entries (see NodeKey): no requests, nothing to build.
template <class Node>
struct NodeInfo {
  using requests = List<>;
  using edges = List<>;
  static constexpr Placement placement = Placement::Strand;
  static constexpr bool isExecutor = false;
  using onKey = void;
  static constexpr RecipeError recipeError = RecipeError::None;
  static constexpr ModError modError = ModError::None;
  static constexpr bool isInline = false;
  static constexpr bool asyncBuild = false;
  static constexpr bool asyncTeardown = false;
  static constexpr bool usesBackground = false;
  static constexpr bool hasCleanup = false;
  static constexpr bool isTransient = false;
  static constexpr bool isFactory = false;
  static constexpr bool valueProducible = false;
};
template <class I, class Impl, class... Mods>
struct NodeInfo<Bind<I, Impl, Mods...>> {
  using key = I;
  using recipe = RecipeOf<Bind<I, Impl, Mods...>>;
  using requests = typename recipe::requests;
  static constexpr RecipeError recipeError = recipe::error;
  static constexpr bool isInline =
      (false || ... || std::is_same_v<Mods, Inline>);
  static constexpr bool isTransient =
      (false || ... || std::is_same_v<Mods, Transient>);
  // A by-value request moves the new product out, so it must be the key type.
  static constexpr bool valueProducible = isTransient &&
      std::is_same_v<Impl, KeyObject<I>> && std::is_move_constructible_v<Impl>;
  static constexpr bool asyncBuild = recipe::isAsync;
  static constexpr bool usesBackground = detail::anyBackground(requests{});
  // A counted factory's teardown step waits for its live products; the
  // product impl's own co_cleanup is rejected.
  static constexpr bool isFactory = FactoryKey<KeyObject<I>>::value;
  static constexpr bool hasCleanup =
      isFactory ? FactoryKey<KeyObject<I>>::counted : hasCoCleanup<Impl>;
  // Joining the node's Background is an awaited teardown step too.
  static constexpr bool asyncTeardown = hasCleanup || usesBackground;
  static constexpr Placement placement = PlacementOf<Mods...>::value;
  static constexpr bool isExecutor =
      std::is_convertible_v<Impl*, folly::Executor*>;
  using onKey = typename PlacementOf<Mods...>::onKey;
  // Graph edges: the recipe's requests, plus the executor node of `On<E>`.
  using edges = typename EdgesOf<requests, onKey>::type;
  static constexpr bool onExecutor = [] {
    if constexpr (std::is_void_v<onKey>) {
      return true;
    } else {
      return std::is_convertible_v<KeyObject<onKey>*, folly::Executor*>;
    }
  }();
  // co_cleanup consumes its object as an rvalue; an Inline object lives in
  // the arena and has no owner to move from.
  // A transient product is owned by whoever holds it: no async teardown, no
  // Background, and never shared with the factory that made it.
  static constexpr bool sharedFnResult = [] {
    if constexpr (requires { recipe::Result::shared; }) {
      return recipe::Result::shared;
    } else {
      return false;
    }
  }();
  static constexpr ModError modError =
      detail::modError<Bind<I, Impl, Mods...>> != ModError::None
      ? detail::modError<Bind<I, Impl, Mods...>>
      : isInline && hasCoCleanup<Impl>    ? ModError::CoCleanupOnInline
      : !onExecutor                       ? ModError::OnNotAnExecutor
      : isTransient && hasCoCleanup<Impl> ? ModError::TransientCleanup
      : isTransient && usesBackground     ? ModError::TransientBackground
      : isTransient && sharedFnResult     ? ModError::TransientShared
      : isTransient && !detail::deletableAs<Impl, KeyObject<I>>()
      ? ModError::ProductNotDeletable
      : isFactory && hasCoCleanup<Impl> ? ModError::FactoryCleanup
      : isFactory && usesBackground     ? ModError::FactoryBackground
      : isFactory && !detail::factoryProductDeletable<I, Impl>()
      ? ModError::ProductNotDeletable
      : ModError::None;
};
// An impl this TU cannot see: only its recipe error, never a check that would
// need its definition.
template <class I, class Impl, class... Mods>
  requires(!CompleteType<Impl>)
struct NodeInfo<Bind<I, Impl, Mods...>> : NodeInfo<void> {
  using key = I;
  using recipe = RecipeOf<Bind<I, Impl, Mods...>>;
  static constexpr RecipeError recipeError = RecipeError::IncompleteImpl;
};
template <class Node>
struct IsBind : std::false_type {};
template <class I, class Impl, class... Mods>
struct IsBind<Bind<I, Impl, Mods...>> : std::true_type {};

// The parts of a binding that must agree for two keys to share its object.
// The recipe modifier counts only when it names a function (Fn/CoFn); Ctor and
// deduced recipes compare by their requests.
template <class Mod>
struct FactoryOf {
  using type = void;
};
template <auto F>
struct FactoryOf<Fn<F>> {
  using type = Fn<F>;
};
template <auto F>
struct FactoryOf<CoFn<F>> {
  using type = CoFn<F>;
};
template <class Requests, class Factory, bool Async>
struct RecipeSignature {};
template <Placement P, class OnKey, bool IsInline, bool IsTransient>
struct ModSignature {};
template <class Node>
struct SignaturesOf;
template <class I, class Impl, class... Mods>
struct SignaturesOf<Bind<I, Impl, Mods...>> {
  using Info = NodeInfo<Bind<I, Impl, Mods...>>;
  using recipe = RecipeSignature<
      typename Info::requests,
      typename FactoryOf<typename FirstRecipeMod<Mods...>::type>::type,
      Info::asyncBuild>;
  using mods = ModSignature<
      Info::placement,
      typename Info::onKey,
      Info::isInline,
      Info::isTransient>;
};

enum class IdentityConflict : std::uint8_t { None, Recipe, Modifiers };

template <class P>
struct MemberOf;
template <class C, class A>
struct MemberOf<A C::*> {
  using composite = C;
  using member = A;
};

// What an alias node reads from the node that owns its object.
template <class Owner>
struct OwnerTraits;
template <class OK, class Impl, class... Mods>
struct OwnerTraits<Bind<OK, Impl, Mods...>> {
  using key = OK;
  using impl = Impl;
  static constexpr bool isInline = NodeInfo<Bind<OK, Impl, Mods...>>::isInline;
  static constexpr bool isTransient =
      NodeInfo<Bind<OK, Impl, Mods...>>::isTransient;
  static constexpr bool isFactory =
      NodeInfo<Bind<OK, Impl, Mods...>>::isFactory;
};
template <class K>
struct OwnerTraits<ImportNode<K>> {
  using key = K;
  using impl = KeyObject<K>;
  static constexpr bool isInline = false;
  static constexpr bool isTransient = false;
  static constexpr bool isFactory = false;
};
template <class T>
struct OwnerTraits<InstanceNode<T>> {
  using key = T;
  using impl = KeyObject<T>;
  static constexpr bool isInline = false;
  static constexpr bool isTransient = false;
  static constexpr bool isFactory = false;
};
// An alias or projection of a projected key serves (part of) the member.
template <class Key, auto Member>
struct OwnerTraits<Project<Key, Member>> {
  using key = Key;
  using impl = typename MemberOf<decltype(Member)>::member;
  static constexpr bool isInline = false;
  static constexpr bool isTransient = false;
  static constexpr bool isFactory = false;
};
// An alias of an Absent key is rejected (ErrorKind::AliasOfAbsent).
template <class T>
struct OwnerTraits<Absent<T>> {
  using key = T;
  using impl = void;
  static constexpr bool isInline = false;
  static constexpr bool isTransient = false;
  static constexpr bool isFactory = false;
  static constexpr bool isAbsent = true;
};
template <class Target>
struct OwnerTraits<Unresolved<Target>> {
  using key = Target;
  using impl = void;
  static constexpr bool isInline = false;
  static constexpr bool isTransient = false;
  static constexpr bool isFactory = false;
};

// The key an alias entry names as its target; the owner's key otherwise.
template <class Original, class Owner>
struct AliasTargetKey {
  using type = typename OwnerTraits<Owner>::key;
};
template <class Key, class Target, class Owner>
struct AliasTargetKey<Alias<Key, Target>, Owner> {
  using type = Target;
};
template <class Key, auto Member, class Owner>
struct AliasTargetKey<Project<Key, Member>, Owner> {
  using type = typename MemberOf<decltype(Member)>::composite;
};

// The type an alias node hands out: the owner's object, or the projected
// member.
template <class Original, class Owner>
struct ServedOf {
  using type = typename OwnerTraits<Owner>::impl;
};
template <class Key, auto Member, class Owner>
struct ServedOf<Project<Key, Member>, Owner> {
  using type = typename MemberOf<decltype(Member)>::member;
};
template <class Key, auto Member, class Target>
struct ServedOf<Project<Key, Member>, Unresolved<Target>> {
  using type = void;
};

template <class Original>
struct IsProjectEntry : std::false_type {};
template <class Key, auto Member>
struct IsProjectEntry<Project<Key, Member>> : std::true_type {};
template <class Original>
struct ProjectComposite;
template <class Key, auto Member>
struct ProjectComposite<Project<Key, Member>> {
  using type = typename MemberOf<decltype(Member)>::composite;
};

template <class Original, class Owner>
constexpr IdentityConflict identityConflictOf() {
  if constexpr (!IsBind<Original>::value || !IsBind<Owner>::value) {
    return IdentityConflict::None;
  } else if constexpr (!std::is_same_v<
                           typename SignaturesOf<Original>::recipe,
                           typename SignaturesOf<Owner>::recipe>) {
    return IdentityConflict::Recipe;
  } else if constexpr (!std::is_same_v<
                           typename SignaturesOf<Original>::mods,
                           typename SignaturesOf<Owner>::mods>) {
    return IdentityConflict::Modifiers;
  } else {
    return IdentityConflict::None;
  }
}

template <class Original, class Owner>
struct NodeInfo<AliasNode<Original, Owner>> {
  using O = OwnerTraits<Owner>;
  using key = typename NodeKey<Original>::type;
  using target = typename AliasTargetKey<Original, Owner>::type;
  using served = typename ServedOf<Original, Owner>::type;
  using requests = List<OwnerRef<typename O::key>>;
  using edges = requests;
  static constexpr Placement placement = Placement::Strand;
  static constexpr bool isExecutor = false;
  using onKey = void;
  // The original binding's own errors still count; it just builds nothing.
  static constexpr RecipeError recipeError = NodeInfo<Original>::recipeError;
  static constexpr ModError modError = NodeInfo<Original>::modError;
  static constexpr bool isInline = O::isInline;
  // A later binding of a transient impl makes products from its owner's
  // recipe; an Alias or Project of a transient key is rejected.
  static constexpr bool isTransient = O::isTransient;
  static constexpr bool aliasOfTransient =
      !IsBind<Original>::value && O::isTransient;
  static constexpr bool isFactory = false;
  static constexpr bool aliasOfFactory =
      !IsBind<Original>::value && O::isFactory;
  static constexpr bool asyncBuild = false;
  static constexpr bool asyncTeardown = false;
  static constexpr bool usesBackground = false;
  static constexpr bool hasCleanup = false;
  static constexpr IdentityConflict identityConflict =
      detail::identityConflictOf<Original, Owner>();
  // A key that serves an Inline object can be asked for shared ownership in
  // any TU; only merged bindings, which carry di::Inline themselves, may.
  static constexpr bool aliasOfInline = !IsBind<Original>::value && O::isInline;
  static constexpr bool aliasOfAbsent = [] {
    if constexpr (requires { O::isAbsent; }) {
      return O::isAbsent;
    } else {
      return false;
    }
  }();
  // A projection's owner must still be its composite, which an override of
  // the composite's key could change.
  static constexpr bool compositeMismatch = [] {
    if constexpr (
        !IsProjectEntry<Original>::value || std::is_void_v<typename O::impl>) {
      return false;
    } else {
      return !std::is_convertible_v<
          typename O::impl*,
          typename ProjectComposite<Original>::type*>;
    }
  }();
  static constexpr bool badAlias = compositeMismatch || [] {
    if constexpr (std::is_void_v<served>) {
      return false;
    } else {
      return !std::is_convertible_v<served*, KeyObject<key>*>;
    }
  }();
};

template <class Node>
struct OriginalOf {
  using type = Node;
};
template <class Original, class Owner>
struct OriginalOf<AliasNode<Original, Owner>> {
  using type = Original;
};

template <class T>
struct NodeInfo<Absent<T>> {
  using key = T;
  using requests = List<>;
  using edges = List<>;
  static constexpr Placement placement = Placement::Strand;
  static constexpr bool isExecutor = false;
  using onKey = void;
  static constexpr RecipeError recipeError = RecipeError::None;
  static constexpr ModError modError = ModError::None;
  static constexpr bool isInline = false;
  static constexpr bool asyncBuild = false;
  static constexpr bool asyncTeardown = false;
  static constexpr bool usesBackground = false;
  static constexpr bool hasCleanup = false;
  static constexpr bool isTransient = false;
  static constexpr bool isFactory = false;
};

template <class T>
struct NodeInfo<InstanceNode<T>> {
  using key = T;
  using requests = List<>;
  using edges = List<>;
  static constexpr Placement placement = Placement::Strand;
  static constexpr bool isExecutor = false;
  using onKey = void;
  static constexpr RecipeError recipeError = RecipeError::None;
  static constexpr ModError modError = ModError::None;
  static constexpr bool isInline = false;
  static constexpr bool asyncBuild = false;
  static constexpr bool asyncTeardown = false;
  static constexpr bool usesBackground = false;
  static constexpr bool hasCleanup = false;
  static constexpr bool isTransient = false;
  static constexpr bool isFactory = false;
};

template <class R>
constexpr std::uint64_t requestKeyHash() {
  return hash_v<typename RequestTraits<R>::key>;
}
template <class Node>
constexpr std::uint32_t requestCount() {
  return static_cast<std::uint32_t>(
      detail::size(typename NodeInfo<Node>::edges{}));
}
template <class Node>
constexpr RecipeError nodeRecipeError() {
  return NodeInfo<Node>::recipeError;
}
template <class Node>
constexpr bool nodeAliasOfInline() {
  if constexpr (requires { NodeInfo<Node>::aliasOfInline; }) {
    return NodeInfo<Node>::aliasOfInline;
  } else {
    return false;
  }
}
template <class Node>
constexpr bool nodeAliasOfAbsent() {
  if constexpr (requires { NodeInfo<Node>::aliasOfAbsent; }) {
    return NodeInfo<Node>::aliasOfAbsent;
  } else {
    return false;
  }
}
template <class Node>
constexpr bool nodeBadAlias() {
  if constexpr (requires { NodeInfo<Node>::badAlias; }) {
    return NodeInfo<Node>::badAlias;
  } else {
    return false;
  }
}
template <class Node>
constexpr IdentityConflict nodeIdentityConflict() {
  if constexpr (requires { NodeInfo<Node>::identityConflict; }) {
    return NodeInfo<Node>::identityConflict;
  } else {
    return IdentityConflict::None;
  }
}
template <class Node>
constexpr ModError nodeModError() {
  return NodeInfo<Node>::modError;
}
template <class Node>
constexpr bool nodeIsTransient() {
  return NodeInfo<Node>::isTransient;
}
template <class Node>
constexpr bool nodeAliasOfFactory() {
  if constexpr (requires { NodeInfo<Node>::aliasOfFactory; }) {
    return NodeInfo<Node>::aliasOfFactory;
  } else {
    return false;
  }
}
template <class Node>
constexpr bool nodeAliasOfTransient() {
  if constexpr (requires { NodeInfo<Node>::aliasOfTransient; }) {
    return NodeInfo<Node>::aliasOfTransient;
  } else {
    return false;
  }
}

template <std::size_t K>
struct Ids {
  std::uint32_t v[K + 1];
  Shape shape[K + 1];
};

template <class M, class R>
consteval std::uint32_t requestId() {
  if constexpr (RequestTraits<R>::shape == Shape::Background) {
    return kBackground;
  } else {
    return findKey<Keys<M>::N, typename RequestTraits<R>::key>(
        Keys<M>::table.e);
  }
}
template <class M, class... R>
consteval Ids<sizeof...(R)> resolveRequests(List<R...>) {
  return {
      {detail::requestId<M, R>()..., 0},
      {RequestTraits<R>::shape..., Shape::Ref}};
}
template <class M, class... K>
consteval Ids<sizeof...(K)> resolveKeys(List<K...>) {
  return {{findKey<Keys<M>::N, K>(Keys<M>::table.e)..., 0}, {}};
}

// One evaluation per node.
template <class M, class Node>
inline constexpr auto depIds =
    detail::resolveRequests<M>(typename NodeInfo<Node>::edges{});
template <class M, class Node>
consteval const std::uint32_t* depPtr() {
  return depIds<M, Node>.v;
}
template <class M, class Node>
consteval const Shape* depShapes() {
  return depIds<M, Node>.shape;
}

constexpr bool isReferenceShape(Shape s) {
  return s == Shape::Ref || s == Shape::ConstRef || s == Shape::Ptr ||
      s == Shape::KeepAlive || s == Shape::Optional;
}

template <class Node>
constexpr bool nodeIsInline() {
  return NodeInfo<Node>::isInline;
}
template <class Node>
constexpr bool nodeAsyncBuild() {
  return NodeInfo<Node>::asyncBuild;
}
template <class Node>
constexpr bool nodeOffStrand() {
  return NodeInfo<Node>::placement != Placement::Strand;
}
template <class Node>
constexpr bool nodeAsyncTeardown() {
  return NodeInfo<Node>::asyncTeardown;
}

template <class... Node>
consteval std::size_t edgeCount(List<Node...>) {
  const std::uint32_t counts[] = {requestCount<Node>()..., 0};
  std::size_t e = 0;
  for (const std::uint32_t c : counts) {
    e += c;
  }
  return e;
}

template <std::size_t N, std::size_t E>
struct Plan {
  std::uint32_t order[N + 1]{};
  std::uint32_t depBegin[N + 1]{};
  std::uint32_t deps[E + 1]{};
  // Graph errors only; recipe and modifier errors are in BindingError.
  ErrorKind firstError = ErrorKind::None;
  // Unbound: the requesting node (kNone for a Roots entry) and the request
  // (or root) index. Duplicate/Collision: both nodes.
  std::uint32_t errorNode = kNone;
  std::uint32_t errorRequest = kNone;
  std::uint32_t cycle[N + 1]{};
  std::uint32_t cycleLen = 0;
};

template <std::size_t N, std::size_t E>
consteval std::uint32_t topologicalOrder(Plan<N, E>& p) {
  std::uint32_t pending[N + 1]{};
  std::uint32_t succBegin[N + 2]{};
  std::uint32_t cursor[N + 1]{};
  std::uint32_t succ[E + 1]{};
  for (std::size_t n = 0; n < N; ++n) {
    pending[n] = p.depBegin[n + 1] - p.depBegin[n];
    for (auto e = p.depBegin[n]; e < p.depBegin[n + 1]; ++e) {
      ++succBegin[p.deps[e] + 1];
    }
  }
  for (std::size_t n = 0; n < N; ++n) {
    succBegin[n + 1] += succBegin[n];
    cursor[n] = succBegin[n];
  }
  for (std::size_t n = 0; n < N; ++n) {
    for (auto e = p.depBegin[n]; e < p.depBegin[n + 1]; ++e) {
      succ[cursor[p.deps[e]]++] = static_cast<std::uint32_t>(n);
    }
  }
  std::uint32_t head = 0;
  std::uint32_t tail = 0;
  for (std::size_t n = 0; n < N; ++n) {
    if (pending[n] == 0) {
      p.order[tail++] = static_cast<std::uint32_t>(n);
    }
  }
  while (head < tail) {
    const std::uint32_t n = p.order[head++];
    for (auto e = succBegin[n]; e < succBegin[n + 1]; ++e) {
      if (--pending[succ[e]] == 0) {
        p.order[tail++] = succ[e];
      }
    }
  }
  return tail;
}

// Every node Kahn could not order has an unordered dependency; following those
// edges must revisit a node, and the revisited stretch is a cycle.
template <std::size_t N, std::size_t E>
consteval void extractCycle(Plan<N, E>& p, std::uint32_t ordered) {
  bool done[N + 1]{};
  for (std::uint32_t i = 0; i < ordered; ++i) {
    done[p.order[i]] = true;
  }
  std::uint32_t visitedAt[N + 1]{};
  std::uint32_t walk[N + 1]{};
  for (std::size_t n = 0; n < N; ++n) {
    visitedAt[n] = kNone;
  }
  std::uint32_t v = 0;
  while (done[v]) {
    ++v;
  }
  std::uint32_t steps = 0;
  while (visitedAt[v] == kNone) {
    visitedAt[v] = steps;
    walk[steps++] = v;
    for (auto e = p.depBegin[v]; e < p.depBegin[v + 1]; ++e) {
      if (!done[p.deps[e]]) {
        v = p.deps[e];
        break;
      }
    }
  }
  for (std::uint32_t i = visitedAt[v]; i < steps; ++i) {
    p.cycle[p.cycleLen++] = walk[i];
  }
}

template <std::size_t N, std::size_t E>
consteval void setError(
    Plan<N, E>& p,
    ErrorKind kind,
    std::uint32_t node,
    std::uint32_t request) {
  if (p.firstError == ErrorKind::None) {
    p.firstError = kind;
    p.errorNode = node;
    p.errorRequest = request;
  }
}

// The whole-graph evaluation: CSR, Kahn and cycle extraction only (rule R5).
// Everything that can be computed per node or from the finished CSR lives in
// separate evaluations below, each with its own -fconstexpr-steps budget.
template <class M, std::size_t E, class... Node>
consteval Plan<sizeof...(Node), E> analyze(List<Node...>) {
  constexpr std::size_t N = sizeof...(Node);
  const std::uint32_t counts[N + 1] = {requestCount<Node>()..., 0};
  const std::uint32_t* const ids[N + 1] = {depPtr<M, Node>()..., nullptr};
  const Shape* const shapes[N + 1] = {depShapes<M, Node>()..., nullptr};
  constexpr auto roots = detail::resolveKeys<M>(typename Flatten<M>::roots{});
  constexpr std::size_t R = detail::size(typename Flatten<M>::roots{});

  Plan<N, E> p{};
  const auto& keys = Keys<M>::table;
  if (keys.error != ErrorKind::None) {
    setError(p, keys.error, keys.first, keys.second);
  }
  std::uint32_t e = 0;
  for (std::size_t n = 0; n < N; ++n) {
    p.depBegin[n] = e;
    for (std::uint32_t k = 0; k < counts[n]; ++k) {
      if (ids[n][k] == kBackground) {
        continue;
      }
      if (ids[n][k] == kNone) {
        setError(p, ErrorKind::Unbound, static_cast<std::uint32_t>(n), k);
      } else if (shapes[n][k] != Shape::Lazy) {
        // A di::Lazy request orders nothing: the key is only checked bound.
        p.deps[e++] = ids[n][k];
      }
    }
  }
  p.depBegin[N] = e;
  for (std::uint32_t r = 0; r < R; ++r) {
    if (roots.v[r] == kNone) {
      setError(p, ErrorKind::Unbound, kNone, r);
    }
  }
  const std::uint32_t ordered = topologicalOrder(p);
  if (ordered < N) {
    extractCycle(p, ordered);
    setError(p, ErrorKind::Cycle, p.cycle[0], kNone);
  }
  return p;
}

// The owner TU's self-check: every node appears once in `order`, after every
// node it depends on.
template <std::size_t N, std::size_t E>
consteval bool isTopological(const Plan<N, E>& p) {
  std::uint32_t position[N + 1]{};
  bool seen[N + 1]{};
  for (std::uint32_t i = 0; i < N; ++i) {
    const std::uint32_t n = p.order[i];
    if (n >= N || seen[n]) {
      return false;
    }
    seen[n] = true;
    position[n] = i;
  }
  for (std::size_t n = 0; n < N; ++n) {
    for (auto e = p.depBegin[n]; e < p.depBegin[n + 1]; ++e) {
      if (position[p.deps[e]] >= position[n]) {
        return false;
      }
    }
  }
  return true;
}

// What the runtime needs per node: whether Roots reach it, and which getters
// its slot must carry (rule R6: one conversion per consumed (key, shape)).
// Exported keys get both getters, Inline ones a reference only.
template <std::size_t N>
struct Exposure {
  bool reachable[N + 1]{};
  bool needsRef[N + 1]{};
  bool needsShared[N + 1]{};
  bool exported[N + 1]{};
  // The first request for shared ownership of a di::Inline node.
  std::uint32_t inlineSharedNode = kNone;
  std::uint32_t inlineSharedRequest = kNone;
  // The first request whose shape the requested node cannot serve.
  ErrorKind shapeError = ErrorKind::None;
  std::uint32_t shapeNode = kNone;
  std::uint32_t shapeRequest = kNone;
};

// The shapes that can carry a new object: the product's holder owns it.
constexpr bool transientShape(Shape s) {
  return s == Shape::Unique || s == Shape::Shared ||
      s == Shape::NotNullShared || s == Shape::Value;
}

template <class Node>
constexpr bool nodeValueProducible() {
  if constexpr (requires { NodeInfo<Node>::valueProducible; }) {
    return NodeInfo<Node>::valueProducible;
  } else {
    return false;
  }
}

template <class Node>
struct IsUnitExportNode : std::false_type {};
template <class U, class E>
struct IsUnitExportNode<UnitExportNode<U, E>> : std::true_type {};
// Wrapper, so N-wide expansions name a function template (rule R3).
template <class Node>
constexpr bool nodeIsUnitExport() {
  return IsUnitExportNode<Node>::value;
}
// A node that serves its key from another module's slot (a unit's import,
// or a composing module's view of a unit's export). Read from NodeKey, which
// every node has already instantiated.
template <class Node>
constexpr bool forwardsKey() {
  return requires { NodeKey<Node>::forwards; };
}
template <class Node>
struct IsAbsentEntry : std::false_type {};
template <class T>
struct IsAbsentEntry<Absent<T>> : std::true_type {};

template <std::size_t N>
consteval void setShapeError(
    Exposure<N>& x,
    ErrorKind kind,
    std::size_t node,
    std::uint32_t request) {
  if (x.shapeError == ErrorKind::None) {
    x.shapeError = kind;
    x.shapeNode = static_cast<std::uint32_t>(node);
    x.shapeRequest = request;
  }
}

template <class M, std::size_t N, std::size_t E, class... Node>
consteval Exposure<N> expose(List<Node...>, const Plan<N, E>& p) {
  const std::uint32_t counts[N + 1] = {requestCount<Node>()..., 0};
  const std::uint32_t* const ids[N + 1] = {depPtr<M, Node>()..., nullptr};
  const Shape* const shapes[N + 1] = {depShapes<M, Node>()..., nullptr};
  const bool inlineStorage[N + 1] = {nodeIsInline<Node>()..., false};
  const bool absent[N + 1] = {IsAbsentEntry<Node>::value..., false};
  const bool transient[N + 1] = {nodeIsTransient<Node>()..., false};
  const bool producible[N + 1] = {nodeValueProducible<Node>()..., false};
  // Only modules composing units have export nodes.
  bool unitExport[N + 1]{};
  if constexpr (Flatten<M>::hasUnits) {
    const bool exports[N + 1] = {nodeIsUnitExport<Node>()..., false};
    for (std::size_t n = 0; n < N; ++n) {
      unitExport[n] = exports[n];
    }
  }
  constexpr auto roots = detail::resolveKeys<M>(typename Flatten<M>::roots{});
  constexpr std::size_t R = detail::size(typename Flatten<M>::roots{});

  Exposure<N> x{};
  for (std::size_t n = 0; n < N; ++n) {
    for (std::uint32_t k = 0; k < counts[n]; ++k) {
      const std::uint32_t d = ids[n][k];
      if (d == kNone || d == kBackground || shapes[n][k] == Shape::Owner) {
        continue;
      }
      // A unit reads its needs in shapes this plan cannot see.
      if (unitExport[n]) {
        x.needsShared[d] = x.needsShared[d] || !inlineStorage[d];
      }
      if (absent[d] && shapes[n][k] != Shape::Optional) {
        setShapeError(x, ErrorKind::AbsentRequired, n, k);
      }
      if (transient[d]) {
        if (!transientShape(shapes[n][k])) {
          setShapeError(x, ErrorKind::TransientShape, n, k);
        } else if (shapes[n][k] == Shape::Value && !producible[d]) {
          setShapeError(x, ErrorKind::ValueOfInterface, n, k);
        } else if (
            shapes[n][k] != Shape::Unique && shapes[n][k] != Shape::Value) {
          x.needsShared[d] = true;
        }
        continue;
      }
      if (shapes[n][k] == Shape::Unique) {
        setShapeError(x, ErrorKind::UniqueFromNode, n, k);
        continue;
      }
      if (shapes[n][k] == Shape::Value) {
        setShapeError(x, ErrorKind::ValueFromNode, n, k);
        continue;
      }
      if (shapes[n][k] == Shape::Provider || shapes[n][k] == Shape::Lazy) {
        x.needsRef[d] = true;
        x.needsShared[d] = x.needsShared[d] || !inlineStorage[d];
      } else if (isReferenceShape(shapes[n][k])) {
        x.needsRef[d] = true;
      } else {
        x.needsShared[d] = true;
        if (inlineStorage[d] && x.inlineSharedNode == kNone) {
          x.inlineSharedNode = static_cast<std::uint32_t>(n);
          x.inlineSharedRequest = k;
        }
      }
    }
  }
  std::uint32_t queue[N + 1]{};
  std::uint32_t tail = 0;
  for (std::size_t n = 0; n < N; ++n) {
    if (R == 0) {
      x.exported[n] = true;
      x.reachable[n] = true;
    }
  }
  for (std::size_t r = 0; r < R; ++r) {
    const std::uint32_t n = roots.v[r];
    if (n != kNone && !x.reachable[n]) {
      x.exported[n] = true;
      x.reachable[n] = true;
      queue[tail++] = n;
    }
  }
  for (std::uint32_t head = 0; head < tail; ++head) {
    const std::uint32_t n = queue[head];
    for (auto e = p.depBegin[n]; e < p.depBegin[n + 1]; ++e) {
      if (!x.reachable[p.deps[e]]) {
        x.reachable[p.deps[e]] = true;
        queue[tail++] = p.deps[e];
      }
    }
    // Lazy requests are not in the CSR, but their targets must still be built.
    for (std::uint32_t k = 0; k < counts[n]; ++k) {
      const std::uint32_t d = ids[n][k];
      if (shapes[n][k] == Shape::Lazy && d != kNone && !x.reachable[d]) {
        x.reachable[d] = true;
        queue[tail++] = d;
      }
    }
  }
  for (std::size_t n = 0; n < N; ++n) {
    if (x.exported[n]) {
      x.needsRef[n] = true;
      x.needsShared[n] = x.needsShared[n] || !inlineStorage[n];
    }
  }
  return x;
}

// What the scheduler core reads at runtime: the build graph is Plan's CSR
// (node -> dependencies); teardown runs over its reverse (node -> consumers),
// counted per edge so both phases decrement one counter per edge. Ties break
// toward the longest chain still to run: `depth` (consumers above) for build,
// `height` (dependencies below) for teardown.
template <std::size_t N, std::size_t E>
struct Schedule {
  bool asyncBuild[N + 1]{};
  bool asyncTeardown[N + 1]{};
  // Placed with an execution modifier: needs co_build.
  bool offStrand[N + 1]{};
  std::uint32_t dependents[N + 1]{};
  std::uint32_t consumerBegin[N + 2]{};
  std::uint32_t consumers[E + 1]{};
  std::uint32_t height[N + 1]{};
  std::uint32_t depth[N + 1]{};
  bool anyAsync = false;
};

// Its own evaluation (rule R5); valid only over an acyclic, fully bound Plan.
template <std::size_t N, std::size_t E, class... Node>
consteval Schedule<N, E> schedule(List<Node...>, const Plan<N, E>& p) {
  const bool build[N + 1] = {nodeAsyncBuild<Node>()..., false};
  const bool teardown[N + 1] = {nodeAsyncTeardown<Node>()..., false};
  const bool offStrand[N + 1] = {nodeOffStrand<Node>()..., false};
  Schedule<N, E> s{};
  for (std::size_t n = 0; n < N; ++n) {
    s.asyncBuild[n] = build[n];
    s.asyncTeardown[n] = teardown[n];
    s.offStrand[n] = offStrand[n];
    s.anyAsync = s.anyAsync || build[n] || teardown[n];
  }
  if (p.firstError != ErrorKind::None) {
    return s;
  }
  for (std::size_t n = 0; n < N; ++n) {
    for (auto e = p.depBegin[n]; e < p.depBegin[n + 1]; ++e) {
      ++s.dependents[p.deps[e]];
    }
  }
  for (std::size_t n = 0; n < N; ++n) {
    s.consumerBegin[n + 1] = s.consumerBegin[n] + s.dependents[n];
  }
  std::uint32_t cursor[N + 1]{};
  for (std::size_t n = 0; n < N; ++n) {
    cursor[n] = s.consumerBegin[n];
  }
  for (std::size_t n = 0; n < N; ++n) {
    for (auto e = p.depBegin[n]; e < p.depBegin[n + 1]; ++e) {
      s.consumers[cursor[p.deps[e]]++] = static_cast<std::uint32_t>(n);
    }
  }
  for (std::size_t i = 0; i < N; ++i) {
    const std::uint32_t n = p.order[i];
    for (auto e = p.depBegin[n]; e < p.depBegin[n + 1]; ++e) {
      const std::uint32_t below = s.height[p.deps[e]] + 1;
      s.height[n] = below > s.height[n] ? below : s.height[n];
    }
  }
  for (std::size_t i = N; i-- > 0;) {
    const std::uint32_t n = p.order[i];
    for (auto e = p.depBegin[n]; e < p.depBegin[n + 1]; ++e) {
      const std::uint32_t d = p.deps[e];
      const std::uint32_t above = s.depth[n] + 1;
      s.depth[d] = above > s.depth[d] ? above : s.depth[d];
    }
  }
  return s;
}

struct BindingError {
  ErrorKind kind = ErrorKind::None;
  std::uint32_t node = kNone;
};

// Modifier errors take precedence over recipe errors (a binding with two
// recipe modifiers is wrong whatever its first recipe says), and both over a
// false `di::SyncOnly` claim, which names the first async node.
template <std::size_t N, std::size_t E, class... Node>
consteval BindingError
bindingErrors(List<Node...>, bool syncOnly, const Schedule<N, E>& s) {
  const RecipeError recipe[] = {nodeRecipeError<Node>()..., RecipeError::None};
  const ModError mod[] = {nodeModError<Node>()..., ModError::None};
  for (std::uint32_t n = 0; n < sizeof...(Node); ++n) {
    if (mod[n] != ModError::None) {
      return {ErrorKind::Mod, n};
    }
  }
  for (std::uint32_t n = 0; n < sizeof...(Node); ++n) {
    if (recipe[n] != RecipeError::None) {
      return {ErrorKind::Recipe, n};
    }
  }
  const IdentityConflict identity[] = {
      nodeIdentityConflict<Node>()..., IdentityConflict::None};
  for (std::uint32_t n = 0; n < sizeof...(Node); ++n) {
    if (identity[n] != IdentityConflict::None) {
      return {ErrorKind::IdentityConflict, n};
    }
  }
  const bool badAlias[] = {nodeBadAlias<Node>()..., false};
  for (std::uint32_t n = 0; n < sizeof...(Node); ++n) {
    if (badAlias[n]) {
      return {ErrorKind::BadAlias, n};
    }
  }
  const bool aliasOfAbsent[] = {nodeAliasOfAbsent<Node>()..., false};
  for (std::uint32_t n = 0; n < sizeof...(Node); ++n) {
    if (aliasOfAbsent[n]) {
      return {ErrorKind::AliasOfAbsent, n};
    }
  }
  const bool aliasOfInline[] = {nodeAliasOfInline<Node>()..., false};
  for (std::uint32_t n = 0; n < sizeof...(Node); ++n) {
    if (aliasOfInline[n]) {
      return {ErrorKind::AliasOfInline, n};
    }
  }
  const bool aliasOfTransient[] = {nodeAliasOfTransient<Node>()..., false};
  for (std::uint32_t n = 0; n < sizeof...(Node); ++n) {
    if (aliasOfTransient[n]) {
      return {ErrorKind::AliasOfTransient, n};
    }
  }
  const bool aliasOfFactory[] = {nodeAliasOfFactory<Node>()..., false};
  for (std::uint32_t n = 0; n < sizeof...(Node); ++n) {
    if (aliasOfFactory[n]) {
      return {ErrorKind::AliasOfFactory, n};
    }
  }
  for (std::uint32_t n = 0; syncOnly && n < N; ++n) {
    if (s.asyncBuild[n] || s.asyncTeardown[n] || s.offStrand[n]) {
      return {ErrorKind::SyncOnlyAsync, n};
    }
  }
  return {};
}

// Node identity is (impl, qualifier): bindings of one impl under unqualified
// keys, or under keys with the same di::Named qualifier, are one object.
template <FixedString Name>
struct Qualifier {};
template <class K>
struct QualifierOf {
  using type = void;
};
template <class K, FixedString Name>
struct QualifierOf<Named<K, Name>> {
  using type = Qualifier<Name>;
};
template <class Impl, class Q>
struct Identity {};
template <class Node>
struct IdentityOf {
  using type = void;
};
template <class I, class Impl, class... Mods>
struct IdentityOf<Bind<I, Impl, Mods...>> {
  using type = Identity<Impl, typename QualifierOf<I>::type>;
};
// A factory is its own object whatever it makes.
template <class I, class Impl, class... Mods>
  requires FactoryKey<KeyObject<I>>::value
struct IdentityOf<Bind<I, Impl, Mods...>> {
  using type = Identity<I, void>;
};
// So is a di::Select key: its impl is the key type, which another binding may
// name too.
template <class I, class Impl, class... Mods>
  requires(
      !FactoryKey<KeyObject<I>>::value &&
      (false || ... || IsAlternativesMod<Mods>::value))
struct IdentityOf<Bind<I, Impl, Mods...>> {
  using type = Identity<typename FirstRecipeMod<Mods...>::type, void>;
};
template <class Node>
constexpr std::uint64_t identityHash() {
  if constexpr (std::is_void_v<typename IdentityOf<Node>::type>) {
    return 0;
  } else {
    return hash_v<typename IdentityOf<Node>::type>;
  }
}
template <class Node>
constexpr std::string_view identityName() {
  if constexpr (std::is_void_v<typename IdentityOf<Node>::type>) {
    return {};
  } else {
    return typeName<typename IdentityOf<Node>::type>();
  }
}

// For each node, the first node of its identity (itself when it has none or
// is first). One sorted table, like the key table (rule R4); the merge sort is
// stable, so within one identity the earliest entry comes first.
template <std::size_t N>
struct IdentityTable {
  std::uint32_t owner[N + 1];
  // An alias entry whose target chain does not end at a binding or Instance.
  bool unresolved[N + 1];
  // Alias and projection entries, and the node each names.
  bool alias[N + 1];
  std::uint32_t target[N + 1];
};

template <class Node>
struct AliasTargetOf {
  static constexpr bool isAlias = false;
  using target = void;
};
template <class Key, class Target>
struct AliasTargetOf<Alias<Key, Target>> {
  static constexpr bool isAlias = true;
  using target = Target;
};
// A projection is an alias of the node bound to the member's class.
template <class Key, auto Member>
struct AliasTargetOf<Project<Key, Member>> {
  static constexpr bool isAlias = true;
  using target = typename MemberOf<decltype(Member)>::composite;
};
template <class Node>
constexpr bool isAliasEntry() {
  return AliasTargetOf<Node>::isAlias;
}
// Only alias entries search the key table, so a graph without aliases pays
// nothing for them. Each search is its own constant evaluation (rule R4):
// inside makeIdentities, N searches would share one step budget.
template <class M, class Target>
inline constexpr std::uint32_t aliasTargetOf_v =
    detail::findKey<Keys<M>::N, Target>(Keys<M>::table.e);
template <class M, class Node>
consteval std::uint32_t aliasTargetNode() {
  if constexpr (AliasTargetOf<Node>::isAlias) {
    return aliasTargetOf_v<M, typename AliasTargetOf<Node>::target>;
  } else {
    return kNone;
  }
}
template <class M, class... Node, std::size_t... I>
consteval IdentityTable<sizeof...(Node)> makeIdentities(
    List<Node...>,
    std::index_sequence<I...>) {
  constexpr std::size_t N = sizeof...(Node);
  KeyEntry e[N + 1] = {
      KeyEntry{
          identityHash<Node>(),
          static_cast<std::uint32_t>(I),
          identityName<Node>()}...,
      KeyEntry{}};
  sortEntries<N>(e);
  IdentityTable<N> t{{static_cast<std::uint32_t>(I)..., 0}, {}, {}, {}};
  // One pass over the sorted entries: each joins the first earlier entry of
  // its hash run with the same name (a different name is a hash collision).
  std::size_t runStart = 0;
  for (std::size_t i = 0; i < N; ++i) {
    if (i == 0 || e[i].hash != e[i - 1].hash) {
      runStart = i;
    }
    if (e[i].hash == 0) {
      continue;
    }
    for (std::size_t j = runStart; j < i; ++j) {
      if (e[j].name == e[i].name) {
        t.owner[e[i].node] = t.owner[e[j].node];
        break;
      }
    }
  }
  // Alias entries take the owner at the end of their target chain; a chain
  // that leaves the graph or loops stays unresolved, bounded by N steps.
  const bool isAlias[N + 1] = {isAliasEntry<Node>()..., false};
  const bool isProject[N + 1] = {IsProjectEntry<Node>::value..., false};
  const std::uint32_t target[N + 1] = {aliasTargetNode<M, Node>()..., kNone};
  for (std::size_t n = 0; n < N; ++n) {
    t.alias[n] = isAlias[n];
    t.target[n] = target[n];
  }
  // Each chain is walked once: every alias on a walked path takes the
  // path's outcome, and a later walk stops at a resolved alias (O(N), where
  // walking each alias's chain from scratch was O(N^2)).
  enum class Walk : std::uint8_t { Pending, OnPath, Done };
  Walk walk[N + 1]{};
  std::uint32_t path[N + 1]{};
  for (std::uint32_t n = 0; n < N; ++n) {
    if (!isAlias[n] || walk[n] == Walk::Done) {
      continue;
    }
    std::uint32_t len = 0;
    path[len++] = n;
    walk[n] = Walk::OnPath;
    // A projection ends the chain: what targets a projected key serves the
    // member, not the composite.
    std::uint32_t at = target[n];
    while (at != kNone && isAlias[at] && !isProject[at] &&
           walk[at] == Walk::Pending) {
      walk[at] = Walk::OnPath;
      path[len++] = at;
      at = target[at];
    }
    bool unresolved = false;
    std::uint32_t owner = kNone;
    if (at == kNone) {
      unresolved = true;
    } else if (isProject[at]) {
      owner = at;
    } else if (!isAlias[at]) {
      owner = t.owner[at];
    } else if (walk[at] == Walk::Done) {
      unresolved = t.unresolved[at];
      owner = t.owner[at];
    } else {
      // Back on this path: the chain loops.
      unresolved = true;
    }
    for (std::uint32_t i = 0; i < len; ++i) {
      if (unresolved) {
        t.unresolved[path[i]] = true;
      } else {
        t.owner[path[i]] = owner;
      }
      walk[path[i]] = Walk::Done;
    }
  }
  return t;
}
template <class M>
struct IdentitiesFor {
  using nodes = NodesOf<M>;
  static constexpr auto table = detail::makeIdentities<M>(
      nodes{},
      std::make_index_sequence<detail::size(nodes{})>{});
};
template <class M>
constexpr std::uint32_t ownerOf(std::size_t n) {
  return IdentitiesFor<M>::table.owner[n];
}
template <class M>
constexpr bool unresolvedAlias(std::size_t n) {
  return IdentitiesFor<M>::table.unresolved[n];
}

enum class Resolution : unsigned char { Self, Alias, Unresolved };
template <class M>
constexpr Resolution resolutionOf(std::size_t n) {
  return detail::unresolvedAlias<M>(n) ? Resolution::Unresolved
      : detail::ownerOf<M>(n) != n     ? Resolution::Alias
                                       : Resolution::Self;
}

template <Resolution R, class Node, std::uint32_t Owner, class All>
struct ResolveNode {
  using type = Node;
};
template <class Node, std::uint32_t Owner, class... All>
struct ResolveNode<Resolution::Alias, Node, Owner, List<All...>> {
  using type = AliasNode<Node, __type_pack_element<Owner, All...>>;
};
template <class Node, std::uint32_t Owner, class All>
struct ResolveNode<Resolution::Unresolved, Node, Owner, All> {
  using type =
      AliasNode<Node, Unresolved<typename AliasTargetOf<Node>::target>>;
};
template <class M, class Nodes, class Seq>
struct Resolved;
template <class M, class... Node, std::size_t... I>
struct Resolved<M, List<Node...>, std::index_sequence<I...>> {
  // Named once: spelling `List<Node...>` inside the expansion re-forms the
  // N-long list for every node, O(N^2) (rule R3).
  using All = List<Node...>;
  using type = List<typename ResolveNode<
      detail::resolutionOf<M>(I),
      Node,
      detail::ownerOf<M>(I),
      All>::type...>;
};
// The nodes analysis and codegen work on: NodesOf<M>, with every later
// binding of an identity turned into an alias of its first.
template <class M>
using ResolvedNodesOf = typename Resolved<
    M,
    NodesOf<M>,
    std::make_index_sequence<detail::size(NodesOf<M>{})>>::type;

template <class M>
struct BaseIdentitiesFor {
  using nodes = BaseNodesOf<M>;
  static constexpr auto table = detail::makeIdentities<M>(
      nodes{},
      std::make_index_sequence<detail::size(nodes{})>{});
};

template <class Ov>
struct OverrideParts;
template <class K, class Impl, class... Mods>
struct OverrideParts<Override<K, Impl, Mods...>> {
  using key = K;
  using impl = Impl;
  static constexpr bool perKey = (false || ... || std::is_same_v<Mods, PerKey>);
};
template <class Impl>
struct IsSelectImpl : std::false_type {};
template <auto Pick, class... Alts>
struct IsSelectImpl<Select<Pick, Alts...>> : std::true_type {};
template <class Ov>
constexpr bool overrideIsSelect() {
  return IsSelectImpl<typename OverrideParts<Ov>::impl>::value;
}
template <class Ov>
constexpr bool overridePerKey() {
  return OverrideParts<Ov>::perKey;
}
template <class M, class K>
consteval bool scopeBindsKey();
// An override of a key some scope binds applies inside that scope.
template <class M, class Ov>
consteval bool overrideScoped() {
  return detail::scopeBindsKey<M, typename OverrideParts<Ov>::key>();
}
template <class M, class Ov>
consteval std::uint32_t overrideBase() {
  return detail::findKey<Keys<M>::N, typename OverrideParts<Ov>::key>(
      Keys<M>::table.e);
}
template <class Node>
constexpr bool nodeIsKeyed() {
  return !NodeKey<Node>::inert;
}
template <class Node>
struct IsInstanceNode : std::false_type {};
template <class T>
struct IsInstanceNode<InstanceNode<T>> : std::true_type {};
template <class Node>
struct IsSeedNode : std::false_type {};
template <class T>
struct IsSeedNode<SeedNode<T>> : std::true_type {};
template <class Node>
struct IsParentRefNode : std::false_type {};
template <class K, class Origin>
struct IsParentRefNode<ParentRef<K, Origin>> : std::true_type {};

// Whether n's alias chain reaches k: then n follows k to whatever replaces it.
template <std::size_t N>
consteval bool
followsKey(const IdentityTable<N>& t, std::uint32_t n, std::uint32_t k) {
  std::uint32_t at = n;
  for (std::size_t steps = 0; steps <= N; ++steps) {
    if (at == k) {
      return true;
    }
    if (at == kNone || !t.alias[at]) {
      return false;
    }
    at = t.target[at];
  }
  return false;
}

struct OverrideCheck {
  ErrorKind kind = ErrorKind::None;
  // Indices into Flatten<M>::overrides, and the overridden node.
  std::uint32_t first = kNone;
  std::uint32_t second = kNone;
  std::uint32_t node = kNone;
};

template <class M, class... Node, class... Ov>
consteval OverrideCheck checkOverrides(List<Node...>, List<Ov...>) {
  constexpr std::size_t K = sizeof...(Ov);
  constexpr std::size_t N = sizeof...(Node);
  if constexpr (K == 0) {
    return {};
  } else {
    const std::uint32_t base[K] = {detail::overrideBase<M, Ov>()...};
    const bool scoped[K] = {detail::overrideScoped<M, Ov>()...};
    const bool perKey[K] = {detail::overridePerKey<Ov>()...};
    const bool select[K] = {detail::overrideIsSelect<Ov>()...};
    for (std::uint32_t a = 0; a < K; ++a) {
      if (select[a]) {
        return {ErrorKind::OverrideWithSelect, a, kNone, kNone};
      }
    }
    const bool keyed[N + 1] = {nodeIsKeyed<Node>()..., false};
    const bool instance[N + 1] = {
        (IsInstanceNode<Node>::value || IsSeedNode<Node>::value)..., false};
    const bool parent[N + 1] = {IsParentRefNode<Node>::value..., false};
    bool unitExport[N + 1]{};
    if constexpr (Flatten<M>::hasUnits) {
      const bool exports[N + 1] = {nodeIsUnitExport<Node>()..., false};
      for (std::uint32_t n = 0; n < N; ++n) {
        unitExport[n] = exports[n];
      }
    }
    const auto& identities = BaseIdentitiesFor<M>::table;
    const auto& owner = identities.owner;
    for (std::uint32_t a = 0; a < K; ++a) {
      if (base[a] == kNone && !scoped[a]) {
        return {ErrorKind::OverrideWithoutBase, a, kNone, kNone};
      }
      if (base[a] == kNone) {
        continue;
      }
      if (unitExport[base[a]]) {
        return {ErrorKind::OverrideOfUnitKey, a, kNone, base[a]};
      }
      if (instance[base[a]]) {
        return {ErrorKind::OverrideOfInstance, a, kNone, base[a]};
      }
      if (parent[base[a]]) {
        return {ErrorKind::OverrideOfParentKey, a, kNone, base[a]};
      }
    }
    for (std::uint32_t a = 0; a < K; ++a) {
      for (std::uint32_t b = a + 1; b < K; ++b) {
        if (base[a] != kNone && base[a] == base[b]) {
          return {ErrorKind::DuplicateOverride, a, b, base[a]};
        }
      }
    }
    bool overridden[N + 1]{};
    for (std::uint32_t a = 0; a < K; ++a) {
      if (base[a] != kNone) {
        overridden[base[a]] = true;
      }
    }
    for (std::uint32_t a = 0; a < K; ++a) {
      if (perKey[a] || base[a] == kNone) {
        continue;
      }
      for (std::uint32_t n = 0; n < N; ++n) {
        if (n != base[a] && keyed[n] && owner[n] == owner[base[a]] &&
            !overridden[n] && !detail::followsKey(identities, n, base[a])) {
          return {ErrorKind::OverrideSplitsGroup, a, kNone, base[a]};
        }
      }
    }
    return {};
  }
}

// The type adapter's errors, from the module tree's di::BindType entries,
// overrides of policy keys and di::Template bindings.
struct BindTypeCheck {
  ErrorKind kind = ErrorKind::None;
  // BindTypeDuplicate: indices into Flatten<M>::bindTypeEntries; so is
  // PolicyKeyBound's `first`. PolicyOverrideModifiers,
  // PolicyOverrideWithoutBase, DuplicateOverride: into policyOverrides.
  // PolicyUnbound: into templates then scopeTemplates, then the policy's
  // position in its template.
  std::uint32_t first = kNone;
  std::uint32_t second = kNone;
};
// The position of the first policy in Ps that Bound lacks; kNone when none.
template <class... P, class Bound>
consteval std::uint32_t firstUnboundIn(List<P...>, Bound) {
  const bool found[] = {Contains<P, Bound>::value..., false};
  for (std::uint32_t i = 0; i < sizeof...(P); ++i) {
    if (!found[i]) {
      return i;
    }
  }
  return kNone;
}
template <class T, class Bound>
consteval std::uint32_t firstUnboundPolicy() {
  return detail::firstUnboundIn(typename TemplateParams<T>::type{}, Bound{});
}
template <class M, class K>
consteval bool keyIsBound() {
  return detail::findKey<Keys<M>::N, K>(Keys<M>::table.e) != kNone;
}
// `scopeTemplates` are overrides' templates replacing a scope's key: their
// policies may be bound in that scope, so they are checked against every key
// a policy override may name.
template <
    class M,
    class... B,
    class... Ov,
    class BaseKeys,
    class... T,
    class... R,
    class... U>
consteval BindTypeCheck checkBindTypes(
    List<B...>,
    List<Ov...>,
    BaseKeys,
    List<T...>,
    List<R...>,
    List<U...>) {
  using keys = List<typename B::key...>;
  using overridden = List<typename OverrideKeyOf<Ov>::type...>;
  const std::size_t firstOfKey[] = {
      detail::indexIn<typename B::key>(keys{})..., 0};
  for (std::uint32_t b = 0; b < sizeof...(B); ++b) {
    if (firstOfKey[b] != b) {
      return {
          ErrorKind::BindTypeDuplicate,
          static_cast<std::uint32_t>(firstOfKey[b]),
          b};
    }
  }
  const bool bound[] = {detail::keyIsBound<M, typename B::key>()..., false};
  for (std::uint32_t b = 0; b < sizeof...(B); ++b) {
    if (bound[b]) {
      return {ErrorKind::PolicyKeyBound, b};
    }
  }
  const bool modified[] = {OverrideKeyOf<Ov>::hasMods..., false};
  for (std::uint32_t a = 0; a < sizeof...(Ov); ++a) {
    if (modified[a]) {
      return {ErrorKind::PolicyOverrideModifiers, a};
    }
  }
  const bool based[] = {
      Contains<typename OverrideKeyOf<Ov>::type, BaseKeys>::value..., true};
  for (std::uint32_t a = 0; a < sizeof...(Ov); ++a) {
    if (!based[a]) {
      return {ErrorKind::PolicyOverrideWithoutBase, a};
    }
  }
  const std::size_t firstOverride[] = {
      detail::indexIn<typename OverrideKeyOf<Ov>::type>(overridden{})..., 0};
  for (std::uint32_t a = 0; a < sizeof...(Ov); ++a) {
    if (firstOverride[a] != a) {
      return {
          ErrorKind::DuplicateOverride,
          static_cast<std::uint32_t>(firstOverride[a]),
          a};
    }
  }
  using resolved = List<typename R::key...>;
  const std::uint32_t unbound[] = {
      detail::firstUnboundPolicy<T, resolved>()...,
      detail::firstUnboundPolicy<U, BaseKeys>()...,
      kNone};
  for (std::uint32_t t = 0; t < sizeof...(T) + sizeof...(U); ++t) {
    if (unbound[t] != kNone) {
      return {ErrorKind::PolicyUnbound, t, unbound[t]};
    }
  }
  return {};
}

// ---- Scopes -----------------------------------------------------------------
//
// A scope's plan is the regular engine over ScopeModule<S, Ancestors, Kind>:
// S's nodes (every ancestor's override of S's keys applied, nested scope
// entries bound to the extended chain), then one SeedNode per di::Instance of
// S, then one ParentRef per key S reads but does not bind. S's keys keep the
// indices they have in S's own key table, so `Entered<S>::get<T>()` needs only
// S. The parent sees the scope as one node whose edges are those reads.

template <class S, class Ancestors, ScopeKind Kind = ScopeKind::Sync>
struct ScopeModule {};
// The nodes a scope binds itself (bindings, nested scopes, seeds): what its
// requests resolve against before they fall through to the parent.
template <class S, class Ancestors, ScopeKind Kind>
struct ScopeOwn {};

template <class L>
struct OverridesOf;
template <class... A>
struct OverridesOf<List<A...>> {
  using type = typename Concat<typename Flatten<A>::overrides...>::type;
};
template <class L>
struct PoliciesOf;
template <class... A>
struct PoliciesOf<List<A...>> {
  using type = typename Concat<List<>, typename Flatten<A>::policies...>::type;
};

// A scope's policies: its own di::BindType entries, then each enclosing
// module's, nearest first (a lookup takes a key's first entry). The enclosing
// modules' policy overrides come first, so they win over the scope's own, as
// for bindings.
template <class S, class Ancestors>
struct ScopeBindTypes;
template <class S, class... A>
struct ScopeBindTypes<S, List<A...>> {
  template <std::size_t... I>
  static auto nearestFirst(std::index_sequence<I...>) -> typename Concat<
      List<>,
      typename Flatten<__type_pack_element<sizeof...(A) - 1 - I, A...>>::
          bindTypeEntries...>::type;
  using entries = typename Concat<
      typename Flatten<S>::bindTypeEntries,
      decltype(nearestFirst(std::index_sequence_for<A...>{}))>::type;
  using overrides = typename Concat<
      List<>,
      typename Flatten<A>::policyOverrides...,
      typename Flatten<S>::policyOverrides>::type;
  using type = typename ResolveBindTypes<entries, overrides>::type;
};

template <class S, class Ancestors>
struct ScopeNodes {
  // An enclosing module's override wins over the scope's own.
  using overrides = typename Concat<
      typename OverridesOf<Ancestors>::type,
      typename Flatten<S>::overrides>::type;
  using chain = typename Append<Ancestors, S>::type;
  using bindTypes = typename ScopeBindTypes<S, Ancestors>::type;
  // The scope's policies instantiate its templates, whichever module's
  // override put them there.
  static constexpr bool hasTemplateOverrides =
      detail::size(typename TemplateOverrides<overrides>::type{}) > 0;
  static constexpr bool hasTemplates =
      Flatten<S>::hasTemplates || hasTemplateOverrides;
  using lowered = typename LowerAll<
      Flatten<S>::hasTemplates,
      typename Flatten<S>::rawBases,
      bindTypes>::type;
  using type = typename ScopesIn<
      Flatten<S>::hasScopes,
      typename LowerAll<
          hasTemplateOverrides,
          typename SubstituteAll<lowered, overrides>::type,
          bindTypes>::type,
      chain>::type;
  using bases = typename ScopesIn<Flatten<S>::hasScopes, lowered, chain>::type;
};

template <class L>
struct SeedNodes;
template <class... T>
struct SeedNodes<List<T...>> {
  using type = List<SeedNode<T>...>;
};
// The node serving K in the innermost of Ancestors that binds it; void when
// none does (the enclosing plan then reports K unbound).
struct NoOrigin {
  using type = void;
};
template <class A, class K>
struct OriginIn {
  static constexpr std::uint32_t at =
      detail::findKey<Keys<A>::N, K>(Keys<A>::table.e);
  static constexpr bool found = at != kNone;
  using type = typename NodeAt<NodesOf<A>, found ? at : 0>::type;
};
template <class K, class Ancestors>
struct OriginOfKey;
template <class K>
struct OriginOfKey<K, List<>> : NoOrigin {};
template <class K, class A, class... Rest>
struct OriginOfKey<K, List<A, Rest...>> {
  using inner = OriginOfKey<K, List<Rest...>>;
  using type = std::conditional_t<
      !std::is_void_v<typename inner::type> || !OriginIn<A, K>::found,
      typename inner::type,
      typename OriginIn<A, K>::type>;
};
template <class L, class Ancestors>
struct ParentRefs;
template <class... K, class Ancestors>
struct ParentRefs<List<K...>, Ancestors> {
  using type = List<ParentRef<K, typename OriginOfKey<K, Ancestors>::type>...>;
};

template <class S, class Ancestors, ScopeKind Kind>
struct ModuleNodes<ScopeOwn<S, Ancestors, Kind>> {
  using seeds = typename SeedNodes<typename Flatten<S>::instances>::type;
  using type =
      typename Concat<typename ScopeNodes<S, Ancestors>::type, seeds>::type;
  using bases =
      typename Concat<typename ScopeNodes<S, Ancestors>::bases, seeds>::type;
};

template <class R>
constexpr std::uint64_t requestTypeHash() {
  return hash_v<R>;
}

// The requests of a scope's own nodes that none of them serves, unique by
// request type (the parent node's edges) and by key (the ParentRefs). Unique
// runs are found by a stable sort on the hash, so the cost stays O(R log R).
template <std::size_t R>
struct ParentPicks {
  std::uint32_t request[R + 1]{};
  std::uint32_t requests = 0;
  std::uint32_t key[R + 1]{};
  std::uint32_t keys = 0;
};
template <std::size_t R>
consteval void
firstOfEachHash(const std::uint64_t* hash, const bool* wanted, bool* keep) {
  KeyEntry entries[R + 1]{};
  std::size_t n = 0;
  for (std::size_t i = 0; i < R; ++i) {
    if (wanted[i]) {
      entries[n++] = KeyEntry{hash[i], static_cast<std::uint32_t>(i), {}};
    }
  }
  detail::sortEntries<R>(entries);
  // sortEntries sorts all R slots; unused slots have hash 0 and come first.
  for (std::size_t i = 0; i < R; ++i) {
    const KeyEntry& e = entries[i];
    if (wanted[e.node] &&
        (i == 0 || entries[i - 1].hash != e.hash ||
         !wanted[entries[i - 1].node])) {
      keep[e.node] = true;
    }
  }
}
template <class Own, class... R>
consteval ParentPicks<sizeof...(R)> parentPicks(List<R...>) {
  constexpr std::size_t N = sizeof...(R);
  ParentPicks<N> p{};
  if constexpr (N > 0) {
    const std::uint32_t ids[N] = {detail::requestId<Own, R>()...};
    const std::uint64_t types[N] = {detail::requestTypeHash<R>()...};
    const std::uint64_t keys[N] = {detail::requestKeyHash<R>()...};
    bool unresolved[N]{};
    for (std::size_t i = 0; i < N; ++i) {
      unresolved[i] = ids[i] == kNone;
    }
    bool keepRequest[N]{};
    bool keepKey[N]{};
    detail::firstOfEachHash<N>(types, unresolved, keepRequest);
    detail::firstOfEachHash<N>(keys, unresolved, keepKey);
    for (std::uint32_t i = 0; i < N; ++i) {
      if (keepRequest[i]) {
        p.request[p.requests++] = i;
      }
      if (keepKey[i]) {
        p.key[p.keys++] = i;
      }
    }
  }
  return p;
}

template <class Nodes>
struct EdgesOfAll;
template <class... Node>
struct EdgesOfAll<List<Node...>> {
  using type = typename Concat<typename NodeInfo<Node>::edges...>::type;
};

template <class Own>
struct ParentReadsOf {
  using all = typename EdgesOfAll<NodesOf<Own>>::type;
  static constexpr auto picks = detail::parentPicks<Own>(all{});

  template <class L>
  struct Picked;
  template <class... R>
  struct Picked<List<R...>> {
    template <std::size_t... I>
    static List<__type_pack_element<picks.request[I], R...>...> requests(
        std::index_sequence<I...>);
    template <std::size_t... I>
    static List<
        typename RequestTraits<__type_pack_element<picks.key[I], R...>>::key...>
        keys(std::index_sequence<I...>);
  };
  using requests = decltype(Picked<all>::requests(
      std::make_index_sequence<picks.requests>{}));
  using keys =
      decltype(Picked<all>::keys(std::make_index_sequence<picks.keys>{}));
};

template <class S, class Ancestors, ScopeKind Kind>
struct ModuleNodes<ScopeModule<S, Ancestors, Kind>> {
  using Own = ScopeOwn<S, Ancestors, Kind>;
  using parents =
      typename ParentRefs<typename ParentReadsOf<Own>::keys, Ancestors>::type;
  using type = typename Concat<NodesOf<Own>, parents>::type;
  using bases = typename Concat<BaseNodesOf<Own>, parents>::type;
};

// An enclosing module's overrides of keys S binds: checked in S's plan, which
// sees S's bindings (the enclosing plans do not).
template <class S, class Ov>
struct OverrideOfScopeKey {
  using type = std::conditional_t<
      detail::findKey<Keys<S>::N, typename OverrideParts<Ov>::key>(
          Keys<S>::table.e) != kNone,
      List<Ov>,
      List<>>;
};
template <class S, class L>
struct OverridesOfScopeKeys;
template <class S, class... Ov>
struct OverridesOfScopeKeys<S, List<Ov...>> {
  using type =
      typename Concat<List<>, typename OverrideOfScopeKey<S, Ov>::type...>::
          type;
};

// The templates enclosing modules' overrides put in place of S's keys.
template <class S, class Ancestors>
struct ScopeTemplateOverrides;
template <class S, class... A>
struct ScopeTemplateOverrides<S, List<A...>> {
  using type = typename Concat<
      List<>,
      typename DeclaredTemplates<
          typename TemplateOverrides<typename OverridesOfScopeKeys<
              S,
              typename Flatten<A>::overrides>::type>::type,
          A,
          true>::type...>::type;
};
// What a scope's plan checks of the type adapter: S's own entries and
// overrides, against the policies S sees.
template <class S, class Ancestors>
struct ScopeAdapter {
  using bindTypeEntries = typename Flatten<S>::bindTypeEntries;
  using policyOverrides = typename Flatten<S>::policyOverrides;
  using bindTypes = typename ScopeBindTypes<S, Ancestors>::type;
  using policyBaseKeys = typename Concat<
      typename BindTypeKeys<bindTypes>::type,
      typename Flatten<S>::scopePolicyKeys>::type;
  using templates = typename Concat<
      typename Flatten<S>::templates,
      typename ScopeTemplateOverrides<S, Ancestors>::type>::type;
  using scopeTemplates = typename Flatten<S>::scopeTemplates;
};

template <class S, class Ancestors, ScopeKind Kind>
struct Flatten<ScopeModule<S, Ancestors, Kind>> : ScopeAdapter<S, Ancestors> {
  using nodes = typename ScopeNodes<S, Ancestors>::type;
  using bases = typename ScopeNodes<S, Ancestors>::bases;
  using overrides = typename Concat<
      typename OverridesOfScopeKeys<S, typename OverridesOf<Ancestors>::type>::
          type,
      typename Flatten<S>::overrides>::type;
  using instances = typename Flatten<S>::instances;
  using maySkip = typename Flatten<S>::maySkip;
  // An enclosing module's policies cover the scope's edges too.
  using policies = typename Concat<
      typename PoliciesOf<Ancestors>::type,
      typename Flatten<S>::policies>::type;
  using roots = List<>;
  static constexpr bool forTesting = false;
  // A sync scope is entered by a plain loop: the SyncOnly checks apply.
  static constexpr bool syncOnly = (Kind == ScopeKind::Sync);
  static constexpr bool hasScopes = Flatten<S>::hasScopes;
  static constexpr bool hasSelects = Flatten<S>::hasSelects;
  using badEntry = typename Flatten<S>::badEntry;
  using badEntryModule = typename Flatten<S>::badEntryModule;
  using units = typename Flatten<S>::units;
  static constexpr bool hasUnits = Flatten<S>::hasUnits;
};

template <class M>
struct IsScopeModule : std::false_type {};
template <class S, class Ancestors, ScopeKind Kind>
struct IsScopeModule<ScopeModule<S, Ancestors, Kind>> : std::true_type {
  using scope = S;
  using ancestors = Ancestors;
};

// Nodes that are not bindings: no requests, nothing to recompute.
struct LeafNodeInfo {
  using requests = List<>;
  using edges = List<>;
  static constexpr Placement placement = Placement::Strand;
  static constexpr bool isExecutor = false;
  using onKey = void;
  static constexpr RecipeError recipeError = RecipeError::None;
  static constexpr ModError modError = ModError::None;
  static constexpr bool isInline = false;
  static constexpr bool asyncBuild = false;
  static constexpr bool asyncTeardown = false;
  static constexpr bool usesBackground = false;
  static constexpr bool hasCleanup = false;
  static constexpr bool isTransient = false;
  static constexpr bool isFactory = false;
};
template <class T>
struct NodeInfo<SeedNode<T>> : LeafNodeInfo {
  using key = T;
  static constexpr bool isInline = true;
};
template <class K, class Origin>
struct NodeInfo<ParentRef<K, Origin>> : LeafNodeInfo {
  using key = K;
  static constexpr bool isTransient = NodeKey<Origin>::isTransient;
  static constexpr bool valueProducible = detail::nodeValueProducible<Origin>();
};
template <class K, class T>
struct IsAbsentEntry<ParentRef<K, Absent<T>>> : std::true_type {};
template <class K>
struct NodeInfo<ImportNode<K>> : LeafNodeInfo {
  using key = K;
};
template <class Node>
struct IsImportNode : std::false_type {};
template <class K>
struct IsImportNode<ImportNode<K>> : std::true_type {};

template <class Mod>
struct NeedsOf {
  using type = List<>;
};
template <class... Ks>
struct NeedsOf<Needs<Ks...>> {
  using type = List<Ks...>;
};
template <class Mod>
struct IsNeedsMod : std::false_type {};
template <class... Ks>
struct IsNeedsMod<Needs<Ks...>> : std::true_type {};

template <class E>
struct ExportParts;
template <class K, class Impl, class... Mods>
struct ExportParts<Export<K, Impl, Mods...>> {
  using key = K;
  using impl = Impl;
  using needs = typename Concat<List<>, typename NeedsOf<Mods>::type...>::type;
  static constexpr bool async = (false || ... || std::is_same_v<Mods, Async>);
  static constexpr bool modsOk =
      (true && ... &&
       (IsNeedsMod<Mods>::value || std::is_same_v<Mods, Async>)) &&
      (0 + ... + int{IsNeedsMod<Mods>::value}) <= 1 &&
      (0 + ... + int{std::is_same_v<Mods, Async>}) <= 1;
};

// How a composing module's export node requests one of the export's needs.
template <class K>
struct NeedRequest {
  using type = K&;
};
template <class T, FixedString Name>
struct NeedRequest<Named<T, Name>> {
  using type = Named<T&, Name>;
};
template <class L>
struct NeedRequests;
template <class... K>
struct NeedRequests<List<K...>> {
  using type = List<typename NeedRequest<K>::type...>;
};
// A unit's export, seen from a module that composes the unit: built by the
// unit, so the composing plan knows only its key, impl and needs. The needs
// are its edges, which is what finds cycles across units.
template <class U, class E>
struct NodeInfo<UnitExportNode<U, E>> : LeafNodeInfo {
  using key = typename E::key;
  using requests = typename NeedRequests<typename ExportParts<E>::needs>::type;
  using edges = requests;
};

template <class S, ScopeKind Kind, class Ancestors>
struct NodeInfo<ScopeEntry<S, Kind, Ancestors>> : LeafNodeInfo {
  using key = ScopeFactoryKey<S, Kind>;
  using requests =
      typename ParentReadsOf<ScopeOwn<S, Ancestors, Kind>>::requests;
  using edges = requests;
  // An async scope factory waits for its live scopes in teardown.
  static constexpr bool asyncTeardown = Kind == ScopeKind::Async;
  static constexpr bool hasCleanup = Kind == ScopeKind::Async;
};

template <class Node>
struct ScopeModuleOf {
  using type = void;
};
template <class S, ScopeKind Kind, class Ancestors>
struct ScopeModuleOf<ScopeEntry<S, Kind, Ancestors>> {
  using type = ScopeModule<S, Ancestors, Kind>;
};

// A request of a selector key outside its di::Select: only the Select's own
// node reads it (as its first request).
template <class K>
struct IsSelectorKey : std::false_type {};
template <class I>
struct IsSelectorKey<SelectorOf<I>> : std::true_type {};
template <class Node>
constexpr bool isSelectKeyNode() {
  if constexpr (requires { NodeInfo<Node>::recipe::kAlternatives; }) {
    return true;
  } else {
    return false;
  }
}
template <class Node, class... R>
consteval std::uint32_t firstSelectorRequestOf(List<R...>) {
  const bool selector[] = {
      IsSelectorKey<typename RequestTraits<R>::key>::value..., false};
  for (std::uint32_t k = isSelectKeyNode<Node>() ? 1 : 0; k < sizeof...(R);
       ++k) {
    if (selector[k]) {
      return k;
    }
  }
  return kNone;
}
template <class Node>
consteval std::uint32_t selectorRequestOf() {
  if constexpr (requires { typename NodeInfo<Node>::edges; }) {
    return detail::firstSelectorRequestOf<Node>(
        typename NodeInfo<Node>::edges{});
  } else {
    return kNone;
  }
}
struct SelectorRequest {
  std::uint32_t node = kNone;
  std::uint32_t request = kNone;
};
template <class... Node>
consteval SelectorRequest firstSelectorRequest(List<Node...>) {
  const std::uint32_t found[] = {selectorRequestOf<Node>()..., kNone};
  for (std::uint32_t n = 0; n < sizeof...(Node); ++n) {
    if (found[n] != kNone) {
      return {n, found[n]};
    }
  }
  return {};
}

// ---- di::Select guards -----------------------------------------------------
//
// A node needed only by alternatives of one di::Select is built only when one
// of them is chosen. One pass over the finished graph, consumers first, gives
// every node its guard: live, or (selector, alternatives). A node needed
// under two different selectors, or by more than 64 alternatives, is live
// (conservative: built, never read through a skipped path). A guarded node
// gets an implicit edge on its selector, so the choice exists when it builds.

enum class GuardState : std::uint8_t { Unset, Live, Guarded };
template <std::size_t N>
struct Guards {
  GuardState state[N + 1]{};
  // The selector node, the Select node whose alternatives need the node, and
  // those alternatives as a bitmask.
  std::uint32_t selector[N + 1]{};
  std::uint32_t select[N + 1]{};
  std::uint64_t mask[N + 1]{};
  std::uint32_t guarded = 0;
  constexpr bool isGuarded(std::size_t n) const {
    return state[n] == GuardState::Guarded;
  }
};

struct AltInfo {
  std::uint32_t count = 0;
  const std::size_t* begin = nullptr;
};
template <class Node>
consteval AltInfo altInfoOf() {
  if constexpr (requires { NodeInfo<Node>::recipe::kAlternatives; }) {
    using R = typename NodeInfo<Node>::recipe;
    return {static_cast<std::uint32_t>(R::begin.size() - 1), R::begin.data()};
  } else {
    return {};
  }
}
template <class Node>
constexpr bool nodeGuardable() {
  return !NodeKey<Node>::inert && !IsInstanceNode<Node>::value &&
      !IsSeedNode<Node>::value && !IsParentRefNode<Node>::value &&
      !forwardsKey<Node>() && !IsAbsentEntry<Node>::value;
}
constexpr std::uint64_t fullMask(std::uint32_t alternatives) {
  return alternatives >= 64 ? ~std::uint64_t{0}
                            : (std::uint64_t{1} << alternatives) - 1;
}
template <std::size_t N>
consteval void mergeGuard(
    Guards<N>& g,
    std::uint32_t into,
    GuardState state,
    std::uint32_t selector,
    std::uint32_t select,
    std::uint64_t mask) {
  if (g.state[into] == GuardState::Live) {
    return;
  }
  if (state == GuardState::Live) {
    g.state[into] = GuardState::Live;
  } else if (g.state[into] == GuardState::Unset) {
    g.state[into] = state;
    g.selector[into] = selector;
    g.select[into] = select;
    g.mask[into] = mask;
  } else if (g.select[into] == select) {
    g.mask[into] |= mask;
  } else {
    g.state[into] = GuardState::Live;
  }
}
template <class M, std::size_t E, class... Node>
consteval Guards<sizeof...(Node)> computeGuards(
    List<Node...>,
    const Plan<sizeof...(Node), E>& p) {
  constexpr std::size_t N = sizeof...(Node);
  Guards<N> g{};
  if (p.firstError != ErrorKind::None) {
    return g;
  }
  const std::uint32_t counts[N + 1] = {requestCount<Node>()..., 0};
  const std::uint32_t* const ids[N + 1] = {depPtr<M, Node>()..., nullptr};
  const AltInfo alts[N + 1] = {altInfoOf<Node>()..., AltInfo{}};
  const bool guardable[N + 1] = {nodeGuardable<Node>()..., false};
  for (std::size_t i = N; i-- > 0;) {
    const std::uint32_t c = p.order[i];
    // Every consumer of c is done: settle its guard before handing it on.
    if (!guardable[c] || g.state[c] == GuardState::Unset) {
      g.state[c] = GuardState::Live;
    } else if (
        g.state[c] == GuardState::Guarded &&
        g.mask[c] == fullMask(alts[g.select[c]].count)) {
      const std::uint32_t s = g.select[c];
      g.state[c] = g.state[s];
      g.selector[c] = g.selector[s];
      g.select[c] = g.select[s];
      g.mask[c] = g.mask[s];
    }
    for (std::uint32_t k = 0; k < counts[c]; ++k) {
      const std::uint32_t d = ids[c][k];
      if (d == kNone || d == kBackground) {
        continue;
      }
      // A Select node's requests past its alternatives' (an On<E> edge) are
      // its own.
      if (alts[c].count > 0 && k > 0 && k < alts[c].begin[alts[c].count]) {
        std::uint32_t a = 0;
        while (a + 1 < alts[c].count && k >= alts[c].begin[a + 1]) {
          ++a;
        }
        if (a >= 64) {
          mergeGuard(g, d, GuardState::Live, 0, 0, 0);
        } else {
          mergeGuard(
              g, d, GuardState::Guarded, ids[c][0], c, std::uint64_t{1} << a);
        }
      } else {
        mergeGuard(g, d, g.state[c], g.selector[c], g.select[c], g.mask[c]);
      }
    }
  }
  for (std::size_t n = 0; n < N; ++n) {
    g.guarded += g.isGuarded(n) ? 1 : 0;
  }
  return g;
}
// The plan with one more edge per guarded node, on its selector.
template <std::size_t N, std::size_t E, std::size_t E0>
consteval Plan<N, E> withGuardEdges(
    const Plan<N, E0>& base,
    const Guards<N>& g) {
  Plan<N, E> p{};
  p.firstError = base.firstError;
  p.errorNode = base.errorNode;
  p.errorRequest = base.errorRequest;
  p.cycleLen = base.cycleLen;
  for (std::size_t n = 0; n <= N; ++n) {
    p.cycle[n] = base.cycle[n];
    p.order[n] = base.order[n];
  }
  std::uint32_t e = 0;
  for (std::size_t n = 0; n < N; ++n) {
    p.depBegin[n] = e;
    for (auto b = base.depBegin[n]; b < base.depBegin[n + 1]; ++b) {
      p.deps[e++] = base.deps[b];
    }
    if (g.isGuarded(n)) {
      p.deps[e++] = g.selector[n];
    }
  }
  p.depBegin[N] = e;
  if (p.firstError == ErrorKind::None && detail::topologicalOrder(p) < N) {
    throw "di: internal error: a guard edge made a cycle";
  }
  return p;
}
template <class M, bool HasSelects = Flatten<M>::hasSelects>
struct GuardedPlan {
  using nodes = ResolvedNodesOf<M>;
  static constexpr std::size_t N = detail::size(nodes{});
  static constexpr std::size_t baseEdges = detail::edgeCount(nodes{});
  static constexpr Guards<N> guards{};
  static constexpr std::size_t E = baseEdges;
  static constexpr Plan<N, E> value = detail::analyze<M, E>(nodes{});
};
template <class M>
struct GuardedPlan<M, true> {
  using nodes = ResolvedNodesOf<M>;
  static constexpr std::size_t N = detail::size(nodes{});
  static constexpr std::size_t baseEdges = detail::edgeCount(nodes{});
  static constexpr Plan<N, baseEdges> base =
      detail::analyze<M, baseEdges>(nodes{});
  static constexpr Guards<N> guards = detail::computeGuards<M>(nodes{}, base);
  static constexpr std::size_t E = baseEdges + guards.guarded;
  static constexpr Plan<N, E> value =
      detail::withGuardEdges<N, E>(base, guards);
};

// ---- di::Policies ----------------------------------------------------------

template <class Node>
struct PolicyImplName {
  static consteval std::string_view get() {
    return detail::nodeKeyName<Node>();
  }
};
template <class K, class Impl, class... Mods>
struct PolicyImplName<Bind<K, Impl, Mods...>> {
  static consteval std::string_view get() {
    if constexpr (isSelectorBinding<Bind<K, Impl, Mods...>>) {
      return DisplayName<K>::get();
    } else {
      return typeName<Impl>();
    }
  }
};
// Another key of an object: the impl that serves it.
template <class Original, class Owner>
struct PolicyImplName<AliasNode<Original, Owner>> {
  static consteval std::string_view get() {
    if constexpr (IsProjectEntry<Original>::value) {
      return typeName<typename OwnerTraits<Original>::impl>();
    } else {
      return PolicyImplName<Owner>::get();
    }
  }
};
template <class Node>
constexpr bool servedByOwner() {
  using Original = typename OriginalOf<Node>::type;
  return !std::is_same_v<Original, Node> && !IsProjectEntry<Original>::value;
}
template <class U, class E>
struct PolicyImplName<UnitExportNode<U, E>> {
  static consteval std::string_view get() {
    return typeName<typename E::impl>();
  }
};
template <class K, class Origin>
struct PolicyImplName<ParentRef<K, Origin>> {
  static consteval std::string_view get() {
    if constexpr (std::is_void_v<Origin>) {
      return typeName<K>();
    } else {
      return PolicyImplName<Origin>::get();
    }
  }
};
// A request as written: clang's `IDb &` without the space.
template <class R>
struct RequestSpelling {
  static constexpr std::string_view raw = typeName<R>();
  static consteval bool dropped(std::size_t i) {
    return raw[i] == ' ' && i + 1 < raw.size() &&
        (raw[i + 1] == '&' || raw[i + 1] == '*');
  }
  static constexpr std::size_t size = [] {
    std::size_t n = 0;
    for (std::size_t i = 0; i < raw.size(); ++i) {
      n += dropped(i) ? 0 : 1;
    }
    return n;
  }();
  static consteval Text<size> render() {
    Text<size> t;
    std::size_t at = 0;
    for (std::size_t i = 0; i < raw.size(); ++i) {
      if (!dropped(i)) {
        t.data[at++] = raw[i];
      }
    }
    return t;
  }
  static constexpr Text<size> text = render();
};
template <class... R>
consteval auto requestTypeNames(List<R...>) {
  struct {
    std::string_view v[sizeof...(R) + 1];
  } r{{RequestSpelling<R>::text.view()..., {}}};
  return r;
}
template <class Node>
inline constexpr auto requestTypeNamesOf =
    detail::requestTypeNames(typename NodeInfo<Node>::edges{});
template <class Node>
consteval const std::string_view* requestTypeNamePtr() {
  return requestTypeNamesOf<Node>.v;
}
template <class Node>
consteval const std::string_view* alternativeNamePtr() {
  if constexpr (requires { NodeInfo<Node>::recipe::kAlternatives; }) {
    return NodeInfo<Node>::recipe::names.data();
  } else {
    return nullptr;
  }
}
template <class Node>
constexpr bool isScopeEntryNode() {
  return !std::is_void_v<typename ScopeModuleOf<Node>::type>;
}
constexpr bool policyShape(Shape s, EdgeShape& out) {
  switch (s) {
    case Shape::Ref:
      out = EdgeShape::Ref;
      return true;
    case Shape::ConstRef:
      out = EdgeShape::ConstRef;
      return true;
    case Shape::Ptr:
      out = EdgeShape::Ptr;
      return true;
    case Shape::KeepAlive:
      out = EdgeShape::KeepAlive;
      return true;
    case Shape::Shared:
      out = EdgeShape::Shared;
      return true;
    case Shape::Weak:
      out = EdgeShape::Weak;
      return true;
    case Shape::NotNullShared:
      out = EdgeShape::NotNullShared;
      return true;
    case Shape::Optional:
      out = EdgeShape::Optional;
      return true;
    case Shape::Provider:
      out = EdgeShape::Provider;
      return true;
    case Shape::Lazy:
      out = EdgeShape::Lazy;
      return true;
    case Shape::Unique:
      out = EdgeShape::Unique;
      return true;
    case Shape::Value:
      out = EdgeShape::Value;
      return true;
    case Shape::Background:
    case Shape::Owner:
      return false;
  }
  return false;
}

// Every node's names and request tables, built once per module.
template <std::size_t N>
struct PolicyTables {
  std::uint32_t counts[N + 1]{};
  const std::uint32_t* ids[N + 1]{};
  const Shape* shapes[N + 1]{};
  std::string_view keys[N + 1]{};
  std::string_view impls[N + 1]{};
  const std::string_view* requests[N + 1]{};
  AltInfo alts[N + 1]{};
  const std::string_view* altNames[N + 1]{};
  bool scopeEntry[N + 1]{};
  // The node whose object serves n: its owner for another key of an object.
  std::uint32_t serving[N + 1]{};
};
template <class M, class... Node>
consteval PolicyTables<sizeof...(Node)> makePolicyTables(List<Node...>) {
  constexpr std::size_t N = sizeof...(Node);
  PolicyTables<N> t{
      {requestCount<Node>()..., 0},
      {depPtr<M, Node>()..., nullptr},
      {depShapes<M, Node>()..., nullptr},
      {nodeKeyName<Node>()..., {}},
      {PolicyImplName<Node>::get()..., {}},
      {requestTypeNamePtr<Node>()..., nullptr},
      {altInfoOf<Node>()..., AltInfo{}},
      {alternativeNamePtr<Node>()..., nullptr},
      {isScopeEntryNode<Node>()..., false}};
  const bool byOwner[N + 1] = {servedByOwner<Node>()..., false};
  for (std::uint32_t n = 0; n < N; ++n) {
    t.serving[n] = byOwner[n] ? detail::ownerOf<M>(n) : n;
  }
  return t;
}
template <class M>
struct PolicyTablesFor {
  static constexpr auto table =
      detail::makePolicyTables<M>(ResolvedNodesOf<M>{});
};

// Request k of node n as a policy sees it, with the dependency served by
// alternative `alt` of a di::Select (kNone otherwise); false for requests
// that are not edges (Background, an alias's owner, unresolved), and for a
// scope node's parent reads, which the scope's own plan checks with their real
// requester.
template <std::size_t N>
consteval bool policyEdgeAt(
    const PolicyTables<N>& t,
    std::uint32_t n,
    std::uint32_t k,
    std::uint32_t alt,
    PolicyEdge& e) {
  const std::uint32_t d = t.ids[n][k];
  if (t.scopeEntry[n] || d == kNone || d == kBackground) {
    return false;
  }
  EdgeShape shape{};
  if (!detail::policyShape(t.shapes[n][k], shape)) {
    return false;
  }
  std::string_view consumer = t.impls[n];
  const AltInfo& own = t.alts[n];
  if (own.count > 0 && k == 0) {
    shape = EdgeShape::Selector;
  } else if (own.count > 0 && k < own.begin[own.count]) {
    std::uint32_t a = 0;
    while (a + 1 < own.count && k >= own.begin[a + 1]) {
      ++a;
    }
    consumer = t.altNames[n][a];
  }
  const std::string_view dependency =
      alt == kNone ? t.impls[d] : t.altNames[t.serving[d]][alt];
  e = PolicyEdge{
      t.keys[n], consumer, t.keys[d], dependency, t.requests[n][k], shape};
  return true;
}

struct PolicyCheck {
  std::uint32_t node = kNone;
  std::uint32_t request = kNone;
  // The serving di::Select alternative the violating edge reaches, or kNone.
  std::uint32_t alternative = kNone;
  std::uint32_t policy = kNone;
};
// Nodes [begin, end): one constant evaluation per chunk keeps a large module's
// check under the constexpr step limit (R5).
template <std::size_t N, class... P>
consteval PolicyCheck checkPolicies(
    const PolicyTables<N>& t,
    List<P...>,
    std::uint32_t begin,
    std::uint32_t end) {
  for (std::uint32_t n = begin; n < end; ++n) {
    for (std::uint32_t k = 0; k < t.counts[n]; ++k) {
      // A dependency a di::Select serves is checked once per alternative.
      const std::uint32_t d = t.ids[n][k];
      const std::uint32_t alternatives = d < N ? t.alts[t.serving[d]].count : 0;
      for (std::uint32_t v = 0; v < (alternatives > 0 ? alternatives : 1);
           ++v) {
        const std::uint32_t alt = alternatives > 0 ? v : kNone;
        PolicyEdge e{};
        if (!detail::policyEdgeAt(t, n, k, alt, e)) {
          break;
        }
        const bool allowed[] = {P::allows(e)..., true};
        for (std::uint32_t p = 0; p < sizeof...(P); ++p) {
          if (!allowed[p]) {
            return {n, k, alt, p};
          }
        }
      }
    }
  }
  return {};
}
template <class... P>
consteval std::size_t firstBadPolicy(List<P...>) {
  const bool ok[] = {EdgePolicy<P>..., false};
  std::size_t i = 0;
  while (i < sizeof...(P) && ok[i]) {
    ++i;
  }
  return i;
}
inline constexpr std::uint32_t kPolicyChunk = 512;
template <class M, std::uint32_t C>
struct PolicyChunkFor {
  static constexpr std::uint32_t N = detail::size(ResolvedNodesOf<M>{});
  static constexpr PolicyCheck value = detail::checkPolicies(
      PolicyTablesFor<M>::table,
      typename Flatten<M>::policies{},
      C* kPolicyChunk,
      (C + 1) * kPolicyChunk < N ? (C + 1) * kPolicyChunk : N);
};
template <class M, std::uint32_t... C>
consteval PolicyCheck firstViolation(
    std::integer_sequence<std::uint32_t, C...>) {
  const PolicyCheck chunks[] = {PolicyChunkFor<M, C>::value..., PolicyCheck{}};
  for (const PolicyCheck& c : chunks) {
    if (c.node != kNone) {
      return c;
    }
  }
  return {};
}
// Only modules with policies pay for the check.
template <class M, bool Check>
struct PolicyCheckFor {
  static constexpr PolicyCheck value{};
};
template <class M>
struct PolicyCheckFor<M, true> {
  static constexpr PolicyCheck value = detail::firstViolation<M>(
      std::make_integer_sequence<
          std::uint32_t,
          (detail::size(ResolvedNodesOf<M>{}) + kPolicyChunk - 1) /
              kPolicyChunk>{});
};

// di::MaySkip claims against the guards (owner TU).
struct MaySkipCheck {
  ErrorKind kind = ErrorKind::None;
  std::uint32_t node = kNone;
  // Index into Flatten<M>::maySkip.
  std::uint32_t key = kNone;
};
// The module's own di::MaySkip entries: an inherited declaration can turn
// false under a composing module's override, and only its owner can fix it.
template <class M>
struct OwnMaySkip {
  using type = typename Own<M>::maySkip;
};
template <class S, class Ancestors, ScopeKind Kind>
struct OwnMaySkip<ScopeModule<S, Ancestors, Kind>> {
  using type = typename Own<S>::maySkip;
};
template <class M, std::size_t N, class... K>
consteval MaySkipCheck
checkMaySkip(List<K...>, const Guards<N>& g, const Exposure<N>& x) {
  const std::uint32_t listed[] = {
      detail::findKey<Keys<M>::N, K>(Keys<M>::table.e)..., kNone};
  const bool own[] = {
      Contains<K, typename OwnMaySkip<M>::type>::value..., false};
  bool declared[N + 1]{};
  for (std::uint32_t k = 0; k < sizeof...(K); ++k) {
    if (listed[k] == kNone) {
      return {ErrorKind::MaySkipUnbound, kNone, k};
    }
    if (!g.isGuarded(listed[k]) && own[k] && !Flatten<M>::forTesting) {
      return {ErrorKind::MaySkipNeverSkipped, listed[k], k};
    }
    declared[listed[k]] = true;
  }
  if (!Flatten<M>::forTesting) {
    for (std::uint32_t n = 0; n < N; ++n) {
      if (g.isGuarded(n) && x.exported[n] && !declared[n]) {
        return {ErrorKind::MaySkipUndeclared, n, kNone};
      }
    }
  }
  return {};
}

template <class M>
struct PlanFor;
template <class Node>
constexpr bool nodeScopeOk() {
  using Scoped = typename ScopeModuleOf<Node>::type;
  if constexpr (std::is_void_v<Scoped>) {
    return true;
  } else {
    return PlanFor<Scoped>::firstError == ErrorKind::None;
  }
}
template <class... Node>
consteval std::uint32_t firstFailingScope(List<Node...>) {
  const bool ok[] = {nodeScopeOk<Node>()..., false};
  std::uint32_t i = 0;
  while (ok[i]) {
    ++i;
  }
  return i == sizeof...(Node) ? kNone : i;
}

// A key the scope binds that an enclosing module binds too.
struct Shadow {
  std::uint32_t node = kNone;
  std::uint32_t ancestor = kNone;
};
template <class Own, class... A>
consteval Shadow shadowOf(List<A...>) {
  constexpr std::size_t N = Keys<Own>::N;
  const KeyEntry* const outer[sizeof...(A) + 1] = {
      Keys<A>::table.e..., nullptr};
  const std::size_t outerN[sizeof...(A) + 1] = {Keys<A>::N..., 0};
  for (std::size_t i = 0; i < N; ++i) {
    const KeyEntry& e = Keys<Own>::table.e[i];
    if (e.hash == 0) {
      continue;
    }
    for (std::uint32_t a = 0; a < sizeof...(A); ++a) {
      std::size_t lo = 0;
      std::size_t hi = outerN[a];
      while (lo < hi) {
        const std::size_t mid = (lo + hi) / 2;
        if (outer[a][mid].hash < e.hash) {
          lo = mid + 1;
        } else {
          hi = mid;
        }
      }
      if (lo < outerN[a] && outer[a][lo].hash == e.hash &&
          outer[a][lo].name == e.name) {
        return {e.node, a};
      }
    }
  }
  return {};
}
template <class M>
struct ShadowFor {
  static constexpr Shadow value{};
};
template <class S, class Ancestors, ScopeKind Kind>
struct ShadowFor<ScopeModule<S, Ancestors, Kind>> {
  static constexpr Shadow value =
      detail::shadowOf<ScopeOwn<S, Ancestors, Kind>>(Ancestors{});
};

// An enclosing module's override must keep the kind of the scoped binding it
// replaces: `di::Entered<S>` reads S's keys by the kind S's own key table
// records, which does not see enclosing overrides.
template <class Node>
consteval std::uint8_t nodeKindBits() {
  return (NodeKey<Node>::isTransient ? 1 : 0) |
      (NodeKey<Node>::isInline ? 2 : 0) | (IsAbsentEntry<Node>::value ? 4 : 0);
}
template <class... Own, class... Overridden>
consteval std::uint32_t firstKindChange(List<Own...>, List<Overridden...>) {
  const std::uint8_t own[] = {nodeKindBits<Own>()..., 0};
  const std::uint8_t overridden[] = {nodeKindBits<Overridden>()..., 0};
  for (std::uint32_t n = 0; n < sizeof...(Own); ++n) {
    if (own[n] != overridden[n]) {
      return n;
    }
  }
  return kNone;
}
template <class M>
struct ScopeKindChangeFor {
  static constexpr std::uint32_t node = kNone;
};
template <class S, class Ancestors, ScopeKind Kind>
struct ScopeKindChangeFor<ScopeModule<S, Ancestors, Kind>> {
  using own = typename Flatten<S>::nodes;
  using overridden = typename ScopeNodes<S, Ancestors>::type;
  static constexpr std::uint32_t node =
      detail::firstKindChange(own{}, overridden{});
};

// The scope (searched through every scope reachable from a module) whose own
// nodes bind K; empty when none does.
template <class K, class... Node>
consteval std::string_view firstScopeBinding(List<Node...>);
template <class Node, class K>
struct ScopeBinding {
  static constexpr std::string_view scope{};
};
template <class S, ScopeKind Kind, class Ancestors, class K>
struct ScopeBinding<ScopeEntry<S, Kind, Ancestors>, K> {
  using Own = ScopeOwn<S, Ancestors, Kind>;
  static consteval std::string_view find() {
    if (detail::findKey<Keys<Own>::N, K>(Keys<Own>::table.e) != kNone) {
      return typeName<S>();
    }
    return detail::firstScopeBinding<K>(NodesOf<Own>{});
  }
  static constexpr std::string_view scope = find();
};
template <class K, class... Node>
consteval std::string_view firstScopeBinding(List<Node...>) {
  const std::string_view found[] = {ScopeBinding<Node, K>::scope..., {}};
  for (const std::string_view f : found) {
    if (!f.empty()) {
      return f;
    }
  }
  return {};
}
template <class M, class K>
consteval bool scopeBindsKey() {
  return !detail::firstScopeBinding<K>(NodesOf<M>{}).empty();
}

// Indices 0..n-1 ordered by hash, stably (bottom-up merge sort: no
// recursion, O(n log n)).
template <std::size_t N>
consteval void sortByHash(const std::uint64_t* hash, std::uint32_t* order) {
  std::uint32_t tmp[N + 1]{};
  std::uint32_t* src = order;
  std::uint32_t* dst = tmp;
  for (std::size_t w = 1; w < N; w *= 2) {
    for (std::size_t lo = 0; lo < N; lo += 2 * w) {
      const std::size_t mid = lo + w < N ? lo + w : N;
      const std::size_t hi = lo + 2 * w < N ? lo + 2 * w : N;
      std::size_t i = lo;
      std::size_t j = mid;
      std::size_t k = lo;
      while (i < mid && j < hi) {
        dst[k++] = hash[src[j]] < hash[src[i]] ? src[j++] : src[i++];
      }
      while (i < mid) {
        dst[k++] = src[i++];
      }
      while (j < hi) {
        dst[k++] = src[j++];
      }
    }
    std::uint32_t* t = src;
    src = dst;
    dst = t;
  }
  if (src != order) {
    for (std::size_t i = 0; i < N; ++i) {
      order[i] = src[i];
    }
  }
}
// What a module composing units must not do with them (owner TU).
struct UnitRootCheck {
  ErrorKind kind = ErrorKind::None;
  std::uint32_t node = kNone;
  std::uint32_t request = kNone;
  // UnitDuplicateImpl: the other node binding the impl; UnitImportKind: the
  // node serving the need.
  std::uint32_t other = kNone;
};
template <class Node>
struct IsBindEntry : std::false_type {};
template <class I, class Impl, class... Mods>
struct IsBindEntry<Bind<I, Impl, Mods...>> : std::true_type {};
template <class U, class E>
constexpr std::uint64_t unitExportIdentity(UnitExportNode<U, E>*) {
  using K = typename E::key;
  return hash_v<Identity<typename E::impl, typename QualifierOf<K>::type>>;
}
template <class Node>
constexpr std::uint64_t unitIdentityHash() {
  if constexpr (IsUnitExportNode<Node>::value) {
    return detail::unitExportIdentity(static_cast<Node*>(nullptr));
  } else if constexpr (IsBindEntry<Node>::value) {
    return detail::identityHash<Node>();
  } else {
    return 0;
  }
}
// The unit serving an export node, as a key hash; 0 for other nodes.
template <class U, class E>
constexpr std::uint64_t unitOrdinalOf(UnitExportNode<U, E>*) {
  return requestTypeHash<U>();
}
template <class Node>
constexpr std::uint64_t unitOrdinal() {
  if constexpr (IsUnitExportNode<Node>::value) {
    return detail::unitOrdinalOf(static_cast<Node*>(nullptr));
  } else {
    return 0;
  }
}
template <class U, class E>
constexpr bool unitExportAsync(UnitExportNode<U, E>*) {
  return ExportParts<E>::async;
}
template <class Node>
constexpr bool exportIsAsync() {
  if constexpr (IsUnitExportNode<Node>::value) {
    return detail::unitExportAsync(static_cast<Node*>(nullptr));
  } else {
    return false;
  }
}
template <class M, class... Node>
consteval UnitRootCheck checkUnitRoot(List<Node...>) {
  constexpr std::size_t N = sizeof...(Node);
  const std::uint32_t counts[N + 1] = {requestCount<Node>()..., 0};
  const std::uint32_t* const ids[N + 1] = {depPtr<M, Node>()..., nullptr};
  const bool unitExport[N + 1] = {nodeIsUnitExport<Node>()..., false};
  const std::uint64_t identity[N + 1] = {unitIdentityHash<Node>()..., 0};
  const std::uint64_t unit[N + 1] = {unitOrdinal<Node>()..., 0};
  const bool transient[N + 1] = {nodeIsTransient<Node>()..., false};
  const bool absent[N + 1] = {IsAbsentEntry<Node>::value..., false};
  const bool inlineStorage[N + 1] = {nodeIsInline<Node>()..., false};
  const bool async[N + 1] = {exportIsAsync<Node>()..., false};
  // Gate H: nodes of one identity, ordered by it, must all live in the same
  // module (one unit, or the container itself). O(N log N).
  std::uint32_t order[N + 1]{};
  for (std::uint32_t n = 0; n < N; ++n) {
    order[n] = n;
  }
  detail::sortByHash<N>(identity, order);
  for (std::uint32_t i = 0; i < N;) {
    std::uint32_t j = i;
    while (j < N && identity[order[j]] == identity[order[i]]) {
      ++j;
    }
    if (identity[order[i]] != 0) {
      for (std::uint32_t a = i; a < j; ++a) {
        if (!unitExport[order[a]]) {
          continue;
        }
        for (std::uint32_t b = i; b < j; ++b) {
          if (unit[order[b]] != unit[order[a]]) {
            return {ErrorKind::UnitDuplicateImpl, order[a], kNone, order[b]};
          }
        }
      }
    }
    i = j;
  }
  for (std::uint32_t n = 0; n < N; ++n) {
    if (!unitExport[n]) {
      continue;
    }
    for (std::uint32_t k = 0; k < counts[n]; ++k) {
      const std::uint32_t d = ids[n][k];
      if (d < N && (transient[d] || absent[d] || inlineStorage[d])) {
        return {ErrorKind::UnitImportKind, n, k, d};
      }
    }
  }
  if (Flatten<M>::syncOnly) {
    for (std::uint32_t n = 0; n < N; ++n) {
      if (async[n]) {
        return {ErrorKind::SyncOnlyAsync, n};
      }
    }
  }
  return {};
}
template <class M, bool HasUnits = Flatten<M>::hasUnits>
struct UnitRootCheckFor {
  static constexpr UnitRootCheck value{};
};
template <class M>
struct UnitRootCheckFor<M, true> {
  static constexpr UnitRootCheck value = IsScopeModule<M>::value
      ? UnitRootCheck{ErrorKind::UnitsUnsupported}
      : detail::checkUnitRoot<M>(ResolvedNodesOf<M>{});
};

template <class M>
struct PlanFor {
  using nodes = ResolvedNodesOf<M>;
  static constexpr std::size_t N = detail::size(nodes{});
  static constexpr const Guards<N>& guards = GuardedPlan<M>::guards;
  static constexpr std::size_t E = GuardedPlan<M>::E;
  static constexpr const Plan<N, E>& value = GuardedPlan<M>::value;
  static constexpr Exposure<N> exposure = detail::expose<M>(nodes{}, value);
  static constexpr std::size_t badPolicy =
      detail::firstBadPolicy(typename Flatten<M>::policies{});
  static constexpr bool policiesValid =
      badPolicy == detail::size(typename Flatten<M>::policies{});
  static constexpr bool checksPolicies =
      policiesValid && detail::size(typename Flatten<M>::policies{}) > 0;
  static constexpr PolicyCheck policyCheck =
      PolicyCheckFor<M, checksPolicies>::value;
  static constexpr MaySkipCheck maySkip =
      detail::checkMaySkip<M>(typename Flatten<M>::maySkip{}, guards, exposure);
  static constexpr Schedule<N, E> schedule = detail::schedule(nodes{}, value);
  static constexpr BindingError bindingError =
      detail::bindingErrors(nodes{}, Flatten<M>::syncOnly, schedule);
  // The first error in precedence order: graph errors, then recipe and
  // modifier errors.
  // A dropped module entry explains any graph error it causes, so it comes
  // first.
  static constexpr bool entriesOk =
      std::is_void_v<typename Flatten<M>::badEntry>;
  static constexpr BindTypeCheck bindTypeCheck = detail::checkBindTypes<M>(
      typename Flatten<M>::bindTypeEntries{},
      typename Flatten<M>::policyOverrides{},
      typename Flatten<M>::policyBaseKeys{},
      typename Flatten<M>::templates{},
      typename Flatten<M>::bindTypes{},
      typename Flatten<M>::scopeTemplates{});
  static constexpr bool bindTypesOk = bindTypeCheck.kind == ErrorKind::None;
  static constexpr OverrideCheck overrideCheck = detail::checkOverrides<M>(
      BaseNodesOf<M>{},
      typename Flatten<M>::overrides{});
  static constexpr bool overridesOk = overrideCheck.kind == ErrorKind::None;
  static constexpr std::uint32_t kindChange = ScopeKindChangeFor<M>::node;
  static constexpr Shadow shadow = ShadowFor<M>::value;
  static constexpr std::uint32_t failingScope =
      detail::firstFailingScope(nodes{});
  static constexpr bool graphOk = value.firstError == ErrorKind::None;
  // Only modules with a di::Select can have selector keys.
  static constexpr SelectorRequest selectorRequest = Flatten<M>::hasSelects
      ? detail::firstSelectorRequest(nodes{})
      : SelectorRequest{};
  static constexpr bool bindingsOk = bindingError.kind == ErrorKind::None;
  static constexpr UnitRootCheck unitRoot = UnitRootCheckFor<M>::value;
  static constexpr ErrorKind firstError = !entriesOk ? ErrorKind::BadEntry
      : !bindTypesOk                                 ? bindTypeCheck.kind
      : !policiesValid                               ? ErrorKind::PolicyInvalid
      : !overridesOk                                 ? overrideCheck.kind
      : kindChange != kNone              ? ErrorKind::ScopeOverrideChangesKind
      : shadow.node != kNone             ? ErrorKind::ScopeShadowsParent
      : !graphOk                         ? value.firstError
      : unitRoot.kind != ErrorKind::None ? unitRoot.kind
      : selectorRequest.node != kNone    ? ErrorKind::SelectorRequested
      : !bindingsOk                      ? bindingError.kind
      : exposure.shapeError != ErrorKind::None ? exposure.shapeError
      : exposure.inlineSharedNode != kNone     ? ErrorKind::InlineShared
      : policyCheck.node != kNone              ? ErrorKind::PolicyViolation
      : maySkip.kind != ErrorKind::None        ? maySkip.kind
      : failingScope != kNone                  ? ErrorKind::InScope
                                               : ErrorKind::None;
  static constexpr std::uint32_t errorNode = !entriesOk ? kNone
      : !bindTypesOk                                    ? kNone
      : !policiesValid                                  ? kNone
      : !overridesOk                                    ? overrideCheck.node
      : kindChange != kNone                             ? kindChange
      : shadow.node != kNone                            ? shadow.node
      : !graphOk                                        ? value.errorNode
      : unitRoot.kind != ErrorKind::None                ? unitRoot.node
      : selectorRequest.node != kNone                   ? selectorRequest.node
      : !bindingsOk                                     ? bindingError.node
      : exposure.shapeError != ErrorKind::None          ? exposure.shapeNode
      : exposure.inlineSharedNode != kNone ? exposure.inlineSharedNode
      : policyCheck.node != kNone          ? policyCheck.node
      : maySkip.kind != ErrorKind::None    ? maySkip.node
                                           : failingScope;
};

// ---- Units (separately compiled modules) -----------------------------------

// A unit's own plan: M's nodes, then one ImportNode per key its exports'
// di::Needs list that M does not bind. Its Roots are its exports.
template <class M>
struct UnitModule {};

template <class L>
struct AllNeeds;
template <class... E>
struct AllNeeds<List<E...>> {
  using type = typename Concat<List<>, typename ExportParts<E>::needs...>::type;
};

template <std::size_t K>
struct ImportPicks {
  std::uint32_t at[K + 1]{};
  std::uint32_t count = 0;
};
// Each listed key M does not bind, once, in hash order.
template <class M, class... K>
consteval ImportPicks<sizeof...(K)> importPicks(List<K...>) {
  constexpr std::size_t n = sizeof...(K);
  const std::uint64_t hash[n + 1] = {requestTypeHash<K>()..., 0};
  const bool bound[n + 1] = {
      (detail::findKey<Keys<M>::N, K>(Keys<M>::table.e) != kNone)..., false};
  std::uint32_t order[n + 1]{};
  for (std::uint32_t i = 0; i < n; ++i) {
    order[i] = i;
  }
  detail::sortByHash<n>(hash, order);
  ImportPicks<n> r{};
  for (std::uint32_t i = 0; i < n; ++i) {
    const std::uint32_t k = order[i];
    const bool repeat = i > 0 && hash[order[i - 1]] == hash[k];
    if (!bound[k] && !repeat) {
      r.at[r.count++] = k;
    }
  }
  return r;
}
template <class M>
struct UnitImports {
  using all = typename AllNeeds<typename Own<M>::exports>::type;
  static constexpr auto picks = detail::importPicks<M>(all{});
  template <class L>
  struct Picked;
  template <class... K>
  struct Picked<List<K...>> {
    template <std::size_t... I>
    static List<ImportNode<__type_pack_element<picks.at[I], K...>>...> nodes(
        std::index_sequence<I...>);
  };
  using type =
      decltype(Picked<all>::nodes(std::make_index_sequence<picks.count>{}));
};

template <class L>
struct ExportKeys;
template <class... E>
struct ExportKeys<List<E...>> {
  using type = List<typename E::key...>;
};

template <class M>
struct Flatten<UnitModule<M>> : Flatten<M> {
  using nodes = typename Concat<
      typename Flatten<M>::nodes,
      typename UnitImports<M>::type>::type;
  using bases = typename Concat<
      typename Flatten<M>::bases,
      typename UnitImports<M>::type>::type;
  using roots = typename ExportKeys<typename Own<M>::exports>::type;
  static constexpr bool forTesting = false;
  using units = List<>;
  static constexpr bool hasUnits = false;
};

// Why a unit's own entries are rejected (ErrorKind::UnitEntry).
enum class UnitEntryError : std::uint8_t {
  None,
  Instance,
  Scope,
  NestedUnit,
  BadExportModifier,
  Roots,
};

struct UnitCheck {
  ErrorKind kind = ErrorKind::None;
  UnitEntryError entry = UnitEntryError::None;
  // Index into Own<M>::exports.
  std::uint32_t exportIndex = kNone;
  // Index into that export's di::Needs (NeedsBoundKey, ExportNeedsExtra).
  std::uint32_t need = kNone;
  // A node of UnitModule<M>: the requester of an unlisted key (with
  // `request`), the import an export reaches without listing it, the node
  // making the closure async, or the skippable export.
  std::uint32_t node = kNone;
  std::uint32_t request = kNone;
};

template <class Node>
struct ExportedImpl {
  using type = void;
};
template <class I, class Impl, class... Mods>
struct ExportedImpl<Bind<I, Impl, Mods...>> {
  using type = Impl;
};
template <class Key, auto Member>
struct ExportedImpl<Project<Key, Member>> {
  using type = typename OwnerTraits<Project<Key, Member>>::impl;
};
template <class M, class E>
consteval bool exportImplMatches() {
  constexpr std::uint32_t at =
      detail::findKey<Keys<M>::N, typename E::key>(Keys<M>::table.e);
  if constexpr (at == kNone) {
    return true;
  } else {
    using Node = typename NodeAt<NodesOf<M>, at>::type;
    return std::is_same_v<typename ExportedImpl<Node>::type, typename E::impl>;
  }
}
// A composing module shares an export: it must be one object, not a
// di::Transient maker or a di::Inline object without shared ownership.
template <class M, class E>
consteval bool exportIsShared() {
  constexpr std::uint32_t at =
      detail::findKey<Keys<M>::N, typename E::key>(Keys<M>::table.e);
  if constexpr (at == kNone) {
    return true;
  } else {
    using Node = typename NodeAt<NodesOf<M>, at>::type;
    return !NodeKey<Node>::isTransient && !NodeKey<Node>::isInline;
  }
}
template <class M, class... K>
consteval std::uint32_t firstBoundNeed(List<K...>) {
  const bool bound[] = {
      (detail::findKey<Keys<M>::N, K>(Keys<M>::table.e) != kNone)..., false};
  for (std::uint32_t i = 0; i < sizeof...(K); ++i) {
    if (bound[i]) {
      return i;
    }
  }
  return kNone;
}

// What a unit declares, checked before its plan exists.
template <class M, class... E>
consteval UnitCheck checkUnitDeclarations(List<E...>) {
  using F = Flatten<M>;
  if (detail::size(typename F::instances{}) > 0) {
    return {ErrorKind::UnitEntry, UnitEntryError::Instance};
  }
  if (F::hasScopes) {
    return {ErrorKind::UnitEntry, UnitEntryError::Scope};
  }
  if (F::hasUnits) {
    return {ErrorKind::UnitEntry, UnitEntryError::NestedUnit};
  }
  if (detail::size(typename F::roots{}) > 0) {
    return {ErrorKind::UnitEntry, UnitEntryError::Roots};
  }
  constexpr std::uint32_t n = sizeof...(E);
  const bool modsOk[n + 1] = {ExportParts<E>::modsOk..., true};
  const std::uint32_t node[n + 1] = {
      detail::findKey<Keys<M>::N, typename E::key>(Keys<M>::table.e)..., kNone};
  const bool implOk[n + 1] = {detail::exportImplMatches<M, E>()..., true};
  const std::uint32_t boundNeed[n + 1] = {
      detail::firstBoundNeed<M>(typename ExportParts<E>::needs{})..., kNone};
  for (std::uint32_t i = 0; i < n; ++i) {
    if (!modsOk[i]) {
      return {ErrorKind::UnitEntry, UnitEntryError::BadExportModifier, i};
    }
  }
  for (std::uint32_t i = 0; i < n; ++i) {
    if (node[i] == kNone) {
      return {ErrorKind::ExportUnbound, UnitEntryError::None, i};
    }
  }
  for (std::uint32_t i = 0; i < n; ++i) {
    if (!implOk[i]) {
      return {ErrorKind::ExportImplMismatch, UnitEntryError::None, i};
    }
  }
  const bool shared[n + 1] = {detail::exportIsShared<M, E>()..., true};
  for (std::uint32_t i = 0; i < n; ++i) {
    if (!shared[i]) {
      return {ErrorKind::ExportKind, UnitEntryError::None, i};
    }
  }
  for (std::uint32_t i = 0; i < n; ++i) {
    if (boundNeed[i] != kNone) {
      return {ErrorKind::NeedsBoundKey, UnitEntryError::None, i, boundNeed[i]};
    }
  }
  return {};
}

template <std::size_t K>
struct KeyHashes {
  std::uint64_t v[K + 1]{};
};
template <class... K>
consteval KeyHashes<sizeof...(K)> keyHashes(List<K...>) {
  return {{requestTypeHash<K>()..., 0}};
}
template <class E>
inline constexpr auto needHashesOf =
    detail::keyHashes(typename ExportParts<E>::needs{});
template <class E>
consteval const std::uint64_t* needHashes() {
  return needHashesOf<E>.v;
}
template <class... K>
consteval std::uint32_t countOf(List<K...>) {
  return sizeof...(K);
}
template <class... K>
consteval KeyHashes<sizeof...(K)> importHashesOf(List<ImportNode<K>...>) {
  return {{requestTypeHash<K>()..., 0}};
}

// The nodes reachable from `from` over the plan's dependency edges.
template <std::size_t N, std::size_t E>
consteval void
reachFrom(const Plan<N, E>& p, std::uint32_t from, bool (&seen)[N + 1]) {
  std::uint32_t queue[N + 1]{};
  std::uint32_t tail = 0;
  seen[from] = true;
  queue[tail++] = from;
  for (std::uint32_t head = 0; head < tail; ++head) {
    const std::uint32_t n = queue[head];
    for (auto e = p.depBegin[n]; e < p.depBegin[n + 1]; ++e) {
      if (!seen[p.deps[e]]) {
        seen[p.deps[e]] = true;
        queue[tail++] = p.deps[e];
      }
    }
  }
}

template <class M>
consteval std::uint32_t firstImportNode() {
  return static_cast<std::uint32_t>(detail::size(typename Flatten<M>::nodes{}));
}

// Each export against its plan: the imports its closure reaches equal its
// di::Needs, its di::Async flag says whether anything in the closure is
// async, and no di::Select may skip it.
template <class M, class... Node, class... E>
consteval UnitCheck checkUnitSummaries(List<Node...>, List<E...>) {
  using U = UnitModule<M>;
  using P = PlanFor<U>;
  constexpr std::size_t N = sizeof...(Node);
  constexpr std::uint32_t X = sizeof...(E);
  const auto& p = P::value;
  const std::uint32_t exportNode[X + 1] = {
      detail::findKey<Keys<U>::N, typename E::key>(Keys<U>::table.e)..., kNone};
  if constexpr (P::firstError == ErrorKind::Unbound && P::errorNode != kNone) {
    for (std::uint32_t i = 0; i < X; ++i) {
      bool seen[N + 1]{};
      detail::reachFrom(p, exportNode[i], seen);
      if (seen[P::errorNode]) {
        return {
            ErrorKind::ExportNeedsMissing,
            UnitEntryError::None,
            i,
            kNone,
            P::errorNode,
            p.errorRequest};
      }
    }
    return {};
  } else if constexpr (P::firstError == ErrorKind::MaySkipUndeclared) {
    for (std::uint32_t i = 0; i < X; ++i) {
      if (exportNode[i] == P::errorNode) {
        return {
            ErrorKind::ExportMaySkip,
            UnitEntryError::None,
            i,
            kNone,
            exportNode[i]};
      }
    }
    return {};
  } else if constexpr (P::firstError != ErrorKind::None) {
    return {};
  } else {
    constexpr std::uint32_t firstImport = detail::firstImportNode<M>();
    constexpr std::uint32_t I = static_cast<std::uint32_t>(N) - firstImport;
    constexpr std::uint32_t W = I / 64 + 1;
    // In hash order (UnitImports), so a need finds its import by bisection.
    constexpr auto importHashes =
        detail::importHashesOf(typename UnitImports<M>::type{});
    const std::uint64_t* const needs[X + 1] = {needHashes<E>()..., nullptr};
    const std::uint32_t needCount[X + 1] = {
        detail::countOf(typename ExportParts<E>::needs{})..., 0};
    const bool declaredAsync[X + 1] = {ExportParts<E>::async..., false};
    const auto& s = P::schedule;
    // One pass, dependencies first: the imports each node's closure reaches
    // (a bitset over imports) and whether anything in it is async.
    std::uint64_t reached[N + 1][W]{};
    bool async[N + 1]{};
    for (std::uint32_t i = 0; i < N; ++i) {
      const std::uint32_t n = p.order[i];
      if (n >= firstImport) {
        reached[n][(n - firstImport) / 64] |= std::uint64_t{1}
            << ((n - firstImport) % 64);
      }
      async[n] = s.asyncBuild[n] || s.asyncTeardown[n] || s.offStrand[n];
      for (auto e = p.depBegin[n]; e < p.depBegin[n + 1]; ++e) {
        const std::uint32_t d = p.deps[e];
        for (std::uint32_t w = 0; w < W; ++w) {
          reached[n][w] |= reached[d][w];
        }
        async[n] = async[n] || async[d];
      }
    }
    const auto importOf = [&](std::uint64_t h) {
      std::uint32_t lo = 0;
      std::uint32_t hi = I;
      while (lo < hi) {
        const std::uint32_t mid = (lo + hi) / 2;
        if (importHashes.v[mid] < h) {
          lo = mid + 1;
        } else {
          hi = mid;
        }
      }
      return lo;
    };
    for (std::uint32_t i = 0; i < X; ++i) {
      const std::uint32_t e = exportNode[i];
      std::uint64_t listed[W]{};
      for (std::uint32_t j = 0; j < needCount[i]; ++j) {
        const std::uint32_t at = importOf(needs[i][j]);
        listed[at / 64] |= std::uint64_t{1} << (at % 64);
      }
      for (std::uint32_t w = 0; w < W; ++w) {
        const std::uint64_t missing = reached[e][w] & ~listed[w];
        if (missing != 0) {
          const std::uint32_t at =
              w * 64 + static_cast<std::uint32_t>(std::countr_zero(missing));
          return {
              ErrorKind::ExportNeedsMissing,
              UnitEntryError::None,
              i,
              kNone,
              firstImport + at};
        }
      }
      for (std::uint32_t j = 0; j < needCount[i]; ++j) {
        const std::uint32_t at = importOf(needs[i][j]);
        if ((reached[e][at / 64] >> (at % 64) & 1) == 0) {
          return {ErrorKind::ExportNeedsExtra, UnitEntryError::None, i, j};
        }
      }
      if (async[e] != declaredAsync[i]) {
        std::uint32_t asyncNode = kNone;
        if (async[e]) {
          bool seen[N + 1]{};
          detail::reachFrom(p, e, seen);
          for (std::uint32_t n = 0; n < N && asyncNode == kNone; ++n) {
            if (seen[n] &&
                (s.asyncBuild[n] || s.asyncTeardown[n] || s.offStrand[n])) {
              asyncNode = n;
            }
          }
        }
        return {
            ErrorKind::ExportAsyncMismatch,
            UnitEntryError::None,
            i,
            kNone,
            asyncNode};
      }
      if (P::guards.isGuarded(e)) {
        return {ErrorKind::ExportMaySkip, UnitEntryError::None, i, kNone, e};
      }
    }
    return {};
  }
}

template <class M, bool Run>
struct UnitSummaryFor {
  static constexpr UnitCheck value{};
  static constexpr ErrorKind planError = ErrorKind::None;
};
template <class M>
struct UnitSummaryFor<M, true> {
  static constexpr UnitCheck value = detail::checkUnitSummaries<M>(
      ResolvedNodesOf<UnitModule<M>>{},
      typename Own<M>::exports{});
  static constexpr ErrorKind planError = PlanFor<UnitModule<M>>::firstError;
};

// A unit's owner-TU checks: its declarations, then its plan (as
// UnitModule<M>), with the plan errors a summary explains reported as
// summary errors.
template <class M>
struct UnitPlanFor {
  static constexpr UnitCheck declared =
      detail::checkUnitDeclarations<M>(typename Own<M>::exports{});
  static constexpr bool declaredOk = declared.kind == ErrorKind::None;
  using Summary = UnitSummaryFor<M, declaredOk>;
  static constexpr UnitCheck check = declaredOk ? Summary::value : declared;
  // The error is one of the unit kinds (rendered by renderUnit), not a
  // regular plan error.
  static constexpr bool unitError = check.kind != ErrorKind::None;
  static constexpr ErrorKind firstError =
      unitError ? check.kind : Summary::planError;
};

} // namespace facebook::di::detail
