/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Producer-only: a test base's owner TU includes this, its impl headers and
// every MockFor header, then writes
// `template class facebook::di::testing::TestContainer<Base>;`. It compiles
// both builders of every node: the real recipe, and the auto-mock.

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string_view>
#include <type_traits>
#include <utility>

#include <di/ContainerImpl.h>
#include <di/Graph.h>
#include <di/LazyContainerImpl.h>
#include <di/testing/TestContainer.h>
#include <di/testing/detail/TestState.h>
#include <folly/portability/GMock.h>

namespace facebook::di::testing::detail {

template <class Base, class Node>
consteval TestNode testNodeOf(std::uint32_t group) {
  if constexpr (
      di::detail::NodeKey<Node>::inert ||
      di::detail::IsInstanceNode<Node>::value) {
    return {.group = group};
  } else {
    using K = typename di::detail::NodeKey<Node>::type;
    TestNode t{
        .group = group,
        .keyed = true,
        .realInBase = di::detail::Contains<K, typename Base::real>::value,
        .parent = di::detail::IsParentRefNode<Node>::value &&
            !di::detail::IsAbsentEntry<Node>::value,
        .transient = di::detail::NodeKey<Node>::isTransient};
    // Absent keys start absent; transient keys, factories and scope
    // factories make a new object per request, so no single mock serves them.
    if constexpr (
        Mockable<K> && !di::detail::IsAbsentEntry<Node>::value &&
        !di::detail::NodeKey<Node>::isTransient &&
        !di::detail::FactoryKey<di::detail::KeyObject<K>>::value &&
        std::is_void_v<typename di::detail::ScopeModuleOf<Node>::type>) {
      t.mock = {
          &makeMock<K>,
          &releaseMock<K>,
          di::detail::hash_v<typename MockFor<K>::type>};
    }
    return t;
  }
}

template <std::size_t N>
struct TestNodeTable {
  TestNode nodes[N + 1];
};
template <class Base, class... Node, std::size_t... I>
consteval TestNodeTable<sizeof...(Node)> makeTestNodes(
    di::detail::List<Node...>,
    std::index_sequence<I...>) {
  using M = typename Base::module;
  TestNodeTable<sizeof...(Node)> t{
      {testNodeOf<Base, Node>(di::detail::ownerOf<M>(I))..., TestNode{}}};
  const auto& guards = di::detail::PlanFor<M>::guards;
  for (std::size_t n = 0; n < sizeof...(Node); ++n) {
    if (guards.isGuarded(n)) {
      t.nodes[n].guardSelector = guards.selector[n];
      t.nodes[n].guardSelect = guards.select[n];
    }
  }
  return t;
}
template <class Base>
struct TestNodesFor {
  using nodes = di::detail::NodesOf<typename Base::module>;
  static constexpr std::size_t N = di::detail::size(nodes{});
  static constexpr TestNodeTable<N> table =
      detail::makeTestNodes<Base>(nodes{}, std::make_index_sequence<N>{});
};

// The nodes that start mocked: every key of their object has a MockFor and
// none is listed in Real<...>.
template <class Base>
consteval auto mockedByDefault() {
  constexpr std::size_t N = TestNodesFor<Base>::N;
  const auto& nodes = TestNodesFor<Base>::table.nodes;
  struct {
    bool mocked[N + 1];
  } r{};
  bool group[N + 1];
  for (std::size_t n = 0; n <= N; ++n) {
    group[n] = true;
  }
  for (std::size_t n = 0; n < N; ++n) {
    if (nodes[n].keyed &&
        (nodes[n].mock.make == nullptr || nodes[n].realInBase)) {
      group[nodes[n].group] = false;
    }
  }
  for (std::size_t n = 0; n < N; ++n) {
    r.mocked[n] = nodes[n].keyed && group[nodes[n].group];
  }
  return r;
}

template <class M, class... Ks>
consteval auto listedNodes(di::detail::List<Ks...>) {
  struct {
    std::uint32_t node[sizeof...(Ks) + 1];
    std::size_t count = sizeof...(Ks);
  } r{{detail::keyNode<M, Ks>()..., di::detail::kNone}};
  return r;
}

template <class... Ks>
consteval auto listedKeyNames(di::detail::List<Ks...>) {
  struct {
    std::string_view name[sizeof...(Ks) + 1];
  } r{{di::detail::displayName<Ks>()..., {}}};
  return r;
}

template <class Base>
consteval bool autoMocksOk() {
  if constexpr (!Base::hasAutoMocks) {
    return true;
  } else {
    using M = typename Base::module;
    constexpr std::size_t N = TestNodesFor<Base>::N;
    const auto mocked = mockedByDefault<Base>();
    const auto listed = listedNodes<M>(typename Base::autoMocks{});
    bool inList[N + 1]{};
    for (std::size_t i = 0; i < listed.count; ++i) {
      if (listed.node[i] == di::detail::kNone ||
          !mocked.mocked[listed.node[i]]) {
        return false;
      }
      inList[listed.node[i]] = true;
    }
    for (std::size_t n = 0; n < N; ++n) {
      if (mocked.mocked[n] && !inList[n]) {
        return false;
      }
    }
    return true;
  }
}

template <class Base>
consteval di::detail::Message autoMocksMessage() {
  using M = typename Base::module;
  constexpr std::size_t N = TestNodesFor<Base>::N;
  const auto& names = di::detail::SchedulerTablesFor<M>::names.names;
  const auto mocked = mockedByDefault<Base>();
  const auto listed = listedNodes<M>(typename Base::autoMocks{});
  bool inList[N + 1]{};
  for (std::size_t i = 0; i < listed.count; ++i) {
    if (listed.node[i] != di::detail::kNone) {
      inList[listed.node[i]] = true;
    }
  }
  di::detail::Message m;
  m << "di: ";
  m.quoted(di::detail::typeName<Base>())
      << "'s `di::testing::AutoMocks` does not match the keys that start "
         "mocked\n";
  m << "  missing:";
  for (std::size_t n = 0; n < N; ++n) {
    if (mocked.mocked[n] && !inList[n]) {
      m << " `" << names[n] << "`";
    }
  }
  m << "\n  extra:  ";
  const auto listedNames = listedKeyNames(typename Base::autoMocks{});
  for (std::size_t i = 0; i < listed.count; ++i) {
    if (listed.node[i] == di::detail::kNone || !mocked.mocked[listed.node[i]]) {
      m << " `" << listedNames.name[i] << "`";
    }
  }
  m << "\n  fix:  list exactly the mocked keys, or drop "
       "`di::testing::AutoMocks`\n";
  return m;
}

template <class M, class V>
constexpr std::uint32_t instanceNode() {
  return static_cast<std::uint32_t>(
      di::detail::Storage<M>::kBindings +
      di::detail::indexIn<V>(typename di::detail::Flatten<M>::instances{}));
}

template <class Base, class... D>
bool storeDefaults(
    di::detail::Storage<typename Base::module>& storage,
    std::uint32_t node,
    di::detail::List<D...>) {
  using M = typename Base::module;
  bool stored = false;
  (
      [&] {
        using V = std::remove_cvref_t<decltype(D::value())>;
        if (!stored && node == instanceNode<M, V>()) {
          storage.storeInstance(D::value());
          stored = true;
        }
      }(),
      ...);
  return stored;
}

// The first Defaults<> function whose result is not one of the module's
// Instances; the list's size when there is none.
template <class Base, class... D>
consteval std::size_t firstBadDefault(di::detail::List<D...>) {
  using Instances =
      typename di::detail::Flatten<typename Base::module>::instances;
  const bool bad[] = {
      !di::detail::Contains<
          std::remove_cvref_t<decltype(D::value())>,
          Instances>::value...,
      true};
  std::size_t i = 0;
  while (!bad[i]) {
    ++i;
  }
  return i;
}

template <class Base, class... D, class... I>
consteval di::detail::Message badDefaultMessage(
    std::size_t bad,
    di::detail::List<D...>,
    di::detail::List<I...>) {
  const std::string_view results[] = {
      di::detail::displayName<std::remove_cvref_t<decltype(D::value())>>()...,
      {}};
  di::detail::Message m;
  m << "di: a `di::testing::Defaults` function of ";
  m.quoted(di::detail::typeName<Base>()) << " returns ";
  m.quoted(results[bad]) << ", which is not a `di::Instance` of its module\n";
  m << "  fix:  return one of its Instances:";
  ((m << " `" << di::detail::displayName<I>() << "`"), ...);
  m << "\n";
  return m;
}

template <class Base>
bool storeDefault(void* storage, std::uint32_t node) {
  return storeDefaults<Base>(
      *static_cast<di::detail::Storage<typename Base::module>*>(storage),
      node,
      typename Base::defaults{});
}

template <class M>
void releaseInstance(Slot* slots, std::uint32_t node) {
  di::detail::ThunksFor<M>::thunks.destroy[node](slots[node]);
}

// A scope test base's parent keys must each be bound by a module enclosing the
// scope; otherwise the module that declares it reports the read itself.
template <class K, class... A>
consteval bool boundInChain() {
  return (
      false || ... ||
      (di::detail::findKey<di::detail::Keys<A>::N, K>(
           di::detail::Keys<A>::table.e) != di::detail::kNone));
}
template <class M>
struct ParentKeysOf {
  static constexpr bool bound = true;
};
template <class S, class... A, di::detail::ScopeKind Kind>
struct ParentKeysOf<ScopeTestModule<S, di::detail::List<A...>, Kind>> {
  using Root = __type_pack_element<0, A...>;
  template <class... K>
  static consteval bool allBound(di::detail::List<K...>) {
    const bool b[] = {boundInChain<K, A...>()..., true};
    for (const bool k : b) {
      if (!k) {
        return false;
      }
    }
    return true;
  }
  static constexpr bool bound = allBound(
      typename di::detail::ParentReadsOf<
          di::detail::ScopeOwn<S, di::detail::List<A...>, Kind>>::keys{});
};

template <class M>
consteval std::string_view scopeNameOf() {
  if constexpr (IsScopeTestModule<M>::value) {
    return di::detail::typeName<typename IsScopeTestModule<M>::scope>();
  } else {
    return {};
  }
}

template <class Base>
TestModuleView moduleView() {
  using M = typename Base::module;
  using S = di::detail::SchedulerTablesFor<M>;
  constexpr std::size_t N = di::detail::PlanFor<M>::N;
  return {
      .table = S::table,
      .steps = std::span<const di::detail::NodeSteps>(S::steps.steps, N + 1),
      .sync = di::detail::SyncBuildFor<M>::table.v,
      .nodes = std::span<const TestNode>(TestNodesFor<Base>::table.nodes, N),
      .base = di::detail::typeName<Base>(),
      .module = di::detail::typeName<M>(),
      .scope = detail::scopeNameOf<M>(),
      .graph = &di::detail::GraphInfoFor<M>::info,
      .makeExecution = &di::detail::makeExecution<M>,
      .rejectOwnedExecutor = &di::detail::rejectTeardownOnOwnedExecutor<M>,
      .bindings = di::detail::Storage<M>::kBindings,
      .storeDefault = &storeDefault<Base>,
      .releaseInstance = &releaseInstance<M>};
}

} // namespace facebook::di::testing::detail

namespace facebook::di::testing {

template <class Base>
TestContainer<Base>::TestContainer(TestOptions options) {
  FOLLY_PUSH_WARNING
  FOLLY_CLANG_DISABLE_WARNING("-Wc++26-extensions")
  if constexpr (di::detail::Flatten<Module>::hasUnits) {
    static_assert(
        false,
        di::detail::unitsUnsupportedMessage_v<
            typename Base::tested,
            di::detail::UnitsForm::TestBase>.view());
  } else if constexpr (!di::detail::ok_v<Module>) {
    static_assert(false, di::detail::message_v<Module>.view());
  } else if constexpr (constexpr std::size_t bad =
                           detail::firstBadDefault<Base>(
                               typename Base::defaults{});
                       bad < di::detail::size(typename Base::defaults{})) {
    static_assert(
        false,
        detail::badDefaultMessage<Base>(
            bad,
            typename Base::defaults{},
            typename di::detail::Flatten<Module>::instances{})
            .view());
  } else if constexpr (!detail::ParentKeysOf<Module>::bound) {
    static_assert(
        false,
        di::detail::message_v<typename detail::ParentKeysOf<Module>::Root>.view());
  } else if constexpr (!detail::autoMocksOk<Base>()) {
    static_assert(false, detail::autoMocksMessage<Base>().view());
  } else {
    storage_.allocateArena();
    state_ = std::make_unique<detail::TestState>(detail::TestStateParams{
        .module = detail::moduleView<Base>(),
        .storage = &storage_,
        .slots = storage_.slots(),
        .arena = storage_.arena(),
        .options = std::move(options),
        .instance = this});
  }
  FOLLY_POP_WARNING
}

template <class Base>
TestContainer<Base>::~TestContainer() {
  if (state_) {
    state_->tearDownOnDestruction();
  }
}

template <class Base>
void TestContainer<Base>::realNode(std::uint32_t node) {
  state_->real(node);
}

template <class Base>
void TestContainer<Base>::strictNode(std::uint32_t node) {
  state_->strict(node);
}

template <class Base>
void TestContainer<Base>::provideNode(std::uint32_t node) {
  state_->requireProvidable(node);
}

template <class Base>
void TestContainer<Base>::providedNode(std::uint32_t node) {
  state_->provided(node);
}

template <class Base>
void TestContainer<Base>::presetNode(
    std::uint32_t node,
    void (*release)(di::detail::Slot&)) {
  state_->preset(node, release);
}

template <class Base>
void TestContainer<Base>::fakeNode(
    std::uint32_t node,
    detail::FakeRecipe recipe) {
  state_->fake(node, std::move(recipe));
}

template <class Base>
di::detail::Slot* TestContainer<Base>::extraMockSlot(
    std::uint64_t key,
    std::uint64_t mockType,
    void* (*make)(di::detail::Slot&, MockStrictness),
    void (*release)(di::detail::Slot&)) {
  return state_->extraMockSlot(key, mockType, make, release);
}

template <class Base>
void TestContainer<Base>::strictExtra(std::uint64_t key) {
  state_->strictExtra(key);
}

template <class Base>
void* TestContainer<Base>::extraMock(
    std::uint64_t key,
    std::uint64_t mockType) {
  return state_->extraMock(key, mockType);
}

template <class Base>
void* TestContainer<Base>::mockNode(
    std::uint32_t node,
    std::uint64_t mockType) {
  return state_->mock(node, mockType);
}

template <class Base>
const di::detail::Slot& TestContainer<Base>::readySlot(std::uint32_t node) {
  state_->ensure(node);
  return storage_.slots()[node];
}

template <class Base>
void TestContainer<Base>::rejectSkipped(std::uint32_t node) const {
  state_->rejectSkipped(node);
}

template <class Base>
folly::coro::movable_task<void> TestContainer<Base>::co_ensure(
    std::uint32_t node) {
  return state_->co_ensure(node);
}

template <class Base>
folly::coro::movable_task<void> TestContainer<Base>::co_teardown() {
  return state_->co_teardown();
}

} // namespace facebook::di::testing
