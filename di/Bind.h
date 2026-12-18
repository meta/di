/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// The binding DSL. Type-level only: impls may be forward-declared here; they
// are inspected only by the owner TU's analysis.

#include <cstddef>
#include <type_traits>
#include <utility>

#include <di/Fwd.h>
#include <di/detail/List.h>

namespace facebook::di {

// Recipe modifiers. Without one, the recipe is deduced: an aggregate impl, or
// an impl with `using Deps = X;`.
template <class... Args>
struct Ctor {};
template <auto F>
struct Fn {};
// An async recipe: a coroutine factory whose parameters are injected like
// constructor parameters, returning folly::coro::movable_task<Impl>, or a
// unique_ptr/shared_ptr to it.
template <auto F>
struct CoFn {};

// Execution modifiers: where a node's steps run instead of the container's
// strand. `On<E>`: its whole lifecycle on executor node E, still serialized
// with the strand. `Parallel`: its constructor and destructor on the strand's
// parent, concurrently with other construction. `Blocking`: on a pool the
// container owns, for constructors that block.
template <class ExecutorKey>
struct On {};
struct Parallel {};
struct Blocking {};

// Storage modifier: the object lives in the container's arena and is injected
// by reference only, with no shared_ptr.
struct Inline {};

// Scope modifier: every request builds a new object from the node's (already
// built) dependencies, handed over as `std::unique_ptr<T>`,
// `folly::not_null_unique_ptr<T>` or `std::shared_ptr<T>`;
// `Container::create<T>()` makes one on demand. The recipe must be
// synchronous, and the product is torn down by whoever holds it.
struct Transient {};

// Module entry enabling the synchronous Container::build().
struct SyncOnly {};

// A runtime choice, in impl position: `di::Bind<IFoo, di::Select<&pick, FooA,
// FooB>>`. `pick`'s parameters are injected like `di::Fn`'s; it returns
// `bool` (true picks the first alternative, so `Select<&flag, Impl,
// NullImpl>` gates Impl) or an alternative's index. Only the chosen
// alternative is built. Its choice is the object of `di::SelectorOf<IFoo>`.
template <auto Pick, class... Alts>
struct Select {};
// A Select alternative with an explicit recipe (`di::Ctor<...>` or
// `di::Fn<&f>`); a bare impl's recipe is deduced.
template <class Impl, class Recipe>
struct Alt {};
// Keys a di::Select may skip (needed only by unchosen alternatives) that the
// program reads: `get<K>()` on them is a compile error in every TU, and
// `tryGet<K>()` returns nullptr when K was skipped. The owner TU checks the
// list against its graph.
template <class... Ks>
struct MaySkip {};
// Edge policies (see Policy.h) the owner TU checks on every edge of the module
// tree, scopes included; nested modules' policies all apply.
template <class... Ps>
struct Policies {};

template <class I, class Impl, class... Mods>
struct Bind {
  using key = I;
  using impl = Impl;
  using mods = detail::List<Mods...>;
};

// Serves Key from the object of the node that serves Target: one object,
// two keys.
template <class Key, class Target>
struct Alias {
  using key = Key;
};

// Serves Key from member `Member` of the object bound to the member's class:
// `di::Project<IA, &Pair::a>`. Shared ownership keeps the whole composite
// alive. Two parts that need each other can be built together this way.
template <class Key, auto Member>
struct Project {
  using key = Key;
};

// Replaces the binding of K wherever it is in the module tree, for harnesses
// wrapping a production module. K must be bound (not a di::Instance).
// di::Alias and di::Project entries that name K follow it to the new object.
// Other keys that shared K's object (bindings of the same impl) must be
// overridden too, or the override needs di::PerKey to split the object
// deliberately. `di::Override<P, T>` of a policy key (see di::BindType)
// replaces the type bound to P.
template <class K, class Impl, class... Mods>
struct Override {};

// Modifier of di::Override: the overridden key gets its own object even
// though its original binding shared one with other keys.
struct PerKey {};

// Binds policy key P to type T for the di::Template impls that name P. A
// harness swaps the type with `di::Override<P, T2>`: every di::Template that
// names P is instantiated with T2 instead, so policies are static types and
// cost no virtual call.
template <class P, class T>
struct BindType {
  using key = P;
  using type = T;
};

// An impl instantiated from policy keys:
// `di::Bind<IRateLimiter, di::Template<TokenBucket, ClockPolicy, RngPolicy>>`
// binds IRateLimiter to `TokenBucket<C, R>`, where C and R are the types
// di::BindType binds ClockPolicy and RngPolicy to.
template <template <class...> class Tmpl, class... Ps>
struct Template {};

// Declares that the module leaves T out on purpose: `di::Optional<T>`
// requests get an empty Optional, any other request is a compile error. A
// harness can supply T with `di::Override<T, Impl>`.
template <class T>
struct Absent {
  using key = T;
};

// A value supplied to the Container constructor through di::provide().
template <class T>
struct Instance {
  using key = T;
};

// A scope: the bindings of module S, built from S's di::Instances (its
// seeds) and the keys its parent serves, whenever the parent's
// `di::ScopeFactory<S(Seeds...)>` enters it. A scope module may list scopes
// of its own; a key resolves to the nearest enclosing scope that binds it.
// `di::AsyncScope<S>` allows async recipes and teardown inside.
template <class S>
struct Scope {};
template <class S>
struct AsyncScope {};

// Keys the program asks for; only nodes they reach are built, and only these
// keys get getters.
template <class... Ts>
struct Roots {};

// Separately compiled modules. A module with Export entries is a unit: its
// owner TU writes `template class facebook::di::Unit<M>;` and checks every
// summary against its plan; containers composing the unit see only the
// summaries, never its recipes or impl headers. `di::Export<K, Impl,
// di::Needs<Ks...>, di::Async>` says the unit binds K to Impl, that K's
// dependencies reach exactly the keys Ks from outside the unit, and whether
// anything K depends on builds or tears down asynchronously.
template <class K, class Impl, class... Mods>
struct Export {
  using key = K;
  using impl = Impl;
};
template <class... Ks>
struct Needs {};
struct Async {};

namespace detail {

template <class T>
struct Provided {
  T value;
};

template <class M>
struct IsExecutionMod : std::false_type {};
template <class E>
struct IsExecutionMod<On<E>> : std::true_type {};
template <>
struct IsExecutionMod<Parallel> : std::true_type {};
template <>
struct IsExecutionMod<Blocking> : std::true_type {};

template <class M>
struct IsCoFnMod : std::false_type {};
template <auto F>
struct IsCoFnMod<CoFn<F>> : std::true_type {};

template <class M>
struct IsRecipeMod : std::false_type {};
template <class... A>
struct IsRecipeMod<Ctor<A...>> : std::true_type {};
template <auto F>
struct IsRecipeMod<Fn<F>> : std::true_type {};
template <auto F>
struct IsRecipeMod<CoFn<F>> : std::true_type {};

// The recipes a di::Select binding becomes (see Module.h): the key's node
// builds the chosen alternative, and the selector node runs `Pick`.
template <class I, class... Alts>
struct Alternatives {};
template <auto Pick, class I, std::size_t N>
struct Choose {};
// One selector impl per key: node identity is (impl, qualifier), so two
// selectors sharing `Choice` would merge into one object.
template <class I>
struct ChoiceOf : Choice {};
// A binding whose object is a selector's choice record. Every place that
// names a node (graph exports, policy messages) names it by its key.
template <class Node>
inline constexpr bool isSelectorBinding = false;
template <class K, class I, class... Mods>
inline constexpr bool isSelectorBinding<Bind<K, ChoiceOf<I>, Mods...>> = true;
template <class I, class... Alts>
struct IsRecipeMod<Alternatives<I, Alts...>> : std::true_type {};
template <auto Pick, class I, std::size_t N>
struct IsRecipeMod<Choose<Pick, I, N>> : std::true_type {};
template <class M>
struct IsAlternativesMod : std::false_type {};
template <class I, class... Alts>
struct IsAlternativesMod<Alternatives<I, Alts...>> : std::true_type {};

template <class K>
struct UnnamedKey {
  using type = K;
};
template <class K, FixedString Name>
struct UnnamedKey<Named<K, Name>> {
  using type = K;
};
template <class I>
struct UnnamedKey<SelectorOf<I>> {
  using type = Choice;
};

// The object type behind a key: `di::Named<IExecutor, "io">` is an IExecutor.
template <class K>
using KeyObject = typename UnnamedKey<K>::type;

template <class R>
struct ProductOf {
  static constexpr bool valid = false;
  static constexpr bool counted = false;
  using type = void;
};
template <class I>
struct ProductOf<Owned<I>> {
  static constexpr bool valid = true;
  static constexpr bool counted = true;
  using type = I;
};
template <class I>
struct ProductOf<std::unique_ptr<I>> {
  static constexpr bool valid = true;
  static constexpr bool counted = false;
  using type = I;
};

// What a `di::Factory<R(Args...)>` key makes; `value` is false for other keys.
template <class K>
struct FactoryKey {
  static constexpr bool value = false;
  static constexpr bool counted = false;
};
template <class R, class... A>
struct FactoryKey<Factory<R(A...)>> {
  static constexpr bool value = true;
  static constexpr bool validResult = ProductOf<R>::valid;
  static constexpr bool counted = ProductOf<R>::counted;
  using result = R;
  using product = typename ProductOf<R>::type;
  using args = List<A...>;
  using uncounted = Factory<std::unique_ptr<product>(A...)>;
};

enum class ModError : unsigned char {
  None,
  SelectInline,
  SelectTransient,
  TwoRecipes,
  StorageTwice,
  CoCleanupOnInline,
  ImplNotDerived,
  TwoExecutionModifiers,
  ParallelOnAsync,
  OnNotAnExecutor,
  TransientAsync,
  TransientCleanup,
  TransientBackground,
  TransientInline,
  TransientPlaced,
  TransientShared,
  ProductNotDeletable,
  FactoryResult,
  FactoryAsync,
  FactoryRecipe,
  FactoryPlaced,
  FactoryStorage,
  FactoryCleanup,
  FactoryBackground
};

// A factory binding's own checks; its impl derives from the product, not the
// key.
template <class I, class Impl, class... Mods>
consteval ModError factoryModError() {
  using F = FactoryKey<typename UnnamedKey<I>::type>;
  constexpr bool asyncFactory = (false || ... || IsCoFnMod<Mods>::value);
  constexpr bool recipe = (false || ... || IsRecipeMod<Mods>::value);
  constexpr bool placed = (false || ... || IsExecutionMod<Mods>::value);
  constexpr bool storage =
      (false || ... ||
       (std::is_same_v<Mods, Inline> || std::is_same_v<Mods, Transient>));
  if constexpr (!F::validResult) {
    return ModError::FactoryResult;
  } else if constexpr (asyncFactory) {
    return ModError::FactoryAsync;
  } else if constexpr (recipe) {
    return ModError::FactoryRecipe;
  } else if constexpr (placed) {
    return ModError::FactoryPlaced;
  } else if constexpr (storage) {
    return ModError::FactoryStorage;
  } else if constexpr (!std::is_convertible_v<Impl*, typename F::product*>) {
    return ModError::ImplNotDerived;
  } else {
    return ModError::None;
  }
}

template <class I, class Impl, class... Mods>
consteval ModError modErrorOf(Bind<I, Impl, Mods...>*) {
  constexpr int recipes = (0 + ... + int{IsRecipeMod<Mods>::value});
  constexpr int inlines = (0 + ... + int{std::is_same_v<Mods, Inline>});
  constexpr int placements = (0 + ... + int{IsExecutionMod<Mods>::value});
  constexpr bool offStrandConstructor =
      (false || ... ||
       (std::is_same_v<Mods, Parallel> || std::is_same_v<Mods, Blocking>));
  constexpr bool asyncFactory = (false || ... || IsCoFnMod<Mods>::value);
  constexpr bool transient = (false || ... || std::is_same_v<Mods, Transient>);
  if (recipes > 1) {
    return ModError::TwoRecipes;
  }
  if (placements > 1) {
    return ModError::TwoExecutionModifiers;
  }
  if (offStrandConstructor && asyncFactory) {
    return ModError::ParallelOnAsync;
  }
  if (inlines > 1) {
    return ModError::StorageTwice;
  }
  constexpr bool select = (false || ... || IsAlternativesMod<Mods>::value);
  if (select && inlines > 0) {
    return ModError::SelectInline;
  }
  if (select && transient) {
    return ModError::SelectTransient;
  }
  if constexpr (FactoryKey<typename UnnamedKey<I>::type>::value) {
    return detail::factoryModError<I, Impl, Mods...>();
  }
  if (!std::is_convertible_v<Impl*, typename UnnamedKey<I>::type*>) {
    return ModError::ImplNotDerived;
  }
  if (transient && asyncFactory) {
    return ModError::TransientAsync;
  }
  if (transient && inlines > 0) {
    return ModError::TransientInline;
  }
  if (transient && placements > 0) {
    return ModError::TransientPlaced;
  }
  return ModError::None;
}

template <class B>
inline constexpr ModError modError =
    detail::modErrorOf(static_cast<B*>(nullptr));

} // namespace detail

template <class T>
detail::Provided<std::decay_t<T>> provide(T&& value) {
  if constexpr (
      std::is_lvalue_reference_v<T> &&
      !std::is_copy_constructible_v<std::decay_t<T>>) {
    static_assert(
        false,
        "di: di::provide() copies an lvalue, and this type is move-only\n"
        "  fix:  di::provide(std::move(x))");
    return {std::move(value)};
  } else {
    return {std::forward<T>(value)};
  }
}

} // namespace facebook::di
