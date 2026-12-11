/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

#include <cstddef>
#include <type_traits>
#include <utility>

#include <di/Bind.h>
#include <di/detail/List.h>

namespace facebook::di {

// A graph is keyed by one named struct deriving from Module (rule R2):
//   struct AppModule : di::Module<StorageModule, di::Bind<IFoo, Foo>> {};
template <class... Entries>
struct Module {};

namespace detail {

enum class EntryKind : unsigned char {
  Other,
  Binding,
  Instance,
  Roots,
  SyncOnly,
  ForTesting,
  Module,
  Override,
  Scope,
  Select,
  MaySkip,
  Policies,
  Export,
  BindType,
  // A di::Bind whose impl is a di::Template: a binding, lowered to its
  // instantiation once policies resolve.
  Template
};

// Module entry for test bases (di::testing): ignores every Roots, so every key
// is exported, reachable and served in both shapes.
struct ForTesting {};

template <class... E>
List<E...> moduleEntries(const Module<E...>*);

template <class T>
concept IsModule =
    requires { detail::moduleEntries(static_cast<const T*>(nullptr)); };

template <class E>
struct EntryKindOf {
  static constexpr EntryKind value =
      IsModule<E> ? EntryKind::Module : EntryKind::Other;
};
template <class I, class Impl, class... Mods>
struct EntryKindOf<Bind<I, Impl, Mods...>> {
  static constexpr EntryKind value = EntryKind::Binding;
};
template <class I, auto Pick, class... Alts, class... Mods>
struct EntryKindOf<Bind<I, Select<Pick, Alts...>, Mods...>> {
  static constexpr EntryKind value = EntryKind::Select;
};
template <class I, template <class...> class Tmpl, class... Ps, class... Mods>
struct EntryKindOf<Bind<I, Template<Tmpl, Ps...>, Mods...>> {
  static constexpr EntryKind value = EntryKind::Template;
};
template <class P, class T>
struct EntryKindOf<BindType<P, T>> {
  static constexpr EntryKind value = EntryKind::BindType;
};

// A di::Select binding is a module of two ordinary bindings: the key, built
// by the chosen alternative, and its selector. Module flattening puts this
// module in the Select entry's place, so nothing downstream sees di::Select.
// One per declaring module (Owner): the same Select in two modules is two
// bindings of one key, a duplicate like any other.
template <class I, auto Pick, class Owner, class Mods, class... Alts>
struct SelectEntry;
template <class I, auto Pick, class Owner, class... Mods, class... Alts>
struct SelectEntry<I, Pick, Owner, List<Mods...>, Alts...>
    : Module<
          Bind<I, ObjectOf<I>, Alternatives<I, Alts...>, Mods...>,
          Bind<SelectorOf<I>, ChoiceOf<I>, Choose<Pick, I, sizeof...(Alts)>>> {
};
template <class E, class Owner>
struct SelectEntryOf {
  using type = E;
};
template <class I, auto Pick, class... Alts, class... Mods, class Owner>
struct SelectEntryOf<Bind<I, Select<Pick, Alts...>, Mods...>, Owner> {
  using type = SelectEntry<I, Pick, Owner, List<Mods...>, Alts...>;
};
template <class Key, class Target>
struct EntryKindOf<Alias<Key, Target>> {
  static constexpr EntryKind value = EntryKind::Binding;
};
template <class Key, auto Member>
struct EntryKindOf<Project<Key, Member>> {
  static constexpr EntryKind value = EntryKind::Binding;
};
template <class K, class Impl, class... Mods>
struct EntryKindOf<Override<K, Impl, Mods...>> {
  static constexpr EntryKind value = EntryKind::Override;
};
template <class T>
struct EntryKindOf<Absent<T>> {
  static constexpr EntryKind value = EntryKind::Binding;
};
template <class T>
struct EntryKindOf<Instance<T>> {
  static constexpr EntryKind value = EntryKind::Instance;
};
template <class... Ts>
struct EntryKindOf<Roots<Ts...>> {
  static constexpr EntryKind value = EntryKind::Roots;
};
template <class... Ks>
struct EntryKindOf<MaySkip<Ks...>> {
  static constexpr EntryKind value = EntryKind::MaySkip;
};
template <class... Ps>
struct EntryKindOf<Policies<Ps...>> {
  static constexpr EntryKind value = EntryKind::Policies;
};
template <class K, class Impl, class... Mods>
struct EntryKindOf<Export<K, Impl, Mods...>> {
  static constexpr EntryKind value = EntryKind::Export;
};
template <>
struct EntryKindOf<SyncOnly> {
  static constexpr EntryKind value = EntryKind::SyncOnly;
};
template <>
struct EntryKindOf<ForTesting> {
  static constexpr EntryKind value = EntryKind::ForTesting;
};
template <class S>
struct EntryKindOf<Scope<S>> {
  static constexpr EntryKind value = EntryKind::Scope;
};
template <class S>
struct EntryKindOf<AsyncScope<S>> {
  static constexpr EntryKind value = EntryKind::Scope;
};

// Joins up to eight lists in one step; Concat joins more as a tree of these,
// so its depth is log8 of the number of lists, never the number of entries.
template <
    class A0 = List<>,
    class A1 = List<>,
    class A2 = List<>,
    class A3 = List<>,
    class A4 = List<>,
    class A5 = List<>,
    class A6 = List<>,
    class A7 = List<>>
struct Join8;
template <
    class... T0,
    class... T1,
    class... T2,
    class... T3,
    class... T4,
    class... T5,
    class... T6,
    class... T7>
struct Join8<
    List<T0...>,
    List<T1...>,
    List<T2...>,
    List<T3...>,
    List<T4...>,
    List<T5...>,
    List<T6...>,
    List<T7...>> {
  using type = List<T0..., T1..., T2..., T3..., T4..., T5..., T6..., T7...>;
};

template <bool InRange, std::size_t K, class... L>
struct ListAt {
  using type = List<>;
};
template <std::size_t K, class... L>
struct ListAt<true, K, L...> {
  using type = __type_pack_element<K, L...>;
};
template <std::size_t K, class... L>
using ListAtOr = typename ListAt<(K < sizeof...(L)), K, L...>::type;

template <class Chunks, class... L>
struct ConcatChunks;

template <class... L>
struct Concat {
  using type = typename Join8<L...>::type;
};
template <class... L>
  requires(sizeof...(L) > 8)
struct Concat<L...> {
  using type = typename ConcatChunks<
      std::make_index_sequence<(sizeof...(L) + 7) / 8>,
      L...>::type;
};

template <std::size_t... C, class... L>
struct ConcatChunks<std::index_sequence<C...>, L...> {
  using type = typename Concat<typename Join8<
      ListAtOr<8 * C, L...>,
      ListAtOr<8 * C + 1, L...>,
      ListAtOr<8 * C + 2, L...>,
      ListAtOr<8 * C + 3, L...>,
      ListAtOr<8 * C + 4, L...>,
      ListAtOr<8 * C + 5, L...>,
      ListAtOr<8 * C + 6, L...>,
      ListAtOr<8 * C + 7, L...>>::type...>::type;
};

// One classification pass over a module's entries. Only the few entries that
// are not bindings (submodules, Roots, Instance) are picked out by index;
// bindings are never selected from the N-pack, which would make every pick
// copy the whole pack (O(N^2), rule R3).
template <class... E>
struct Classified {
  static constexpr std::size_t N = sizeof...(E);

  struct Info {
    std::size_t modules[N + 1];
    std::size_t roots[N + 1];
    std::size_t instances[N + 1];
    std::size_t overrides[N + 1];
    std::size_t selects[N + 1];
    std::size_t maySkips[N + 1];
    std::size_t maySkipCount;
    std::size_t policies[N + 1];
    std::size_t policyCount;
    std::size_t exports[N + 1];
    std::size_t exportCount;
    std::size_t bindTypes[N + 1];
    std::size_t bindTypeCount;
    std::size_t templates[N + 1];
    std::size_t templateCount;
    std::size_t scopes[N + 1];
    std::size_t overrideCount;
    std::size_t selectCount;
    std::size_t moduleCount;
    std::size_t rootsCount;
    std::size_t instanceCount;
    std::size_t firstOther;
    std::size_t scopeCount;
    bool syncOnly;
    bool forTesting;
  };

  static consteval Info classify() {
    const EntryKind kinds[] = {EntryKindOf<E>::value..., EntryKind::Other};
    Info r{};
    r.firstOther = N;
    for (std::size_t i = 0; i < N; ++i) {
      switch (kinds[i]) {
        case EntryKind::Module:
          r.modules[r.moduleCount++] = i;
          break;
        case EntryKind::Roots:
          r.roots[r.rootsCount++] = i;
          break;
        case EntryKind::Instance:
          r.instances[r.instanceCount++] = i;
          break;
        case EntryKind::Override:
          r.overrides[r.overrideCount++] = i;
          break;
        case EntryKind::SyncOnly:
          r.syncOnly = true;
          break;
        case EntryKind::ForTesting:
          r.forTesting = true;
          break;
        case EntryKind::Other:
          r.firstOther = r.firstOther == N ? i : r.firstOther;
          break;
        case EntryKind::Scope:
          r.scopes[r.scopeCount++] = i;
          break;
        case EntryKind::Select:
          r.selects[r.selectCount++] = i;
          break;
        case EntryKind::MaySkip:
          r.maySkips[r.maySkipCount++] = i;
          break;
        case EntryKind::Policies:
          r.policies[r.policyCount++] = i;
          break;
        case EntryKind::Export:
          r.exports[r.exportCount++] = i;
          break;
        case EntryKind::BindType:
          r.bindTypes[r.bindTypeCount++] = i;
          break;
        case EntryKind::Template:
          r.templates[r.templateCount++] = i;
          break;
        case EntryKind::Binding:
          break;
      }
    }
    return r;
  }

  static constexpr Info kInfo = classify();

  static consteval std::size_t module(std::size_t i) {
    return kInfo.modules[i];
  }
  static consteval std::size_t root(std::size_t i) {
    return kInfo.roots[i];
  }
  static consteval std::size_t instance(std::size_t i) {
    return kInfo.instances[i];
  }
  static consteval std::size_t override_(std::size_t i) {
    return kInfo.overrides[i];
  }
  static consteval std::size_t select(std::size_t i) {
    return kInfo.selects[i];
  }
  static consteval std::size_t maySkip(std::size_t i) {
    return kInfo.maySkips[i];
  }
  static consteval std::size_t policy(std::size_t i) {
    return kInfo.policies[i];
  }
  static consteval std::size_t export_(std::size_t i) {
    return kInfo.exports[i];
  }
  static consteval std::size_t bindType(std::size_t i) {
    return kInfo.bindTypes[i];
  }
  static consteval std::size_t template_(std::size_t i) {
    return kInfo.templates[i];
  }
  static consteval std::size_t scope(std::size_t i) {
    return kInfo.scopes[i];
  }

  template <std::size_t... I>
  static List<__type_pack_element<module(I), E...>...> pickModules(
      std::index_sequence<I...>);
  template <std::size_t... I>
  static List<__type_pack_element<root(I), E...>...> pickRoots(
      std::index_sequence<I...>);
  template <std::size_t... I>
  static List<__type_pack_element<instance(I), E...>...> pickInstances(
      std::index_sequence<I...>);
  template <std::size_t... I>
  static List<__type_pack_element<override_(I), E...>...> pickOverrides(
      std::index_sequence<I...>);
  // The modules of di::Select entries, declared in module Owner.
  template <class Owner, std::size_t... I>
  static List<typename SelectEntryOf<
      __type_pack_element<select(I), E...>,
      Owner>::type...>
      pickSelects(std::index_sequence<I...>);
  template <class Owner>
  using selectModules = decltype(pickSelects<Owner>(
      std::make_index_sequence<kInfo.selectCount>{}));
  template <std::size_t... I>
  static List<__type_pack_element<maySkip(I), E...>...> pickMaySkips(
      std::index_sequence<I...>);
  template <std::size_t... I>
  static List<__type_pack_element<policy(I), E...>...> pickPolicies(
      std::index_sequence<I...>);
  template <std::size_t... I>
  static List<__type_pack_element<export_(I), E...>...> pickExports(
      std::index_sequence<I...>);
  template <std::size_t... I>
  static List<__type_pack_element<bindType(I), E...>...> pickBindTypes(
      std::index_sequence<I...>);
  template <std::size_t... I>
  static List<__type_pack_element<template_(I), E...>...> pickTemplates(
      std::index_sequence<I...>);
  template <std::size_t... I>
  static List<__type_pack_element<scope(I), E...>...> pickScopes(
      std::index_sequence<I...>);

  using modules =
      decltype(pickModules(std::make_index_sequence<kInfo.moduleCount>{}));
  using rootEntries =
      decltype(pickRoots(std::make_index_sequence<kInfo.rootsCount>{}));
  using instanceEntries =
      decltype(pickInstances(std::make_index_sequence<kInfo.instanceCount>{}));
  using overrideEntries =
      decltype(pickOverrides(std::make_index_sequence<kInfo.overrideCount>{}));
  using maySkipEntries =
      decltype(pickMaySkips(std::make_index_sequence<kInfo.maySkipCount>{}));
  using policyEntries =
      decltype(pickPolicies(std::make_index_sequence<kInfo.policyCount>{}));
  using exportEntries =
      decltype(pickExports(std::make_index_sequence<kInfo.exportCount>{}));
  using bindTypeEntries =
      decltype(pickBindTypes(std::make_index_sequence<kInfo.bindTypeCount>{}));
  using templateEntries =
      decltype(pickTemplates(std::make_index_sequence<kInfo.templateCount>{}));
  using scopeEntries =
      decltype(pickScopes(std::make_index_sequence<kInfo.scopeCount>{}));

  template <bool Has, std::size_t I>
  struct PickOrVoid {
    using type = void;
  };
  template <std::size_t I>
  struct PickOrVoid<true, I> {
    using type = __type_pack_element<I, E...>;
  };
  // The first entry that is neither a binding, Instance, Roots, SyncOnly nor a
  // complete module; void when there is none.
  using badEntry =
      typename PickOrVoid<(kInfo.firstOther < N), kInfo.firstOther>::type;
};

template <class L>
struct InstanceKeys;
template <class... T>
struct InstanceKeys<List<Instance<T>...>> {
  using type = List<T...>;
};

template <class L>
struct RootKeys;
template <class... R>
struct RootKeys<List<R...>> {
  template <class X>
  struct Of;
  template <class... Ts>
  struct Of<Roots<Ts...>> {
    using type = List<Ts...>;
  };
  using type = typename Concat<typename Of<R>::type...>::type;
};

template <class L>
struct MaySkipKeys;
template <class... S>
struct MaySkipKeys<List<S...>> {
  template <class X>
  struct Of;
  template <class... Ks>
  struct Of<MaySkip<Ks...>> {
    using type = List<Ks...>;
  };
  using type = typename Concat<List<>, typename Of<S>::type...>::type;
};

template <class L>
struct PolicyTypes;
template <class... S>
struct PolicyTypes<List<S...>> {
  template <class X>
  struct Of;
  template <class... Ps>
  struct Of<Policies<Ps...>> {
    using type = List<Ps...>;
  };
  using type = typename Concat<List<>, typename Of<S>::type...>::type;
};

template <class M>
using EntriesOf =
    decltype(detail::moduleEntries(static_cast<const M*>(nullptr)));

template <class L>
struct ClassifiedOf;
template <class... E>
struct ClassifiedOf<List<E...>> {
  using type = Classified<E...>;
};

// Membership via the __is_same builtin: no instantiation per pair.
template <class T, class L>
struct Contains;
template <class T, class... X>
struct Contains<T, List<X...>> {
  static consteval bool find() {
    const bool same[] = {__is_same(T, X)..., false};
    for (const bool s : same) {
      if (s) {
        return true;
      }
    }
    return false;
  }
  static constexpr bool value = find();
};

template <class L, class Seq>
struct Pick;
template <class... X, std::size_t... I>
struct Pick<List<X...>, std::index_sequence<I...>> {
  using type = List<__type_pack_element<I, X...>...>;
};
template <std::size_t Offset, class Seq>
struct Shift;
template <std::size_t Offset, std::size_t... I>
struct Shift<Offset, std::index_sequence<I...>> {
  using type = std::index_sequence<(Offset + I)...>;
};
template <class L>
struct Halves;
template <class... X>
struct Halves<List<X...>> {
  static constexpr std::size_t kFirst = sizeof...(X) / 2;
  using first =
      typename Pick<List<X...>, std::make_index_sequence<kFirst>>::type;
  using second = typename Pick<
      List<X...>,
      typename Shift<kFirst, std::make_index_sequence<sizeof...(X) - kFirst>>::
          type>::type;
};

template <class L, class M>
struct Append;
template <class... X, class M>
struct Append<List<X...>, M> {
  using type = List<X..., M>;
};

template <class M, class Visited>
struct VisitModule;

// A separately compiled submodule (a unit) is visited as its summary: its
// recipes and submodules belong to its own owner TU.
template <class U>
struct UnitSummary {};
template <class M>
consteval bool isUnitModule();
template <bool Unit, class S, class Visited>
struct VisitSub {
  using type = typename VisitModule<S, Visited>::type;
};
template <class S, class Visited>
struct VisitSub<true, S, Visited> {
  using type = typename Append<Visited, UnitSummary<S>>::type;
};
template <bool Seen, class S, class Visited>
struct VisitIfNew {
  using type = Visited;
};
template <class S, class Visited>
struct VisitIfNew<false, S, Visited> {
  using type = typename VisitSub<detail::isUnitModule<S>(), S, Visited>::type;
};
template <class S, class Visited>
consteval bool visited() {
  return Contains<S, Visited>::value ||
      Contains<UnitSummary<S>, Visited>::value;
}

// Siblings are visited in order, threading the visited set, but split in
// halves: recursion depth is log2 of the number of siblings, and the work is
// one membership test per inclusion edge.
template <class Subs, class Visited>
struct VisitAll {
  using type = Visited;
};
template <class S, class Visited>
struct VisitAll<List<S>, Visited> {
  using type =
      typename VisitIfNew<detail::visited<S, Visited>(), S, Visited>::type;
};
template <class S0, class S1, class... Rest, class Visited>
struct VisitAll<List<S0, S1, Rest...>, Visited> {
  using halves = Halves<List<S0, S1, Rest...>>;
  using type = typename VisitAll<
      typename halves::second,
      typename VisitAll<typename halves::first, Visited>::type>::type;
};

// Every distinct module reachable from M, each once, submodules before the
// modules that include them. A module included through several parents
// contributes its entries once.
template <class M, class Visited>
struct VisitModule {
  using classified = typename ClassifiedOf<EntriesOf<M>>::type;
  // Submodules to visit, the modules of di::Select entries included.
  using subs = typename Concat<
      typename classified::modules,
      typename classified::template selectModules<M>>::type;
  using type = typename Append<typename VisitAll<subs, Visited>::type, M>::type;
};

// Each di::Select entry, in place, as its module (an inert node); only
// modules with a Select pay for the mapping.
template <bool HasSelects, class M, class Entries>
struct SelectsIn {
  using type = Entries;
};
template <class M, class... E>
struct SelectsIn<true, M, List<E...>> {
  using type = List<typename SelectEntryOf<E, M>::type...>;
};

template <class M>
struct Own {
  using classified = typename ClassifiedOf<EntriesOf<M>>::type;
  using nodes =
      typename SelectsIn<(classified::kInfo.selectCount > 0), M, EntriesOf<M>>::
          type;
  using instances =
      typename InstanceKeys<typename classified::instanceEntries>::type;
  using roots = typename RootKeys<typename classified::rootEntries>::type;
  using maySkip =
      typename MaySkipKeys<typename classified::maySkipEntries>::type;
  using policies =
      typename PolicyTypes<typename classified::policyEntries>::type;
  using overrides = typename classified::overrideEntries;
  using exports = typename classified::exportEntries;
  using bindTypes = typename classified::bindTypeEntries;
  using templates = typename classified::templateEntries;
  using scopes = typename classified::scopeEntries;
  static constexpr bool syncOnly = classified::kInfo.syncOnly;
  static constexpr bool forTesting = classified::kInfo.forTesting;
  static constexpr bool hasScopes = classified::kInfo.scopeCount > 0;
  static constexpr bool hasSelects = classified::kInfo.selectCount > 0;
  static constexpr bool isUnit = classified::kInfo.exportCount > 0;
  using badEntry = typename classified::badEntry;
};

template <class M>
consteval bool isUnitModule() {
  return Own<M>::isUnit;
}

// One node per export of a unit included in another module: keyed by the
// export's key, served by the unit's object. Composing modules see only
// these (their edges are the export's di::Needs).
template <class U, class E>
struct UnitExportNode {
  using key = typename E::key;
};
template <class U, class L>
struct UnitExportNodes;
template <class U, class... E>
struct UnitExportNodes<U, List<E...>> {
  using type = List<UnitExportNode<U, E>...>;
};
template <class U>
struct Own<UnitSummary<U>> {
  using nodes = typename UnitExportNodes<U, typename Own<U>::exports>::type;
  using instances = List<>;
  using roots = List<>;
  using maySkip = List<>;
  using policies = List<>;
  using overrides = List<>;
  using exports = List<>;
  using bindTypes = List<>;
  using templates = List<>;
  using scopes = List<>;
  static constexpr bool syncOnly = false;
  static constexpr bool forTesting = false;
  static constexpr bool hasScopes = false;
  static constexpr bool hasSelects = false;
  static constexpr bool isUnit = false;
  using badEntry = void;
};
template <class M>
struct UnitOf {
  using type = List<>;
};
template <class U>
struct UnitOf<UnitSummary<U>> {
  using type = List<U>;
};

struct NoBadEntry {
  using entry = void;
  using module = void;
};
template <class M>
struct BadEntryIn {
  using entry = typename Own<M>::badEntry;
  using module = M;
};
template <class... Ms>
consteval std::size_t firstBadModule() {
  const bool bad[] = {!std::is_void_v<typename Own<Ms>::badEntry>..., true};
  std::size_t i = 0;
  while (!bad[i]) {
    ++i;
  }
  return i;
}
template <bool Any, class... Ms>
struct FirstBadEntryImpl : NoBadEntry {};
template <class... Ms>
struct FirstBadEntryImpl<true, Ms...>
    : BadEntryIn<__type_pack_element<detail::firstBadModule<Ms...>(), Ms...>> {
};
template <class... Ms>
struct FirstBadEntry : FirstBadEntryImpl<
                           (detail::firstBadModule<Ms...>() < sizeof...(Ms)),
                           Ms...> {};

template <class... Ms>
consteval bool anySyncOnly() {
  const bool syncOnly[] = {Own<Ms>::syncOnly..., false};
  for (const bool s : syncOnly) {
    if (s) {
      return true;
    }
  }
  return false;
}
template <class... Ms>
consteval bool anyScopes() {
  const bool scopes[] = {Own<Ms>::hasScopes..., false};
  for (const bool s : scopes) {
    if (s) {
      return true;
    }
  }
  return false;
}
template <class... Ms>
consteval bool anySelects() {
  const bool selects[] = {Own<Ms>::hasSelects..., false};
  for (const bool s : selects) {
    if (s) {
      return true;
    }
  }
  return false;
}
template <class... Ms>
consteval bool anyForTesting() {
  const bool forTesting[] = {Own<Ms>::forTesting..., false};
  for (const bool f : forTesting) {
    if (f) {
      return true;
    }
  }
  return false;
}

// `nodes` keeps every entry in place: bindings are graph nodes, the other
// entries (submodules, Roots, Instance, SyncOnly) are inert nodes without a
// key. `badEntry` is the first entry that is none of these, with its module.
// Overrides replace the binding of their key in place: one pass over the
// entries, each checked against the (few) overrides.
template <class K, class Ov>
struct OverridesKey : std::false_type {};
template <class K, class Impl, class... Mods>
struct OverridesKey<K, Override<K, Impl, Mods...>> : std::true_type {};

template <class... B>
consteval std::size_t firstTrue() {
  const bool hit[] = {B::value..., true};
  std::size_t i = 0;
  while (!hit[i]) {
    ++i;
  }
  return i;
}

template <class K, class Impl, class Mods>
struct BindOfList;
template <class K, class Impl, class... Mods>
struct BindOfList<K, Impl, List<Mods...>> {
  using type = Bind<K, Impl, Mods...>;
};
template <class Ov>
struct OverrideBind;
template <class K, class Impl, class... Mods>
struct OverrideBind<Override<K, Impl, Mods...>> {
  using type = typename BindOfList<
      K,
      Impl,
      typename Concat<std::conditional_t<
          std::is_same_v<Mods, PerKey>,
          List<>,
          List<Mods>>...>::type>::type;
};

template <bool Found, std::size_t I, class Ovs>
struct PickOverride {
  using type = void;
};
template <std::size_t I, class... Ov>
struct PickOverride<true, I, List<Ov...>> {
  using type = typename OverrideBind<__type_pack_element<I, Ov...>>::type;
};
template <
    class E,
    class Ovs,
    bool Keyed = EntryKindOf<E>::value == EntryKind::Binding ||
        EntryKindOf<E>::value == EntryKind::Template>
struct Substitute {
  using type = E;
};
template <class E, class Ovs>
struct SubstituteKeyed;
template <class E, class... Ov>
struct SubstituteKeyed<E, List<Ov...>> {
  static constexpr std::size_t i =
      detail::firstTrue<OverridesKey<typename E::key, Ov>...>();
  using picked =
      typename PickOverride<(i < sizeof...(Ov)), i, List<Ov...>>::type;
  using type = std::conditional_t<std::is_void_v<picked>, E, picked>;
};
template <class E, class... Ov>
struct Substitute<E, List<Ov...>, true> : SubstituteKeyed<E, List<Ov...>> {};
// A di::Select key's override replaces the whole Select: its selector goes
// too (an inert node in its place).
template <class I>
struct DroppedSelector {};
template <class I, auto Pick, std::size_t N, class... Ov>
struct Substitute<
    Bind<SelectorOf<I>, ChoiceOf<I>, Choose<Pick, I, N>>,
    List<Ov...>,
    true> {
  using type = std::conditional_t<
      (false || ... || OverridesKey<I, Ov>::value),
      DroppedSelector<I>,
      typename SubstituteKeyed<
          Bind<SelectorOf<I>, ChoiceOf<I>, Choose<Pick, I, N>>,
          List<Ov...>>::type>;
};
template <class Nodes, class Ovs>
struct SubstituteAll {
  using type = Nodes;
};
template <class... E, class Ov0, class... Ov>
struct SubstituteAll<List<E...>, List<Ov0, Ov...>> {
  using type = List<typename Substitute<E, List<Ov0, Ov...>>::type...>;
};

// ---- Type adapter (di::BindType, di::Template) -----------------------------
//
// A binding whose impl is `di::Template<Tmpl, Ps...>` is lowered to
// `Bind<I, Tmpl<T...>, Mods...>`, each T the type bound to its policy key. An
// Override of a policy key replaces the policy's type, not a binding. A
// template naming a policy no module binds stays as written: `di::Template` is
// a tag, so Tmpl is never instantiated with a placeholder, and the owner TU
// reports the policy. A scope's templates use its own policies and, for keys
// it does not bind, the enclosing modules' (detail/Analyze.h).

// The index of the first X equal to T; sizeof...(X) when there is none.
template <class T, class... X>
constexpr std::size_t indexIn(List<X...>) {
  const bool same[] = {__is_same(T, X)..., true};
  std::size_t i = 0;
  while (!same[i]) {
    ++i;
  }
  return i;
}

template <class L>
struct BindTypeKeys;
template <class... B>
struct BindTypeKeys<List<B...>> {
  using type = List<typename B::key...>;
};

// A di::Template binding with the module that declares it (as a binding, or
// as an Override's replacement), which diagnostics name.
template <class E, class Owner, bool IsOverride>
struct DeclaredTemplate {
  using entry = E;
  using owner = Owner;
  using key = typename E::key;
  static constexpr bool isOverride = IsOverride;
};

template <class E>
struct TemplateParams {
  using type = List<>;
};
template <class I, template <class...> class Tmpl, class... Ps, class... Mods>
struct TemplateParams<Bind<I, Template<Tmpl, Ps...>, Mods...>> {
  using type = List<Ps...>;
};
template <class E, class Owner, bool IsOverride>
struct TemplateParams<DeclaredTemplate<E, Owner, IsOverride>>
    : TemplateParams<E> {};
template <class L>
struct AllTemplateParams;
template <class... T>
struct AllTemplateParams<List<T...>> {
  using type =
      typename Concat<List<>, typename TemplateParams<T>::type...>::type;
};

template <class Ov>
struct OverrideKeyOf;
template <class K, class Impl, class... Mods>
struct OverrideKeyOf<Override<K, Impl, Mods...>> {
  using type = K;
  using impl = Impl;
  static constexpr bool hasMods = sizeof...(Mods) > 0;
};
template <class Impl>
struct IsTemplate : std::false_type {};
template <template <class...> class Tmpl, class... Ps>
struct IsTemplate<Template<Tmpl, Ps...>> : std::true_type {};
// The bindings that overrides with a di::Template impl put in place.
template <class L>
struct TemplateOverrides;
template <class... Ov>
struct TemplateOverrides<List<Ov...>> {
  using type = typename Concat<
      List<>,
      std::conditional_t<
          IsTemplate<typename OverrideKeyOf<Ov>::impl>::value,
          List<typename OverrideBind<Ov>::type>,
          List<>>...>::type;
};

// Overrides of policy keys apart from overrides of bindings.
template <bool HasPolicies, class Ovs, class PolicyKeys>
struct SplitOverrides {
  using bindings = Ovs;
  using policies = List<>;
};
template <class... Ov, class PolicyKeys>
struct SplitOverrides<true, List<Ov...>, PolicyKeys> {
  using bindings = typename Concat<
      List<>,
      std::conditional_t<
          Contains<typename OverrideKeyOf<Ov>::type, PolicyKeys>::value,
          List<>,
          List<Ov>>...>::type;
  using policies = typename Concat<
      List<>,
      std::conditional_t<
          Contains<typename OverrideKeyOf<Ov>::type, PolicyKeys>::value,
          List<Ov>,
          List<>>...>::type;
};

// Each BindType with the first override of its key applied.
template <bool Found, std::size_t I, class B, class Ovs>
struct PickPolicyOverride {
  using type = B;
};
template <std::size_t I, class B, class... Ov>
struct PickPolicyOverride<true, I, B, List<Ov...>> {
  using type = BindType<
      typename B::key,
      typename OverrideKeyOf<__type_pack_element<I, Ov...>>::impl>;
};
template <class B, class Ovs>
struct ResolveBindType;
template <class B, class... Ov>
struct ResolveBindType<B, List<Ov...>> {
  static constexpr std::size_t i =
      detail::firstTrue<OverridesKey<typename B::key, Ov>...>();
  using type =
      typename PickPolicyOverride<(i < sizeof...(Ov)), i, B, List<Ov...>>::type;
};
template <class L, class Ovs>
struct ResolveBindTypes;
template <class... B, class Ovs>
struct ResolveBindTypes<List<B...>, Ovs> {
  using type = List<typename ResolveBindType<B, Ovs>::type...>;
};

// The type bound to policy key P (void when none is).
template <class P, class BindTypes>
struct PolicyLookup;
template <class P, class... B>
struct PolicyLookup<P, List<B...>> {
  static constexpr std::size_t i =
      detail::indexIn<P>(List<typename B::key...>{});
  static constexpr bool found = i < sizeof...(B);
  using type = __type_pack_element<i, typename B::type..., void>;
};

template <bool Bound, class E, class BindTypes>
struct LowerTemplate;
template <
    class I,
    template <class...> class Tmpl,
    class... Ps,
    class... Mods,
    class BindTypes>
struct LowerTemplate<true, Bind<I, Template<Tmpl, Ps...>, Mods...>, BindTypes> {
  using type =
      Bind<I, Tmpl<typename PolicyLookup<Ps, BindTypes>::type...>, Mods...>;
};
template <class E, class BindTypes>
struct LowerTemplate<false, E, BindTypes> {
  using type = E;
};
template <class E, class BindTypes>
struct Lower {
  using type = E;
};
template <
    class I,
    template <class...> class Tmpl,
    class... Ps,
    class... Mods,
    class BindTypes>
struct Lower<Bind<I, Template<Tmpl, Ps...>, Mods...>, BindTypes>
    : LowerTemplate<
          (true && ... && PolicyLookup<Ps, BindTypes>::found),
          Bind<I, Template<Tmpl, Ps...>, Mods...>,
          BindTypes> {};
template <bool HasTemplates, class Nodes, class BindTypes>
struct LowerAll {
  using type = Nodes;
};
template <class... E, class BindTypes>
struct LowerAll<true, List<E...>, BindTypes> {
  using type = List<typename Lower<E, BindTypes>::type...>;
};

template <class L, class Owner, bool IsOverride>
struct DeclaredTemplates;
template <class... E, class Owner, bool IsOverride>
struct DeclaredTemplates<List<E...>, Owner, IsOverride> {
  using type = List<DeclaredTemplate<E, Owner, IsOverride>...>;
};
// M's own di::Template bindings, then its overrides' replacements.
template <class M>
struct TemplatesOf {
  using type = typename Concat<
      typename DeclaredTemplates<typename Own<M>::templates, M, false>::type,
      typename DeclaredTemplates<
          typename TemplateOverrides<typename Own<M>::overrides>::type,
          M,
          true>::type>::type;
};

template <class M>
struct Flatten;
// The policy keys of every scope in a module tree, nested scopes included:
// an override in the tree may target them.
template <class E>
struct ScopePolicyKeysOf {
  using type = List<>;
};
template <class S>
struct ScopePolicyKeysOf<Scope<S>> {
  using type = typename Flatten<S>::policyKeys;
};
template <class S>
struct ScopePolicyKeysOf<AsyncScope<S>> {
  using type = typename Flatten<S>::policyKeys;
};
template <class L>
struct ScopePolicyKeys;
template <class... E>
struct ScopePolicyKeys<List<E...>> {
  using type =
      typename Concat<List<>, typename ScopePolicyKeysOf<E>::type...>::type;
};

// The keys a module tree binds, named only when an override's di::Template
// may target a scope's key instead.
template <class E, EntryKind Kind = EntryKindOf<E>::value>
struct BoundKeyOf {
  using type = List<>;
};
template <class E>
struct BoundKeyOf<E, EntryKind::Binding> {
  using type = List<typename E::key>;
};
template <class E>
struct BoundKeyOf<E, EntryKind::Template> {
  using type = List<typename E::key>;
};
template <bool Needed, class Nodes>
struct BoundKeys {
  using type = List<>;
};
template <class... E>
struct BoundKeys<true, List<E...>> {
  using type = typename Concat<List<>, typename BoundKeyOf<E>::type...>::type;
};
// Templates checked against this tree's policies, apart from overrides' that
// replace a scope's key (each scope checks those against its own).
template <class Declared, class Bound>
struct SplitTemplates;
template <class... D, class Bound>
struct SplitTemplates<List<D...>, Bound> {
  using own = typename Concat<
      List<>,
      std::conditional_t<
          !D::isOverride || Contains<typename D::key, Bound>::value,
          List<D>,
          List<>>...>::type;
  using scoped = typename Concat<
      List<>,
      std::conditional_t<
          !D::isOverride || Contains<typename D::key, Bound>::value,
          List<>,
          List<D>>...>::type;
};

template <class L>
struct FlattenModules;
template <class... Ms>
struct FlattenModules<List<Ms...>> {
  // Every module's di::BindType entries, as written.
  using bindTypeEntries =
      typename Concat<List<>, typename Own<Ms>::bindTypes...>::type;
  using allOverrides = typename Concat<typename Own<Ms>::overrides...>::type;
  using declaredTemplates =
      typename Concat<List<>, typename TemplatesOf<Ms>::type...>::type;
  static constexpr bool hasTemplates = detail::size(declaredTemplates{}) > 0;
  using scopePolicyKeys = typename ScopePolicyKeys<
      typename Concat<List<>, typename Own<Ms>::scopes...>::type>::type;
  // Every key a policy override in this tree may name: its own policies,
  // its templates' and its scopes'.
  using policyKeys = typename Concat<
      typename BindTypeKeys<bindTypeEntries>::type,
      typename AllTemplateParams<declaredTemplates>::type,
      scopePolicyKeys>::type;
  // The keys a policy override needs a base among.
  using policyBaseKeys = typename Concat<
      typename BindTypeKeys<bindTypeEntries>::type,
      scopePolicyKeys>::type;
  using split = SplitOverrides<
      (detail::size(policyKeys{}) > 0),
      allOverrides,
      policyKeys>;
  using policyOverrides = typename split::policies;
  // The policies' types, overrides applied: one per di::BindType entry.
  using bindTypes =
      typename ResolveBindTypes<bindTypeEntries, policyOverrides>::type;
  using rawBases = typename Concat<typename Own<Ms>::nodes...>::type;
  static constexpr bool hasTemplateOverrides =
      detail::size(typename TemplateOverrides<allOverrides>::type{}) > 0;
  using splitTemplates = SplitTemplates<
      declaredTemplates,
      typename BoundKeys<hasTemplateOverrides, rawBases>::type>;
  using templates = typename splitTemplates::own;
  using scopeTemplates = typename splitTemplates::scoped;
  // The entries before overrides, templates instantiated: overrides are
  // checked against these (owner TU).
  using bases = typename LowerAll<hasTemplates, rawBases, bindTypes>::type;
  using overrides = typename split::bindings;
  using nodes = typename LowerAll<
      hasTemplateOverrides,
      typename SubstituteAll<bases, overrides>::type,
      bindTypes>::type;
  using instances = typename Concat<typename Own<Ms>::instances...>::type;
  using maySkip = typename Concat<List<>, typename Own<Ms>::maySkip...>::type;
  using policies = typename Concat<List<>, typename Own<Ms>::policies...>::type;
  static constexpr bool forTesting = detail::anyForTesting<Ms...>();
  using roots = std::conditional_t<
      forTesting,
      List<>,
      typename Concat<typename Own<Ms>::roots...>::type>;
  static constexpr bool syncOnly = detail::anySyncOnly<Ms...>();
  static constexpr bool hasScopes = detail::anyScopes<Ms...>();
  static constexpr bool hasSelects = detail::anySelects<Ms...>();
  using badEntry = typename FirstBadEntry<Ms...>::entry;
  using badEntryModule = typename FirstBadEntry<Ms...>::module;
  // The separately compiled submodules, each once.
  using units = typename Concat<List<>, typename UnitOf<Ms>::type...>::type;
  static constexpr bool hasUnits = detail::size(units{}) > 0;
};

// A scope entry bound to its chain of enclosing modules (outermost first),
// whose overrides reach the scope's keys and whose keys it reads.
template <class S, ScopeKind Kind, class Ancestors>
struct ScopeEntry {};

template <class E, class Ancestors>
struct ScopeIn {
  using type = E;
};
template <class S, class Ancestors>
struct ScopeIn<Scope<S>, Ancestors> {
  using type = ScopeEntry<S, ScopeKind::Sync, Ancestors>;
};
template <class S, class Ancestors>
struct ScopeIn<AsyncScope<S>, Ancestors> {
  using type = ScopeEntry<S, ScopeKind::Async, Ancestors>;
};
template <bool HasScopes, class Nodes, class Ancestors>
struct ScopesIn {
  using type = Nodes;
};
template <class... E, class Ancestors>
struct ScopesIn<true, List<E...>, Ancestors> {
  using type = List<typename ScopeIn<E, Ancestors>::type...>;
};

template <class M, class Modules>
struct FlattenOf : FlattenModules<Modules> {
  using nodes = typename ScopesIn<
      FlattenModules<Modules>::hasScopes,
      typename FlattenModules<Modules>::nodes,
      List<M>>::type;
};
template <class M>
struct Flatten : FlattenOf<M, typename VisitModule<M, List<>>::type> {};

} // namespace detail

template <class M>
inline constexpr bool IsSyncOnly = detail::Flatten<M>::syncOnly;

} // namespace facebook::di
