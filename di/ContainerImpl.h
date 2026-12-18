/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Analysis and codegen for Container<M>. Include only from the TU that owns a
// module (`template class facebook::di::Container<M>;`).

#include <di/Container.h>
#include <di/Graph.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <new>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <type_traits>
#include <utility>

#include <di/Background.h>
#include <di/Scope.h>
#include <di/Unit.h>
#include <di/detail/Analyze.h>
#include <di/detail/Args.h>
#include <di/detail/Diagnostics.h>
#include <di/detail/FactoryNode.h>
#include <di/detail/Recipe.h>
#include <di/detail/Report.h>
#include <di/detail/Scheduler.h>
#include <di/detail/ScopeRuntime.h>
#include <di/detail/Splice.h>
#include <di/detail/UnitDescriptor.h>
#include <folly/Executor.h>
#include <folly/Portability.h>
#include <folly/coro/CurrentExecutor.h>
#include <folly/coro/ViaIfAsync.h>
#include <folly/executors/CPUThreadPoolExecutor.h>
#include <folly/executors/GlobalExecutor.h>
#include <folly/executors/StrandExecutor.h>
#include <folly/executors/thread_factory/NamedThreadFactory.h>
#include <folly/memory/not_null.h>

namespace facebook::di::detail {

using BuildAsyncFn = folly::coro::movable_task<void> (*)(BuildArgs);
using CleanupAsyncFn = folly::coro::movable_task<void> (*)(Slot&);

template <
    class Node,
    bool Ref,
    bool Shared,
    class Requests = typename NodeInfo<Node>::requests,
    class Seq = std::make_index_sequence<detail::size(Requests{})>>
struct NodeOps {
  // Inert entries (see NodeKey).
  static void build(const BuildArgs&) {}
  static void destroy(Slot&) {}
};

// One function per node: the table points straight at NodeOps::build.
template <
    class I,
    class Impl,
    class... Mods,
    bool Ref,
    bool Shared,
    class... R,
    std::size_t... K>
struct NodeOps<
    Bind<I, Impl, Mods...>,
    Ref,
    Shared,
    List<R...>,
    std::index_sequence<K...>> {
  using Recipe = RecipeOf<Bind<I, Impl, Mods...>>;
  using Key = KeyObject<I>;
  static constexpr bool kInline = NodeInfo<Bind<I, Impl, Mods...>>::isInline;
  static constexpr bool kTransient =
      NodeInfo<Bind<I, Impl, Mods...>>::isTransient;
  static constexpr bool kFactory = NodeInfo<Bind<I, Impl, Mods...>>::isFactory;
  static_assert(
      !(kInline && Shared),
      "di: a di::Inline binding can only be injected by reference");

  using Factory = typename FactoryNodeFor<
      kFactory,
      Key,
      Recipe,
      List<R...>,
      std::index_sequence<K...>>::type;

  static void build(const BuildArgs& a) {
    Slot& me = a.slots[a.self];
    if constexpr (kFactory) {
      Slot* const requests[] = {a.slots + a.deps[K]..., nullptr};
      Factory::publish(me, requests);
    } else if constexpr (kTransient) {
      // The maker reads its dependencies' slots whenever a product is
      // requested; `owner` keeps the node's row of dependency ids.
      using Deps = const std::uint32_t*;
      static_assert(sizeof(Deps) <= sizeof(me.owner));
      ::new (static_cast<void*>(me.owner)) Deps(a.deps);
      me.obj = a.slots;
      me.maker = reinterpret_cast<ErasedFn>(&makeKey);
      if constexpr (Shared) {
        me.sharedGetter = reinterpret_cast<ErasedFn>(&makeShared);
      }
    } else if constexpr (kInline) {
      me.obj = Recipe::construct(a.at, arg<R>(a, K)...);
      registerGetters(me);
    } else if constexpr (requires { Recipe::kAlternatives; }) {
      publish(me, makeChosen(a));
    } else {
      publish(me, Recipe::make(arg<R>(a, K)...));
    }
  }

  // A di::Select key: only the chosen alternative's requests become proxies.
  // A selector override can choose an index the Select does not have.
  static std::shared_ptr<Impl> makeChosen(const BuildArgs& a) {
    const std::size_t chosen = refFrom<Choice>(a.slots[a.deps[0]]).index;
    std::shared_ptr<Impl> made;
    [&]<std::size_t... A>(std::index_sequence<A...>) {
      (void)((chosen == A && ((made = makeAlternative<A>(a)), true)) || ...);
    }(std::make_index_sequence<Recipe::count>{});
    if (made == nullptr) {
      detail::chosenAlternative<typename Recipe::key, Recipe::count>(chosen);
    }
    return made;
  }
  template <std::size_t A>
  static std::shared_ptr<Impl> makeAlternative(const BuildArgs& a) {
    using Alt = typename Recipe::template Alternative<A>;
    return makeAlternativeFrom<Alt, Recipe::begin[A]>(
        a, typename Alt::requests{});
  }
  template <class Alt, std::size_t Begin, class... Q>
  static std::shared_ptr<Impl> makeAlternativeFrom(
      const BuildArgs& a,
      List<Q...>) {
    return [&]<std::size_t... J>(std::index_sequence<J...>) {
      return std::shared_ptr<Impl>(Alt::make(arg<Q>(a, Begin + J)...));
    }(std::index_sequence_for<Q...>{});
  }

  // Only async nodes get a coroutine (rule R8). `a` is by value: the frame
  // owns everything the factory reads while suspended.
  static folly::coro::movable_task<void> buildAsync(BuildArgs a) {
    publish(
        a.slots[a.self],
        Recipe::adopt(co_await Recipe::factory(arg<R>(a, K)...)));
  }

  // Only nodes whose impl has the co_cleanup CPO get one (rule R8).
  // A `di::Background&` request is served by the node's own slot.
  template <class Request>
  static Arg<Request> arg(const BuildArgs& a, std::size_t k) {
    if constexpr (RequestTraits<Request>::shape == Shape::Background) {
      return Arg<Request>{a.slots + a.self};
    } else {
      return Arg<Request>{a.slots + a.deps[k]};
    }
  }

  // Only impls with the co_cleanup CPO, and counted factories, get one (rule
  // R8).
  static folly::coro::movable_task<void> cleanupAsync(Slot& s) {
    if constexpr (kFactory) {
      co_await Factory::stop(s);
    } else {
      co_await folly::coro::co_cleanup(std::move(*static_cast<Impl*>(s.obj)));
    }
  }

  static void publish(Slot& me, std::shared_ptr<Impl>&& made) {
    using P = std::shared_ptr<Impl>;
    static_assert(sizeof(P) == sizeof(me.owner));
    P* p = ::new (static_cast<void*>(me.owner)) P(std::move(made));
    me.obj = p->get();
    if constexpr (Shared) {
      me.sharedGetter = reinterpret_cast<ErasedFn>(&sharedAs<Impl, Key>);
    }
    registerGetters(me);
  }

  static void registerGetters(Slot& me) {
    if constexpr (Ref) {
      me.refGetter = reinterpret_cast<ErasedFn>(&refAs<Impl, Key>);
    }
  }

  // A new product from the dependencies recorded at build time.
  static std::unique_ptr<Impl> makeImpl(const Slot& self) {
    Slot* slots = static_cast<Slot*>(self.obj);
    const BuildArgs a{
        slots,
        *__builtin_launder(
            reinterpret_cast<const std::uint32_t* const*>(self.owner)),
        static_cast<std::uint32_t>(&self - slots),
        nullptr};
    return Recipe::makeUnique(arg<R>(a, K)...);
  }
  static std::unique_ptr<Key> makeKey(const Slot& self) {
    return makeImpl(self);
  }
  static std::shared_ptr<Key> makeShared(const Slot& self) {
    return makeImpl(self);
  }

  static void destroy(Slot& s) {
    if constexpr (kFactory) {
      Factory::destroy(s);
    } else if constexpr (kTransient) {
      // Products belong to their holders; the node keeps nothing.
    } else if constexpr (kInline) {
      static_cast<Impl*>(s.obj)->~Impl();
    } else {
      using P = std::shared_ptr<Impl>;
      __builtin_launder(reinterpret_cast<P*>(s.owner))->~P();
    }
  }
};

// Instances are stored by the Container constructor and released after every
// built node.
template <class T, bool Ref, bool Shared>
struct NodeOps<InstanceNode<T>, Ref, Shared, List<>, std::index_sequence<>> {
  static void build(const BuildArgs&) {}
  static void destroy(Slot& s) {
    using P = std::shared_ptr<KeyObject<T>>;
    __builtin_launder(reinterpret_cast<P*>(s.owner))->~P();
  }
};

// Serves its key from the object its owner node built: copies the owner's
// object pointer and, for shared storage, its shared_ptr (rule R6: one copy).
template <class Original, class Owner, bool Ref, bool Shared, class R>
struct NodeOps<
    AliasNode<Original, Owner>,
    Ref,
    Shared,
    List<R>,
    std::index_sequence<0>> {
  using Key = KeyObject<typename NodeKey<Original>::type>;
  using Impl = typename OwnerTraits<Owner>::impl;
  static constexpr bool kInline = OwnerTraits<Owner>::isInline;
  static constexpr bool kTransient = OwnerTraits<Owner>::isTransient;
  using P = std::shared_ptr<Impl>;

  static void build(const BuildArgs& a) {
    Slot& me = a.slots[a.self];
    const Slot& owner = a.slots[a.deps[0]];
    if constexpr (kTransient) {
      // Another key of a transient impl: products from the owner's recipe.
      me.obj = const_cast<Slot*>(&owner);
      me.maker = reinterpret_cast<ErasedFn>(&makeKey);
      if constexpr (Shared) {
        me.sharedGetter = reinterpret_cast<ErasedFn>(&makeShared);
      }
      return;
    }
    me.obj = owner.obj;
    if constexpr (!kInline) {
      ::new (static_cast<void*>(me.owner))
          P(*__builtin_launder(reinterpret_cast<const P*>(owner.owner)));
      if constexpr (Shared) {
        me.sharedGetter = reinterpret_cast<ErasedFn>(&sharedAs<Impl, Key>);
      }
    }
    if constexpr (Ref) {
      me.refGetter = reinterpret_cast<ErasedFn>(&refAs<Impl, Key>);
    }
  }

  static std::unique_ptr<Key> makeKey(const Slot& self) {
    return NodeOps<Owner, false, false>::makeImpl(
        *static_cast<const Slot*>(self.obj));
  }
  static std::shared_ptr<Key> makeShared(const Slot& self) {
    return NodeOps<Owner, false, false>::makeImpl(
        *static_cast<const Slot*>(self.obj));
  }

  static void destroy(Slot& s) {
    if constexpr (!kInline && !kTransient) {
      __builtin_launder(reinterpret_cast<P*>(s.owner))->~P();
    }
  }
};

// Serves its key from a member of the owner's object; shared ownership is an
// aliasing shared_ptr that keeps the whole composite alive.
template <class K, auto Member, class Owner, bool Ref, bool Shared, class R>
struct NodeOps<
    AliasNode<Project<K, Member>, Owner>,
    Ref,
    Shared,
    List<R>,
    std::index_sequence<0>> {
  using Key = KeyObject<K>;
  using Impl = typename OwnerTraits<Owner>::impl;
  using Composite = typename MemberOf<decltype(Member)>::composite;
  using A = typename MemberOf<decltype(Member)>::member;
  static constexpr bool kInline = OwnerTraits<Owner>::isInline;
  using P = std::shared_ptr<A>;

  static void build(const BuildArgs& a) {
    Slot& me = a.slots[a.self];
    const Slot& owner = a.slots[a.deps[0]];
    Composite& composite = *static_cast<Impl*>(owner.obj);
    A* member = &(composite.*Member);
    me.obj = member;
    if constexpr (!kInline) {
      using OwnerP = std::shared_ptr<Impl>;
      ::new (static_cast<void*>(me.owner))
          P(*__builtin_launder(reinterpret_cast<const OwnerP*>(owner.owner)),
            member);
      if constexpr (Shared) {
        me.sharedGetter = reinterpret_cast<ErasedFn>(&sharedAs<A, Key>);
      }
    }
    if constexpr (Ref) {
      me.refGetter = reinterpret_cast<ErasedFn>(&refAs<A, Key>);
    }
  }

  static void destroy(Slot& s) {
    if constexpr (!kInline) {
      __builtin_launder(reinterpret_cast<P*>(s.owner))->~P();
    }
  }
};

template <std::size_t N>
struct Thunks {
  BuildFn build[N + 1];
  BuildAsyncFn buildAsync[N + 1];
  CleanupAsyncFn cleanupAsync[N + 1];
  DestroyFn destroy[N + 1];
};

template <class M>
constexpr bool needsRef(std::size_t n) {
  return PlanFor<M>::exposure.needsRef[n];
}
template <class M>
constexpr bool needsShared(std::size_t n) {
  return PlanFor<M>::exposure.needsShared[n];
}

// Exactly one of build and buildAsync per node, so a sync recipe never gets a
// coroutine and an async one never a sync thunk.
template <class Node, bool Ref, bool Shared>
constexpr BuildFn buildThunk() {
  if constexpr (NodeInfo<Node>::asyncBuild) {
    return nullptr;
  } else {
    return &NodeOps<Node, Ref, Shared>::build;
  }
}
template <class Node, bool Ref, bool Shared>
constexpr BuildAsyncFn buildAsyncThunk() {
  if constexpr (NodeInfo<Node>::asyncBuild) {
    return &NodeOps<Node, Ref, Shared>::buildAsync;
  } else {
    return nullptr;
  }
}

template <class Node, bool Ref, bool Shared>
constexpr CleanupAsyncFn cleanupAsyncThunk() {
  if constexpr (NodeInfo<Node>::hasCleanup) {
    return &NodeOps<Node, Ref, Shared>::cleanupAsync;
  } else {
    return nullptr;
  }
}

// A node only unchosen di::Select alternatives need: its steps run only when
// its selector chose one of its alternatives, and a skipped node's slot stays
// empty, so its teardown steps skip too.
template <class M>
bool guardChosenAt(const Slot* slots, std::uint32_t n) {
  const auto& g = PlanFor<M>::guards;
  if (!g.isGuarded(n)) {
    return true;
  }
  const Slot& selector = slots[g.selector[n]];
  if (selector.obj == nullptr) {
    return false;
  }
  const std::size_t chosen = refFrom<Choice>(selector).index;
  return chosen < 64 && ((g.mask[n] >> chosen) & 1) != 0;
}
template <class M, std::size_t I>
bool guardChosen(const Slot* slots) {
  return detail::guardChosenAt<M>(slots, I);
}
template <class M, std::size_t I, class Node, bool Ref, bool Shared>
struct GuardedOps {
  using Ops = NodeOps<Node, Ref, Shared>;
  static void build(const BuildArgs& a) {
    if (detail::guardChosen<M, I>(a.slots)) {
      Ops::build(a);
    }
  }
  static folly::coro::movable_task<void> buildAsync(BuildArgs a) {
    if (detail::guardChosen<M, I>(a.slots)) {
      co_await Ops::buildAsync(a);
    }
  }
  static folly::coro::movable_task<void> cleanupAsync(Slot& s) {
    if (s.obj != nullptr) {
      co_await Ops::cleanupAsync(s);
    }
  }
  static void destroy(Slot& s) {
    if (s.obj != nullptr) {
      Ops::destroy(s);
    }
  }
};
template <class M, std::size_t I>
constexpr bool guarded() {
  return PlanFor<M>::guards.isGuarded(I);
}
template <class M, std::size_t I, class Node, bool Ref, bool Shared>
constexpr BuildFn buildThunkAt() {
  if constexpr (!guarded<M, I>() || NodeInfo<Node>::asyncBuild) {
    return buildThunk<Node, Ref, Shared>();
  } else {
    return &GuardedOps<M, I, Node, Ref, Shared>::build;
  }
}
template <class M, std::size_t I, class Node, bool Ref, bool Shared>
constexpr BuildAsyncFn buildAsyncThunkAt() {
  if constexpr (!guarded<M, I>() || !NodeInfo<Node>::asyncBuild) {
    return buildAsyncThunk<Node, Ref, Shared>();
  } else {
    return &GuardedOps<M, I, Node, Ref, Shared>::buildAsync;
  }
}
template <class M, std::size_t I, class Node, bool Ref, bool Shared>
constexpr CleanupAsyncFn cleanupAsyncThunkAt() {
  if constexpr (!guarded<M, I>() || !NodeInfo<Node>::hasCleanup) {
    return cleanupAsyncThunk<Node, Ref, Shared>();
  } else {
    return &GuardedOps<M, I, Node, Ref, Shared>::cleanupAsync;
  }
}
template <class M, std::size_t I, class Node, bool Ref, bool Shared>
constexpr DestroyFn destroyThunkAt() {
  if constexpr (!guarded<M, I>()) {
    return &NodeOps<Node, Ref, Shared>::destroy;
  } else {
    return &GuardedOps<M, I, Node, Ref, Shared>::destroy;
  }
}

template <class M, class... Node, std::size_t... I>
consteval Thunks<sizeof...(Node)> makeThunks(
    List<Node...>,
    std::index_sequence<I...>) {
  if constexpr (!Flatten<M>::hasSelects) {
    return {
        {buildThunk<Node, needsRef<M>(I), needsShared<M>(I)>()..., nullptr},
        {buildAsyncThunk<Node, needsRef<M>(I), needsShared<M>(I)>()...,
         nullptr},
        {cleanupAsyncThunk<Node, needsRef<M>(I), needsShared<M>(I)>()...,
         nullptr},
        {&NodeOps<Node, needsRef<M>(I), needsShared<M>(I)>::destroy...,
         nullptr}};
  } else {
    return {
        {buildThunkAt<M, I, Node, needsRef<M>(I), needsShared<M>(I)>()...,
         nullptr},
        {buildAsyncThunkAt<M, I, Node, needsRef<M>(I), needsShared<M>(I)>()...,
         nullptr},
        {cleanupAsyncThunkAt<
             M,
             I,
             Node,
             needsRef<M>(I),
             needsShared<M>(I)>()...,
         nullptr},
        {destroyThunkAt<M, I, Node, needsRef<M>(I), needsShared<M>(I)>()...,
         nullptr}};
  }
}

template <std::size_t N>
struct Layout {
  std::size_t offset[N + 1]{};
  std::size_t total = 0;
};

template <class Node>
struct InlineSize {
  static constexpr std::size_t size = 0;
  static constexpr std::size_t align = 1;
};
template <class I, class Impl, class... Mods>
  requires NodeInfo<Bind<I, Impl, Mods...>>::isInline
struct InlineSize<Bind<I, Impl, Mods...>> {
  static constexpr std::size_t size = sizeof(Impl);
  static constexpr std::size_t align = alignof(Impl);
};
template <class SM>
struct ScopeTablesFor;

// A sync scope's factory node: the factory consumers hold, and the pool of
// arenas its scopes are built in. Its parent reads come from the slot array
// and request ids it was built with (the enclosing container's, or an
// enclosing scope's arena).
template <
    class S,
    class Ancestors,
    bool Ref,
    bool Shared,
    class... R,
    std::size_t... K>
struct NodeOps<
    ScopeEntry<S, ScopeKind::Sync, Ancestors>,
    Ref,
    Shared,
    List<R...>,
    std::index_sequence<K...>> {
  using SM = ScopeModule<S, Ancestors, ScopeKind::Sync>;
  using Key = ScopeFactoryKey<S, ScopeKind::Sync>;
  struct Node {
    explicit Node(ParentSlots parent)
        : state(ScopeTablesFor<SM>::ops, ScopeTablesFor<SM>::hooks, parent),
          factory(ScopeFactoryAccess::make<Key>(&state)) {}
    ScopeState state;
    Key factory;
  };
  using P = std::shared_ptr<Node>;

  static void build(const BuildArgs& a) {
    Slot& me = a.slots[a.self];
    static_assert(sizeof(P) == sizeof(me.owner));
    P* p = ::new (static_cast<void*>(me.owner))
        P(std::make_shared<Node>(ParentSlots{a.slots, a.deps}));
    me.obj = &(*p)->factory;
    if constexpr (Ref) {
      me.refGetter = reinterpret_cast<ErasedFn>(&refAs<Key, Key>);
    }
    if constexpr (Shared) {
      me.sharedGetter = reinterpret_cast<ErasedFn>(&shared);
    }
  }
  static std::shared_ptr<Key> shared(const Slot& s) {
    const P& p = *__builtin_launder(reinterpret_cast<const P*>(s.owner));
    return std::shared_ptr<Key>(p, &p->factory);
  }
  // Fatal while a scope it made is still live; a consumer still holding the
  // factory through shared ownership gets di::StoppedError from then on.
  static void destroy(Slot& s) {
    P* p = __builtin_launder(reinterpret_cast<P*>(s.owner));
    (*p)->state.stop();
    p->~P();
  }
};

template <class T>
struct InlineSize<SeedNode<T>> {
  static constexpr std::size_t size = sizeof(T);
  static constexpr std::size_t align = alignof(T);
};

template <class Node>
constexpr std::size_t inlineSize() {
  return InlineSize<Node>::size;
}
template <class Node>
constexpr std::size_t inlineAlign() {
  return InlineSize<Node>::align;
}

template <class... Node>
consteval Layout<sizeof...(Node)> makeLayout(List<Node...>) {
  constexpr std::size_t N = sizeof...(Node);
  const std::size_t sizes[N + 1] = {inlineSize<Node>()..., 0};
  const std::size_t aligns[N + 1] = {inlineAlign<Node>()..., 1};
  Layout<N> l{};
  std::size_t at = 0;
  for (std::size_t n = 0; n < N; ++n) {
    if (aligns[n] > alignof(std::max_align_t)) {
      throw "di: an over-aligned di::Inline impl or scope seed needs a dedicated arena";
    }
    at = (at + aligns[n] - 1) / aligns[n] * aligns[n];
    l.offset[n] = at;
    at += sizes[n];
  }
  l.total = at;
  return l;
}

template <class M>
struct ThunksFor {
  using nodes = ResolvedNodesOf<M>;
  static constexpr std::size_t N = detail::size(nodes{});
  static constexpr Thunks<N> thunks =
      detail::makeThunks<M>(nodes{}, std::make_index_sequence<N>{});
  static constexpr Layout<N> layout = detail::makeLayout(nodes{});
};

// What the scheduler core's `void* container` points at.
// Where co_build runs a graph: the scheduler's control strand, and what node
// steps run on.
struct Execution {
  std::shared_ptr<folly::StrandContext> strand;
  folly::Executor::KeepAlive<> parent;
  folly::Executor::KeepAlive<> control;
  Serialize serialize = Serialize::OnStrand;
  std::optional<std::chrono::milliseconds> teardownDeadline;
  std::shared_ptr<Observer> observer;
  std::optional<std::uint64_t> shuffleSeed;
  // Joined last, after teardown released `blocking`.
  std::unique_ptr<folly::CPUThreadPoolExecutor> blockingPool;
  folly::Executor::KeepAlive<> blocking;
  // One per node that requests `di::Background&`, indexed by node.
  std::unique_ptr<std::unique_ptr<Background>[]> backgrounds;
};

template <class Node>
constexpr bool nodeUsesBackground() {
  return NodeInfo<Node>::usesBackground;
}
template <std::size_t N>
struct BackgroundTable {
  bool uses[N + 1];
  bool any = false;
};
template <class... Node>
consteval BackgroundTable<sizeof...(Node)> makeBackgrounds(List<Node...>) {
  BackgroundTable<sizeof...(Node)> t{{nodeUsesBackground<Node>()..., false}};
  for (const bool u : t.uses) {
    t.any = t.any || u;
  }
  return t;
}
template <class M>
struct BackgroundsFor {
  static constexpr auto table = detail::makeBackgrounds(ResolvedNodesOf<M>{});
};

using OnExecutorFn = folly::Executor& (*)(const Slot&);
template <class K>
folly::Executor& onExecutorOf(const Slot& s) {
  return refFrom<KeyObject<K>>(s);
}
template <class Node>
constexpr Placement nodePlacementOf() {
  return NodeInfo<Node>::placement;
}
template <class Node>
constexpr OnExecutorFn onExecutorFnOf() {
  using E = typename NodeInfo<Node>::onKey;
  if constexpr (std::is_void_v<E>) {
    return nullptr;
  } else {
    return &onExecutorOf<E>;
  }
}
template <class M, class Node>
consteval std::uint32_t onNodeOf() {
  using E = typename NodeInfo<Node>::onKey;
  if constexpr (std::is_void_v<E>) {
    return kNone;
  } else {
    return detail::findKey<Keys<M>::N, E>(Keys<M>::table.e);
  }
}

template <std::size_t N>
struct PlacementTable {
  Placement placement[N + 1];
  OnExecutorFn on[N + 1];
  std::uint32_t onNode[N + 1];
  bool anyBlocking = false;
};
template <class M, class... Node>
consteval PlacementTable<sizeof...(Node)> makePlacements(List<Node...>) {
  PlacementTable<sizeof...(Node)> t{
      {nodePlacementOf<Node>()..., Placement::Strand},
      {onExecutorFnOf<Node>()..., nullptr},
      {onNodeOf<M, Node>()..., kNone}};
  for (const Placement p : t.placement) {
    t.anyBlocking = t.anyBlocking || p == Placement::Blocking;
  }
  return t;
}
// The executor a built executor node is, to recognize a teardown awaited on
// one of them.
using AsExecutorFn = const folly::Executor* (*)(const Slot&);
template <class Impl>
const folly::Executor* asExecutor(const Slot& s) {
  return static_cast<const Impl*>(s.obj);
}
template <class Node>
struct ImplOfNode {
  using type = void;
};
template <class I, class Impl, class... Mods>
struct ImplOfNode<Bind<I, Impl, Mods...>> {
  using type = Impl;
};
template <class Node>
constexpr AsExecutorFn asExecutorFnOf() {
  if constexpr (NodeInfo<Node>::isExecutor) {
    return &asExecutor<typename ImplOfNode<Node>::type>;
  } else {
    return nullptr;
  }
}
template <std::size_t N>
struct ExecutorNodeTable {
  AsExecutorFn as[N + 1];
};
template <class... Node>
consteval ExecutorNodeTable<sizeof...(Node)> makeExecutorNodes(List<Node...>) {
  return {{asExecutorFnOf<Node>()..., nullptr}};
}
template <class M>
struct ExecutorNodesFor {
  static constexpr auto table = detail::makeExecutorNodes(ResolvedNodesOf<M>{});
};

template <class M>
struct PlacementsFor {
  static constexpr auto table = detail::makePlacements<M>(ResolvedNodesOf<M>{});
};

struct RuntimeView {
  Slot* slots;
  std::byte* arena;
  Execution* execution = nullptr;
};

// Each node's resolved request ids, one per recipe request (the CSR in Plan
// leaves out `di::Background&` requests, which are not edges).
template <std::size_t N>
struct RequestIdTable {
  const std::uint32_t* ids[N + 1];
};
template <class M, class... Node>
consteval RequestIdTable<sizeof...(Node)> makeRequestIds(List<Node...>) {
  return {{depPtr<M, Node>()..., nullptr}};
}
template <class M>
struct RequestIdsFor {
  static constexpr auto table = detail::makeRequestIds<M>(ResolvedNodesOf<M>{});
};

// A ParentRef slot forwards to the enclosing scope's slot for its key: its
// owner holds that slot's address, and only the getters the enclosing slot
// has are registered.
inline const Slot& enclosingSlot(const Slot& s) {
  return **__builtin_launder(reinterpret_cast<const Slot* const*>(s.owner));
}
template <class K>
K& forwardRef(const Slot& s) {
  return refFrom<K>(enclosingSlot(s));
}
template <class K>
std::shared_ptr<K> forwardShared(const Slot& s) {
  return sharedFrom<K>(enclosingSlot(s));
}
template <class K>
std::unique_ptr<K> forwardMake(const Slot& s) {
  return makeFrom<K>(enclosingSlot(s));
}
template <class K>
void forwardTo(Slot& me, const Slot& enclosing) {
  ::new (static_cast<void*>(me.owner)) const Slot*(&enclosing);
  me.obj = enclosing.obj;
  if (enclosing.refGetter != nullptr) {
    me.refGetter = reinterpret_cast<ErasedFn>(&forwardRef<K>);
  }
  if (enclosing.sharedGetter != nullptr) {
    me.sharedGetter = reinterpret_cast<ErasedFn>(&forwardShared<K>);
  }
  if (enclosing.maker != nullptr) {
    me.maker = reinterpret_cast<ErasedFn>(&forwardMake<K>);
  }
}

// A unit's import, and a composing container's view of a unit's export: the
// slot forwards to the slot serving its key in the other module, whose
// address the composing container stores in `owner` before the build.
template <class K>
void forwardToStored(Slot& me) {
  detail::forwardTo<KeyObject<K>>(me, detail::enclosingSlot(me));
}
template <class K, bool Ref, bool Shared>
struct NodeOps<ImportNode<K>, Ref, Shared, List<>, std::index_sequence<>> {
  static void build(const BuildArgs& a) {
    detail::forwardToStored<K>(a.slots[a.self]);
  }
  static void destroy(Slot&) {}
};
template <class U, class E, bool Ref, bool Shared, class... R, std::size_t... K>
struct NodeOps<
    UnitExportNode<U, E>,
    Ref,
    Shared,
    List<R...>,
    std::index_sequence<K...>> {
  static void build(const BuildArgs& a) {
    detail::forwardToStored<typename E::key>(a.slots[a.self]);
  }
  static void destroy(Slot&) {}
};

// For each key a scope reads from its parent, the first of the scope node's
// edges with that key: the request id the enclosing plan resolved for it.
template <class... R, class... K>
consteval auto parentEdges(List<R...>, List<K...>) {
  struct {
    std::uint32_t edge[sizeof...(K) + 1];
  } r{};
  const std::uint64_t requests[] = {requestKeyHash<R>()..., 0};
  const std::uint64_t keys[] = {hash_v<K>..., 0};
  for (std::size_t j = 0; j < sizeof...(K); ++j) {
    std::uint32_t i = 0;
    while (requests[i] != keys[j]) {
      ++i;
    }
    r.edge[j] = i;
  }
  return r;
}

template <class SM>
struct ScopeTablesFor;
template <class S, class Ancestors, ScopeKind Kind>
struct ScopeTablesFor<ScopeModule<S, Ancestors, Kind>> {
  using SM = ScopeModule<S, Ancestors, Kind>;
  using Own = ScopeOwn<S, Ancestors, Kind>;
  using P = PlanFor<SM>;
  using T = ThunksFor<SM>;
  using Reads = ParentReadsOf<Own>;
  static constexpr std::uint32_t kSeedsAt =
      static_cast<std::uint32_t>(detail::size(typename Flatten<S>::nodes{}));
  static constexpr std::uint32_t kParentsAt =
      static_cast<std::uint32_t>(detail::size(NodesOf<Own>{}));
  static constexpr auto edges =
      detail::parentEdges(typename Reads::requests{}, typename Reads::keys{});

  template <class... Seeds, std::size_t... I>
  static void storeSeedsIn(
      Slot* slots,
      std::byte* inline_,
      std::tuple<Seeds&&...>& seeds,
      std::index_sequence<I...>) {
    std::size_t stored = 0;
    try {
      (
          [&] {
            using V = std::remove_cvref_t<Seeds>;
            Slot& s = slots[kSeedsAt + I];
            s.obj = ::new (
                static_cast<void*>(inline_ + T::layout.offset[kSeedsAt + I]))
                V(std::move(std::get<I>(seeds)));
            s.refGetter = reinterpret_cast<ErasedFn>(&refAs<V, V>);
            ++stored;
          }(),
          ...);
    } catch (...) {
      destroySeedsUpTo(slots, stored, typename Flatten<S>::instances{});
      throw;
    }
  }
  template <class... V>
  static void storeSeeds(Slot* slots, std::byte* inline_, void* seeds) {
    storeSeedsIn(
        slots,
        inline_,
        *static_cast<std::tuple<V&&...>*>(seeds),
        std::index_sequence_for<V...>{});
  }
  template <class... V>
  static void destroySeedsUpTo(Slot* slots, std::size_t count, List<V...>) {
    [&]<std::size_t... I>(std::index_sequence<I...>) {
      (
          [&] {
            if (I < count) {
              static_cast<V*>(slots[kSeedsAt + I].obj)->~V();
              slots[kSeedsAt + I].obj = nullptr;
            }
          }(),
          ...);
    }(std::index_sequence_for<V...>{});
  }
  static void destroySeeds(Slot* slots) noexcept {
    destroySeedsUpTo(slots, ~std::size_t{0}, typename Flatten<S>::instances{});
  }
  template <class... K>
  static void fillParentsOf(Slot* slots, ParentSlots parent, List<K...>) {
    [&]<std::size_t... J>(std::index_sequence<J...>) {
      (forwardTo<KeyObject<K>>(
           slots[kParentsAt + J], parent.slots[parent.ids[edges.edge[J]]]),
       ...);
    }(std::index_sequence_for<K...>{});
  }
  static void fillParents(Slot* slots, ParentSlots parent) {
    fillParentsOf(slots, parent, typename Reads::keys{});
  }
  template <class... V>
  static constexpr auto storeSeedsFor(List<V...>) {
    return &storeSeeds<V...>;
  }

  static constexpr ScopeOps ops{
      .nodes = static_cast<std::uint32_t>(P::N),
      .arenaBytes = T::layout.total,
      .order = P::value.order,
      .ids = RequestIdsFor<SM>::table.ids,
      .offset = T::layout.offset,
      .build = T::thunks.build,
      .destroy = T::thunks.destroy,
      .scope = moduleName<SM>()};
  static constexpr ScopeHooks hooks{
      .storeSeeds = storeSeedsFor(typename Flatten<S>::instances{}),
      .destroySeeds = &destroySeeds,
      .fillParents = &fillParents};
};

template <class M>
BuildArgs buildArgs(const RuntimeView& v, NodeId node) {
  const std::uint32_t n = node.value;
  return {
      v.slots,
      RequestIdsFor<M>::table.ids[n],
      n,
      v.arena + ThunksFor<M>::layout.offset[n],
      v.execution != nullptr ? v.execution->observer.get() : nullptr};
}

template <class M>
folly::Executor::KeepAlive<> executorStep(void* view, NodeId node);
template <class M>
bool skippedStep(void* view, NodeId node) {
  return !detail::guardChosenAt<M>(
      static_cast<RuntimeView*>(view)->slots, node.value);
}
template <class M>
struct SchedulerTablesFor;

// A node that requests `di::Background&` gets it right before its build
// step, bound to the executor its steps run on.
template <class M>
void prepareBackground(RuntimeView& v, NodeId n) {
  if constexpr (BackgroundsFor<M>::table.any) {
    if (!BackgroundsFor<M>::table.uses[n.value] ||
        !detail::guardChosenAt<M>(v.slots, n.value)) {
      return;
    }
    auto executor = detail::executorStep<M>(&v, n);
    if (!executor) {
      executor = v.execution->control;
    }
    auto& background = v.execution->backgrounds[n.value];
    background = BackgroundAccess::create(
        std::move(executor), SchedulerTablesFor<M>::names.names[n.value]);
    v.slots[n.value].background = background.get();
  }
}

// One step function per module, not per node: they index the thunk tables.
template <class M>
void buildStep(void* view, NodeId n) {
  auto& v = *static_cast<RuntimeView*>(view);
  detail::prepareBackground<M>(v, n);
  ThunksFor<M>::thunks.build[n.value](detail::buildArgs<M>(v, n));
}
template <class M>
folly::coro::movable_task<void> buildAsyncStep(void* view, NodeId n) {
  auto& v = *static_cast<RuntimeView*>(view);
  detail::prepareBackground<M>(v, n);
  return ThunksFor<M>::thunks.buildAsync[n.value](detail::buildArgs<M>(v, n));
}
// Joins the node's Background. The object stays until the node is destroyed,
// since the node may hold a reference to it.
inline folly::coro::movable_task<void> releaseBackground(
    RuntimeView& v,
    NodeId n) {
  Slot& slot = v.slots[n.value];
  if (slot.background == nullptr) {
    co_return;
  }
  co_await BackgroundAccess::cancelAndJoin(*slot.background);
}

// Joins what the node started on its Background (the scheduler calls it
// after a failed build step and first in the node's teardown).
template <class M>
folly::coro::movable_task<void> drainStep(void* view, NodeId n) {
  return detail::releaseBackground(*static_cast<RuntimeView*>(view), n);
}
template <class M>
folly::coro::movable_task<void> cleanupAsyncStep(void* view, NodeId n) {
  return ThunksFor<M>::thunks.cleanupAsync[n.value](
      static_cast<RuntimeView*>(view)->slots[n.value]);
}
// Provided Instances are released by the destructor, after every built node.
template <class M>
void destroyStep(void* view, NodeId n) {
  auto& v = *static_cast<RuntimeView*>(view);
  if (n.value < detail::size(typename Flatten<M>::nodes{})) {
    ThunksFor<M>::thunks.destroy[n.value](v.slots[n.value]);
  }
  if (v.slots[n.value].background != nullptr) {
    v.slots[n.value].background = nullptr;
    v.execution->backgrounds[n.value].reset();
  }
}

// Where node `node` runs its steps. Unplaced nodes run inline on the control
// strand under Serialize::OnStrand and on the parent under ByExecutor. An
// On<E> node shares the control strand's queue (so it never overlaps other
// construction) but runs on E's threads.
template <class M>
folly::Executor::KeepAlive<> executorStep(void* view, NodeId node) {
  const auto& v = *static_cast<RuntimeView*>(view);
  const Execution& e = *v.execution;
  const auto& placements = PlacementsFor<M>::table;
  const std::uint32_t n = node.value;
  switch (placements.placement[n]) {
    case Placement::Parallel:
      return e.parent;
    case Placement::Blocking:
      return e.blocking;
    case Placement::On: {
      // A skipped node's executor may be skipped too: it then runs inline,
      // and its guarded step does nothing.
      if (v.slots[placements.onNode[n]].obj == nullptr) {
        break;
      }
      auto on = folly::getKeepAliveToken(
          placements.on[n](v.slots[placements.onNode[n]]));
      if (e.serialize == Serialize::OnStrand) {
        return folly::StrandExecutor::create(e.strand, std::move(on));
      }
      return on;
    }
    case Placement::Strand:
      break;
  }
  if (e.serialize == Serialize::ByExecutor) {
    return e.parent;
  }
  return {};
}

template <std::size_t N>
struct StepTable {
  NodeSteps steps[N + 1];
};
template <class M>
consteval StepTable<PlanFor<M>::N> makeSteps() {
  const auto& schedule = PlanFor<M>::schedule;
  StepTable<PlanFor<M>::N> t{};
  for (std::size_t n = 0; n < PlanFor<M>::N; ++n) {
    if (schedule.asyncBuild[n]) {
      t.steps[n].buildAsync = &buildAsyncStep<M>;
    } else {
      t.steps[n].build = &buildStep<M>;
    }
    if (ThunksFor<M>::thunks.cleanupAsync[n] != nullptr) {
      t.steps[n].cleanupAsync = &cleanupAsyncStep<M>;
    }
    t.steps[n].destroy = &destroyStep<M>;
    t.steps[n].executor = &executorStep<M>;
    if (PlanFor<M>::guards.isGuarded(n)) {
      t.steps[n].skipped = &skippedStep<M>;
    }
    if (BackgroundsFor<M>::table.uses[n]) {
      t.steps[n].drain = &drainStep<M>;
    }
  }
  return t;
}

// The steps come from the schedule's flags, the thunks from each node's
// NodeInfo; a mismatch would hand the scheduler a null thunk.
template <class M>
consteval bool stepsMatchThunks() {
  const auto& steps = makeSteps<M>();
  const auto& thunks = ThunksFor<M>::thunks;
  for (std::size_t n = 0; n < PlanFor<M>::N; ++n) {
    if ((steps.steps[n].buildAsync != nullptr) !=
            (thunks.buildAsync[n] != nullptr) ||
        (steps.steps[n].cleanupAsync != nullptr) !=
            (thunks.cleanupAsync[n] != nullptr)) {
      return false;
    }
  }
  return true;
}

template <std::size_t N>
struct NameTable {
  std::string_view names[N + 1];
};
template <class... Node>
consteval NameTable<sizeof...(Node)> keyNames(List<Node...>) {
  return {{nodeKeyNameOf<Node>()..., {}}};
}

// Views over PlanFor<M> for the non-template scheduler core.
// Teardown destroys every executor node; awaited on one, it would wait for
// that executor to finish destroying itself.
template <class M>
void rejectTeardownOnOwnedExecutor(
    const Slot* slots,
    std::span<const NodeId> built,
    const folly::Executor* current) {
  for (const NodeId n : built) {
    // Ids past the container's own are a unit's nodes, whose executor
    // tables only the unit's owner TU has.
    if (n.value >= PlanFor<M>::N) {
      continue;
    }
    const auto as = ExecutorNodesFor<M>::table.as[n.value];
    if (as != nullptr && as(slots[n.value]) == current) {
      throw std::logic_error(
          std::string("di: teardown of `") + std::string(typeName<M>()) +
          "` is awaited on `" +
          std::string(SchedulerTablesFor<M>::names.names[n.value]) +
          "`, an executor the container owns; it would be destroyed while "
          "running this teardown");
    }
  }
}

struct ExecutionOptions {
  folly::Executor::KeepAlive<> executor;
  Serialize serialize = Serialize::OnStrand;
  std::size_t blockingThreads = 4;
  std::optional<std::chrono::milliseconds> teardownDeadline;
  std::shared_ptr<Observer> observer;
  std::optional<std::uint64_t> shuffleSeed;
};

// The control strand over the parent executor, and the per-module pieces
// (Background table, blocking pool) only modules that need them get.
template <class M>
std::shared_ptr<Execution> makeExecution(ExecutionOptions options) {
  auto parent = options.executor ? std::move(options.executor)
                                 : folly::getGlobalCPUExecutor();
  auto strand = folly::StrandContext::create();
  folly::Executor::KeepAlive<> control =
      folly::StrandExecutor::create(strand, parent);
  auto execution = std::make_shared<Execution>(Execution{
      .strand = std::move(strand),
      .parent = std::move(parent),
      .control = std::move(control),
      .serialize = options.serialize,
      .teardownDeadline = options.teardownDeadline,
      .observer = std::move(options.observer),
      .shuffleSeed = options.shuffleSeed});
  if constexpr (BackgroundsFor<M>::table.any) {
    execution->backgrounds =
        std::make_unique<std::unique_ptr<Background>[]>(PlanFor<M>::N);
  }
  if constexpr (PlacementsFor<M>::table.anyBlocking) {
    execution->blockingPool = std::make_unique<folly::CPUThreadPoolExecutor>(
        options.blockingThreads,
        std::make_shared<folly::NamedThreadFactory>("di-blocking"));
    execution->blocking =
        folly::getKeepAliveToken(execution->blockingPool.get());
  }
  return execution;
}

// An async scope's factory node. Each entry is a run: the scope's slots and
// inline storage, an execution (a strand over the caller's executor, with
// the enclosing graph's observer), and the nodes it built. The node's own
// teardown step waits for every live run.
template <
    class S,
    class Ancestors,
    bool Ref,
    bool Shared,
    class... R,
    std::size_t... K>
struct NodeOps<
    ScopeEntry<S, ScopeKind::Async, Ancestors>,
    Ref,
    Shared,
    List<R...>,
    std::index_sequence<K...>> {
  using SM = ScopeModule<S, Ancestors, ScopeKind::Async>;
  using Key = ScopeFactoryKey<S, ScopeKind::Async>;
  using Tables = ScopeTablesFor<SM>;
  using Scheduled = SchedulerTablesFor<SM>;
  using T = ThunksFor<SM>;
  static constexpr std::size_t kSlots = PlanFor<SM>::N + 1;

  struct Node;
  static folly::coro::movable_task<void*> enter(void* node, void* seeds);
  static folly::coro::movable_task<void> teardown(void* run);
  static void drop(void* run) noexcept;
  static Slot* slotsOf(void* run) noexcept;
  static constexpr AsyncScopeOps kOps{
      .enter = &enter,
      .teardown = &teardown,
      .drop = &drop,
      .slots = &slotsOf};

  struct Node {
    Node(ParentSlots parent, Observer* observer)
        : parent(parent),
          observer(observer),
          factory(ScopeFactoryAccess::makeAsync<Key>(this, &kOps)) {}
    ParentSlots parent;
    Observer* observer;
    ProductCount live;
    Key factory;
  };
  struct Run {
    explicit Run(Node& node)
        : node(node),
          arena(
              std::make_unique<std::max_align_t[]>(
                  (T::layout.total + sizeof(std::max_align_t) - 1) /
                      sizeof(std::max_align_t) +
                  1)) {}
    std::byte* inline_() {
      return reinterpret_cast<std::byte*>(arena.get());
    }
    Node& node;
    Slot slots[kSlots]{};
    std::unique_ptr<std::max_align_t[]> arena;
    std::shared_ptr<Execution> execution;
    RuntimeView view{};
    std::vector<NodeId> built;
  };
  using P = std::shared_ptr<Node>;

  static ScheduleOptions options(Run& run) {
    return {
        .control = run.execution->control,
        .module = moduleName<SM>(),
        .observer = run.execution->observer.get(),
        .graph = &GraphInfoFor<SM>::info,
        .instance = &run};
  }

  static void build(const BuildArgs& a) {
    Slot& me = a.slots[a.self];
    static_assert(sizeof(P) == sizeof(me.owner));
    P* p = ::new (static_cast<void*>(me.owner))
        P(std::make_shared<Node>(ParentSlots{a.slots, a.deps}, a.observer));
    me.obj = &(*p)->factory;
    if constexpr (Ref) {
      me.refGetter = reinterpret_cast<ErasedFn>(&refAs<Key, Key>);
    }
    if constexpr (Shared) {
      me.sharedGetter = reinterpret_cast<ErasedFn>(&shared);
    }
  }
  static std::shared_ptr<Key> shared(const Slot& s) {
    const P& p = *__builtin_launder(reinterpret_cast<const P*>(s.owner));
    return std::shared_ptr<Key>(p, &p->factory);
  }
  static folly::coro::movable_task<void> cleanupAsync(Slot& s) {
    co_await (*__builtin_launder(reinterpret_cast<P*>(s.owner)))
        ->live.co_stop();
  }
  static void destroy(Slot& s) {
    P* p = __builtin_launder(reinterpret_cast<P*>(s.owner));
    (*p)->live.stop();
    p->~P();
  }
};

template <
    class S,
    class Ancestors,
    bool Ref,
    bool Shared,
    class... R,
    std::size_t... K>
folly::coro::movable_task<void*> NodeOps<
    ScopeEntry<S, ScopeKind::Async, Ancestors>,
    Ref,
    Shared,
    List<R...>,
    std::index_sequence<K...>>::enter(void* nodePtr, void* seeds) {
  Node& node = *static_cast<Node*>(nodePtr);
  if (!node.live.acquire()) {
    throwFactoryStopped(displayName<Key>());
  }
  std::unique_ptr<Run> run;
  bool seeded = false;
  try {
    run = std::make_unique<Run>(node);
    Tables::fillParents(run->slots, node.parent);
    Tables::storeSeedsFor(typename Flatten<S>::instances{})(
        run->slots, run->inline_(), seeds);
    seeded = true;
    // The enclosing graph outlives its scopes, and so does its observer.
    run->execution = makeExecution<SM>(
        {.executor = folly::getKeepAliveToken(
             co_await folly::coro::co_current_executor),
         .observer = std::shared_ptr<Observer>(
             std::shared_ptr<Observer>{}, node.observer)});
  } catch (...) {
    if (seeded) {
      Tables::destroySeeds(run->slots);
    }
    node.live.release();
    throw;
  }
  run->view = RuntimeView{run->slots, run->inline_(), run->execution.get()};
  auto built = co_await folly::coro::co_awaitTry(runBuild(
      Scheduled::table, Scheduled::steps.steps, &run->view, options(*run)));
  if (built.hasException()) {
    Tables::destroySeeds(run->slots);
    node.live.release();
    co_yield folly::coro::co_error(std::move(built.exception()));
  }
  run->built = std::move(built).value();
  co_return run.release();
}

template <
    class S,
    class Ancestors,
    bool Ref,
    bool Shared,
    class... R,
    std::size_t... K>
folly::coro::movable_task<void> NodeOps<
    ScopeEntry<S, ScopeKind::Async, Ancestors>,
    Ref,
    Shared,
    List<R...>,
    std::index_sequence<K...>>::teardown(void* runPtr) {
  std::unique_ptr<Run> run(static_cast<Run*>(runPtr));
  auto result = co_await folly::coro::co_awaitTry(runTeardown(
      Scheduled::table,
      Scheduled::steps.steps,
      &run->view,
      options(*run),
      std::move(run->built)));
  Tables::destroySeeds(run->slots);
  ProductCount& live = run->node.live;
  run.reset();
  // Last: the factory's own teardown may finish as soon as this releases.
  live.release();
  if (result.hasException()) {
    co_yield folly::coro::co_error(std::move(result.exception()));
  }
}

template <
    class S,
    class Ancestors,
    bool Ref,
    bool Shared,
    class... R,
    std::size_t... K>
void NodeOps<
    ScopeEntry<S, ScopeKind::Async, Ancestors>,
    Ref,
    Shared,
    List<R...>,
    std::index_sequence<K...>>::drop(void* runPtr) noexcept {
  std::unique_ptr<Run> run(static_cast<Run*>(runPtr));
  for (const NodeId n : run->built) {
    if (PlanFor<SM>::schedule.asyncTeardown[n.value]) {
      fatalScopeNotTornDown(moduleName<SM>());
    }
  }
  for (auto it = run->built.rbegin(); it != run->built.rend(); ++it) {
    T::thunks.destroy[it->value](run->slots[it->value]);
  }
  Tables::destroySeeds(run->slots);
  ProductCount& live = run->node.live;
  run.reset();
  live.release();
}

template <
    class S,
    class Ancestors,
    bool Ref,
    bool Shared,
    class... R,
    std::size_t... K>
Slot* NodeOps<
    ScopeEntry<S, ScopeKind::Async, Ancestors>,
    Ref,
    Shared,
    List<R...>,
    std::index_sequence<K...>>::slotsOf(void* run) noexcept {
  return static_cast<Run*>(run)->slots;
}

template <class M>
struct SchedulerTablesFor {
  using P = PlanFor<M>;
  static constexpr StepTable<P::N> steps = detail::makeSteps<M>();
  static_assert(
      detail::stepsMatchThunks<M>(),
      "di: internal error: the scheduler steps and the node thunks disagree "
      "on which nodes are async");
  static constexpr NameTable<P::N> names = detail::keyNames(NodesOf<M>{});
  static constexpr NodeTable table{
      .nodes = P::N,
      .depBegin = P::value.depBegin,
      .deps = P::value.deps,
      .consumerBegin = P::schedule.consumerBegin,
      .consumers = P::schedule.consumers,
      .reachable = P::exposure.reachable,
      .height = P::schedule.height,
      .depth = P::schedule.depth,
      .names = names.names,
  };
};

// The units a container composes, live for one build: their state, and the
// spliced graph the scheduler runs. Only modules with units have one.
struct UnitRuntime {
  RuntimeView root{};
  std::vector<UnitState> states;
  std::unique_ptr<SplicedGraph> graph;
};

template <class Node, class Units>
struct UnitIndexOf {
  static constexpr std::uint32_t value = kNone;
};
template <class U, class E, class Units>
struct UnitIndexOf<UnitExportNode<U, E>, Units> {
  static constexpr std::uint32_t value =
      static_cast<std::uint32_t>(detail::indexIn<U>(Units{}));
};
template <std::size_t N>
struct RootExportTable {
  // The unit serving each node, kNone for the container's own nodes.
  std::uint32_t unit[N + 1]{};
  std::uint64_t key[N + 1]{};
};
template <class M, class... Node>
consteval RootExportTable<sizeof...(Node)> makeRootExports(List<Node...>) {
  using Units = typename Flatten<M>::units;
  return {
      {UnitIndexOf<Node, Units>::value..., kNone}, {nodeKeyHash<Node>()..., 0}};
}
template <class M>
struct RootExportsFor {
  static constexpr auto table =
      detail::makeRootExports<M>(ResolvedNodesOf<M>{});
};
template <class... U>
const UnitDescriptor* const* unitDescriptors(List<U...>) {
  static const UnitDescriptor* const descriptors[] = {
      &Unit<U>::descriptor()..., nullptr};
  return descriptors;
}
template <class M>
std::uint32_t nodeOfKeyHash(std::uint64_t hash) {
  const KeyEntry* begin = Keys<M>::table.e;
  const KeyEntry* end = begin + Keys<M>::N;
  const KeyEntry* it = std::lower_bound(
      begin, end, hash, [](const KeyEntry& e, std::uint64_t h) {
        return e.hash < h;
      });
  return it != end && it->hash == hash ? it->node : kNone;
}
inline std::uint32_t portNode(
    std::span<const UnitPort> ports,
    std::uint64_t key,
    std::string_view module) {
  const auto it = std::ranges::find_if(
      ports, [key](const UnitPort& p) { return p.key == key; });
  if (it == ports.end()) {
    throw std::logic_error(
        "di: internal error: `" + std::string(module) +
        "` has no port for a key its summary lists");
  }
  return it->node;
}

// What the splice is made of: the container's part and one part per unit;
// offsets[u] is unit u's first global id.
struct SpliceParts {
  std::vector<SplicePart> parts;
  std::vector<std::uint32_t> offsets;
};
template <class M>
SpliceParts createUnitStates(
    UnitRuntime& rt,
    const UnitDescriptor* const* units,
    const std::shared_ptr<Execution>& execution) {
  using S = SchedulerTablesFor<M>;
  constexpr std::size_t N = PlanFor<M>::N;
  constexpr std::size_t kUnits = detail::size(typename Flatten<M>::units{});
  SpliceParts out;
  out.parts.push_back(
      {&S::table,
       std::span<const NodeSteps>(S::steps.steps, N),
       &rt.root,
       &GraphInfoFor<M>::info});
  out.offsets.push_back(static_cast<std::uint32_t>(N));
  rt.states.reserve(kUnits);
  for (std::size_t u = 0; u < kUnits; ++u) {
    rt.states.push_back(units[u]->create(execution));
    out.parts.push_back(
        {&units[u]->table,
         units[u]->steps,
         rt.states[u].context,
         units[u]->graph});
    out.offsets.push_back(
        out.offsets.back() + static_cast<std::uint32_t>(units[u]->table.nodes));
  }
  return out;
}
// Each export node forwards to its unit's node; its own edges (the needs)
// are analysis-only.
template <class M>
void linkExports(
    Slot* slots,
    UnitRuntime& rt,
    const UnitDescriptor* const* units,
    const SpliceParts& parts,
    std::vector<std::uint32_t>& replaced,
    std::vector<SpliceLink>& links) {
  const auto& exports = RootExportsFor<M>::table;
  for (std::uint32_t n = 0; n < PlanFor<M>::N; ++n) {
    const std::uint32_t u = exports.unit[n];
    if (u == kNone) {
      continue;
    }
    const std::uint32_t local =
        detail::portNode(units[u]->exports, exports.key[n], units[u]->module);
    replaced.push_back(n);
    links.push_back({n, parts.offsets[u] + local});
    ::new (static_cast<void*>(slots[n].owner))
        const Slot*(&rt.states[u].slots[local]);
  }
}
// Each unit import forwards to the container's node for its key.
template <class M>
void linkImports(
    Slot* slots,
    UnitRuntime& rt,
    const UnitDescriptor* const* units,
    const SpliceParts& parts,
    std::vector<SpliceLink>& links) {
  constexpr std::size_t kUnits = detail::size(typename Flatten<M>::units{});
  for (std::size_t u = 0; u < kUnits; ++u) {
    for (const UnitPort& port : units[u]->imports) {
      const std::uint32_t provider = detail::nodeOfKeyHash<M>(port.key);
      if (provider == kNone) {
        throw std::logic_error(
            "di: internal error: `" + std::string(typeName<M>()) +
            "` serves no `" + std::string(port.name) + "` for `" +
            std::string(units[u]->module) + "`");
      }
      links.push_back({parts.offsets[u] + port.node, provider});
      ::new (static_cast<void*>(rt.states[u].slots[port.node].owner))
          const Slot*(&slots[provider]);
    }
  }
}

// Whether a unit composed by M has di::Blocking nodes: the container then
// creates its blocking pool, sized by BuildOptions, for them too.
template <class M>
bool unitsNeedBlocking() {
  using Units = typename Flatten<M>::units;
  const UnitDescriptor* const* units = detail::unitDescriptors(Units{});
  return std::any_of(
      units, units + detail::size(Units{}), [](const UnitDescriptor* u) {
        return u->needsBlocking;
      });
}

// Creates every unit's state and splices the units' nodes into the
// container's. `execution` is null for a sync build; each unit's state keeps
// it alive, so the container's executors outlive every unit node.
template <class M>
std::shared_ptr<UnitRuntime> spliceUnits(
    Slot* slots,
    std::byte* arena,
    const std::shared_ptr<Execution>& execution) {
  const UnitDescriptor* const* units =
      detail::unitDescriptors(typename Flatten<M>::units{});
  auto rt = std::make_shared<UnitRuntime>();
  rt->root = RuntimeView{slots, arena, execution.get()};
  const SpliceParts parts = detail::createUnitStates<M>(*rt, units, execution);
  std::vector<std::uint32_t> replaced;
  std::vector<SpliceLink> links;
  detail::linkExports<M>(slots, *rt, units, parts, replaced, links);
  detail::linkImports<M>(slots, *rt, units, parts, links);
  rt->graph = std::make_unique<SplicedGraph>(SpliceInput{
      .parts = parts.parts,
      .replaced = replaced,
      .links = links,
      .module = typeName<M>(),
  });
  return rt;
}

} // namespace facebook::di::detail

namespace facebook::di {

template <class M>
void detail::Storage<M>::allocateArena() {
  using T = detail::ThunksFor<M>;
  if constexpr (T::layout.total != 0) {
    arena_ = std::make_unique<std::max_align_t[]>(
        T::layout.total / sizeof(std::max_align_t) + 1);
  }
}

template <class M>
void detail::Storage<M>::destroyInstances() noexcept {
  if constexpr (detail::ok_v<M>) {
    using T = detail::ThunksFor<M>;
    for (std::size_t n = kNodes; n > kBindings; --n) {
      T::thunks.destroy[n - 1](slots_[n - 1]);
    }
  }
}

template <class M>
void Container<M>::initialize() {
  if constexpr (!detail::ok_v<M>) {
    FOLLY_PUSH_WARNING
    FOLLY_CLANG_DISABLE_WARNING("-Wc++26-extensions")
    static_assert(false, detail::message_v<M>.view());
    FOLLY_POP_WARNING
  } else {
    // Resolution ran in the compiler (it is consteval); check its result there
    // too, so a resolution bug cannot reach build().
    static_assert(
        detail::isTopological(detail::PlanFor<M>::value),
        "di: internal error: the resolved build order is not topological");
  }
}

template <class M>
void Container<M>::build()
  requires IsSyncOnly<M>
{
  if constexpr (detail::ok_v<M>) {
    using P = detail::PlanFor<M>;
    using T = detail::ThunksFor<M>;
    if (built_ || execution_ || !builtNodes_.empty()) {
      throw std::logic_error("di: build() called twice");
    }
    storage_.allocateArena();
    if constexpr (detail::Flatten<M>::hasUnits) {
      buildSpliced();
      return;
    }
    builtNodes_.reserve(P::N);
    const detail::RuntimeView view{storage_.slots(), storage_.arena()};
    try {
      for (std::size_t i = 0; i < P::N; ++i) {
        const std::uint32_t n = P::value.order[i];
        if (P::exposure.reachable[n]) {
          T::thunks.build[n](detail::buildArgs<M>(view, detail::NodeId{n}));
          builtNodes_.push_back(detail::NodeId{n});
        }
      }
    } catch (...) {
      unwind();
      throw;
    }
    built_ = true;
  }
}

template <class M>
folly::coro::movable_task<void> Container<M>::co_build(BuildOptions options) {
  if constexpr (detail::ok_v<M>) {
    using S = detail::SchedulerTablesFor<M>;
    if (built_ || execution_ || !builtNodes_.empty()) {
      throw std::logic_error("di: co_build() called twice");
    }
    if (options.maxConcurrentAsync == std::size_t{0}) {
      throw std::logic_error(
          "di: BuildOptions::maxConcurrentAsync must be at least 1; leave it "
          "empty for no limit");
    }
    execution_ = detail::makeExecution<M>(
        {.executor = std::move(options.executor),
         .serialize = options.serialize,
         .blockingThreads = options.blockingThreads,
         .teardownDeadline = options.teardownDeadline,
         .observer = std::move(options.observer),
         .shuffleSeed = options.shuffleSeed});
    maxConcurrentAsync_ = options.maxConcurrentAsync;
    storage_.allocateArena();
    detail::RuntimeView view{
        storage_.slots(), storage_.arena(), execution_.get()};
    detail::NodeTable table = S::table;
    std::span<const detail::NodeSteps> steps = S::steps.steps;
    void* context = &view;
    const GraphInfo* graph = &detail::GraphInfoFor<M>::info;
    if constexpr (detail::Flatten<M>::hasUnits) {
      if (!execution_->blocking && detail::unitsNeedBlocking<M>()) {
        execution_->blockingPool =
            std::make_unique<folly::CPUThreadPoolExecutor>(
                options.blockingThreads,
                std::make_shared<folly::NamedThreadFactory>("di-blocking"));
        execution_->blocking =
            folly::getKeepAliveToken(execution_->blockingPool.get());
      }
      try {
        units_ = detail::spliceUnits<M>(
            storage_.slots(), storage_.arena(), execution_);
      } catch (...) {
        units_.reset();
        execution_.reset();
        throw;
      }
      table = units_->graph->table();
      steps = units_->graph->steps();
      context = units_->graph->context();
      graph = &units_->graph->graph();
    }
    auto result = co_await folly::coro::co_awaitTry(
        detail::runBuild(
            table,
            steps,
            context,
            {.control = execution_->control,
             .maxConcurrentAsync = options.maxConcurrentAsync,
             .deadline = options.buildDeadline,
             .rollbackDeadline = options.rollbackDeadline,
             .module = detail::typeName<M>(),
             .observer = execution_->observer.get(),
             .graph = graph,
             .instance = this,
             .shuffleSeed = execution_->shuffleSeed}));
    if (result.hasException()) {
      units_.reset();
      execution_.reset();
      co_yield folly::coro::co_error(std::move(result.exception()));
    }
    builtNodes_ = std::move(result).value();
    built_ = true;
  }
  co_return;
}

template <class M>
folly::coro::movable_task<void> Container<M>::co_teardown() {
  if constexpr (detail::ok_v<M>) {
    using S = detail::SchedulerTablesFor<M>;
    if (tearingDown_) {
      co_await teardownDone_;
      co_return;
    }
    detail::rejectTeardownOnOwnedExecutor<M>(
        storage_.slots(),
        builtNodes_,
        co_await folly::coro::co_current_executor);
    built_ = false;
    // Only co_build can have built nodes with an async teardown step.
    if (!execution_) {
      unwind();
      co_return;
    }
    tearingDown_ = true;
    teardownDone_.reset();
    const auto execution = std::move(execution_);
    const auto units = std::move(units_);
    detail::RuntimeView view{
        storage_.slots(), storage_.arena(), execution.get()};
    detail::NodeTable table = S::table;
    std::span<const detail::NodeSteps> steps = S::steps.steps;
    void* context = &view;
    const GraphInfo* graph = &detail::GraphInfoFor<M>::info;
    if (units) {
      table = units->graph->table();
      steps = units->graph->steps();
      context = units->graph->context();
      graph = &units->graph->graph();
    }
    auto result = co_await folly::coro::co_awaitTry(
        detail::runTeardown(
            table,
            steps,
            context,
            {.control = execution->control,
             .maxConcurrentAsync = maxConcurrentAsync_,
             .deadline = execution->teardownDeadline,
             .module = detail::typeName<M>(),
             .observer = execution->observer.get(),
             .graph = graph,
             .instance = this,
             .shuffleSeed = execution->shuffleSeed},
            std::exchange(builtNodes_, {})));
    tearingDown_ = false;
    teardownDone_.post();
    if (result.hasException()) {
      co_yield folly::coro::co_error(std::move(result.exception()));
    }
  }
  co_return;
}

template <class M>
folly::coro::
    value_or_fatal<folly::coro::movable_task<>, folly::coro::on_stopped_void>
    Container<M>::co_cleanup(
        folly::coro::async_closure_private_t,
        const folly::exception_wrapper*) {
  auto result = co_await folly::coro::co_awaitTry(co_teardown());
  if (result.hasException()) {
    detail::fatalTeardownWithoutErrorChannel(result.exception());
  }
}

template <class M>
void Container<M>::failIfAsyncTeardownPending() const {
  if constexpr (detail::ok_v<M>) {
    using S = detail::SchedulerTablesFor<M>;
    const std::span<const detail::NodeSteps> steps =
        units_ ? units_->graph->steps() : S::steps.steps;
    const std::string_view* names =
        units_ ? units_->graph->table().names : S::names.names;
    std::string pending;
    for (const detail::NodeId n : builtNodes_) {
      const auto& step = steps[n.value];
      if (step.cleanupAsync != nullptr || step.drain != nullptr) {
        pending += " `";
        pending += names[n.value];
        pending += "`";
      }
    }
    if (!pending.empty()) {
      detail::fatalAsyncTeardownPending(detail::typeName<M>(), pending);
    }
  }
}

template <class M>
void Container<M>::buildSpliced() {
  if constexpr (detail::Flatten<M>::hasUnits && detail::ok_v<M>) {
    units_ = detail::spliceUnits<M>(storage_.slots(), storage_.arena(), {});
    const detail::SplicedGraph& g = *units_->graph;
    const detail::NodeTable& t = g.table();
    builtNodes_.reserve(t.nodes);
    try {
      for (const std::uint32_t n : g.order()) {
        if (!t.reachable[n]) {
          continue;
        }
        if (g.steps()[n].build != nullptr) {
          g.steps()[n].build(units_->graph->context(), detail::NodeId{n});
        }
        builtNodes_.push_back(detail::NodeId{n});
      }
    } catch (...) {
      unwind();
      throw;
    }
    built_ = true;
  }
}

template <class M>
void Container<M>::unwindSpliced() noexcept {
  if constexpr (detail::Flatten<M>::hasUnits) {
    detail::SplicedGraph& g = *units_->graph;
    std::vector<bool> built(g.table().nodes);
    for (const detail::NodeId n : builtNodes_) {
      built[n.value] = true;
    }
    // Static reverse topological order; the container's own Instances are
    // released with its storage.
    std::vector<detail::NodeId> order;
    for (auto it = g.order().rbegin(); it != g.order().rend(); ++it) {
      const std::uint32_t n = *it;
      const bool instance = n >= Storage::kBindings && n < Storage::kNodes;
      if (built[n] && !instance) {
        order.push_back(detail::NodeId{n});
      }
    }
    if (!order.empty()) {
      detail::runSyncTeardown(
          {.table = g.table(),
           .module = detail::typeName<M>(),
           .observer = execution_ ? execution_->observer.get() : nullptr,
           .graph = &g.graph(),
           .instance = this,
           .order = order,
           .destroy =
               [](void* context, detail::NodeId n) noexcept {
                 const auto& step = static_cast<detail::SplicedGraph*>(context)
                                        ->steps()[n.value];
                 if (step.destroy != nullptr) {
                   step.destroy(context, n);
                 }
               },
           .context = g.context()});
    }
  }
}

template <class M>
void Container<M>::unwind() noexcept {
  if constexpr (detail::ok_v<M>) {
    if (units_) {
      unwindSpliced();
      units_.reset();
      builtNodes_.clear();
      built_ = false;
      return;
    }
    using P = detail::PlanFor<M>;
    // Static reverse topological order, whatever order async factories
    // happened to finish in.
    std::vector<bool> built(P::N);
    for (const detail::NodeId n : builtNodes_) {
      built[n.value] = true;
    }
    std::vector<detail::NodeId> order;
    for (std::size_t i = P::N; i-- > 0;) {
      const std::uint32_t n = P::value.order[i];
      if (built[n] && n < Storage::kBindings) {
        order.push_back(detail::NodeId{n});
      }
    }
    if (!order.empty()) {
      detail::runSyncTeardown(
          {.table = detail::SchedulerTablesFor<M>::table,
           .module = detail::typeName<M>(),
           .observer = execution_ ? execution_->observer.get() : nullptr,
           .graph = &detail::GraphInfoFor<M>::info,
           .instance = this,
           .order = order,
           .destroy =
               [](void* slots, detail::NodeId n) noexcept {
                 detail::ThunksFor<M>::thunks.destroy[n.value](
                     static_cast<detail::Slot*>(slots)[n.value]);
               },
           .context = storage_.slots()});
    }
    builtNodes_.clear();
    built_ = false;
  }
}

template <class M>
Container<M>::~Container() {
  failIfAsyncTeardownPending();
  unwind();
  storage_.destroyInstances();
}

} // namespace facebook::di
