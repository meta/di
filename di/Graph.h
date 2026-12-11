/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Compile-time queries over a module's resolved graph. Every query is
// consteval: consumers can static_assert facts about their own graph, e.g.
//   static_assert(di::buildsBefore<AppModule, IStore, ICache>());
// Include in tests or owner TUs; it pulls in the analysis.

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <type_traits>

#include <di/GraphInfo.h>
#include <di/Module.h>
#include <di/detail/Analyze.h>
#include <di/detail/Checks.h>
#include <di/detail/Diagnostics.h>
#include <di/detail/DisplayName.h>
#include <di/detail/Keys.h>
#include <di/detail/List.h>
#include <folly/Portability.h>

namespace facebook::di {

namespace detail {

template <class M, class K>
consteval Message unboundKeyMessage() {
  Message m;
  m << "di: ";
  m.quoted(displayName<K>()) << " is not bound in ";
  m.quoted(typeName<M>()) << "\n";
  m << "  fix:  add `di::Bind<" << displayName<K>()
    << ", Impl>` to a module of ";
  m.quoted(typeName<M>()) << ", or query a bound key\n";
  return m;
}
template <class M, class K>
inline constexpr Message unboundKeyMessage_v = unboundKeyMessage<M, K>();

// A broken module is a di: error at the query.
template <class M>
consteval void queryModule() {
  FOLLY_PUSH_WARNING
  FOLLY_CLANG_DISABLE_WARNING("-Wc++26-extensions")
  if constexpr (!ok_v<M>) {
    static_assert(false, message_v<M>.view());
  }
  FOLLY_POP_WARNING
}

// The node of key K; a broken module or an unbound key is a di: error here.
template <class M, class K>
consteval std::uint32_t queryNode() {
  FOLLY_PUSH_WARNING
  FOLLY_CLANG_DISABLE_WARNING("-Wc++26-extensions")
  if constexpr (!ok_v<M>) {
    static_assert(false, message_v<M>.view());
    return kNone;
  } else {
    constexpr std::uint32_t node =
        detail::findKey<Keys<M>::N, K>(Keys<M>::table.e);
    if constexpr (node == kNone) {
      static_assert(false, unboundKeyMessage_v<M, K>.view());
    }
    return node;
  }
  FOLLY_POP_WARNING
}

template <class M>
consteval std::uint32_t buildPosition(std::uint32_t node) {
  const auto& plan = PlanFor<M>::value;
  for (std::uint32_t i = 0; i < PlanFor<M>::N; ++i) {
    if (plan.order[i] == node) {
      return i;
    }
  }
  return kNone;
}

template <class Node>
constexpr bool nodeIsInert() {
  return NodeKey<Node>::inert;
}

template <class Node>
consteval std::string_view nodeKeyDisplayName() {
  if constexpr (NodeKey<Node>::inert) {
    return {};
  } else {
    return displayName<typename NodeKey<Node>::type>();
  }
}

template <std::size_t N>
struct NodeNameTable {
  bool inert[N + 1];
  std::string_view key[N + 1];
};
template <class... Node>
consteval NodeNameTable<sizeof...(Node)> nodeNames(List<Node...>) {
  return {
      {detail::nodeIsInert<Node>()..., true},
      {detail::nodeKeyDisplayName<Node>()..., {}}};
}

} // namespace detail

namespace detail {

template <class Node>
constexpr NodeKind graphNodeKind() {
  if constexpr (NodeKey<Node>::inert) {
    return NodeKind::Inert;
  } else if constexpr (IsInstanceNode<Node>::value) {
    return NodeKind::Instance;
  } else if constexpr (forwardsKey<Node>()) {
    // Served from another module's object: a unit's import, or a composing
    // module's view of a unit's export.
    return NodeKind::Alias;
  } else if constexpr (!std::is_same_v<typename OriginalOf<Node>::type, Node>) {
    return NodeKind::Alias;
  } else {
    return NodeKind::Binding;
  }
}
template <class Node>
consteval std::string_view graphImplName() {
  if constexpr (NodeKey<Node>::inert) {
    return {};
  } else if constexpr (isSelectorBinding<Node>) {
    return nodeKeyDisplayName<Node>();
  } else {
    return nodeImplNameOf<Node>();
  }
}
template <class Node>
constexpr NodePlacement graphPlacement() {
  switch (NodeInfo<Node>::placement) {
    case Placement::On:
      return NodePlacement::On;
    case Placement::Parallel:
      return NodePlacement::Parallel;
    case Placement::Blocking:
      return NodePlacement::Blocking;
    case Placement::Strand:
      break;
  }
  return NodePlacement::Strand;
}

template <std::size_t N, std::size_t E>
struct GraphTables {
  GraphNode nodes[N + 1];
  GraphEdge edges[E + 1];
  std::uint32_t order[N + 1];
  std::size_t edgeCount = 0;
};
template <class M, class... Node>
consteval GraphTables<sizeof...(Node), PlanFor<M>::E> makeGraphTables(
    List<Node...>) {
  constexpr std::size_t N = sizeof...(Node);
  using P = PlanFor<M>;
  const NodeKind kinds[N + 1] = {graphNodeKind<Node>()..., NodeKind::Inert};
  const std::string_view keys[N + 1] = {nodeKeyDisplayName<Node>()..., {}};
  const std::string_view impls[N + 1] = {graphImplName<Node>()..., {}};
  const NodePlacement placements[N + 1] = {
      graphPlacement<Node>()..., NodePlacement::Strand};
  GraphTables<N, P::E> g{};
  std::uint32_t stampedBy[N + 1] = {};
  std::size_t edgeOf[N + 1] = {};
  for (std::uint32_t n = 0; n < N; ++n) {
    g.nodes[n] = GraphNode{
        kinds[n],
        keys[n],
        impls[n],
        P::schedule.asyncBuild[n],
        P::schedule.asyncTeardown[n],
        placements[n],
        P::schedule.height[n],
        kinds[n] == NodeKind::Alias ? detail::ownerOf<M>(n) : n,
        P::guards.isGuarded(n) ? P::guards.selector[n] : kNoGuard,
        P::guards.isGuarded(n) ? P::guards.mask[n] : 0};
    g.order[n] = P::value.order[n];
    // One edge per dependency, although a node may request it twice or be
    // placed on it with di::On as well. Linear: a dependency is stamped with
    // the consumer that last emitted it.
    for (auto e = P::value.depBegin[n]; e < P::value.depBegin[n + 1]; ++e) {
      const std::uint32_t dependency = P::value.deps[e];
      const bool guard =
          P::guards.isGuarded(n) && e + 1 == P::value.depBegin[n + 1];
      if (stampedBy[dependency] == n + 1) {
        GraphEdge& kept = g.edges[edgeOf[dependency]];
        kept.guard = kept.guard || guard;
        continue;
      }
      stampedBy[dependency] = n + 1;
      edgeOf[dependency] = g.edgeCount;
      g.edges[g.edgeCount++] = GraphEdge{n, dependency, guard};
    }
  }
  return g;
}
template <class M>
struct GraphInfoFor {
  static constexpr auto tables =
      detail::makeGraphTables<M>(ResolvedNodesOf<M>{});
  static constexpr GraphInfo info{
      typeName<M>(),
      {tables.nodes, PlanFor<M>::N},
      {tables.edges, tables.edgeCount},
      {tables.order, PlanFor<M>::N}};
};

template <class E, class F>
constexpr int visitIfBinding(F& f) {
  if constexpr (EntryKindOf<E>::value == EntryKind::Binding) {
    f(std::type_identity<E>{});
  }
  return 0;
}
template <class F, class... E, class... T>
constexpr void visitBindings(F& f, List<E...>, List<T...>) {
  // Braced expansions are flat; a fold over N entries would nest N deep.
  [[maybe_unused]] const int entries[] = {visitIfBinding<E>(f)..., 0};
  [[maybe_unused]] const int instances[] = {
      (f(std::type_identity<Instance<T>>{}), 0)..., 0};
}

} // namespace detail

// M's resolved graph: every plan node (inert entries included, so indices
// match NodeEvent::node), the dependency edges and the build order. The
// tables live in the TU that calls it; call it from the owner TU.
template <class M>
const GraphInfo& graphInfo() {
  detail::queryModule<M>();
  return detail::GraphInfoFor<M>::info;
}

// Calls `f(std::type_identity<Entry>{})` for every di::Bind, di::Alias and
// di::Project entry of M (after overrides), then for every `di::Instance<T>`,
// in flattened order.
template <class M, class F>
constexpr void forEachBinding(F&& f) {
  detail::visitBindings(
      f,
      typename detail::Flatten<M>::nodes{},
      typename detail::Flatten<M>::instances{});
}

// Bindings and provided Instances in M (entries like Roots are not counted).
template <class M>
consteval std::size_t nodeCount() {
  detail::queryModule<M>();
  constexpr auto names = detail::nodeNames(detail::NodesOf<M>{});
  std::size_t count = 0;
  for (std::size_t n = 0; n < detail::PlanFor<M>::N; ++n) {
    count += names.inert[n] ? 0 : 1;
  }
  return count;
}

// Whether A's node is built before B's.
template <class M, class A, class B>
consteval bool buildsBefore() {
  return detail::buildPosition<M>(detail::queryNode<M, A>()) <
      detail::buildPosition<M>(detail::queryNode<M, B>());
}

// Whether To is a transitive dependency of From.
template <class M, class From, class To>
consteval bool reaches() {
  constexpr std::size_t N = detail::PlanFor<M>::N;
  const auto& plan = detail::PlanFor<M>::value;
  const std::uint32_t target = detail::queryNode<M, To>();
  bool seen[N + 1]{};
  std::uint32_t stack[N + 1]{};
  std::uint32_t top = 0;
  stack[top++] = detail::queryNode<M, From>();
  while (top != 0) {
    const std::uint32_t n = stack[--top];
    for (auto e = plan.depBegin[n]; e < plan.depBegin[n + 1]; ++e) {
      const std::uint32_t d = plan.deps[e];
      if (d == target) {
        return true;
      }
      if (!seen[d]) {
        seen[d] = true;
        stack[top++] = d;
      }
    }
  }
  return false;
}

// Whether K's node is built or torn down asynchronously.
template <class M, class K>
consteval bool isAsync() {
  constexpr std::uint32_t node = detail::queryNode<M, K>();
  using Node = typename detail::NodeAt<detail::NodesOf<M>, node>::type;
  return detail::NodeInfo<Node>::asyncBuild ||
      detail::NodeInfo<Node>::asyncTeardown;
}

// Whether any node of M is built or torn down asynchronously.
template <class M>
consteval bool isAsyncModule() {
  detail::queryModule<M>();
  return detail::PlanFor<M>::schedule.anyAsync;
}

// The longest dependency chain in M, in edges: a lower bound on sequential
// build steps however much the scheduler overlaps.
template <class M>
consteval std::uint32_t maxBuildDepth() {
  detail::queryModule<M>();
  const auto& s = detail::PlanFor<M>::schedule;
  std::uint32_t depth = 0;
  for (std::size_t n = 0; n < detail::PlanFor<M>::N; ++n) {
    depth = s.height[n] > depth ? s.height[n] : depth;
  }
  return depth;
}

// Key names in build order.
template <class M>
consteval auto buildOrder() {
  detail::queryModule<M>();
  constexpr auto names = detail::nodeNames(detail::NodesOf<M>{});
  const auto& plan = detail::PlanFor<M>::value;
  std::array<std::string_view, di::nodeCount<M>()> order{};
  std::size_t next = 0;
  for (std::size_t i = 0; i < detail::PlanFor<M>::N; ++i) {
    const std::uint32_t n = plan.order[i];
    if (!names.inert[n]) {
      order[next++] = names.key[n];
    }
  }
  return order;
}

} // namespace facebook::di
