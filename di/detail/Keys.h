/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// The sorted key table of a module: node keys only, no recipes. Light enough
// for holder TUs, whose get<T>() finds a slot through it.

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <type_traits>
#include <utility>

#include <di/Bind.h>
#include <di/Module.h>
#include <di/detail/List.h>
#include <di/detail/TypeName.h>

namespace facebook::di::detail {

inline constexpr std::uint32_t kNone = 0xffffffffu;
// A `di::Background&` request: the requesting node itself, not an edge.
inline constexpr std::uint32_t kBackground = 0xfffffffeu;

enum class ErrorKind : std::uint8_t {
  None,
  Duplicate,
  Collision,
  Unbound,
  Cycle,
  Recipe,
  Mod,
  BadEntry,
  InlineShared,
  SyncOnlyAsync,
  IdentityConflict,
  BadAlias,
  AliasOfInline,
  OverrideWithoutBase,
  OverrideSplitsGroup,
  DuplicateOverride,
  OverrideOfInstance,
  AbsentRequired,
  AliasOfAbsent,
  ScopeShadowsParent,
  InScope,
  OverrideWithSelect,
  SelectorRequested,
  TransientShape,
  UniqueFromNode,
  ValueFromNode,
  ValueOfInterface,
  AliasOfTransient,
  AliasOfFactory,
  OverrideOfParentKey,
  ScopeOverrideChangesKind,
  MaySkipUndeclared,
  MaySkipNeverSkipped,
  MaySkipUnbound,
  PolicyInvalid,
  PolicyViolation,
  ExportUnbound,
  ExportImplMismatch,
  ExportNeedsMissing,
  ExportNeedsExtra,
  NeedsBoundKey,
  ExportAsyncMismatch,
  ExportMaySkip,
  UnitEntry,
  ExportKind,
  UnitDuplicateImpl,
  UnitImportKind,
  OverrideOfUnitKey,
  UnitsUnsupported,
  PolicyUnbound,
  BindTypeDuplicate,
  PolicyOverrideWithoutBase,
  PolicyOverrideModifiers,
  PolicyKeyBound
};

// A value supplied to the Container constructor is a node without requests.
template <class T>
struct InstanceNode {
  using key = T;
};

// Entries other than bindings and provided Instances (submodules, Roots,
// SyncOnly, Instance markers) are inert nodes: no key, no requests.
template <class Node>
struct NodeKey {
  static constexpr bool inert = true;
  static constexpr bool isInline = false;
  static constexpr bool isTransient = false;
};
template <class I, class Impl, class... Mods>
struct NodeKey<Bind<I, Impl, Mods...>> {
  static constexpr bool inert = false;
  static constexpr bool isInline =
      (false || ... || std::is_same_v<Mods, Inline>);
  static constexpr bool isTransient =
      (false || ... || std::is_same_v<Mods, Transient>);
  using type = I;
};
template <class Key, class Target>
struct NodeKey<Alias<Key, Target>> {
  static constexpr bool inert = false;
  static constexpr bool isInline = false;
  static constexpr bool isTransient = false;
  using type = Key;
};
template <class Key, auto Member>
struct NodeKey<Project<Key, Member>> {
  static constexpr bool inert = false;
  static constexpr bool isInline = false;
  static constexpr bool isTransient = false;
  using type = Key;
};
template <class T>
struct NodeKey<Absent<T>> {
  static constexpr bool inert = false;
  static constexpr bool isInline = false;
  static constexpr bool isTransient = false;
  using type = T;
};
template <class T>
struct NodeKey<InstanceNode<T>> {
  static constexpr bool inert = false;
  static constexpr bool isInline = false;
  static constexpr bool isTransient = false;
  using type = T;
};

// A node that serves its own key from the object another node owns: a later
// binding of an impl already bound (node identity is (impl, qualifier)).
// Analysis-only (owner TUs); key tables keep the original entry.
template <class Original, class Owner>
struct AliasNode {};
// The owner of an alias whose target does not lead to a binding: its edge
// still points at the target key, so the graph reports it as unbound or as
// part of a cycle.
template <class Target>
struct Unresolved {};
template <class Original, class Owner>
struct NodeKey<AliasNode<Original, Owner>> : NodeKey<Original> {};

template <class L>
struct InstanceNodes;
template <class... T>
struct InstanceNodes<List<T...>> {
  using type = List<InstanceNode<T>...>;
};

// A scope's seed: a di::Instance of the scope module, stored in the scope's
// arena when it is entered and injected by reference only.
template <class T>
struct SeedNode {};
// A key a scope does not bind, served from the enclosing scope or container.
// Origin is the node serving K in the nearest enclosing module (void when none
// does), so a scope reads a parent di::Transient or di::Absent key as one.
template <class K, class Origin>
struct ParentRef {};

template <class S, ScopeKind Kind>
struct ScopeFactoryOf;
template <class S>
struct ScopeFactoryOf<S, ScopeKind::Sync> {
  template <class... Seeds>
  static ScopeFactory<S(Seeds...)>* of(List<Seeds...>*);
};
template <class S>
struct ScopeFactoryOf<S, ScopeKind::Async> {
  template <class... Seeds>
  static AsyncScopeFactory<S(Seeds...)>* of(List<Seeds...>*);
};
template <class S, ScopeKind Kind>
using ScopeFactoryKey =
    std::remove_pointer_t<decltype(ScopeFactoryOf<S, Kind>::of(
        static_cast<typename Flatten<S>::instances*>(nullptr)))>;

template <class S, ScopeKind Kind, class Ancestors>
struct NodeKey<ScopeEntry<S, Kind, Ancestors>> {
  static constexpr bool inert = false;
  static constexpr bool isInline = false;
  static constexpr bool isTransient = false;
  using type = ScopeFactoryKey<S, Kind>;
};
template <class S>
struct NodeKey<Scope<S>> : NodeKey<ScopeEntry<S, ScopeKind::Sync, List<>>> {};
template <class S>
struct NodeKey<AsyncScope<S>>
    : NodeKey<ScopeEntry<S, ScopeKind::Async, List<>>> {};
template <class T>
struct NodeKey<SeedNode<T>> {
  static constexpr bool inert = false;
  static constexpr bool isInline = true;
  static constexpr bool isTransient = false;
  using type = T;
};
template <class K, class Origin>
struct NodeKey<ParentRef<K, Origin>> {
  static constexpr bool inert = false;
  static constexpr bool isInline = false;
  static constexpr bool isTransient = NodeKey<Origin>::isTransient;
  using type = K;
};
// A key a unit (a module with di::Export entries) does not bind but lists in
// its exports' di::Needs: served by the container that composes the unit.
template <class K>
struct ImportNode {
  using key = K;
};
template <class K>
struct NodeKey<ImportNode<K>> {
  static constexpr bool inert = false;
  static constexpr bool isInline = false;
  static constexpr bool isTransient = false;
  static constexpr bool forwards = true;
  using type = K;
};
template <class U, class E>
struct NodeKey<UnitExportNode<U, E>> {
  static constexpr bool inert = false;
  static constexpr bool isInline = false;
  static constexpr bool isTransient = false;
  static constexpr bool forwards = true;
  using type = typename E::key;
};

// The node list of a module: its entries in place, then its Instances.
// Specialized for scope plans (detail/Analyze.h).
template <class M>
struct ModuleNodes {
  using type = typename Concat<
      typename Flatten<M>::nodes,
      typename InstanceNodes<typename Flatten<M>::instances>::type>::type;
  // The same nodes before overrides; keys and indices match `type`.
  using bases = typename Concat<
      typename Flatten<M>::bases,
      typename InstanceNodes<typename Flatten<M>::instances>::type>::type;
};
template <class M>
using NodesOf = typename ModuleNodes<M>::type;
template <class M>
using BaseNodesOf = typename ModuleNodes<M>::bases;

// Wrappers, so N-wide expansions name function templates rather than
// per-element variable templates (rule R3).
template <class K>
constexpr std::uint64_t keyHash() {
  return hash_v<K>;
}
// Inert nodes hash to 0, which the table skips; a real key hashing to 0 is
// not a practical concern for FNV-1a-64.
template <class Node>
constexpr std::uint64_t nodeKeyHash() {
  if constexpr (NodeKey<Node>::inert) {
    return 0;
  } else {
    return hash_v<typename NodeKey<Node>::type>;
  }
}
template <class Node>
constexpr std::string_view nodeKeyName() {
  if constexpr (NodeKey<Node>::inert) {
    return {};
  } else {
    return typeName<typename NodeKey<Node>::type>();
  }
}
struct KeyEntry {
  std::uint64_t hash = 0;
  std::uint32_t node = 0;
  std::string_view name;
};

template <std::size_t N>
struct KeyTable {
  KeyEntry e[N + 1];
  ErrorKind error = ErrorKind::None;
  std::uint32_t first = kNone;
  std::uint32_t second = kNone;
};

template <std::size_t N>
consteval void sortEntries(KeyEntry* a) {
  KeyEntry tmp[N + 1]{};
  KeyEntry* src = a;
  KeyEntry* dst = tmp;
  for (std::size_t w = 1; w < N; w *= 2) {
    for (std::size_t lo = 0; lo < N; lo += 2 * w) {
      const std::size_t mid = lo + w < N ? lo + w : N;
      const std::size_t hi = lo + 2 * w < N ? lo + 2 * w : N;
      std::size_t i = lo;
      std::size_t j = mid;
      std::size_t k = lo;
      while (i < mid && j < hi) {
        dst[k++] = src[j].hash < src[i].hash ? src[j++] : src[i++];
      }
      while (i < mid) {
        dst[k++] = src[i++];
      }
      while (j < hi) {
        dst[k++] = src[j++];
      }
    }
    KeyEntry* t = src;
    src = dst;
    dst = t;
  }
  if (src != a) {
    for (std::size_t i = 0; i < N; ++i) {
      a[i] = src[i];
    }
  }
}

template <class... Node, std::size_t... I>
consteval KeyTable<sizeof...(Node)> makeKeyTable(
    List<Node...>,
    std::index_sequence<I...>) {
  constexpr std::size_t N = sizeof...(Node);
  KeyTable<N> t{
      {KeyEntry{
           nodeKeyHash<Node>(),
           static_cast<std::uint32_t>(I),
           nodeKeyName<Node>()}...,
       KeyEntry{}}};
  sortEntries<N>(t.e);
  for (std::size_t i = 1; i < N; ++i) {
    if (t.e[i].hash != 0 && t.e[i].hash == t.e[i - 1].hash) {
      t.error = t.e[i].name == t.e[i - 1].name ? ErrorKind::Duplicate
                                               : ErrorKind::Collision;
      t.first = t.e[i - 1].node;
      t.second = t.e[i].node;
      break;
    }
  }
  return t;
}

template <class L, std::size_t I>
struct NodeAt;
template <class... Node, std::size_t I>
struct NodeAt<List<Node...>, I> {
  using type = __type_pack_element<I, Node...>;
};

template <class M>
struct Keys {
  using nodes = NodesOf<M>;
  static constexpr std::size_t N = detail::size(nodes{});
  static constexpr KeyTable<N> table =
      detail::makeKeyTable(nodes{}, std::make_index_sequence<N>{});
};

// A hash hit counts only if the stored name matches too: two keys sharing a
// 64-bit hash (2^-64 per pair) never alias one node.
template <std::size_t N>
consteval std::uint32_t
find(const KeyEntry* t, std::uint64_t h, std::string_view name) {
  std::size_t lo = 0;
  std::size_t hi = N;
  while (lo < hi) {
    const std::size_t mid = (lo + hi) / 2;
    if (t[mid].hash < h) {
      lo = mid + 1;
    } else {
      hi = mid;
    }
  }
  return lo < N && t[lo].hash == h && t[lo].name == name ? t[lo].node : kNone;
}
template <std::size_t N, class K>
consteval std::uint32_t findKey(const KeyEntry* t) {
  return detail::find<N>(t, hash_v<K>, typeName<K>());
}

// Whether key T is bound to a di::Inline node: one pack lookup per query,
// usable in any TU (shared<T>() rejects Inline keys).
template <class M, class T>
consteval bool isInlineKey() {
  constexpr std::uint32_t i = detail::findKey<Keys<M>::N, T>(Keys<M>::table.e);
  if constexpr (i == kNone) {
    return false;
  } else {
    return NodeKey<typename NodeAt<NodesOf<M>, i>::type>::isInline;
  }
}
template <class M, class T>
inline constexpr bool inlineKey_v = detail::isInlineKey<M, T>();

template <class Node>
inline constexpr bool isAbsentNode = false;
template <class T>
inline constexpr bool isAbsentNode<Absent<T>> = true;

// Whether key T is declared di::Absent: a node without an object, readable only
// through di::Optional (get<T>() and shared<T>() check it in any TU).
template <class M, class T>
consteval bool isAbsentKey() {
  constexpr std::uint32_t i = detail::findKey<Keys<M>::N, T>(Keys<M>::table.e);
  if constexpr (i == kNone) {
    return false;
  } else {
    return isAbsentNode<typename NodeAt<NodesOf<M>, i>::type>;
  }
}
template <class M, class T>
inline constexpr bool absentKey_v = detail::isAbsentKey<M, T>();
// Whether key T is declared di::MaySkip (get<T>() and tryGet<T>() check it in
// any TU).
template <class M, class T>
inline constexpr bool maySkip_v =
    Contains<T, typename Flatten<M>::maySkip>::value;
// Whether key T is bound with di::Transient (get<T>() and create<T>() check it
// in any TU).
template <class M, class T>
consteval bool isTransientKey() {
  constexpr std::uint32_t i = detail::findKey<Keys<M>::N, T>(Keys<M>::table.e);
  if constexpr (i == kNone) {
    return false;
  } else {
    return NodeKey<typename NodeAt<NodesOf<M>, i>::type>::isTransient;
  }
}
template <class M, class T>
inline constexpr bool transientKey_v = detail::isTransientKey<M, T>();
template <class M, class T>
inline constexpr bool boundKey_v =
    detail::findKey<Keys<M>::N, T>(Keys<M>::table.e) != kNone;

} // namespace facebook::di::detail
