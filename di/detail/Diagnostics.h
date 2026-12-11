/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Diagnostics as constexpr data. message_v<M> is evaluated only in the failing
// branch of the Container constructor's `if constexpr`, so a correct module
// never pays for rendering, and tests can compare the text directly.

#include <bit>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <type_traits>

#include <di/Bind.h>
#include <di/Module.h>
#include <di/detail/Aggregate.h>
#include <di/detail/Analyze.h>
#include <di/detail/Checks.h>
#include <di/detail/DisplayName.h>
#include <di/detail/List.h>
#include <di/detail/Recipe.h>
#include <di/detail/Request.h>
#include <di/detail/TypeName.h>

namespace facebook::di::detail {

// Clang: "... valueName() [V = <value>]"; GCC: "... [with auto V = <value>]".
template <auto V>
consteval std::string_view valueName() {
  const std::string_view f = __PRETTY_FUNCTION__;
  const std::size_t begin = f.find("V = ") + 4;
  return f.substr(begin, f.find_first_of(";]", begin) - begin);
}

template <auto F>
constexpr void appendAsyncFactoryOf(Message& m, CoFn<F>*) {
  m << "`di::CoFn<" << valueName<F>() << ">`";
}
template <class X>
constexpr void appendAsyncFactoryOf(Message&, X*) {}

// Inert entries never carry an error; their names are only listed.
template <class... A>
constexpr void appendCtorArgsOf(Message& m, Ctor<A...>*) {
  const std::string_view names[] = {displayName<A>()..., {}};
  for (std::size_t i = 0; i < sizeof...(A); ++i) {
    if (i != 0) {
      m << ", ";
    }
    m.quoted(names[i]);
  }
}
template <class X>
constexpr void appendCtorArgsOf(Message&, X*) {}

// The first entry of a recipe's request list that is not a request:
// "`int` (field 1)".
template <class... T>
constexpr void
appendFirstNonRequest(Message& m, std::string_view kind, List<T...>) {
  const bool ok[] = {IsRequest<T>..., false};
  const std::string_view names[] = {displayName<T>()..., {}};
  std::uint32_t i = 0;
  while (ok[i]) {
    ++i;
  }
  m.quoted(names[i]) << " (" << kind << " " << i << ")";
}
template <class F>
struct ByValue {
  using type = std::remove_cvref_t<F>;
};
template <class R, FixedString Name>
struct ByValue<Named<R, Name>> {
  using type = Named<std::remove_cvref_t<R>, Name>;
};

// "field 0 is `const std::shared_ptr<T> &`, ..." plus its fix line.
template <class... F>
constexpr void appendTemporaryField(Message& m, List<F...>) {
  const bool binds[] = {bindsTemporary<F>..., true};
  const std::string_view names[] = {displayName<F>()..., {}};
  const std::string_view values[] = {
      displayName<typename ByValue<F>::type>()..., {}};
  std::uint32_t i = 0;
  while (!binds[i]) {
    ++i;
  }
  m << " field " << i << " is ";
  m.quoted(names[i]) << ", a reference that would bind a temporary\n";
  m << "  fix:  declare the field ";
  m.quoted(values[i]) << ", by value\n";
}

template <class E>
constexpr void appendExecutionModOf(Message& m, On<E>*) {
  m << "`di::On<" << displayName<E>() << ">`";
}
constexpr void appendExecutionModOf(Message& m, Parallel*) {
  m << "`di::Parallel`";
}
constexpr void appendExecutionModOf(Message& m, Blocking*) {
  m << "`di::Blocking`";
}
template <class X>
constexpr void appendExecutionModOf(Message&, X*) {}

template <class... A>
constexpr void appendBadRequestOf(Message& m, Ctor<A...>*) {
  appendFirstNonRequest(m, "parameter", List<A...>{});
}
template <auto F>
constexpr void appendBadRequestOf(Message& m, Fn<F>*) {
  appendFirstNonRequest(m, "parameter", typename FnTraitsOf<F>::params{});
}
template <auto F>
constexpr void appendBadRequestOf(Message& m, CoFn<F>*) {
  appendFirstNonRequest(m, "parameter", typename FnTraitsOf<F>::params{});
}
template <auto Pick, class I, std::size_t N>
constexpr void appendBadRequestOf(Message& m, Choose<Pick, I, N>*) {
  appendFirstNonRequest(m, "parameter", typename FnTraitsOf<Pick>::params{});
}
// An alternative's bad request is rendered from the alternative's binding.
template <class I, class... Alts>
constexpr void appendBadRequestOf(Message&, Alternatives<I, Alts...>*) {}

// The name after the last `::` outside template arguments.
constexpr std::string_view unqualifiedName(std::string_view name) {
  std::size_t depth = 0;
  std::size_t start = 0;
  for (std::size_t i = 0; i + 1 < name.size(); ++i) {
    if (name[i] == '<') {
      ++depth;
    } else if (name[i] == '>') {
      --depth;
    } else if (depth == 0 && name[i] == ':' && name[i + 1] == ':') {
      start = i + 2;
    }
  }
  return name.substr(start);
}
template <class... A>
constexpr void appendFactoryArgs(Message& m, List<A...>) {
  ((m << ", " << displayName<A>()), ...);
}

template <class Node>
struct NodeNames {
  static constexpr std::string_view key() {
    return typeName<Node>();
  }
  static constexpr void appendBadRequest(Message&) {}
  static constexpr void appendTemporaryField(Message&) {}
  static constexpr std::string_view impl() {
    return typeName<Node>();
  }
  static constexpr std::string_view recipeSubject() {
    return typeName<Node>();
  }
  static constexpr bool suggestCtor() {
    return false;
  }
  static constexpr void appendCtorArgs(Message&) {}
  static constexpr void appendAsyncFactory(Message&) {}
  static constexpr std::string_view depsName() {
    return {};
  }
  static constexpr ModError modError() {
    return ModError::None;
  }
  static constexpr void appendExecutionMod(Message&) {}
  static constexpr std::string_view productName() {
    return {};
  }
  static constexpr void appendStorageMod(Message&) {}
  static constexpr void appendFactoryCtor(Message&) {}
  static constexpr std::string_view onKeyName() {
    return {};
  }
};
// The aggregate whose fields a recipe error is about: the impl itself, its
// Deps, or the Deps its constructor takes; void when there is none, or when
// this TU cannot see the impl.
template <class Impl>
consteval auto fieldsSubject() {
  if constexpr (!CompleteType<Impl>) {
    return std::type_identity<void>{};
  } else if constexpr (isDecomposableAggregate<Impl>) {
    return std::type_identity<Impl>{};
  } else if constexpr (HasDeps<Impl>) {
    return std::type_identity<typename Impl::Deps>{};
  } else {
    return std::type_identity<CtorDepsOf<Impl>>{};
  }
}
template <class Impl>
using FieldsSubject = typename decltype(detail::fieldsSubject<Impl>())::type;
template <class Impl>
inline constexpr bool hasFieldsSubject =
    isDecomposableAggregate<FieldsSubject<Impl>>;
// The recipe modifier diagnostics describe: a probed recipe's recovered
// di::Ctor (void when Impl::Deps won, as for a deduced recipe), else the
// binding's own.
template <class B>
struct DescribedRecipeMod;
template <class I, class Impl, class... Mods>
struct DescribedRecipeMod<Bind<I, Impl, Mods...>> {
  using type = typename FirstRecipeMod<Mods...>::type;
};
template <class I, class Impl, class... Mods>
  requires requires { typename RecipeOf<Bind<I, Impl, Mods...>>::probed; }
struct DescribedRecipeMod<Bind<I, Impl, Mods...>> {
  using type = typename RecipeOf<Bind<I, Impl, Mods...>>::probed;
};
// What a di::Probe error adds (0 for every other node): the arities found, or
// the parameter not recovered.
template <class Node>
struct ProbeDetailOf {
  static constexpr std::uint32_t value = 0;
};
template <class I, class Impl, class... Mods>
  requires requires { RecipeOf<Bind<I, Impl, Mods...>>::probeDetail; }
struct ProbeDetailOf<Bind<I, Impl, Mods...>> {
  static constexpr std::uint32_t value =
      RecipeOf<Bind<I, Impl, Mods...>>::probeDetail;
};

template <class I, class Impl, class... Mods>
struct NodeNames<Bind<I, Impl, Mods...>> {
  static constexpr std::string_view key() {
    return displayName<I>();
  }
  static constexpr std::string_view impl() {
    return typeName<Impl>();
  }
  // The type whose fields an aggregate-related error is about.
  static constexpr std::string_view recipeSubject() {
    if constexpr (std::is_void_v<FieldsSubject<Impl>>) {
      return typeName<Impl>();
    } else {
      return typeName<FieldsSubject<Impl>>();
    }
  }
  static constexpr bool suggestCtor() {
    return RecipeOf<Bind<I, Impl, Mods...>>::suggestCtor;
  }
  // The recipe modifier is looked up only here, on the failure path.
  static constexpr void appendCtorArgs(Message& m) {
    using Mod = typename DescribedRecipeMod<Bind<I, Impl, Mods...>>::type;
    appendCtorArgsOf(m, static_cast<Mod*>(nullptr));
  }
  static constexpr void appendAsyncFactory(Message& m) {
    using Mod = typename DescribedRecipeMod<Bind<I, Impl, Mods...>>::type;
    appendAsyncFactoryOf(m, static_cast<Mod*>(nullptr));
  }
  static constexpr void appendBadRequest(Message& m) {
    using Mod = typename DescribedRecipeMod<Bind<I, Impl, Mods...>>::type;
    if constexpr (!std::is_void_v<Mod>) {
      appendBadRequestOf(m, static_cast<Mod*>(nullptr));
    } else if constexpr (hasFieldsSubject<Impl>) {
      appendFirstNonRequest(m, "field", FieldTypes<FieldsSubject<Impl>>{});
    }
  }
  // Both render only for aggregates or Deps; every recipe error instantiates
  // them, and decomposing a class with private fields is a hard error.
  static constexpr void appendTemporaryField(Message& m) {
    if constexpr (hasFieldsSubject<Impl>) {
      detail::appendTemporaryField(m, FieldTypes<FieldsSubject<Impl>>{});
    }
  }
  static constexpr std::string_view depsName() {
    if constexpr (CompleteType<Impl> && HasDeps<Impl>) {
      return typeName<typename Impl::Deps>();
    } else {
      return {};
    }
  }
  static constexpr ModError modError() {
    return NodeInfo<Bind<I, Impl, Mods...>>::modError;
  }
  // `di::Factory<std::unique_ptr<I>(Args...)>` for a factory binding.
  static constexpr std::string_view uncountedFactoryName() {
    if constexpr (FactoryKey<KeyObject<I>>::value) {
      return displayName<typename FactoryKey<KeyObject<I>>::uncounted>();
    } else {
      return {};
    }
  }
  // What a transient product is held as.
  static constexpr std::string_view productName() {
    if constexpr (FactoryKey<KeyObject<I>>::value) {
      return displayName<typename FactoryKey<KeyObject<I>>::product>();
    } else {
      return displayName<KeyObject<I>>();
    }
  }
  static constexpr void appendExecutionMod(Message& m) {
    (appendExecutionModOf(m, static_cast<Mods*>(nullptr)), ...);
  }
  static constexpr void appendStorageMod(Message& m) {
    if constexpr ((false || ... || std::is_same_v<Mods, Inline>)) {
      m << "`di::Inline`";
    } else {
      m << "`di::Transient`";
    }
  }
  // `Conn(Conn::Deps, Endpoint)` for a factory binding.
  static constexpr void appendFactoryCtor(Message& m) {
    if constexpr (FactoryKey<KeyObject<I>>::value) {
      const std::string_view impl = unqualifiedName(typeName<Impl>());
      m << impl << "(" << impl << "::Deps";
      detail::appendFactoryArgs(m, typename FactoryKey<KeyObject<I>>::args{});
      m << ")";
    }
  }
  static constexpr std::string_view onKeyName() {
    using E = typename NodeInfo<Bind<I, Impl, Mods...>>::onKey;
    if constexpr (std::is_void_v<E>) {
      return {};
    } else {
      return displayName<E>();
    }
  }
};
template <class T>
struct NodeNames<InstanceNode<T>> {
  static constexpr std::string_view key() {
    return displayName<T>();
  }
  static constexpr std::string_view impl() {
    return displayName<T>();
  }
  static constexpr std::string_view recipeSubject() {
    return displayName<T>();
  }
  static constexpr bool suggestCtor() {
    return false;
  }
  static constexpr void appendCtorArgs(Message&) {}
  static constexpr void appendBadRequest(Message&) {}
  static constexpr void appendTemporaryField(Message&) {}
  static constexpr void appendAsyncFactory(Message&) {}
  static constexpr std::string_view depsName() {
    return {};
  }
  static constexpr ModError modError() {
    return ModError::None;
  }
  static constexpr void appendExecutionMod(Message&) {}
  static constexpr std::string_view productName() {
    return {};
  }
  static constexpr void appendStorageMod(Message&) {}
  static constexpr void appendFactoryCtor(Message&) {}
  static constexpr std::string_view onKeyName() {
    return {};
  }
};

template <class T>
struct NodeNames<Absent<T>> : NodeNames<InstanceNode<T>> {};

template <class Key, class Target>
struct NodeNames<Alias<Key, Target>> {
  static constexpr std::string_view key() {
    return displayName<Key>();
  }
  static constexpr std::string_view impl() {
    return typeName<Alias<Key, Target>>();
  }
  static constexpr std::string_view recipeSubject() {
    return displayName<Key>();
  }
  static constexpr void appendBadRequest(Message&) {}
  static constexpr void appendTemporaryField(Message&) {}
  static constexpr void appendAsyncFactory(Message&) {}
};
template <class Key, auto Member>
struct NodeNames<Project<Key, Member>> {
  static constexpr std::string_view key() {
    return displayName<Key>();
  }
  static constexpr std::string_view impl() {
    return typeName<Project<Key, Member>>();
  }
  static constexpr std::string_view recipeSubject() {
    return displayName<Key>();
  }
  static constexpr void appendBadRequest(Message&) {}
  static constexpr void appendTemporaryField(Message&) {}
  static constexpr void appendAsyncFactory(Message&) {}
};
template <class Original, class Owner>
struct NodeNames<AliasNode<Original, Owner>> : NodeNames<Original> {};
template <class T>
struct NodeNames<SeedNode<T>> : NodeNames<InstanceNode<T>> {};
template <class K, class Origin>
struct NodeNames<ParentRef<K, Origin>> : NodeNames<InstanceNode<K>> {};
template <class K>
struct NodeNames<ImportNode<K>> : NodeNames<InstanceNode<K>> {};
template <class U, class E>
struct NodeNames<UnitExportNode<U, E>>
    : NodeNames<InstanceNode<typename E::key>> {
  static constexpr std::string_view impl() {
    return typeName<typename E::impl>();
  }
  static constexpr std::string_view recipeSubject() {
    return typeName<typename E::impl>();
  }
};
template <class S, ScopeKind Kind, class Ancestors>
struct NodeNames<ScopeEntry<S, Kind, Ancestors>>
    : NodeNames<InstanceNode<ScopeFactoryKey<S, Kind>>> {
  static constexpr std::string_view impl() {
    return typeName<S>();
  }
  static constexpr std::string_view recipeSubject() {
    return typeName<S>();
  }
};

// The unit serving a composing module's export node; empty for other nodes.
template <class Node>
struct UnitOfNode {
  static constexpr std::string_view name() {
    return {};
  }
};
template <class U, class E>
struct UnitOfNode<UnitExportNode<U, E>> {
  static constexpr std::string_view name() {
    return typeName<U>();
  }
};
template <class Node>
constexpr std::string_view unitNameOf() {
  return UnitOfNode<Node>::name();
}
// Whether node `i` is a unit's export node; false for indices past the end
// (kNone), so `if constexpr` conditions can test it safely.
template <class... Node>
consteval bool unitExportAt(List<Node...>, std::uint32_t i) {
  const bool unit[] = {nodeIsUnitExport<Node>()..., false};
  return i < sizeof...(Node) && unit[i];
}

template <class Original>
struct IsProject : std::false_type {};
template <class Key, auto Member>
struct IsProject<Project<Key, Member>> : std::true_type {};

template <class Node>
constexpr std::string_view nodeKeyNameOf() {
  return NodeNames<Node>::key();
}
template <class Node>
constexpr std::string_view nodeImplNameOf() {
  return NodeNames<Node>::impl();
}

template <class M>
struct IsUnitPlan : std::false_type {};
template <class M>
struct IsUnitPlan<UnitModule<M>> : std::true_type {
  using unit = M;
};

// How diagnostics name a module: a scope plan is named after its scope, a
// unit's plan after the unit.
template <class M>
consteval std::string_view moduleName() {
  if constexpr (IsScopeModule<M>::value) {
    return typeName<typename IsScopeModule<M>::scope>();
  } else if constexpr (IsUnitPlan<M>::value) {
    return typeName<typename IsUnitPlan<M>::unit>();
  } else {
    return typeName<M>();
  }
}

template <class K>
struct ScopeOfFactory;
template <class S, class... Seeds>
struct ScopeOfFactory<ScopeFactory<S(Seeds...)>> {
  using scope = S;
};
template <class S, class... Seeds>
struct ScopeOfFactory<AsyncScopeFactory<S(Seeds...)>> {
  using scope = S;
};
template <class Node>
struct ScopeOfEntry {
  using type = void;
};
template <class S, ScopeKind Kind, class Ancestors>
struct ScopeOfEntry<ScopeEntry<S, Kind, Ancestors>> {
  using type = S;
};

// The scope factory key M declares for the scope K names, when K names a
// scope factory with other seeds; empty otherwise.
template <class K, class... Node>
consteval std::string_view declaredScopeFactory(List<Node...>) {
  if constexpr (requires { typename ScopeOfFactory<K>::scope; }) {
    using S = typename ScopeOfFactory<K>::scope;
    const bool same[] = {
        std::is_same_v<typename ScopeOfEntry<Node>::type, S>..., false};
    const std::string_view names[] = {nodeKeyNameOf<Node>()..., {}};
    for (std::size_t i = 0; i < sizeof...(Node); ++i) {
      if (same[i]) {
        return names[i];
      }
    }
  }
  return {};
}

// The factory key of the scope (searched like firstScopeBinding) whose own
// nodes bind K.
template <class K, class... Node>
consteval std::string_view firstScopeFactory(List<Node...>);
template <class Node, class K>
struct ScopeFactoryBinding {
  static constexpr std::string_view factory{};
};
template <class S, ScopeKind Kind, class Ancestors, class K>
struct ScopeFactoryBinding<ScopeEntry<S, Kind, Ancestors>, K> {
  using Own = ScopeOwn<S, Ancestors, Kind>;
  static consteval std::string_view find() {
    if (detail::findKey<Keys<Own>::N, K>(Keys<Own>::table.e) != kNone) {
      return displayName<ScopeFactoryKey<S, Kind>>();
    }
    return detail::firstScopeFactory<K>(NodesOf<Own>{});
  }
  static constexpr std::string_view factory = find();
};
template <class K, class... Node>
consteval std::string_view firstScopeFactory(List<Node...>) {
  const std::string_view found[] = {
      ScopeFactoryBinding<Node, K>::factory..., {}};
  for (const std::string_view f : found) {
    if (!f.empty()) {
      return f;
    }
  }
  return {};
}

template <class... P>
consteval std::string_view policyRuleAt(List<P...>, std::size_t i) {
  const std::string_view rules[] = {std::string_view(P::rule)..., {}};
  return rules[i];
}
template <class... A>
consteval std::string_view typeNameAt(List<A...>, std::size_t i) {
  const std::string_view names[] = {typeName<A>()..., {}};
  return names[i];
}

// Where a request a scope forwards to its parent comes from: the innermost
// node that makes it, and the scope that node lives in.
struct RequestOrigin {
  std::string_view impl;
  std::string_view scope;
  // Whether a scope nested in the requester's own lifetime binds the key: the
  // requester outlives that scope, so it can take what it needs from it as a
  // method argument.
  bool keyBoundBelow = false;
};
// X is a key, or with Exact a request type (a key read with one shape).
template <class Node, class X, bool Exact>
constexpr bool nodeMakesRequest() {
  return []<class... R>(List<R...>) {
    if constexpr (Exact) {
      return (false || ... || std::is_same_v<R, X>);
    } else {
      return (
          false || ... || std::is_same_v<typename RequestTraits<R>::key, X>);
    }
  }(typename NodeInfo<Node>::edges{});
}
template <class X, bool Exact, class... Node>
consteval std::uint32_t firstRequester(List<Node...>) {
  const bool requests[] = {nodeMakesRequest<Node, X, Exact>()..., true};
  std::uint32_t i = 0;
  while (!requests[i]) {
    ++i;
  }
  return i;
}
// A requester directly in a module: any scope binding the key is nested in it.
template <class Node, class X, bool Exact = false>
struct OriginOf {
  static constexpr RequestOrigin value{nodeImplNameOf<Node>(), {}, true};
};
template <class S, ScopeKind Kind, class Ancestors, class X, bool Exact>
struct OriginOf<ScopeEntry<S, Kind, Ancestors>, X, Exact> {
  using Nodes = NodesOf<ScopeOwn<S, Ancestors, Kind>>;
  static constexpr std::uint32_t at = detail::firstRequester<X, Exact>(Nodes{});
  using Requester = typename NodeAt<Nodes, at>::type;
  static consteval RequestOrigin find() {
    if constexpr (!std::is_void_v<typename ScopeModuleOf<Requester>::type>) {
      return OriginOf<Requester, X, Exact>::value;
    } else if constexpr (Exact) {
      return {nodeImplNameOf<Requester>(), typeName<S>(), false};
    } else {
      return {
          nodeImplNameOf<Requester>(),
          typeName<S>(),
          !detail::firstScopeBinding<X>(Nodes{}).empty()};
    }
  }
  static constexpr RequestOrigin value = find();
};

// The key of the di::Select a node belongs to (its key node or its
// selector); empty for any other node.
template <class Node>
struct SelectKeyNameOf {
  static consteval std::string_view get() {
    return {};
  }
};
template <class I, class Impl, class... Mods>
  requires(false || ... || IsAlternativesMod<Mods>::value)
struct SelectKeyNameOf<Bind<I, Impl, Mods...>> {
  static consteval std::string_view get() {
    return displayName<I>();
  }
};
template <class I, auto Pick, std::size_t N>
struct SelectKeyNameOf<Bind<SelectorOf<I>, ChoiceOf<I>, Choose<Pick, I, N>>> {
  static consteval std::string_view get() {
    return displayName<I>();
  }
};
template <class... Node>
consteval std::string_view
selectKeyNameAt(List<Node...>, std::uint32_t a, std::uint32_t b) {
  const std::string_view names[] = {SelectKeyNameOf<Node>::get()..., {}};
  constexpr std::uint32_t n = sizeof...(Node);
  if (a < n && !names[a].empty()) {
    return names[a];
  }
  return b < n ? names[b] : std::string_view{};
}

template <class Node, class K>
consteval bool hasAlternative() {
  if constexpr (requires { NodeInfo<Node>::recipe::kAlternatives; }) {
    for (const std::string_view name : NodeInfo<Node>::recipe::names) {
      if (name == typeName<K>()) {
        return true;
      }
    }
  }
  return false;
}
// The first di::Select node one of whose alternatives is impl K; kNone when
// there is none.
template <class K, class... Node>
consteval std::uint32_t selectOfAlternative(List<Node...>) {
  const bool has[] = {hasAlternative<Node, K>()..., true};
  std::uint32_t i = 0;
  while (!has[i]) {
    ++i;
  }
  return i == sizeof...(Node) ? kNone : i;
}

template <class Node>
consteval std::string_view kindWord() {
  if constexpr (NodeKey<Node>::isTransient) {
    return "`di::Transient`";
  } else if constexpr (NodeKey<Node>::isInline) {
    return "`di::Inline`";
  } else if constexpr (IsAbsentEntry<Node>::value) {
    return "`di::Absent`";
  } else {
    return "shared";
  }
}

// The node making request `Request` of Requester: itself, or for a scope node
// (whose requests are its scoped nodes' parent reads) the scoped node.
template <class Requester, std::uint32_t Request>
consteval void appendRequester(Message& m, std::string_view impl) {
  if constexpr (std::is_void_v<typename ScopeModuleOf<Requester>::type>) {
    m.quoted(impl);
  } else {
    using R =
        typename NodeAt<typename NodeInfo<Requester>::edges, Request>::type;
    constexpr RequestOrigin origin = OriginOf<Requester, R, true>::value;
    m.quoted(origin.impl) << " in scope ";
    m.quoted(origin.scope);
  }
}

template <class R>
constexpr std::string_view requestKeyName() {
  return displayName<typename RequestTraits<R>::key>();
}
template <class K>
constexpr std::string_view keyName() {
  return displayName<K>();
}

template <class... R>
constexpr std::string_view requestKeyNameAt(List<R...>, std::uint32_t k) {
  const std::string_view names[] = {requestKeyName<R>()..., {}};
  return names[k];
}
template <class... R>
constexpr std::string_view requestTypeNameAt(List<R...>, std::uint32_t k) {
  const std::string_view names[] = {displayName<R>()..., {}};
  return names[k];
}
template <class... K>
constexpr std::string_view keyNameAt(List<K...>, std::uint32_t k) {
  const std::string_view names[] = {keyName<K>()..., {}};
  return names[k];
}

// Paths longer than five elements keep the first three and the last two.
constexpr void appendPath(
    Message& m,
    const std::string_view* names,
    std::uint32_t count,
    std::uint32_t nodes) {
  m << "  path: ";
  if (count <= 5) {
    for (std::uint32_t i = 0; i < count; ++i) {
      if (i != 0) {
        m << " -> ";
      }
      m.quoted(names[i]);
    }
  } else {
    m.quoted(names[0]) << " -> ";
    m.quoted(names[1]) << " -> ";
    m.quoted(names[2]) << " -> ... -> ";
    m.quoted(names[count - 2]) << " -> ";
    m.quoted(names[count - 1]) << " (" << nodes << " nodes)";
  }
  m << "\n";
}

template <std::size_t N, std::size_t E>
consteval std::uint32_t
pathToTop(const Plan<N, E>& p, std::uint32_t from, std::uint32_t* path) {
  std::uint32_t consumerBegin[N + 2]{};
  std::uint32_t cursor[N + 1]{};
  std::uint32_t consumers[E + 1]{};
  for (std::size_t n = 0; n < N; ++n) {
    for (auto e = p.depBegin[n]; e < p.depBegin[n + 1]; ++e) {
      ++consumerBegin[p.deps[e] + 1];
    }
  }
  for (std::size_t n = 0; n < N; ++n) {
    consumerBegin[n + 1] += consumerBegin[n];
    cursor[n] = consumerBegin[n];
  }
  for (std::size_t n = 0; n < N; ++n) {
    for (auto e = p.depBegin[n]; e < p.depBegin[n + 1]; ++e) {
      consumers[cursor[p.deps[e]]++] = static_cast<std::uint32_t>(n);
    }
  }
  std::uint32_t towardError[N + 1]{};
  bool seen[N + 1]{};
  std::uint32_t queue[N + 1]{};
  std::uint32_t tail = 0;
  queue[tail++] = from;
  seen[from] = true;
  std::uint32_t top = from;
  for (std::uint32_t head = 0; head < tail; ++head) {
    const std::uint32_t n = queue[head];
    if (consumerBegin[n] == consumerBegin[n + 1]) {
      top = n;
      break;
    }
    for (auto e = consumerBegin[n]; e < consumerBegin[n + 1]; ++e) {
      if (!seen[consumers[e]]) {
        seen[consumers[e]] = true;
        towardError[consumers[e]] = n;
        queue[tail++] = consumers[e];
      }
    }
  }
  std::uint32_t len = 0;
  for (std::uint32_t n = top; n != from; n = towardError[n]) {
    path[len++] = n;
  }
  path[len++] = from;
  return len;
}

template <class Node>
constexpr void
renderRecipeError(Message& m, std::string_view key, std::string_view impl);
template <class Node>
constexpr void
renderModError(Message& m, std::string_view key, std::string_view impl);

template <class T>
concept IsComplete = requires { sizeof(T); };

// The keys that still share the overridden node's object: same owner before
// overrides, keyed, and not overridden themselves.
template <class M, class... Node, class... Ov>
consteval void appendSplitSiblings(
    Message& m,
    std::uint32_t node,
    List<Node...>,
    List<Ov...>) {
  constexpr std::size_t N = sizeof...(Node);
  const std::string_view keys[N + 1] = {nodeKeyNameOf<Node>()..., {}};
  const bool keyed[N + 1] = {nodeIsKeyed<Node>()..., false};
  const std::uint32_t bases[] = {detail::overrideBase<M, Ov>()..., kNone};
  const auto& owner = BaseIdentitiesFor<M>::table.owner;
  const char* separator = "";
  for (std::uint32_t n = 0; n < N; ++n) {
    bool overridden = false;
    for (const std::uint32_t b : bases) {
      overridden = overridden || b == n;
    }
    if (n != node && keyed[n] && owner[n] == owner[node] && !overridden &&
        !detail::followsKey(BaseIdentitiesFor<M>::table, n, node)) {
      m << separator;
      m.quoted(keys[n]);
      separator = ", ";
    }
  }
}
template <class M, class... Node>
consteval std::string_view baseImplName(std::uint32_t n, List<Node...>) {
  const std::string_view impls[] = {nodeImplNameOf<Node>()..., {}};
  return impls[BaseIdentitiesFor<M>::table.owner[n]];
}

template <class T>
struct TemplateOf;
template <class I, template <class...> class Tmpl, class... Ps, class... Mods>
struct TemplateOf<Bind<I, Template<Tmpl, Ps...>, Mods...>> {
  static consteval std::string_view name() {
    return templateName<Tmpl>();
  }
};
template <class E, class Owner, bool IsOverride>
struct TemplateOf<DeclaredTemplate<E, Owner, IsOverride>> : TemplateOf<E> {};

template <class M>
consteval void appendBindTypeError(Message& m, std::string_view module) {
  constexpr BindTypeCheck check = PlanFor<M>::bindTypeCheck;
  using Policies = typename Flatten<M>::policyOverrides;
  if constexpr (check.kind == ErrorKind::BindTypeDuplicate) {
    using Entries = typename Flatten<M>::bindTypeEntries;
    using First = typename NodeAt<Entries, check.first>::type;
    using Second = typename NodeAt<Entries, check.second>::type;
    const std::string_view key = typeName<typename First::key>();
    m << "di: policy ";
    m.quoted(key) << " is bound twice in ";
    m.quoted(module) << " (to ";
    m.quoted(typeName<typename First::type>()) << " and to ";
    m.quoted(typeName<typename Second::type>()) << ")\n";
    m << "  fix:  keep one `di::BindType`, or replace it in a harness with "
         "`di::Override<"
      << key << ", Type>`\n";
  } else if constexpr (check.kind == ErrorKind::PolicyKeyBound) {
    using Entry =
        typename NodeAt<typename Flatten<M>::bindTypeEntries, check.first>::
            type;
    m << "di: ";
    m.quoted(typeName<typename Entry::key>())
        << " is both a policy (`di::BindType`) and a bound key in ";
    m.quoted(module) << "\n";
    m << "  fix:  bind the policy to a separate tag type\n";
  } else if constexpr (check.kind == ErrorKind::PolicyOverrideModifiers) {
    using Ov = OverrideKeyOf<typename NodeAt<Policies, check.first>::type>;
    const std::string_view key = typeName<typename Ov::type>();
    const std::string_view impl = typeName<typename Ov::impl>();
    m << "di: `di::Override<" << key << ", " << impl << ", ...>` in ";
    m.quoted(module) << " overrides policy ";
    m.quoted(key) << ", which takes no modifiers\n";
    m << "  fix:  use `di::Override<" << key << ", " << impl << ">`\n";
  } else if constexpr (check.kind == ErrorKind::PolicyOverrideWithoutBase) {
    using Ov = OverrideKeyOf<typename NodeAt<Policies, check.first>::type>;
    const std::string_view key = typeName<typename Ov::type>();
    const std::string_view impl = typeName<typename Ov::impl>();
    m << "di: `di::Override<" << key << ", " << impl << ">` in ";
    m.quoted(module) << " overrides nothing: no module binds policy ";
    m.quoted(key) << "\n";
    m << "  fix:  use `di::BindType<" << key << ", " << impl << ">`\n";
  } else if constexpr (check.kind == ErrorKind::DuplicateOverride) {
    using First = OverrideKeyOf<typename NodeAt<Policies, check.first>::type>;
    using Second = OverrideKeyOf<typename NodeAt<Policies, check.second>::type>;
    const std::string_view key = typeName<typename First::type>();
    m << "di: policy ";
    m.quoted(key) << " is overridden twice in ";
    m.quoted(module) << " (with ";
    m.quoted(typeName<typename First::impl>()) << " and with ";
    m.quoted(typeName<typename Second::impl>()) << ")\n";
    m << "  fix:  keep one `di::Override<" << key << ", ...>`\n";
  } else if constexpr (check.kind == ErrorKind::PolicyUnbound) {
    using Templates = typename Concat<
        typename Flatten<M>::templates,
        typename Flatten<M>::scopeTemplates>::type;
    using T = typename NodeAt<Templates, check.first>::type;
    using P =
        typename NodeAt<typename TemplateParams<T>::type, check.second>::type;
    const std::string_view policy = typeName<P>();
    m << "di: ";
    m.quoted(displayName<typename T::key>())
        << (T::isOverride ? " (overridden in " : " (bound in ");
    m.quoted(typeName<typename T::owner>()) << ") instantiates ";
    m.quoted(TemplateOf<T>::name()) << " with policy ";
    m.quoted(policy) << ", which no module binds\n";
    m << "  fix:  add `di::BindType<" << policy << ", Type>` to a module of ";
    m.quoted(module) << "\n";
  } else {
    static_assert(false, "di: a type adapter error without a message");
  }
}

template <class M, class... Node>
consteval Message render(List<Node...>) {
  constexpr std::size_t N = sizeof...(Node);
  constexpr auto& p = PlanFor<M>::value;
  const std::string_view keys[N + 1] = {nodeKeyNameOf<Node>()..., {}};
  const std::string_view impls[N + 1] = {nodeImplNameOf<Node>()..., {}};
  const std::string_view module = moduleName<M>();
  Message m;

  if constexpr (!PlanFor<M>::entriesOk) {
    using Entry = typename Flatten<M>::badEntry;
    const std::string_view in = typeName<typename Flatten<M>::badEntryModule>();
    m << "di: ";
    if constexpr (IsComplete<Entry>) {
      m.quoted(typeName<Entry>()) << " is not a module entry in ";
      m.quoted(in) << "\n";
      m << "  fix:  list `di::Bind`, `di::Instance`, `di::Roots`, "
           "`di::SyncOnly` or a module\n";
    } else {
      m.quoted(typeName<Entry>()) << " is incomplete in ";
      m.quoted(in) << "\n";
      m << "  fix:  include the header that defines ";
      m.quoted(typeName<Entry>()) << "\n";
    }
  } else if constexpr (!PlanFor<M>::bindTypesOk) {
    detail::appendBindTypeError<M>(m, module);
  } else if constexpr (!PlanFor<M>::overridesOk) {
    constexpr OverrideCheck check = PlanFor<M>::overrideCheck;
    using Overrides = typename Flatten<M>::overrides;
    using First = OverrideParts<typename NodeAt<Overrides, check.first>::type>;
    const std::string_view key = displayName<typename First::key>();
    const std::string_view impl = typeName<typename First::impl>();
    if constexpr (
        check.kind == ErrorKind::OverrideWithoutBase &&
        detail::selectOfAlternative<typename First::key>(List<Node...>{}) !=
            kNone) {
      constexpr std::uint32_t select =
          detail::selectOfAlternative<typename First::key>(List<Node...>{});
      m << "di: ";
      m.quoted(typeName<typename First::key>()) << " is an alternative of "
                                                   "`di::Select` for ";
      m.quoted(keys[select]) << ", not a key\n";
      m << "  fix:  override ";
      m.quoted(keys[select]) << ", or `di::SelectorOf<" << keys[select]
                             << ">` to force a choice\n";
    } else if constexpr (check.kind == ErrorKind::OverrideWithSelect) {
      m << "di: the `di::Override` of ";
      m.quoted(key) << " in ";
      m.quoted(module) << " has a `di::Select` impl; an override cannot add "
                          "a selector\n";
      m << "  fix:  bind the `di::Select` in place of the original binding, or "
           "override `di::SelectorOf<"
        << key << ">` to force a choice\n";
    } else if constexpr (check.kind == ErrorKind::OverrideWithoutBase) {
      m << "di: `di::Override<" << key << ", " << impl << ">` in ";
      m.quoted(module) << " overrides nothing: no module binds ";
      m.quoted(key) << "\n";
      m << "  fix:  use `di::Bind<" << key << ", " << impl
        << ">`, or remove the override\n";
    } else if constexpr (check.kind == ErrorKind::OverrideOfParentKey) {
      m << "di: `di::Override<" << key << ", " << impl << ">` in scope ";
      m.quoted(module) << " overrides ";
      m.quoted(key) << ", which the scope reads from an enclosing module\n";
      m << "  fix:  put the override in a module enclosing the one that binds ";
      m.quoted(key) << "\n";
    } else if constexpr (check.kind == ErrorKind::OverrideOfUnitKey) {
      const std::string_view unit =
          unitNameOf<typename NodeAt<BaseNodesOf<M>, check.node>::type>();
      m << "di: ";
      m.quoted(key) << " is bound inside the separately compiled ";
      m.quoted(unit) << ", which `di::Override` cannot reach\n";
      m << "  fix:  compose `" << unit
        << "`'s module directly instead (a harness over its bindings), or "
           "bind ";
      m.quoted(key) << " outside the unit\n";
    } else if constexpr (
        check.kind == ErrorKind::OverrideOfInstance &&
        IsSeedNode<typename NodeAt<BaseNodesOf<M>, check.node>::type>::value) {
      m << "di: ";
      m.quoted(key) << " is a seed of scope ";
      m.quoted(module) << "; `di::Override` replaces bindings only\n";
      m << "  fix:  pass a different `" << key << "` when entering the scope\n";
    } else if constexpr (check.kind == ErrorKind::OverrideOfInstance) {
      m << "di: ";
      m.quoted(key) << " is a `di::Instance` of ";
      m.quoted(module) << "; `di::Override` replaces bindings only\n";
      m << "  fix:  provide a different value with `di::provide`, or bind `"
        << key << "` with `di::Bind` in the module you override\n";
    } else if constexpr (check.kind == ErrorKind::DuplicateOverride) {
      using Second =
          OverrideParts<typename NodeAt<Overrides, check.second>::type>;
      m << "di: ";
      m.quoted(key) << " is overridden twice in ";
      m.quoted(module) << " (with ";
      m.quoted(impl) << " and with ";
      m.quoted(typeName<typename Second::impl>()) << ")\n";
      m << "  fix:  keep one `di::Override<" << key << ", ...>`\n";
    } else {
      m << "di: overriding ";
      m.quoted(key) << " alone splits ";
      m.quoted(detail::baseImplName<M>(check.node, BaseNodesOf<M>{}))
          << ", which also serves ";
      detail::appendSplitSiblings<M>(
          m, check.node, BaseNodesOf<M>{}, Overrides{});
      m << "\n";
      m << "  fix:  override those keys too, or add `di::PerKey` to the "
           "override to split the object deliberately\n";
    }
  } else if constexpr (
      p.firstError == ErrorKind::Unbound &&
      detail::unitExportAt(List<Node...>{}, p.errorNode)) {
    using Requester = __type_pack_element<p.errorNode, Node...>;
    const std::string_view missing = detail::requestKeyNameAt(
        typename NodeInfo<Requester>::edges{}, p.errorRequest);
    m << "di: export ";
    m.quoted(keys[p.errorNode]) << " of ";
    m.quoted(unitNameOf<Requester>()) << " needs ";
    m.quoted(missing) << ", which no module of ";
    m.quoted(module) << " binds\n";
    m << "  fix:  add a module that binds ";
    m.quoted(missing) << " to ";
    m.quoted(module) << ", or `di::Instance<" << missing << ">`\n";
  } else if constexpr (p.firstError == ErrorKind::Unbound) {
    std::string_view missing;
    if constexpr (p.errorNode == kNone) {
      missing = detail::keyNameAt(typename Flatten<M>::roots{}, p.errorRequest);
      m << "di: no binding for ";
      m.quoted(missing) << " (listed in `di::Roots` of ";
      m.quoted(module) << ")\n";
    } else if constexpr (
        depShapes<M, __type_pack_element<p.errorNode, Node...>>()
            [p.errorRequest] == Shape::Value) {
      using Requester = __type_pack_element<p.errorNode, Node...>;
      missing = detail::requestKeyNameAt(
          typename NodeInfo<Requester>::edges{}, p.errorRequest);
      m << "di: ";
      detail::appendRequester<Requester, p.errorRequest>(m, impls[p.errorNode]);
      m << " asks for ";
      m.quoted(missing) << " by value, which is not injectable\n";
      m << "  fix:  put plain values in an injected config object, or bind `"
        << missing << "` with `di::Transient`\n";
      return m;
    } else if constexpr (
        !detail::firstScopeBinding<typename RequestTraits<typename NodeAt<
             typename NodeInfo<
                 __type_pack_element<p.errorNode, Node...>>::edges,
             p.errorRequest>::type>::key>(List<Node...>{})
             .empty()) {
      using Requester = __type_pack_element<p.errorNode, Node...>;
      using K = typename RequestTraits<typename NodeAt<
          typename NodeInfo<Requester>::edges,
          p.errorRequest>::type>::key;
      constexpr RequestOrigin origin = OriginOf<Requester, K>::value;
      const std::string_view captor =
          detail::firstScopeBinding<K>(List<Node...>{});
      const std::string_view key = displayName<K>();
      m << "di: ";
      m.quoted(origin.impl) << " lives as long as ";
      if (origin.scope.empty()) {
        m.quoted(module);
      } else {
        m << "scope ";
        m.quoted(origin.scope);
      }
      m << " but requests ";
      m.quoted(key) << ", which lives only in scope ";
      m.quoted(captor) << "\n";
      m << "  fix:  move ";
      m.quoted(origin.impl) << " into ";
      m.quoted(captor) << ", ";
      if (origin.keyBoundBelow) {
        m << "pass what it needs from the scope as a method argument, ";
      }
      m << "or request `" << detail::firstScopeFactory<K>(List<Node...>{})
        << "` and enter the scope\n";
      return m;
    } else if constexpr (
        !detail::declaredScopeFactory<typename RequestTraits<typename NodeAt<
             typename NodeInfo<
                 __type_pack_element<p.errorNode, Node...>>::edges,
             p.errorRequest>::type>::key>(List<Node...>{})
             .empty()) {
      using Requester = __type_pack_element<p.errorNode, Node...>;
      using K = typename RequestTraits<typename NodeAt<
          typename NodeInfo<Requester>::edges,
          p.errorRequest>::type>::key;
      m << "di: no binding for ";
      m.quoted(displayName<K>()) << " (required by ";
      m.quoted(impls[p.errorNode]) << ")\n";
      m << "  fix:  ";
      m.quoted(typeName<typename ScopeOfFactory<K>::scope>())
          << " is entered with `"
          << detail::declaredScopeFactory<K>(List<Node...>{}) << "`\n";
      return m;
    } else {
      using Requester = __type_pack_element<p.errorNode, Node...>;
      missing = detail::requestKeyNameAt(
          typename NodeInfo<Requester>::edges{}, p.errorRequest);
      m << "di: no binding for ";
      m.quoted(missing) << " (required by ";
      detail::appendRequester<Requester, p.errorRequest>(m, impls[p.errorNode]);
      m << ")\n";
      std::uint32_t path[N + 1]{};
      const std::uint32_t len = pathToTop(p, p.errorNode, path);
      std::string_view names[N + 3]{};
      for (std::uint32_t i = 0; i < len; ++i) {
        names[i] = impls[path[i]];
      }
      std::uint32_t named = len;
      if constexpr (!std::is_void_v<typename ScopeModuleOf<Requester>::type>) {
        using R = typename NodeAt<
            typename NodeInfo<Requester>::edges,
            p.errorRequest>::type;
        names[named++] = OriginOf<Requester, R, true>::value.impl;
      }
      names[named] = missing;
      appendPath(m, names, named + 1, named + 1);
    }
    m << "  fix:  add `di::Bind<" << missing << ", Impl>` to a module of ";
    m.quoted(module) << ", or `di::Instance<" << missing << ">`\n";
  } else if constexpr (p.firstError == ErrorKind::Cycle) {
    const std::string_view units[N + 1] = {unitNameOf<Node>()..., {}};
    m << "di: dependency cycle through ";
    m.quoted(impls[p.cycle[0]]);
    if (!units[p.cycle[0]].empty()) {
      m << " (exported by ";
      m.quoted(units[p.cycle[0]]) << ")";
    }
    m << "\n";
    std::string_view names[N + 2]{};
    bool throughUnit = false;
    for (std::uint32_t i = 0; i < p.cycleLen; ++i) {
      names[i] = impls[p.cycle[i]];
      throughUnit = throughUnit || !units[p.cycle[i]].empty();
    }
    names[p.cycleLen] = impls[p.cycle[0]];
    appendPath(m, names, p.cycleLen + 1, p.cycleLen);
    if (throughUnit) {
      m << "  fix:  break the cycle in one of the units (a `di::Provider`, or "
           "move the shared part into its own unit)\n";
    } else {
      m << "  fix:  remove one dependency on this path; a graph built at "
           "startup cannot contain a cycle\n";
    }
  } else if constexpr (PlanFor<M>::firstError == ErrorKind::SelectorRequested) {
    constexpr SelectorRequest r = PlanFor<M>::selectorRequest;
    using Requests =
        typename NodeInfo<__type_pack_element<r.node, Node...>>::edges;
    const std::string_view key =
        detail::requestKeyNameAt(Requests{}, r.request);
    m << "di: ";
    m.quoted(impls[r.node]) << " requests ";
    m.quoted(key) << ", which only its `di::Select` reads\n";
    m << "  fix:  read the choice with `get<" << key
      << ">()` on the container\n";
  } else if constexpr (
      p.firstError == ErrorKind::Duplicate &&
      !detail::selectKeyNameAt(List<Node...>{}, p.errorNode, p.errorRequest)
           .empty()) {
    m << "di: ";
    m.quoted(
        detail::selectKeyNameAt(List<Node...>{}, p.errorNode, p.errorRequest))
        << " is bound twice in ";
    m.quoted(module) << " (two `di::Select` bindings)\n";
    m << "  fix:  keep one of them\n";
  } else if constexpr (
      p.firstError == ErrorKind::Duplicate &&
      detail::unitExportAt(List<Node...>{}, p.errorNode) &&
      detail::unitExportAt(List<Node...>{}, p.errorRequest)) {
    using First = __type_pack_element<p.errorNode, Node...>;
    using Second = __type_pack_element<p.errorRequest, Node...>;
    m << "di: ";
    m.quoted(keys[p.errorNode]) << " is exported by two separately compiled "
                                   "modules, ";
    m.quoted(unitNameOf<First>()) << " (as ";
    m.quoted(impls[p.errorNode]) << ") and ";
    m.quoted(unitNameOf<Second>()) << " (as ";
    m.quoted(impls[p.errorRequest]) << ")\n";
    m << "  fix:  export it from one of them\n";
  } else if constexpr (
      p.firstError == ErrorKind::Duplicate &&
      (detail::unitExportAt(List<Node...>{}, p.errorNode) ||
       detail::unitExportAt(List<Node...>{}, p.errorRequest))) {
    constexpr bool firstExports =
        detail::unitExportAt(List<Node...>{}, p.errorNode);
    constexpr std::uint32_t exported =
        firstExports ? p.errorNode : p.errorRequest;
    constexpr std::uint32_t bound = firstExports ? p.errorRequest : p.errorNode;
    m << "di: ";
    m.quoted(keys[exported]) << " is bound in ";
    m.quoted(module) << " (to ";
    m.quoted(impls[bound]) << ") and exported by the separately compiled ";
    m.quoted(unitNameOf<__type_pack_element<exported, Node...>>()) << " (as ";
    m.quoted(impls[exported]) << ")\n";
    m << "  fix:  remove one of them\n";
  } else if constexpr (p.firstError == ErrorKind::Duplicate) {
    m << "di: ";
    m.quoted(keys[p.errorNode]) << " is bound twice in ";
    m.quoted(module) << " (to ";
    m.quoted(impls[p.errorNode]) << " and to ";
    m.quoted(impls[p.errorRequest]) << ")\n";
    m << "  fix:  remove one binding, or qualify one key as `di::Named<"
      << keys[p.errorNode] << ", \"name\">`\n";
  } else if constexpr (p.firstError == ErrorKind::Collision) {
    m << "di: keys ";
    m.quoted(keys[p.errorNode]) << " and ";
    m.quoted(keys[p.errorRequest]) << " have the same FNV-1a-64 hash\n";
    m << "  fix:  rename one of the types, or qualify one key with "
         "`di::Named`\n";
  } else if constexpr (PlanFor<M>::firstError == ErrorKind::InlineShared) {
    constexpr std::uint32_t node = PlanFor<M>::errorNode;
    constexpr std::uint32_t request = PlanFor<M>::exposure.inlineSharedRequest;
    using Requests =
        typename NodeInfo<__type_pack_element<node, Node...>>::edges;
    const std::string_view key = detail::requestKeyNameAt(Requests{}, request);
    using Requester = __type_pack_element<node, Node...>;
    if constexpr (IsSeedNode<__type_pack_element<
                      depPtr<M, Requester>()[request],
                      Node...>>::value) {
      m << "di: ";
      m.quoted(impls[node]) << " asks for ";
      m.quoted(detail::requestTypeNameAt(Requests{}, request)) << " but ";
      m.quoted(key) << " is a seed of scope ";
      m.quoted(module) << " (reference only)\n";
      m << "  fix:  inject `" << key << "&`\n";
      return m;
    }
    m << "di: ";
    detail::appendRequester<Requester, request>(m, impls[node]);
    m << " asks for ";
    m.quoted(detail::requestTypeNameAt(Requests{}, request)) << " but ";
    m.quoted(key) << " is `di::Inline` (reference only)\n";
    m << "  fix:  inject `" << key
      << "&`, or remove `di::Inline` from its "
         "binding\n";
  } else if constexpr (PlanFor<M>::firstError == ErrorKind::AbsentRequired) {
    constexpr std::uint32_t node = PlanFor<M>::errorNode;
    constexpr std::uint32_t request = PlanFor<M>::exposure.shapeRequest;
    using Requests =
        typename NodeInfo<__type_pack_element<node, Node...>>::edges;
    const std::string_view key = detail::requestKeyNameAt(Requests{}, request);
    using Requester = __type_pack_element<node, Node...>;
    m << "di: ";
    detail::appendRequester<Requester, request>(m, impls[node]);
    m << " requests ";
    m.quoted(detail::requestTypeNameAt(Requests{}, request)) << ", but ";
    m.quoted(key) << " is `di::Absent` in ";
    m.quoted(module) << "\n";
    m << "  fix:  request `di::Optional<" << key << ">`\n";
  } else if constexpr (PlanFor<M>::firstError == ErrorKind::TransientShape) {
    constexpr std::uint32_t node = PlanFor<M>::errorNode;
    constexpr std::uint32_t request = PlanFor<M>::exposure.shapeRequest;
    using Requests =
        typename NodeInfo<__type_pack_element<node, Node...>>::edges;
    const std::string_view key = detail::requestKeyNameAt(Requests{}, request);
    using Requester = __type_pack_element<node, Node...>;
    m << "di: ";
    detail::appendRequester<Requester, request>(m, impls[node]);
    m << " requests ";
    m.quoted(detail::requestTypeNameAt(Requests{}, request)) << " from ";
    m.quoted(key) << ", which is `di::Transient`\n";
    m << "  fix:  request `std::unique_ptr<" << key << ">`\n";
  } else if constexpr (PlanFor<M>::firstError == ErrorKind::ValueFromNode) {
    constexpr std::uint32_t node = PlanFor<M>::errorNode;
    constexpr std::uint32_t request = PlanFor<M>::exposure.shapeRequest;
    using Requests =
        typename NodeInfo<__type_pack_element<node, Node...>>::edges;
    const std::string_view key = detail::requestKeyNameAt(Requests{}, request);
    using Requester = __type_pack_element<node, Node...>;
    m << "di: ";
    detail::appendRequester<Requester, request>(m, impls[node]);
    m << " requests ";
    m.quoted(key) << " by value, but ";
    m.quoted(key) << " is one object of ";
    m.quoted(module) << "\n";
    m << "  fix:  request `const " << key
      << "&`, or bind it with `di::Transient`\n";
  } else if constexpr (PlanFor<M>::firstError == ErrorKind::ValueOfInterface) {
    constexpr std::uint32_t node = PlanFor<M>::errorNode;
    constexpr std::uint32_t request = PlanFor<M>::exposure.shapeRequest;
    using Requester = __type_pack_element<node, Node...>;
    using Requests = typename NodeInfo<Requester>::edges;
    const std::string_view key = detail::requestKeyNameAt(Requests{}, request);
    m << "di: ";
    detail::appendRequester<Requester, request>(m, impls[node]);
    m << " requests ";
    m.quoted(key) << " by value, but its `di::Transient` binding makes a ";
    m.quoted(impls[depPtr<M, Requester>()[request]]) << "\n";
    m << "  fix:  request `std::unique_ptr<" << key << ">`\n";
  } else if constexpr (PlanFor<M>::firstError == ErrorKind::UniqueFromNode) {
    constexpr std::uint32_t node = PlanFor<M>::errorNode;
    constexpr std::uint32_t request = PlanFor<M>::exposure.shapeRequest;
    using Requests =
        typename NodeInfo<__type_pack_element<node, Node...>>::edges;
    const std::string_view key = detail::requestKeyNameAt(Requests{}, request);
    using Requester = __type_pack_element<node, Node...>;
    m << "di: ";
    detail::appendRequester<Requester, request>(m, impls[node]);
    m << " requests ";
    m.quoted(detail::requestTypeNameAt(Requests{}, request)) << ", but ";
    m.quoted(key) << " is one object of ";
    m.quoted(module) << "\n";
    m << "  fix:  request `" << key << "&`, or bind it with `di::Transient`\n";
  } else if constexpr (PlanFor<M>::firstError == ErrorKind::Recipe) {
    constexpr std::uint32_t node = PlanFor<M>::errorNode;
    using Failing =
        typename OriginalOf<__type_pack_element<node, Node...>>::type;
    renderRecipeError<Failing>(m, keys[node], impls[node]);
  } else if constexpr (PlanFor<M>::firstError == ErrorKind::Mod) {
    constexpr std::uint32_t node = PlanFor<M>::errorNode;
    using Failing =
        typename OriginalOf<__type_pack_element<node, Node...>>::type;
    renderModError<Failing>(m, keys[node], impls[node]);
  } else if constexpr (PlanFor<M>::firstError == ErrorKind::IdentityConflict) {
    constexpr std::uint32_t node = PlanFor<M>::errorNode;
    constexpr std::uint32_t owner = detail::ownerOf<M>(node);
    using Failing = __type_pack_element<node, Node...>;
    m << "di: ";
    m.quoted(keys[owner]) << " and ";
    m.quoted(keys[node]) << " are both bound to ";
    m.quoted(impls[owner])
        << ", which makes them one object, but their bindings disagree on "
           "its "
        << (NodeInfo<Failing>::identityConflict == IdentityConflict::Recipe
                ? "recipe"
                : "modifiers")
        << "\n";
    m << "  fix:  give both bindings the same recipe and modifiers, or "
         "qualify one with `di::Named` to keep two objects\n";
  } else if constexpr (PlanFor<M>::firstError == ErrorKind::BadAlias) {
    constexpr std::uint32_t node = PlanFor<M>::errorNode;
    using Failing = __type_pack_element<node, Node...>;
    using Info = NodeInfo<Failing>;
    const std::string_view key = displayName<typename Info::key>();
    const std::string_view target = displayName<typename Info::target>();
    const std::string_view served = typeName<typename Info::served>();
    if constexpr (Info::compositeMismatch) {
      const std::string_view owner = typeName<typename Info::O::impl>();
      m << "di: `di::Project<" << key << ", " << target << ">`: ";
      m.quoted(owner) << " serves ";
      m.quoted(target) << " but is not a ";
      m.quoted(target) << "\n";
      m << "  fix:  bind `" << target << "` to a `" << target
        << "`, or project from the type that has the member\n";
    } else if constexpr (IsProject<typename OriginalOf<Failing>::type>::value) {
      m << "di: `di::Project<" << key << ", " << target
        << ">`: the projected member is a ";
      m.quoted(served) << ", which is not a ";
      m.quoted(key) << "\n";
      m << "  fix:  project a member whose type derives from `" << key
        << "`, or bind `" << key << "` to its own implementation\n";
    } else {
      m << "di: `di::Alias<" << key << ", " << target << ">`: ";
      m.quoted(served) << ", which serves ";
      m.quoted(target) << ", is not a ";
      m.quoted(key) << "\n";
      m << "  fix:  bind `" << key << "` to its own implementation, or derive `"
        << served << "` from `" << key << "`\n";
    }
  } else if constexpr (PlanFor<M>::firstError == ErrorKind::AliasOfAbsent) {
    constexpr std::uint32_t node = PlanFor<M>::errorNode;
    using Info = NodeInfo<__type_pack_element<node, Node...>>;
    const std::string_view key = displayName<typename Info::key>();
    const std::string_view target = displayName<typename Info::target>();
    if constexpr (IsProject<typename OriginalOf<
                      __type_pack_element<node, Node...>>::type>::value) {
      m << "di: `di::Project<" << key << ", " << target
        << ">` serves a member of ";
    } else {
      m << "di: `di::Alias<" << key << ", " << target << ">` serves ";
    }
    m.quoted(target) << ", which is `di::Absent`\n";
    m << "  fix:  declare `di::Absent<" << key << ">` too, or bind `" << target
      << "`\n";
  } else if constexpr (PlanFor<M>::firstError == ErrorKind::AliasOfInline) {
    constexpr std::uint32_t node = PlanFor<M>::errorNode;
    using Info = NodeInfo<__type_pack_element<node, Node...>>;
    const std::string_view key = displayName<typename Info::key>();
    const std::string_view target = displayName<typename Info::target>();
    if constexpr (IsProject<typename OriginalOf<
                      __type_pack_element<node, Node...>>::type>::value) {
      m << "di: `di::Project<" << key << ", " << target
        << ">` serves a member of ";
    } else {
      m << "di: `di::Alias<" << key << ", " << target << ">` serves ";
    }
    m.quoted(target) << ", which is `di::Inline`; its key could then be "
                        "asked for shared ownership\n";
    m << "  fix:  request `" << target
      << "&` instead, or remove `di::Inline` from its binding\n";
  } else if constexpr (PlanFor<M>::firstError == ErrorKind::AliasOfTransient) {
    constexpr std::uint32_t node = PlanFor<M>::errorNode;
    using Info = NodeInfo<__type_pack_element<node, Node...>>;
    const std::string_view key = displayName<typename Info::key>();
    const std::string_view target = displayName<typename Info::target>();
    if constexpr (IsProject<typename OriginalOf<
                      __type_pack_element<node, Node...>>::type>::value) {
      m << "di: `di::Project<" << key << ", " << target
        << ">` serves a member of ";
    } else {
      m << "di: `di::Alias<" << key << ", " << target << ">` serves ";
    }
    m.quoted(target) << ", which is `di::Transient`; each request of it makes "
                        "a new object\n";
    m << "  fix:  bind `" << key << "` with its own `di::Transient` binding\n";
  } else if constexpr (PlanFor<M>::firstError == ErrorKind::AliasOfFactory) {
    constexpr std::uint32_t node = PlanFor<M>::errorNode;
    using Info = NodeInfo<__type_pack_element<node, Node...>>;
    const std::string_view key = displayName<typename Info::key>();
    const std::string_view target = displayName<typename Info::target>();
    m << "di: `di::Alias<" << key << ", " << target << ">` serves ";
    m.quoted(target) << ", which makes a new object per call\n";
    m << "  fix:  bind `" << key
      << "` with its own binding, or request the factory\n";
  } else if constexpr (
      PlanFor<M>::firstError == ErrorKind::SyncOnlyAsync &&
      IsScopeModule<M>::value) {
    constexpr std::uint32_t node = PlanFor<M>::errorNode;
    using Failing = __type_pack_element<node, Node...>;
    m << "di: scope ";
    m.quoted(module) << " is entered synchronously (`di::Scope`) but ";
    m.quoted(keys[node]);
    if constexpr (NodeInfo<Failing>::asyncBuild) {
      m << " is built asynchronously (by ";
      NodeNames<Failing>::appendAsyncFactory(m);
      m << ")\n  fix:  declare `di::AsyncScope<" << module << ">`, or give ";
      m.quoted(impls[node]) << " a synchronous recipe\n";
    } else if constexpr (NodeInfo<Failing>::placement != Placement::Strand) {
      m << " runs on another executor (by ";
      NodeNames<Failing>::appendExecutionMod(m);
      m << ")\n  fix:  declare `di::AsyncScope<" << module << ">`, or remove ";
      NodeNames<Failing>::appendExecutionMod(m);
      m << "\n";
    } else if constexpr (NodeInfo<Failing>::usesBackground) {
      m << " uses `di::Background`\n  fix:  declare `di::AsyncScope<" << module
        << ">`, or stop taking `di::Background&`\n";
    } else if constexpr (NodeInfo<Failing>::isFactory) {
      m << " counts its products, and its teardown waits for them\n"
        << "  fix:  declare `di::AsyncScope<" << module
        << ">`, or declare it as `"
        << NodeNames<Failing>::uncountedFactoryName() << "`\n";
    } else if constexpr (!std::is_void_v<
                             typename ScopeModuleOf<Failing>::type>) {
      m << " waits for its live scopes in teardown\n"
        << "  fix:  declare `di::AsyncScope<" << module << ">`, or make ";
      m.quoted(impls[node]) << " a `di::Scope`\n";
    } else {
      m << " has an async teardown step (folly::coro::co_cleanup)\n"
        << "  fix:  declare `di::AsyncScope<" << module
        << ">`, or drop the `co_cleanup` customization of ";
      m.quoted(impls[node]) << "\n";
    }
  } else if constexpr (PlanFor<M>::firstError == ErrorKind::PolicyInvalid) {
    m << "di: ";
    m.quoted(
        detail::typeNameAt(
            typename Flatten<M>::policies{}, PlanFor<M>::badPolicy))
        << " in `di::Policies` of ";
    m.quoted(module) << " is not an edge policy\n";
    m << "  fix:  give it `static consteval bool allows(const "
         "di::PolicyEdge&)` and `static constexpr std::string_view rule`\n";
  } else if constexpr (PlanFor<M>::firstError == ErrorKind::PolicyViolation) {
    constexpr PolicyCheck check = PlanFor<M>::policyCheck;
    PolicyEdge e{};
    detail::policyEdgeAt(
        PolicyTablesFor<M>::table,
        check.node,
        check.request,
        check.alternative,
        e);
    using Policies = typename Flatten<M>::policies;
    m << "di: ";
    m.quoted(e.consumerImpl) << " requests ";
    m.quoted(e.request) << " (bound to ";
    m.quoted(e.dependencyImpl) << "), which policy ";
    m.quoted(detail::typeNameAt(Policies{}, check.policy))
        << " forbids: " << detail::policyRuleAt(Policies{}, check.policy)
        << "\n";
    m << "  fix:  change the dependency, or the policy\n";
  } else if constexpr (PlanFor<M>::firstError == ErrorKind::MaySkipUndeclared) {
    constexpr std::uint32_t node = PlanFor<M>::errorNode;
    constexpr std::uint32_t select = PlanFor<M>::guards.select[node];
    constexpr std::uint64_t mask = PlanFor<M>::guards.mask[node];
    using Alternatives =
        typename NodeInfo<__type_pack_element<select, Node...>>::recipe;
    m << "di: ";
    m.quoted(keys[node]) << " may be skipped (only alternative";
    if ((mask & (mask - 1)) != 0) {
      m << "s";
    }
    bool first = true;
    for (std::size_t a = 0; a < Alternatives::names.size(); ++a) {
      if (((mask >> a) & 1) != 0) {
        m << (first ? " " : ", ");
        m.quoted(Alternatives::names[a]);
        first = false;
      }
    }
    m << " of `di::Select` for ";
    m.quoted(keys[select]) << " needs it) but is not declared\n";
    m << "  fix:  add `di::MaySkip<" << keys[node] << ">` to ";
    m.quoted(module) << " and read it with `tryGet`\n";
  } else if constexpr (
      PlanFor<M>::firstError == ErrorKind::MaySkipNeverSkipped) {
    m << "di: ";
    m.quoted(
        detail::keyNameAt(
            typename Flatten<M>::maySkip{}, PlanFor<M>::maySkip.key))
        << " is declared `di::MaySkip` in ";
    m.quoted(module) << ", but no `di::Select` can skip it\n";
    m << "  fix:  remove it from `di::MaySkip`\n";
  } else if constexpr (PlanFor<M>::firstError == ErrorKind::MaySkipUnbound) {
    m << "di: ";
    m.quoted(
        detail::keyNameAt(
            typename Flatten<M>::maySkip{}, PlanFor<M>::maySkip.key))
        << " in `di::MaySkip` of ";
    m.quoted(module) << " is not bound\n";
    m << "  fix:  bind it, or remove it from `di::MaySkip`\n";
  } else if constexpr (PlanFor<M>::firstError == ErrorKind::InScope) {
    using Scoped = typename ScopeModuleOf<
        __type_pack_element<PlanFor<M>::errorNode, Node...>>::type;
    return detail::render<Scoped>(ResolvedNodesOf<Scoped>{});
  } else if constexpr (
      PlanFor<M>::firstError == ErrorKind::ScopeOverrideChangesKind) {
    constexpr std::uint32_t node = PlanFor<M>::errorNode;
    using Scoped = IsScopeModule<M>;
    using Own =
        typename NodeAt<typename Flatten<typename Scoped::scope>::nodes, node>::
            type;
    using Overridden = typename NodeAt<
        typename ScopeNodes<
            typename Scoped::scope,
            typename Scoped::ancestors>::type,
        node>::type;
    m << "di: an enclosing module overrides ";
    m.quoted(keys[node]) << " of scope ";
    m.quoted(module) << " as " << detail::kindWord<Overridden>()
                     << ", but the scope binds it as "
                     << detail::kindWord<Own>() << "\n";
    m << "  fix:  give the override the same kind as the scope's binding "
         "(`di::Transient`, `di::Inline`, `di::Absent` or shared)\n";
  } else if constexpr (
      PlanFor<M>::firstError == ErrorKind::ScopeShadowsParent) {
    constexpr Shadow shadow = PlanFor<M>::shadow;
    using Ancestors = typename IsScopeModule<M>::ancestors;
    m << "di: ";
    m.quoted(keys[shadow.node]) << " is bound both in ";
    m.quoted(detail::typeNameAt(Ancestors{}, shadow.ancestor))
        << " and in its scope ";
    m.quoted(module) << "\n";
    m << "  fix:  bind it once (qualify one with `di::Named` to keep both); to "
         "replace it for a test, put `di::Override<"
      << keys[shadow.node] << ", Impl>` in a module enclosing ";
    m.quoted(detail::typeNameAt(Ancestors{}, shadow.ancestor)) << "\n";
  } else if constexpr (
      PlanFor<M>::firstError == ErrorKind::SyncOnlyAsync &&
      detail::unitExportAt(List<Node...>{}, PlanFor<M>::errorNode)) {
    constexpr std::uint32_t node = PlanFor<M>::errorNode;
    m << "di: ";
    m.quoted(module) << " declares `di::SyncOnly` but export ";
    m.quoted(keys[node]) << " of ";
    m.quoted(unitNameOf<__type_pack_element<node, Node...>>())
        << " builds or tears down asynchronously\n";
    m << "  fix:  remove `di::SyncOnly` and use `co_await c.co_build()`\n";
  } else if constexpr (PlanFor<M>::firstError == ErrorKind::UnitDuplicateImpl) {
    constexpr UnitRootCheck check = PlanFor<M>::unitRoot;
    using First = __type_pack_element<check.node, Node...>;
    using Other = __type_pack_element<check.other, Node...>;
    m << "di: ";
    m.quoted(impls[check.node]) << " is bound in ";
    if constexpr (IsUnitExportNode<Other>::value) {
      m << "two separately compiled modules, ";
      m.quoted(unitNameOf<First>()) << " and ";
      m.quoted(unitNameOf<Other>());
    } else {
      m.quoted(module) << " and in the separately compiled ";
      m.quoted(unitNameOf<First>());
    }
    m << ", so each would build its own object\n";
    m << "  fix:  bind it in one of them and list its key in the other's "
         "`di::Needs`\n";
  } else if constexpr (PlanFor<M>::firstError == ErrorKind::UnitImportKind) {
    constexpr UnitRootCheck check = PlanFor<M>::unitRoot;
    using Requester = __type_pack_element<check.node, Node...>;
    using Provider = __type_pack_element<check.other, Node...>;
    const std::string_view need = detail::requestKeyNameAt(
        typename NodeInfo<Requester>::edges{}, check.request);
    m << "di: ";
    m.quoted(unitNameOf<Requester>()) << " needs ";
    m.quoted(need) << ", which ";
    m.quoted(module);
    if constexpr (IsAbsentEntry<Provider>::value) {
      m << " declares `di::Absent`; a unit's needs must be single objects\n";
      m << "  fix:  bind ";
      m.quoted(need) << ", or move its consumer out of the unit\n";
    } else {
      const std::string_view kind =
          nodeIsTransient<Provider>() ? "di::Transient" : "di::Inline";
      m << " binds as `" << kind
        << "`; a unit's needs must be single objects\n";
      m << "  fix:  bind ";
      m.quoted(need) << " without `" << kind
                     << "`, or move its consumer out of the unit\n";
    }
  } else if constexpr (PlanFor<M>::firstError == ErrorKind::UnitsUnsupported) {
    m << "di: ";
    m.quoted(module) << " contains separately compiled modules (";
    m.quoted(typeName<typename NodeAt<typename Flatten<M>::units, 0>::type>())
        << "); `di::Scope` does not support them yet\n";
    m << "  fix:  list the unit in a module outside the scope\n";
  } else if constexpr (PlanFor<M>::firstError == ErrorKind::SyncOnlyAsync) {
    constexpr std::uint32_t node = PlanFor<M>::errorNode;
    using Failing = __type_pack_element<node, Node...>;
    m << "di: ";
    m.quoted(module) << " declares `di::SyncOnly` but ";
    m.quoted(keys[node]);
    if constexpr (NodeInfo<Failing>::asyncBuild) {
      m << " is built asynchronously (by ";
      NodeNames<Failing>::appendAsyncFactory(m);
      m << ")\n";
      m << "  fix:  remove `di::SyncOnly` and use `co_await c.co_build()`, or "
           "give ";
      m.quoted(impls[node]) << " a synchronous recipe\n";
    } else if constexpr (NodeInfo<Failing>::placement != Placement::Strand) {
      m << " runs on another executor (by ";
      NodeNames<Failing>::appendExecutionMod(m);
      m << ")\n";
      m << "  fix:  remove `di::SyncOnly` and use `co_await c.co_build()`, or "
           "remove ";
      NodeNames<Failing>::appendExecutionMod(m);
      m << "\n";
    } else if constexpr (NodeInfo<Failing>::usesBackground) {
      m << " uses `di::Background`\n";
      m << "  fix:  remove `di::SyncOnly`, then `co_await c.co_build()` and "
           "await teardown with `di::co_withBuilt` or "
           "`folly::coro::co_cleanup(std::move(c))`; or stop taking "
           "`di::Background&`\n";
    } else if constexpr (NodeInfo<Failing>::isFactory) {
      m << " counts its products, and its teardown waits for them\n";
      m << "  fix:  remove `di::SyncOnly`, then `co_await c.co_build()` and "
           "await teardown with `di::co_withBuilt` or "
           "`folly::coro::co_cleanup(std::move(c))`; or declare it as `"
        << NodeNames<Failing>::uncountedFactoryName() << "`\n";
    } else {
      m << " has an async teardown step (folly::coro::co_cleanup)\n";
      m << "  fix:  remove `di::SyncOnly`, then `co_await c.co_build()` and "
           "await teardown with `di::co_withBuilt` or "
           "`folly::coro::co_cleanup(std::move(c))`; or drop the `co_cleanup` "
           "customization of ";
      m.quoted(impls[node]) << "\n";
    }
  }
  return m;
}

template <class Node>
constexpr void
renderPlainRecipeError(Message& m, std::string_view key, std::string_view impl);

template <class Recipe>
constexpr void renderSelectRecipeError(Message& m) {
  if constexpr (requires { typename Recipe::failing; }) {
    const std::string_view key = displayName<typename Recipe::key>();
    const std::string_view alternative =
        typeName<typename AltParts<typename Recipe::failing>::impl>();
    switch (Recipe::error) {
      case RecipeError::SelectSingleAlternative:
        m << "di: `di::Select` for ";
        m.quoted(key) << " has one alternative\n";
        m << "  fix:  bind ";
        m.quoted(alternative) << " directly\n";
        break;
      case RecipeError::SelectNotImpl:
        m << "di: alternative ";
        m.quoted(alternative) << " of `di::Select` for ";
        m.quoted(key) << " does not implement ";
        m.quoted(key) << "\n";
        m << "  fix:  bind only implementations of ";
        m.quoted(key) << " as its alternatives\n";
        break;
      case RecipeError::SelectCleanupAlternative:
        m << "di: alternative ";
        m.quoted(alternative) << " of `di::Select` for ";
        m.quoted(key) << " has an async teardown step "
                         "(folly::coro::co_cleanup); Select alternatives are "
                         "torn down synchronously\n";
        m << "  fix:  drop the `co_cleanup` customization, or bind it outside "
             "the `di::Select` and select a wrapper that uses it\n";
        break;
      case RecipeError::SelectAsyncAlternative:
        m << "di: alternative ";
        m.quoted(alternative) << " of `di::Select` for ";
        m.quoted(key) << " is built by a `di::CoFn`; Select alternatives are "
                         "built synchronously\n";
        m << "  fix:  give it a `di::Ctor` or `di::Fn`, or select inside its "
             "async factory\n";
        break;
      default:
        break;
    }
  } else if constexpr (requires { typename Recipe::result; }) {
    m << "di: the selector of ";
    m.quoted(displayName<typename Recipe::key>()) << " returns ";
    m.quoted(typeName<typename Recipe::result>()) << "\n";
    m << "  fix:  return `bool` (true picks the first alternative) or an "
         "alternative's index\n";
  }
}

// An alternative's own recipe error, rendered as if it were bound alone.
template <class I, class A, class Mod = typename AltParts<A>::mod>
struct AltBindOf {
  using type = Bind<I, typename AltParts<A>::impl, Mod>;
};
template <class I, class A>
struct AltBindOf<I, A, void> {
  using type = Bind<I, typename AltParts<A>::impl>;
};
template <class Recipe>
constexpr bool isSelectRecipeError(RecipeError e) {
  return requires { typename Recipe::result; } ||
      (requires { typename Recipe::failing; } &&
       (e == RecipeError::SelectSingleAlternative ||
        e == RecipeError::SelectNotImpl ||
        e == RecipeError::SelectAsyncAlternative ||
        e == RecipeError::SelectCleanupAlternative));
}

template <class Node>
constexpr void
renderRecipeError(Message& m, std::string_view key, std::string_view impl) {
  using Recipe = typename NodeInfo<Node>::recipe;
  if constexpr (detail::isSelectRecipeError<Recipe>(Recipe::error)) {
    detail::renderSelectRecipeError<Recipe>(m);
  } else if constexpr (requires { typename Recipe::failing; }) {
    using Failing = typename AltParts<typename Recipe::failing>::impl;
    renderRecipeError<typename AltBindOf<
        typename Recipe::key,
        typename Recipe::failing>::type>(m, key, typeName<Failing>());
  } else {
    renderPlainRecipeError<Node>(m, key, impl);
  }
}

// "1 and 2", "0, 1 and 3": the set bits of `arities`.
constexpr void appendArities(Message& m, std::uint32_t arities) {
  std::uint32_t left = static_cast<std::uint32_t>(std::popcount(arities));
  for (std::uint32_t a = 0; left != 0; ++a) {
    if ((arities & (1u << a)) == 0) {
      continue;
    }
    m << a;
    --left;
    m << (left > 1 ? ", " : left == 1 ? " and " : "");
  }
}

template <class Node>
constexpr void renderPlainRecipeError(
    Message& m,
    std::string_view key,
    std::string_view impl) {
  const std::string_view subject = NodeNames<Node>::recipeSubject();
  switch (NodeInfo<Node>::recipeError) {
    case RecipeError::IncompleteImpl:
      m << "di: ";
      m.quoted(impl) << " (bound to ";
      m.quoted(key) << ") is an incomplete type in this TU\n";
      m << "  fix:  include the header that defines ";
      m.quoted(impl) << " in this TU; the owner TU of a module needs every "
                        "impl's definition\n";
      break;
    case RecipeError::ProbeAggregate:
      m << "di: ";
      m.quoted(impl) << " is an aggregate, so its recipe is deduced; "
                        "`di::Probe` does not apply\n";
      m << "  fix:  remove `di::Probe` from the binding of ";
      m.quoted(key) << "\n";
      break;
    case RecipeError::ProbeNone:
      m << "di: ";
      m.quoted(impl) << " has no constructor taking 0 to 8 arguments that "
                        "`di::Probe` can see: none is public, two take the "
                        "same number of arguments, or a parameter's type "
                        "converts from anything\n";
      m << "  fix:  name the recipe with `di::Ctor<...>`, or give it one "
           "public constructor\n";
      break;
    case RecipeError::ProbeMultiArity:
      m << "di: ";
      m.quoted(impl) << " has constructors taking ";
      detail::appendArities(m, ProbeDetailOf<Node>::value);
      m << " arguments; `di::Probe` needs exactly one\n";
      m << "  fix:  name the recipe with `di::Ctor<...>`\n";
      break;
    case RecipeError::ProbeGreedy:
      m << "di: ";
      m.quoted(impl) << " has a constructor template that accepts any "
                        "arguments; `di::Probe` cannot see its parameters\n";
      m << "  fix:  name the recipe with `di::Ctor<...>`\n";
      break;
    case RecipeError::ProbeUndeduced:
      m << "di: `di::Probe` cannot recover parameter "
        << ProbeDetailOf<Node>::value + 1 << " of ";
      m.quoted(impl) << "'s constructor\n";
      m << "  fix:  name the recipe with `di::Ctor<...>`\n";
      break;
    case RecipeError::Ambiguous:
      m << "di: ";
      m.quoted(impl) << " has two recipes: it is an aggregate and declares "
                        "`using Deps`\n";
      m << "  fix:  remove `using Deps`, or make ";
      m.quoted(impl) << " a non-aggregate constructed from its Deps\n";
      break;
    case RecipeError::CtorOnAggregate:
      m << "di: `di::Ctor` on aggregate ";
      m.quoted(impl) << " would value-initialize the fields it does not list\n";
      m << "  fix:  drop the `di::Ctor`; an aggregate is built from all of "
           "its fields\n";
      break;
    case RecipeError::Unconstructible:
    case RecipeError::NoRecipe:
      m << "di: no recipe for ";
      m.quoted(impl) << ": it is not an aggregate and declares no `using "
                        "Deps`\n";
      if (NodeNames<Node>::suggestCtor()) {
        m << "  fix:  use `di::Bind<" << key << ", " << impl
          << ", di::Ctor<>>`\n";
      } else {
        m << "  fix:  declare `using Deps = ...;` and a constructor taking "
             "it, or use `di::Ctor<...>` or `di::Fn<&factory>`\n";
      }
      break;
    case RecipeError::CtorMismatch:
      m << "di: ";
      m.quoted(impl) << " has no constructor taking (";
      NodeNames<Node>::appendCtorArgs(m);
      m << ")\n";
      m << "  fix:  make `di::Ctor<...>` list the parameters of a constructor "
           "of ";
      m.quoted(impl) << "\n";
      break;
    case RecipeError::DepsNoCtor:
      m << "di: ";
      m.quoted(impl) << " declares `using Deps = "
                     << NodeNames<Node>::depsName()
                     << "` but no constructor taking it\n";
      m << "  fix:  add a constructor `" << impl << "("
        << NodeNames<Node>::depsName() << ")`\n";
      break;
    case RecipeError::CountMismatch:
      m << "di: ";
      m.quoted(subject) << " cannot be brace-initialized from exactly its "
                           "fields\n";
      m << "  fix:  declare every field public and in one class, with no "
           "base class that needs its own initializer\n";
      break;
    case RecipeError::CArrayField:
      m << "di: ";
      m.quoted(subject) << " has a C-array field, which cannot be injected\n";
      m << "  fix:  use `std::array`, or move the values into an injected "
           "object\n";
      break;
    case RecipeError::NotARequest:
      m << "di: ";
      m.quoted(subject) << " asks for ";
      NodeNames<Node>::appendBadRequest(m);
      m << ", which is not injectable\n";
      m << "  fix:  inject `T&`, `const T&`, `T*`, `std::shared_ptr<T>`, "
           "`std::weak_ptr<T>` or `folly::not_null_shared_ptr<T>`; put plain "
           "values in an injected config object\n";
      break;
    case RecipeError::BadFnResult:
      if (NodeInfo<Node>::isInline) {
        m << "di: under `di::Inline` the `di::Fn` factory for ";
        m.quoted(impl) << " must return it by value\n";
        m << "  fix:  return `" << impl
          << "` by value, or remove "
             "`di::Inline`\n";
        break;
      }
      m << "di: the `di::Fn` factory for ";
      m.quoted(impl) << " must return it by value, or as `std::unique_ptr` "
                        "or `std::shared_ptr`\n";
      m << "  fix:  return `" << impl << "`, `std::unique_ptr<" << impl
        << ">` or `std::shared_ptr<" << impl << ">`\n";
      break;
    case RecipeError::BadCoFnResult:
      if (NodeInfo<Node>::isInline) {
        m << "di: `di::CoFn` cannot build ";
        m.quoted(impl) << " under `di::Inline`\n";
        m << "  fix:  remove `di::Inline`, or give ";
        m.quoted(impl) << " a synchronous recipe\n";
        break;
      }
      m << "di: the `di::CoFn` factory for ";
      m.quoted(impl) << " must return a `folly::coro::Task` of it, of "
                        "`std::unique_ptr` or of `std::shared_ptr`\n";
      m << "  fix:  return `folly::coro::Task<" << impl
        << ">`, `folly::coro::Task<std::unique_ptr<" << impl
        << ">>` or `folly::coro::Task<std::shared_ptr<" << impl << ">>`\n";
      break;
    case RecipeError::FieldBindsTemporary:
      m << "di: ";
      m.quoted(subject);
      NodeNames<Node>::appendTemporaryField(m);
      break;
    case RecipeError::PinnedCoFnResult:
      m << "di: ";
      m.quoted(impl) << " cannot be returned by value from a `di::CoFn` "
                        "factory: it is not movable\n";
      m << "  fix:  return `folly::coro::Task<std::unique_ptr<" << impl
        << ">>`\n";
      break;
    case RecipeError::FactoryNoDeps:
      m << "di: ";
      m.quoted(impl) << " has no constructor `";
      NodeNames<Node>::appendFactoryCtor(m);
      m << "` for ";
      m.quoted(key) << "\n";
      m << "  fix:  declare `using Deps = ...;` and that constructor\n";
      break;
    case RecipeError::SelectSingleAlternative:
    case RecipeError::SelectNotImpl:
    case RecipeError::SelectAsyncAlternative:
    case RecipeError::SelectCleanupAlternative:
    case RecipeError::SelectPickResult:
    case RecipeError::None:
      break;
  }
}

template <class Node>
constexpr void
renderModError(Message& m, std::string_view key, std::string_view impl) {
  switch (NodeNames<Node>::modError()) {
    case ModError::SelectInline:
      m << "di: `di::Inline` cannot be combined with `di::Select` (binding of ";
      m.quoted(key) << "): the chosen object's type is known only at run "
                       "time\n";
      m << "  fix:  remove `di::Inline`\n";
      break;
    case ModError::SelectTransient:
      m << "di: `di::Transient` cannot be combined with `di::Select` (binding "
           "of ";
      m.quoted(key) << "): a selection is made once, when the graph is built\n";
      m << "  fix:  remove `di::Transient`, or select inside a `di::Fn` "
           "recipe\n";
      break;
    case ModError::TwoRecipes:
      m << "di: the binding for ";
      m.quoted(key) << " has more than one recipe modifier\n";
      m << "  fix:  keep one of `di::Ctor`, `di::Fn` and `di::CoFn`\n";
      break;
    case ModError::StorageTwice:
      m << "di: the binding for ";
      m.quoted(key) << " lists `di::Inline` twice\n";
      m << "  fix:  remove the duplicate `di::Inline`\n";
      break;
    case ModError::CoCleanupOnInline:
      m << "di: ";
      m.quoted(impl) << " has an async teardown step "
                        "(folly::coro::co_cleanup) but is `di::Inline`\n";
      m << "  fix:  remove `di::Inline` from the binding for ";
      m.quoted(key) << "\n";
      break;
    case ModError::TwoExecutionModifiers:
      m << "di: the binding for ";
      m.quoted(key) << " has more than one execution modifier\n";
      m << "  fix:  keep one of `di::On<Executor>`, `di::Parallel` and "
           "`di::Blocking`\n";
      break;
    case ModError::ParallelOnAsync:
      m << "di: ";
      m.quoted(impl) << " is built by a `di::CoFn` factory, so ";
      NodeNames<Node>::appendExecutionMod(m);
      m << " has no constructor to move\n";
      m << "  fix:  remove ";
      NodeNames<Node>::appendExecutionMod(m);
      m << ", or run the factory elsewhere with `di::On<Executor>`\n";
      break;
    case ModError::OnNotAnExecutor:
      m << "di: ";
      NodeNames<Node>::appendExecutionMod(m);
      m << " needs an executor, but ";
      m.quoted(NodeNames<Node>::onKeyName()) << " is not a `folly::Executor`\n";
      m << "  fix:  bind ";
      m.quoted(NodeNames<Node>::onKeyName())
          << " to a type that derives from `folly::Executor`, or remove the "
             "`di::On`\n";
      break;
    case ModError::TransientAsync:
      m << "di: the binding for ";
      m.quoted(key) << " is `di::Transient` but builds it with a `di::CoFn` "
                       "factory; a transient object is built synchronously "
                       "when it is requested\n";
      m << "  fix:  use `di::Ctor<...>` or `di::Fn<&factory>`, or remove "
           "`di::Transient`\n";
      break;
    case ModError::TransientCleanup:
      m << "di: ";
      m.quoted(impl) << " has an async teardown step "
                        "(folly::coro::co_cleanup) but is `di::Transient`; its "
                        "holders destroy it synchronously\n";
      m << "  fix:  remove `di::Transient` from the binding for ";
      m.quoted(key) << ", or drop the `co_cleanup` customization\n";
      break;
    case ModError::TransientBackground:
      m << "di: ";
      m.quoted(impl) << " requests `di::Background&` but is `di::Transient`; "
                        "only objects the container owns have a Background\n";
      m << "  fix:  remove `di::Transient` from the binding for ";
      m.quoted(key) << ", or stop taking `di::Background&`\n";
      break;
    case ModError::TransientInline:
      m << "di: the binding for ";
      m.quoted(key) << " is both `di::Transient` and `di::Inline`; a transient "
                       "object is not stored in the container\n";
      m << "  fix:  remove `di::Inline`\n";
      break;
    case ModError::TransientPlaced:
      m << "di: the binding for ";
      m.quoted(key) << " is `di::Transient` and has ";
      NodeNames<Node>::appendExecutionMod(m);
      m << "; a transient object is built on the thread that requests it\n";
      m << "  fix:  remove ";
      NodeNames<Node>::appendExecutionMod(m);
      m << "\n";
      break;
    case ModError::TransientShared:
      m << "di: the `di::Fn` factory for ";
      m.quoted(impl) << " returns a `std::shared_ptr`, but the binding is "
                        "`di::Transient`, whose products are uniquely owned\n";
      m << "  fix:  return `" << impl << "` or `std::unique_ptr<" << impl
        << ">`\n";
      break;
    case ModError::ProductNotDeletable:
      m << "di: ";
      m.quoted(NodeNames<Node>::productName())
          << " has no virtual destructor, so a ";
      m.quoted(impl) << " product held as `std::unique_ptr<"
                     << NodeNames<Node>::productName()
                     << ">` would be destroyed in part\n";
      m << "  fix:  declare a virtual destructor in ";
      m.quoted(NodeNames<Node>::productName()) << "\n";
      break;
    case ModError::FactoryResult:
      m << "di: the binding for ";
      m.quoted(key) << " returns neither `di::Owned<T>` nor "
                       "`std::unique_ptr<T>`\n";
      m << "  fix:  declare it as `di::Factory<di::Owned<T>(Args...)>`, or "
           "`di::Factory<std::unique_ptr<T>(Args...)>` for products that must "
           "not outlive the container\n";
      break;
    case ModError::FactoryAsync:
      m << "di: the binding for ";
      m.quoted(key) << " has a `di::CoFn` factory; a `di::Factory` builds each "
                       "product synchronously when it is called\n";
      m << "  fix:  remove the `di::CoFn`; products are built with "
           "`Impl(Impl::Deps, Args...)`\n";
      break;
    case ModError::FactoryRecipe:
      m << "di: the binding for ";
      m.quoted(key) << " has a recipe modifier; a `di::Factory` builds its "
                       "products with `Impl(Impl::Deps, Args...)`\n";
      m << "  fix:  remove the `di::Ctor` or `di::Fn`\n";
      break;
    case ModError::FactoryPlaced:
      m << "di: the binding for ";
      m.quoted(key) << " is a `di::Factory` and has ";
      NodeNames<Node>::appendExecutionMod(m);
      m << "; its products are built on the thread that calls it\n";
      m << "  fix:  remove ";
      NodeNames<Node>::appendExecutionMod(m);
      m << "\n";
      break;
    case ModError::FactoryStorage:
      m << "di: the binding for ";
      m.quoted(key) << " is a `di::Factory` and has ";
      NodeNames<Node>::appendStorageMod(m);
      m << "; a factory is one object of the container and its products "
           "belong to their callers\n";
      m << "  fix:  remove ";
      NodeNames<Node>::appendStorageMod(m);
      m << "\n";
      break;
    case ModError::FactoryCleanup:
      m << "di: ";
      m.quoted(impl) << " has an async teardown step "
                        "(folly::coro::co_cleanup) but is a `di::Factory` "
                        "product; its holders destroy it synchronously\n";
      m << "  fix:  drop the `co_cleanup` customization of ";
      m.quoted(impl) << "\n";
      break;
    case ModError::FactoryBackground:
      m << "di: ";
      m.quoted(impl) << " requests `di::Background&` but is a `di::Factory` "
                        "product; only objects the container owns have a "
                        "Background\n";
      m << "  fix:  stop taking `di::Background&` in ";
      m.quoted(impl) << "\n";
      break;
    case ModError::ImplNotDerived:
      m << "di: ";
      m.quoted(impl) << " does not derive from ";
      m.quoted(key) << "\n";
      m << "  fix:  bind " << "`" << key << "` to a type that derives from "
        << "it\n";
      break;
    case ModError::None:
      break;
  }
}

// ---- Every other error, so one build lists all of them
// -----------------------

constexpr std::string_view recipeErrorBrief(RecipeError e) {
  switch (e) {
    case RecipeError::IncompleteImpl:
      return "incomplete in this TU";
    case RecipeError::NoRecipe:
    case RecipeError::Unconstructible:
      return "no recipe: not an aggregate, no `using Deps`, no constructor "
             "taking a Deps aggregate";
    case RecipeError::NotARequest:
      return "asks for something that is not injectable";
    default:
      return "invalid recipe";
  }
}

template <class... R>
struct RequestNames {
  std::string_view v[sizeof...(R) + 1] = {requestKeyName<R>()..., {}};
};
template <class... R>
consteval RequestNames<R...> requestNames(List<R...>) {
  return {};
}
template <class Node>
inline constexpr auto requestNamesOf =
    detail::requestNames(typename NodeInfo<Node>::requests{});
template <class Node>
consteval const std::string_view* requestNamesPtr() {
  return requestNamesOf<Node>.v;
}

inline constexpr std::uint32_t kMaxOtherErrors = 32;

// Distinct unbound keys and the first impls requiring each.
struct Missing {
  std::string_view key;
  std::string_view by[3];
  std::uint32_t count = 0;
};

template <class M, class... Node>
consteval Message withOtherErrors(Message m, List<Node...>) {
  constexpr std::size_t N = sizeof...(Node);
  constexpr auto& p = PlanFor<M>::value;
  const std::string_view impls[N + 1] = {nodeImplNameOf<Node>()..., {}};
  const RecipeError recipes[N + 1] = {
      NodeInfo<Node>::recipeError..., RecipeError::None};
  const std::uint32_t counts[N + 1] = {requestCount<Node>()..., 0};
  const std::uint32_t* const ids[N + 1] = {depPtr<M, Node>()..., nullptr};
  const std::string_view* const names[N + 1] = {
      requestNamesPtr<Node>()..., nullptr};

  if constexpr (!PlanFor<M>::entriesOk) {
    return m;
  }
  constexpr ErrorKind first = PlanFor<M>::firstError;
  constexpr std::uint32_t firstNode = PlanFor<M>::errorNode;
  std::string_view primary;
  if (first == ErrorKind::Unbound && firstNode != kNone) {
    primary = names[firstNode][p.errorRequest];
  }
  Missing missing[kMaxOtherErrors]{};
  std::uint32_t distinct = 0;
  std::uint32_t lines = 0;
  std::uint32_t dropped = 0;
  for (std::size_t n = 0; n < N; ++n) {
    for (std::uint32_t k = 0; k < counts[n]; ++k) {
      if (ids[n][k] != kNone || names[n][k] == primary) {
        continue;
      }
      std::uint32_t i = 0;
      while (i < distinct && missing[i].key != names[n][k]) {
        ++i;
      }
      if (i == distinct) {
        if (distinct == kMaxOtherErrors) {
          ++dropped;
          continue;
        }
        missing[distinct++].key = names[n][k];
      }
      if (missing[i].count < 3) {
        missing[i].by[missing[i].count] = impls[n];
      }
      ++missing[i].count;
    }
  }
  for (std::uint32_t i = 0; i < distinct; ++i) {
    m << "  also: no binding for ";
    m.quoted(missing[i].key) << " (required by ";
    const std::uint32_t shown = missing[i].count < 3 ? missing[i].count : 3;
    for (std::uint32_t j = 0; j < shown; ++j) {
      if (j != 0) {
        m << ", ";
      }
      m.quoted(missing[i].by[j]);
    }
    if (missing[i].count > shown) {
      m << " and " << (missing[i].count - shown) << " more";
    }
    m << ")\n";
    ++lines;
  }
  for (std::size_t n = 0; n < N; ++n) {
    if (recipes[n] == RecipeError::None ||
        ((first == ErrorKind::Recipe || first == ErrorKind::Mod) &&
         firstNode == n)) {
      continue;
    }
    if (lines == kMaxOtherErrors) {
      ++dropped;
      continue;
    }
    m << "  also: ";
    m.quoted(impls[n]) << ": " << recipeErrorBrief(recipes[n]) << "\n";
    ++lines;
  }
  if (dropped != 0) {
    m << "  also: " << dropped << " more\n";
  }
  return m;
}

template <class M>
inline constexpr bool ok_v = PlanFor<M>::firstError == ErrorKind::None;

template <class M>
inline constexpr Message message_v = detail::withOtherErrors<M>(
    detail::render<M>(ResolvedNodesOf<M>{}),
    ResolvedNodesOf<M>{});

// ---- Units ------------------------------------------------------------------

template <class... R>
consteval auto requestKeyNames(List<R...>) {
  struct {
    std::string_view v[sizeof...(R) + 1];
  } r{{requestKeyName<R>()..., {}}};
  return r;
}
template <class Node>
inline constexpr auto requestKeyNamesOf =
    detail::requestKeyNames(typename NodeInfo<Node>::edges{});
template <class Node>
consteval const std::string_view* requestKeyNamePtr() {
  return requestKeyNamesOf<Node>.v;
}

struct ScopeEntryName {
  std::string_view scope;
  bool async = false;
};
template <class S, ScopeKind Kind, class Ancestors>
consteval ScopeEntryName scopeEntryNameOf(ScopeEntry<S, Kind, Ancestors>*) {
  return {typeName<S>(), Kind == ScopeKind::Async};
}
template <class... Node>
consteval ScopeEntryName firstScopeEntry(List<Node...>) {
  const ScopeEntryName names[] = {
      [] {
        if constexpr (requires {
                        detail::scopeEntryNameOf(static_cast<Node*>(nullptr));
                      }) {
          return detail::scopeEntryNameOf(static_cast<Node*>(nullptr));
        } else {
          return ScopeEntryName{};
        }
      }()...,
      ScopeEntryName{}};
  for (const ScopeEntryName& n : names) {
    if (!n.scope.empty()) {
      return n;
    }
  }
  return {};
}

// The nodes from `from` to `to` over dependency edges (a shortest path);
// returns its length.
template <std::size_t N, std::size_t E>
consteval std::uint32_t pathDown(
    const Plan<N, E>& p,
    std::uint32_t from,
    std::uint32_t to,
    std::uint32_t* path) {
  std::uint32_t parent[N + 1]{};
  bool seen[N + 1]{};
  std::uint32_t queue[N + 1]{};
  std::uint32_t tail = 0;
  seen[from] = true;
  queue[tail++] = from;
  for (std::uint32_t head = 0; head < tail && !seen[to]; ++head) {
    const std::uint32_t n = queue[head];
    for (auto e = p.depBegin[n]; e < p.depBegin[n + 1]; ++e) {
      if (!seen[p.deps[e]]) {
        seen[p.deps[e]] = true;
        parent[p.deps[e]] = n;
        queue[tail++] = p.deps[e];
      }
    }
  }
  std::uint32_t len = 0;
  for (std::uint32_t n = to; n != from; n = parent[n]) {
    path[len++] = n;
  }
  path[len++] = from;
  for (std::uint32_t i = 0; i < len / 2; ++i) {
    const std::uint32_t t = path[i];
    path[i] = path[len - 1 - i];
    path[len - 1 - i] = t;
  }
  return len;
}

// The summary export `E` must have: `di::Export<K, Impl[, di::Needs<...>][,
// di::Async]>`, its needs sorted by name. Unlisted keys its closure requests
// count as needs.
template <class M, class E, class... Node>
consteval void
appendSummary(Message& m, std::uint32_t exportNode, List<Node...>) {
  using U = UnitModule<M>;
  using P = PlanFor<U>;
  constexpr std::size_t N = sizeof...(Node);
  constexpr std::uint32_t total = (0 + ... + requestCount<Node>());
  const auto& p = P::value;
  const auto& s = P::schedule;
  const std::uint32_t counts[N + 1] = {requestCount<Node>()..., 0};
  const std::uint32_t* const ids[N + 1] = {depPtr<U, Node>()..., nullptr};
  const std::string_view* const requestKeys[N + 1] = {
      requestKeyNamePtr<Node>()..., nullptr};
  const std::string_view keys[N + 1] = {nodeKeyNameOf<Node>()..., {}};
  constexpr std::uint32_t firstImport = detail::firstImportNode<M>();
  bool seen[N + 1]{};
  detail::reachFrom(p, exportNode, seen);
  std::string_view needs[N + total + 1]{};
  std::uint32_t count = 0;
  bool async = false;
  for (std::uint32_t n = 0; n < N; ++n) {
    if (!seen[n]) {
      continue;
    }
    async = async || s.asyncBuild[n] || s.asyncTeardown[n] || s.offStrand[n];
    if (n >= firstImport) {
      needs[count++] = keys[n];
    }
    for (std::uint32_t k = 0; k < counts[n]; ++k) {
      if (ids[n][k] == kNone) {
        needs[count++] = requestKeys[n][k];
      }
    }
  }
  for (std::uint32_t i = 1; i < count; ++i) {
    for (std::uint32_t j = i; j > 0 && needs[j] < needs[j - 1]; --j) {
      const std::string_view t = needs[j];
      needs[j] = needs[j - 1];
      needs[j - 1] = t;
    }
  }
  m << "`di::Export<" << displayName<typename E::key>() << ", "
    << typeName<typename E::impl>();
  if (count > 0) {
    m << ", di::Needs<";
    for (std::uint32_t i = 0; i < count; ++i) {
      if (i > 0 && needs[i] == needs[i - 1]) {
        continue;
      }
      m << (i > 0 ? ", " : "") << needs[i];
    }
    m << ">";
  }
  if (async) {
    m << ", di::Async";
  }
  m << ">`";
}

template <class Node>
consteval std::string_view asyncReason() {
  if constexpr (NodeInfo<Node>::asyncBuild) {
    return "is a `di::CoFn`";
  } else if constexpr (NodeInfo<Node>::hasCleanup) {
    return "has a `co_cleanup`";
  } else if constexpr (NodeInfo<Node>::usesBackground) {
    return "requests `di::Background&`";
  } else {
    return "runs off the strand (`di::On`, `di::Parallel` or `di::Blocking`)";
  }
}

// The errors only a unit's owner TU reports (UnitPlanFor<M>::unitError).
template <class M>
consteval Message renderUnitError() {
  constexpr UnitCheck check = UnitPlanFor<M>::check;
  const std::string_view module = typeName<M>();
  Message m;
  m << "di: ";
  if constexpr (check.kind == ErrorKind::UnitEntry) {
    m.quoted(module)
        << " is separately compiled (it has `di::Export` entries) and ";
    if constexpr (check.entry == UnitEntryError::Instance) {
      const std::string_view t =
          detail::keyNameAt(typename Flatten<M>::instances{}, 0);
      m << "cannot declare `di::Instance<" << t << ">`\n";
      m << "  fix:  list ";
      m.quoted(t) << " in the `di::Needs` of the exports that use it; the "
                     "root provides it\n";
    } else if constexpr (check.entry == UnitEntryError::Scope) {
      constexpr ScopeEntryName scope =
          detail::firstScopeEntry(typename Flatten<M>::nodes{});
      m << "cannot declare `di::" << (scope.async ? "AsyncScope<" : "Scope<")
        << scope.scope << ">`\n";
      m << "  fix:  declare the scope in a module that is not separately "
           "compiled\n";
    } else if constexpr (check.entry == UnitEntryError::Roots) {
      m << "cannot declare `di::Roots`\n";
      m << "  fix:  remove `di::Roots`: a unit's exports are its roots\n";
    } else if constexpr (check.entry == UnitEntryError::NestedUnit) {
      const std::string_view inner =
          typeName<typename NodeAt<typename Flatten<M>::units, 0>::type>();
      m << "cannot contain the separately compiled ";
      m.quoted(inner) << "\n";
      m << "  fix:  list both in the root, and add `" << inner
        << "`'s keys to the `di::Needs` of the exports that use them\n";
    } else {
      using E =
          typename NodeAt<typename Own<M>::exports, check.exportIndex>::type;
      m << "its `di::Export<" << displayName<typename E::key>()
        << ", ...>` takes only `di::Needs<...>` and `di::Async`, each at most "
           "once\n";
      m << "  fix:  drop the other modifiers\n";
    }
  } else {
    using E =
        typename NodeAt<typename Own<M>::exports, check.exportIndex>::type;
    const std::string_view key = displayName<typename E::key>();
    if constexpr (check.kind == ErrorKind::ExportUnbound) {
      m.quoted(module) << " exports ";
      m.quoted(key) << ", which it does not bind\n";
      m << "  fix:  bind ";
      m.quoted(key) << " in ";
      m.quoted(module) << ", or drop its `di::Export`\n";
    } else if constexpr (check.kind == ErrorKind::ExportImplMismatch) {
      constexpr std::uint32_t at =
          detail::findKey<Keys<M>::N, typename E::key>(Keys<M>::table.e);
      const std::string_view bound = typeName<
          typename ExportedImpl<typename NodeAt<NodesOf<M>, at>::type>::type>();
      m.quoted(module) << " exports ";
      m.quoted(key) << " as ";
      m.quoted(typeName<typename E::impl>()) << ", but binds it to ";
      m.quoted(bound) << "\n";
      m << "  fix:  `di::Export<" << key << ", " << bound << ", ...>`\n";
    } else if constexpr (check.kind == ErrorKind::ExportKind) {
      constexpr std::uint32_t at =
          detail::findKey<Keys<M>::N, typename E::key>(Keys<M>::table.e);
      const std::string_view kind =
          NodeKey<typename NodeAt<NodesOf<M>, at>::type>::isTransient
          ? "di::Transient"
          : "di::Inline";
      m.quoted(module) << " exports ";
      m.quoted(key) << ", which it binds as `" << kind
                    << "`; an export is one object its consumers share\n";
      m << "  fix:  export a key bound without `" << kind
        << "`, or move the consumers of ";
      m.quoted(key) << " into the unit\n";
    } else if constexpr (check.kind == ErrorKind::NeedsBoundKey) {
      const std::string_view need =
          detail::keyNameAt(typename ExportParts<E>::needs{}, check.need);
      m.quoted(module) << " binds ";
      m.quoted(need) << ", so it is not a need of export ";
      m.quoted(key) << "\n";
      m << "  fix:  drop it from `di::Needs`\n";
    } else {
      using U = UnitModule<M>;
      using Nodes = ResolvedNodesOf<U>;
      constexpr std::uint32_t exportNode =
          detail::findKey<Keys<U>::N, typename E::key>(Keys<U>::table.e);
      m << "export ";
      m.quoted(key) << " of ";
      m.quoted(module);
      if constexpr (check.kind == ErrorKind::ExportNeedsMissing) {
        using Target = typename NodeAt<Nodes, check.node>::type;
        std::string_view missing;
        if constexpr (check.request != kNone) {
          missing = detail::requestKeyNameAt(
              typename NodeInfo<Target>::edges{}, check.request);
        } else {
          missing = nodeKeyNameOf<Target>();
        }
        m << " needs ";
        m.quoted(missing) << ", which its `di::Needs` does not list\n";
        constexpr std::size_t N = detail::size(Nodes{});
        std::uint32_t path[N + 1]{};
        const std::uint32_t len =
            detail::pathDown(PlanFor<U>::value, exportNode, check.node, path);
        const auto implNames = [&]<class... Node>(List<Node...>) {
          struct {
            std::string_view v[N + 1];
          } r{{nodeImplNameOf<Node>()..., {}}};
          return r;
        }(Nodes{});
        std::string_view names[N + 2]{};
        for (std::uint32_t i = 0; i < len; ++i) {
          names[i] = implNames.v[path[i]];
        }
        std::uint32_t count = len;
        if constexpr (check.request != kNone) {
          names[count++] = missing;
        }
        detail::appendPath(m, names, count, count);
        m << "  fix:  ";
        detail::appendSummary<M, E>(m, exportNode, Nodes{});
        m << "\n";
      } else if constexpr (check.kind == ErrorKind::ExportNeedsExtra) {
        m << " lists ";
        m.quoted(
            detail::keyNameAt(typename ExportParts<E>::needs{}, check.need))
            << " in `di::Needs`, but never reaches it\n";
        m << "  fix:  ";
        detail::appendSummary<M, E>(m, exportNode, Nodes{});
        m << "\n";
      } else if constexpr (check.kind == ErrorKind::ExportAsyncMismatch) {
        if constexpr (check.node != kNone) {
          using Async = typename NodeAt<Nodes, check.node>::type;
          m << " builds asynchronously (";
          m.quoted(nodeImplNameOf<Async>()) << " " << asyncReason<Async>()
                                            << "), but its summary does not "
                                               "say `di::Async`\n";
        } else {
          m << " says `di::Async`, but nothing it depends on builds or tears "
               "down asynchronously\n";
        }
        m << "  fix:  ";
        detail::appendSummary<M, E>(m, exportNode, Nodes{});
        m << "\n";
      } else {
        constexpr std::uint32_t select = PlanFor<U>::guards.select[check.node];
        m << " may be skipped by the `di::Select` for ";
        m.quoted(nodeKeyNameOf<typename NodeAt<Nodes, select>::type>()) << "\n";
        m << "  fix:  export a key that is always built\n";
      }
    }
  }
  return m;
}

template <class M>
consteval Message unitMessage() {
  if constexpr (UnitPlanFor<M>::unitError) {
    return detail::renderUnitError<M>();
  } else {
    return detail::render<UnitModule<M>>(ResolvedNodesOf<UnitModule<M>>{});
  }
}
// The containers that do not run units yet.
enum class UnitsForm : std::uint8_t { LazyContainer, TestBase };
template <class M, UnitsForm F>
consteval Message unitsUnsupportedMessage() {
  Message m;
  m << "di: ";
  m.quoted(typeName<M>()) << " contains separately compiled modules (";
  m.quoted(typeName<typename NodeAt<typename Flatten<M>::units, 0>::type>())
      << "); `"
      << (F == UnitsForm::LazyContainer ? "di::LazyContainer"
                                        : "di::testing::TestBase")
      << "` does not support them yet\n";
  m << "  fix:  use `di::Container`\n";
  return m;
}
template <class M, UnitsForm F>
inline constexpr Message unitsUnsupportedMessage_v =
    detail::unitsUnsupportedMessage<M, F>();

template <class M>
consteval Message notAUnitMessage() {
  Message m;
  m << "di: ";
  m.quoted(typeName<M>()) << " has no `di::Export` entries, so it is not "
                             "separately compiled\n";
  m << "  fix:  add `di::Export` entries, or use `di::Container<"
    << typeName<M>() << ">`\n";
  return m;
}
template <class M>
inline constexpr Message notAUnitMessage_v = detail::notAUnitMessage<M>();
template <class M>
inline constexpr bool unitOk_v = UnitPlanFor<M>::firstError == ErrorKind::None;
template <class M>
inline constexpr Message unitMessage_v = detail::unitMessage<M>();

} // namespace facebook::di::detail
