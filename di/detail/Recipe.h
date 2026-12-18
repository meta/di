/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

#include <array>
#include <cstddef>
#include <memory>
#include <new>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>

#include <di/Bind.h>
#include <di/detail/Aggregate.h>
#include <di/detail/CtorDeps.h>
#include <di/detail/DisplayName.h>
#include <di/detail/Lifecycle.h>
#include <di/detail/List.h>
#include <di/detail/Request.h>
#include <di/detail/TypeName.h>
#include <folly/coro/Task.h>

namespace facebook::di::detail {

enum class RecipeError : unsigned char {
  None,
  IncompleteImpl,
  NoRecipe,
  Ambiguous,
  CtorOnAggregate,
  Unconstructible,
  CountMismatch,
  CArrayField,
  NotARequest,
  BadFnResult,
  CtorMismatch,
  DepsNoCtor,
  BadCoFnResult,
  PinnedCoFnResult,
  FieldBindsTemporary,
  FactoryNoDeps,
  SelectSingleAlternative,
  SelectNotImpl,
  SelectAsyncAlternative,
  SelectCleanupAlternative,
  SelectPickResult,
  // di::Probe (experimental/Probe.h).
  ProbeAggregate,
  ProbeNone,
  ProbeMultiArity,
  ProbeGreedy,
  ProbeUndeduced
};

template <class T>
concept HasDeps = requires { typename T::Deps; };

template <class... R>
constexpr bool allRequests(List<R...>) {
  return (true && ... && IsRequest<R>);
}

// A field holding a reference to an owning shape would bind the temporary the
// node is built from, and dangle once construction returns.
template <class F>
inline constexpr bool bindsTemporary = false;
template <class F>
  requires(std::is_reference_v<F> && IsRequest<F>)
inline constexpr bool bindsTemporary<F> =
    RequestTraits<F>::shape == Shape::Shared ||
    RequestTraits<F>::shape == Shape::Weak ||
    RequestTraits<F>::shape == Shape::NotNullShared;
template <class R, FixedString Name>
inline constexpr bool bindsTemporary<Named<R, Name>> = bindsTemporary<R>;

template <class... F>
consteval bool anyBindsTemporary(List<F...>) {
  const bool binds[] = {bindsTemporary<F>..., false};
  for (const bool b : binds) {
    if (b) {
      return true;
    }
  }
  return false;
}

template <class T, class L>
inline constexpr bool braceConstructible = false;
template <class T, class... F>
inline constexpr bool braceConstructible<T, List<F...>> =
    requires { T{std::declval<F>()...}; };

template <class T>
consteval bool isNonEmptyAggregate() {
  if constexpr (isDecomposableAggregate<T>) {
    return fieldCount<T> > 0;
  } else {
    return false;
  }
}

// Shared by the aggregate and Deps recipes, in diagnostic precedence.
template <class Agg>
consteval RecipeError fieldsError() {
  if constexpr (!isDecomposableAggregate<Agg>) {
    return RecipeError::NoRecipe;
  } else if constexpr (hasCArrayField<Agg>) {
    return RecipeError::CArrayField;
  } else if constexpr (!detail::allRequests(FieldTypes<Agg>{})) {
    return RecipeError::NotARequest;
  } else if constexpr (detail::anyBindsTemporary(FieldTypes<Agg>{})) {
    return RecipeError::FieldBindsTemporary;
  } else if constexpr (!braceConstructible<Agg, FieldTypes<Agg>>) {
    return RecipeError::CountMismatch;
  } else {
    return RecipeError::None;
  }
}

// A failed recipe has no requests, so analysis never resolves keys from it.
// Only for a deduced recipe that found neither an aggregate nor Deps: in
// every other case a default constructor would silently drop dependencies.
template <RecipeError E, class Impl>
consteval bool suggestsCtor() {
  if constexpr (E == RecipeError::Unconstructible) {
    return std::is_default_constructible_v<Impl>;
  } else {
    return false;
  }
}

template <RecipeError E, class Impl>
struct ErrorRecipe {
  using requests = List<>;
  static constexpr RecipeError error = E;
  static constexpr bool isAsync = false;
  static constexpr bool suggestCtor = detail::suggestsCtor<E, Impl>();
};

struct ValidRecipe {
  static constexpr RecipeError error = RecipeError::None;
  static constexpr bool suggestCtor = false;
  static constexpr bool isAsync = false;
};

template <class Impl, class... A>
struct CtorRecipe : ValidRecipe {
  using requests = List<A...>;
  static std::shared_ptr<Impl> make(A&&... a) {
    return std::make_shared<Impl>(std::forward<A>(a)...);
  }
  static std::unique_ptr<Impl> makeUnique(A&&... a) {
    return std::make_unique<Impl>(std::forward<A>(a)...);
  }
  static Impl* construct(void* at, A&&... a) {
    return ::new (at) Impl(std::forward<A>(a)...);
  }
};

template <class Impl, class... F>
struct AggregateRecipe : ValidRecipe {
  using requests = List<F...>;
  // Parenthesized aggregate initialization (C++20) builds the aggregate in
  // place. Fields declared in an aggregate base need brace elision, which
  // parentheses never do; those aggregates are built and moved.
  static std::shared_ptr<Impl> make(F&&... f) {
    if constexpr (std::is_constructible_v<Impl, F&&...>) {
      return std::make_shared<Impl>(std::forward<F>(f)...);
    } else {
      return std::make_shared<Impl>(Impl{std::forward<F>(f)...});
    }
  }
  static std::unique_ptr<Impl> makeUnique(F&&... f) {
    return std::unique_ptr<Impl>(new Impl{std::forward<F>(f)...});
  }
  static Impl* construct(void* at, F&&... f) {
    return ::new (at) Impl{std::forward<F>(f)...};
  }
};

template <class Impl, class Deps, class... F>
struct DepsRecipe : ValidRecipe {
  using requests = List<F...>;
  static std::shared_ptr<Impl> make(F&&... f) {
    return std::make_shared<Impl>(Deps{std::forward<F>(f)...});
  }
  static std::unique_ptr<Impl> makeUnique(F&&... f) {
    return std::make_unique<Impl>(Deps{std::forward<F>(f)...});
  }
  static Impl* construct(void* at, F&&... f) {
    return ::new (at) Impl(Deps{std::forward<F>(f)...});
  }
};

template <class F>
struct FnTraits;
template <class R, class... P>
struct FnTraits<R (*)(P...)> {
  using result = R;
  using params = List<P...>;
};
template <class R, class... P>
struct FnTraits<R (*)(P...) noexcept> : FnTraits<R (*)(P...)> {};
// A stateless lambda given as the template argument: `di::Fn<[](IB&) {...}>`.
template <class C, class R, class... P>
struct FnTraits<R (C::*)(P...) const> : FnTraits<R (*)(P...)> {};
template <class C, class R, class... P>
struct FnTraits<R (C::*)(P...) const noexcept> : FnTraits<R (*)(P...)> {};
template <class F>
  requires std::is_class_v<F>
struct FnTraits<F> : FnTraits<decltype(&F::operator())> {};
template <auto Fn>
using FnTraitsOf = FnTraits<std::remove_cv_t<decltype(Fn)>>;

template <class R, class Impl>
struct FnResult {
  static constexpr bool ok = std::is_same_v<std::remove_cv_t<R>, Impl>;
  static constexpr bool pointer = false;
  static constexpr bool shared = false;
};
template <class X, class Impl>
struct FnResult<std::unique_ptr<X>, Impl> {
  static constexpr bool ok = std::is_convertible_v<X*, Impl*>;
  static constexpr bool pointer = true;
  static constexpr bool shared = false;
};
template <class X, class Impl>
struct FnResult<std::shared_ptr<X>, Impl> {
  static constexpr bool ok = std::is_convertible_v<X*, Impl*>;
  static constexpr bool pointer = true;
  static constexpr bool shared = true;
};

template <class Impl, auto Fn, class Params>
struct FnRecipe;
template <class Impl, auto Fn, class... P>
struct FnRecipe<Impl, Fn, List<P...>> : ValidRecipe {
  using requests = List<P...>;
  using Result = FnResult<typename FnTraitsOf<Fn>::result, Impl>;

  static std::shared_ptr<Impl> make(P&&... p) {
    if constexpr (Result::pointer) {
      auto made = Fn(std::forward<P>(p)...);
      if (!made) {
        throw std::invalid_argument(
            std::string("di: factory for `") + std::string(typeName<Impl>()) +
            "` returned null");
      }
      return std::shared_ptr<Impl>(std::move(made));
    } else if constexpr (std::is_move_constructible_v<Impl>) {
      return std::make_shared<Impl>(Fn(std::forward<P>(p)...));
    } else {
      // make_shared would move the result; `new` is initialized from the
      // prvalue directly (guaranteed copy elision).
      return std::shared_ptr<Impl>(new Impl(Fn(std::forward<P>(p)...)));
    }
  }

  // A di::Transient product; a shared_ptr result is rejected on the binding.
  static std::unique_ptr<Impl> makeUnique(P&&... p) {
    if constexpr (Result::pointer) {
      auto made = Fn(std::forward<P>(p)...);
      if (!made) {
        throw std::invalid_argument(
            std::string("di: factory for `") + std::string(typeName<Impl>()) +
            "` returned null");
      }
      return std::unique_ptr<Impl>(std::move(made));
    } else {
      return std::unique_ptr<Impl>(new Impl(Fn(std::forward<P>(p)...)));
    }
  }

  static Impl* construct(void* at, P&&... p)
    requires(!Result::pointer)
  {
    return ::new (at) Impl(Fn(std::forward<P>(p)...));
  }
};

template <class T>
struct TaskResult {
  static constexpr bool isTask = false;
  using type = void;
};
template <class T>
struct TaskResult<folly::coro::movable_task<T>> {
  static constexpr bool isTask = true;
  using type = T;
};

template <class Impl, auto Fn, class Params>
struct CoFnRecipe;
template <class Impl, auto Fn, class... P>
struct CoFnRecipe<Impl, Fn, List<P...>> : ValidRecipe {
  using requests = List<P...>;
  using Made = typename TaskResult<typename FnTraitsOf<Fn>::result>::type;
  using Result = FnResult<Made, Impl>;
  static constexpr bool isAsync = true;

  // Awaited directly by the per-node thunk, so an async node costs one
  // coroutine besides the factory. The factory's frame owns its by-value
  // parameters; the thunk's frame keeps the converted reference arguments
  // alive across the await.
  static constexpr auto factory = Fn;

  static std::shared_ptr<Impl> adopt(Made&& made) {
    if constexpr (Result::pointer) {
      if (!made) {
        throw std::invalid_argument(
            std::string("di: factory for `") + std::string(typeName<Impl>()) +
            "` returned null");
      }
      return std::shared_ptr<Impl>(std::move(made));
    } else {
      return std::make_shared<Impl>(std::move(made));
    }
  }
};

template <class Impl, class Mod, bool IsInline>
struct ExplicitRecipe;

template <class Impl, class... A, bool IsInline>
struct ExplicitRecipe<Impl, Ctor<A...>, IsInline> {
  static consteval RecipeError check() {
    if (isNonEmptyAggregate<Impl>()) {
      return RecipeError::CtorOnAggregate;
    }
    if (!detail::allRequests(List<A...>{})) {
      return RecipeError::NotARequest;
    }
    if (!std::is_constructible_v<Impl, A...>) {
      return RecipeError::CtorMismatch;
    }
    return RecipeError::None;
  }
  using type = std::conditional_t<
      check() == RecipeError::None,
      CtorRecipe<Impl, A...>,
      ErrorRecipe<check(), Impl>>;
};

template <class Impl, auto Fn, bool IsInline>
struct ExplicitRecipe<Impl, di::Fn<Fn>, IsInline> {
  using Params = typename FnTraitsOf<Fn>::params;
  using Result = FnResult<typename FnTraitsOf<Fn>::result, Impl>;
  static consteval RecipeError check() {
    if (!detail::allRequests(Params{})) {
      return RecipeError::NotARequest;
    }
    if (!Result::ok || (IsInline && Result::pointer)) {
      return RecipeError::BadFnResult;
    }
    return RecipeError::None;
  }
  using type = std::conditional_t<
      check() == RecipeError::None,
      FnRecipe<Impl, Fn, Params>,
      ErrorRecipe<check(), Impl>>;
};

template <class Impl, auto Fn, bool IsInline>
struct ExplicitRecipe<Impl, di::CoFn<Fn>, IsInline> {
  using Params = typename FnTraitsOf<Fn>::params;
  using Returned = TaskResult<typename FnTraitsOf<Fn>::result>;
  static consteval RecipeError check() {
    if (!detail::allRequests(Params{})) {
      return RecipeError::NotARequest;
    }
    if constexpr (!Returned::isTask) {
      return RecipeError::BadCoFnResult;
    } else {
      // Inline objects live in the arena and are constructed in place; an
      // async factory's result would have to be moved there.
      using Made = FnResult<typename Returned::type, Impl>;
      if (IsInline || !Made::ok) {
        return RecipeError::BadCoFnResult;
      }
      // The task stores its result and hands it over by move.
      if (!Made::pointer && !std::is_move_constructible_v<Impl>) {
        return RecipeError::PinnedCoFnResult;
      }
      return RecipeError::None;
    }
  }
  using type = std::conditional_t<
      check() == RecipeError::None,
      CoFnRecipe<Impl, Fn, Params>,
      ErrorRecipe<check(), Impl>>;
};

template <class Impl, class Fields>
struct AggregateRecipeFor;
template <class Impl, class... F>
struct AggregateRecipeFor<Impl, List<F...>> {
  using type = AggregateRecipe<Impl, F...>;
};

// The Deps struct: `Impl::Deps`, or the aggregate a constructor takes.
template <class Impl>
struct DepsOf {
  using type = CtorDepsOf<Impl>;
};
template <HasDeps Impl>
struct DepsOf<Impl> {
  using type = typename Impl::Deps;
};

template <class Impl, class Deps, class Fields>
struct DepsRecipeFor;
template <class Impl, class Deps, class... F>
struct DepsRecipeFor<Impl, Deps, List<F...>> {
  using type = DepsRecipe<Impl, Deps, F...>;
};

template <class Impl>
consteval RecipeError deducedError() {
  constexpr bool aggregate = isDecomposableAggregate<Impl>;
  if constexpr (aggregate && HasDeps<Impl>) {
    return RecipeError::Ambiguous;
  } else if constexpr (aggregate) {
    return fieldsError<Impl>();
  } else if constexpr (HasDeps<Impl>) {
    constexpr RecipeError e = fieldsError<typename Impl::Deps>();
    if constexpr (e != RecipeError::None) {
      return e;
    } else if constexpr (!std::is_constructible_v<Impl, typename Impl::Deps>) {
      return RecipeError::DepsNoCtor;
    } else {
      return RecipeError::None;
    }
  } else if constexpr (!std::is_void_v<CtorDepsOf<Impl>>) {
    return fieldsError<CtorDepsOf<Impl>>();
  } else if constexpr (std::is_default_constructible_v<Impl>) {
    return RecipeError::Unconstructible;
  } else {
    return RecipeError::NoRecipe;
  }
}

template <class Impl, bool Aggregate = isDecomposableAggregate<Impl>>
struct ValidDeducedRecipe : AggregateRecipeFor<Impl, FieldTypes<Impl>> {};
template <class Impl>
struct ValidDeducedRecipe<Impl, false>
    : DepsRecipeFor<
          Impl,
          typename DepsOf<Impl>::type,
          FieldTypes<typename DepsOf<Impl>::type>> {};

template <class Impl, RecipeError E = deducedError<Impl>()>
struct DeducedRecipe {
  using type = ErrorRecipe<E, Impl>;
};
template <class Impl>
struct DeducedRecipe<Impl, RecipeError::None> : ValidDeducedRecipe<Impl> {};

template <class... M>
struct FirstRecipeMod {
  using type = void;
};
template <class M0, class... M>
struct FirstRecipeMod<M0, M...> {
  using type = std::conditional_t<
      IsRecipeMod<M0>::value,
      M0,
      typename FirstRecipeMod<M...>::type>;
};

template <class Impl, class Mod, bool IsInline>
struct SelectRecipe : ExplicitRecipe<Impl, Mod, IsInline> {};
template <class Impl, bool IsInline>
struct SelectRecipe<Impl, void, IsInline> : DeducedRecipe<Impl> {};

// ---- di::Select -------------------------------------------------------------

template <class A>
struct AltParts {
  using impl = A;
  using mod = void;
};
template <class Impl, class Recipe>
struct AltParts<Alt<Impl, Recipe>> {
  using impl = Impl;
  using mod = Recipe;
};
template <class A>
using AltRecipe = typename SelectRecipe<
    typename AltParts<A>::impl,
    typename AltParts<A>::mod,
    false>::type;

template <class... L>
struct JoinLists {
  using type = List<>;
};
template <class... A>
struct JoinLists<List<A...>> {
  using type = List<A...>;
};
template <class... A, class... B, class... Rest>
struct JoinLists<List<A...>, List<B...>, Rest...>
    : JoinLists<List<A..., B...>, Rest...> {};

// The first failing check over the alternatives, and the alternative it
// names (an index; the alternative count when it is about all of them).
struct AltCheck {
  RecipeError error = RecipeError::None;
  std::size_t alternative = 0;
};
template <class I, class... Alts>
consteval AltCheck checkAlternatives() {
  constexpr std::size_t N = sizeof...(Alts);
  if (N < 2) {
    return {RecipeError::SelectSingleAlternative, 0};
  }
  const bool implements[] = {
      std::is_convertible_v<typename AltParts<Alts>::impl*, ObjectOf<I>*>...,
      true};
  const RecipeError errors[] = {AltRecipe<Alts>::error..., RecipeError::None};
  const bool async[] = {AltRecipe<Alts>::isAsync..., false};
  const bool cleanup[] = {
      hasCoCleanup<typename AltParts<Alts>::impl>..., false};
  for (std::size_t k = 0; k < N; ++k) {
    if (!implements[k]) {
      return {RecipeError::SelectNotImpl, k};
    }
    if (errors[k] != RecipeError::None) {
      return {errors[k], k};
    }
    if (async[k]) {
      return {RecipeError::SelectAsyncAlternative, k};
    }
    if (cleanup[k]) {
      return {RecipeError::SelectCleanupAlternative, k};
    }
  }
  return {};
}

// The key's node of a di::Select binding: its requests are the selector, then
// every alternative's requests in order. NodeOps builds only the chosen
// alternative, from that alternative's own requests, so an unchosen
// alternative's dependencies are never read.
template <class I, class... Alts>
struct AlternativesRecipe : ValidRecipe {
  static constexpr bool kAlternatives = true;
  using key = I;
  using Key = ObjectOf<I>;
  static constexpr std::size_t count = sizeof...(Alts);
  static constexpr std::array<std::string_view, sizeof...(Alts)> names = {
      typeName<typename AltParts<Alts>::impl>()...};
  using requests = typename JoinLists<
      List<SelectorOf<I>&>,
      typename AltRecipe<Alts>::requests...>::type;
  // Each alternative's first request; the last entry is the end.
  static constexpr std::array<std::size_t, sizeof...(Alts) + 1> begin = [] {
    const std::size_t counts[] = {
        detail::size(typename AltRecipe<Alts>::requests{})..., 0};
    std::size_t b[sizeof...(Alts) + 1]{};
    std::size_t at = 1;
    for (std::size_t k = 0; k <= sizeof...(Alts); ++k) {
      b[k] = at;
      at += counts[k];
    }
    return std::to_array(b);
  }();
  template <std::size_t K>
  using Alternative = AltRecipe<__type_pack_element<K, Alts...>>;

  // Rejected on the binding (di::Transient, di::Inline); never called.
  template <class... P>
  static std::unique_ptr<Key> makeUnique(P&&...) {
    throw std::logic_error("di: a di::Select binding is never transient");
  }
  template <class... P>
  static Key* construct(void*, P&&...) {
    throw std::logic_error("di: a di::Select binding is never inline");
  }
};
// A failed check: no requests, and the alternative it names.
template <class I, AltCheck C, class... Alts>
struct AlternativesError : ErrorRecipe<C.error, ObjectOf<I>> {
  using key = I;
  using failing = __type_pack_element<
      (C.alternative < sizeof...(Alts) ? C.alternative : 0),
      Alts...>;
};
template <class Impl, class I, class... Alts, bool IsInline>
struct ExplicitRecipe<Impl, Alternatives<I, Alts...>, IsInline> {
  static constexpr AltCheck check = detail::checkAlternatives<I, Alts...>();
  using type = std::conditional_t<
      check.error == RecipeError::None,
      AlternativesRecipe<I, Alts...>,
      AlternativesError<I, check, Alts...>>;
};

// The index `Pick` returned (or a selector override's): true picks the first
// alternative.
template <class I, std::size_t N, class R>
std::size_t chosenAlternative(R r) {
  if constexpr (std::is_same_v<R, bool>) {
    return r ? 0 : 1;
  } else {
    bool negative = false;
    if constexpr (std::is_signed_v<R>) {
      negative = r < 0;
    }
    if (negative || static_cast<std::size_t>(r) >= N) {
      throw std::out_of_range(
          "di: the selector of `" + std::string(displayName<I>()) +
          "` chose alternative " + std::to_string(r) + ", but `" +
          std::string(displayName<I>()) + "` has " + std::to_string(N));
    }
    return static_cast<std::size_t>(r);
  }
}
template <auto Pick, class I, std::size_t N, class Params>
struct ChooseRecipe;
template <auto Pick, class I, std::size_t N, class... P>
struct ChooseRecipe<Pick, I, N, List<P...>> : ValidRecipe {
  using requests = List<P...>;
  static ChoiceOf<I> choose(P&&... p) {
    return ChoiceOf<I>{
        {detail::chosenAlternative<I, N>(Pick(std::forward<P>(p)...))}};
  }
  static std::shared_ptr<ChoiceOf<I>> make(P&&... p) {
    return std::make_shared<ChoiceOf<I>>(choose(std::forward<P>(p)...));
  }
  static std::unique_ptr<ChoiceOf<I>> makeUnique(P&&... p) {
    return std::make_unique<ChoiceOf<I>>(choose(std::forward<P>(p)...));
  }
  static ChoiceOf<I>* construct(void* at, P&&... p) {
    return ::new (at) ChoiceOf<I>(choose(std::forward<P>(p)...));
  }
};
template <class I, class Result>
struct ChooseError : ErrorRecipe<RecipeError::SelectPickResult, ChoiceOf<I>> {
  using key = I;
  using result = Result;
};
template <class Impl, auto Pick, class I, std::size_t N, bool IsInline>
struct ExplicitRecipe<Impl, Choose<Pick, I, N>, IsInline> {
  using Params = typename FnTraitsOf<Pick>::params;
  using Result = typename FnTraitsOf<Pick>::result;
  static constexpr bool kResultOk =
      std::is_same_v<Result, bool> || std::is_integral_v<Result>;
  using type = std::conditional_t<
      !detail::allRequests(Params{}),
      ErrorRecipe<RecipeError::NotARequest, ChoiceOf<I>>,
      std::conditional_t<
          kResultOk,
          ChooseRecipe<Pick, I, N, Params>,
          ChooseError<I, Result>>>;
};

// A factory's requests are its Deps fields; each call builds
// `Impl(Impl::Deps{...}, args...)`.
template <class Impl, class Fields, class Args>
struct FactoryRecipe;
template <class Impl, class... F, class... A>
struct FactoryRecipe<Impl, List<F...>, List<A...>> : ValidRecipe {
  using requests = List<F...>;
  static std::unique_ptr<Impl> makeProduct(F&&... f, A&&... a) {
    return std::make_unique<Impl>(
        typename Impl::Deps{std::forward<F>(f)...}, std::forward<A>(a)...);
  }
};

template <class Impl, class Args>
inline constexpr bool constructibleFromDeps = false;
template <class Impl, class... A>
inline constexpr bool constructibleFromDeps<Impl, List<A...>> =
    std::is_constructible_v<Impl, typename Impl::Deps, A...>;

template <class Impl, class Args>
consteval RecipeError factoryError() {
  if constexpr (!HasDeps<Impl>) {
    return RecipeError::FactoryNoDeps;
  } else {
    constexpr RecipeError e = fieldsError<typename Impl::Deps>();
    if constexpr (e != RecipeError::None) {
      return e;
    } else if constexpr (!constructibleFromDeps<Impl, Args>) {
      return RecipeError::FactoryNoDeps;
    } else {
      return RecipeError::None;
    }
  }
}
template <class Impl, class Args, RecipeError E = factoryError<Impl, Args>()>
struct FactoryRecipeFor {
  using type = ErrorRecipe<E, Impl>;
};
template <class Impl, class Args>
struct FactoryRecipeFor<Impl, Args, RecipeError::None> {
  using type = FactoryRecipe<Impl, FieldTypes<typename Impl::Deps>, Args>;
};

template <class B>
struct RecipeOf;
template <class I, class Impl, class... Mods>
struct RecipeOf<Bind<I, Impl, Mods...>>
    : SelectRecipe<
          Impl,
          typename FirstRecipeMod<Mods...>::type,
          (false || ... || std::is_same_v<Mods, Inline>)>::type {};
// Nothing about an impl this TU cannot see is checked: every check would be
// a compiler error instead of a `di:` one.
template <class I, class Impl, class... Mods>
  requires(!CompleteType<Impl>)
struct RecipeOf<Bind<I, Impl, Mods...>>
    : ErrorRecipe<RecipeError::IncompleteImpl, Impl> {};
template <class I, class Impl, class... Mods>
  requires(FactoryKey<KeyObject<I>>::value && CompleteType<Impl>)
struct RecipeOf<Bind<I, Impl, Mods...>>
    : FactoryRecipeFor<Impl, typename FactoryKey<KeyObject<I>>::args>::type {};

} // namespace facebook::di::detail
