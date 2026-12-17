/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Opt-in constructor probing (experimental): `di::Bind<I, Impl, di::Probe>`
// recovers the parameters of Impl's constructor, so a class with one ordinary
// constructor needs neither `using Deps` nor `di::Ctor<...>`. When Impl
// declares `using Deps`, its Deps recipe wins.
//
// Limits:
//  - Impl has exactly one public non-template constructor, taking 0 to 24
//    arguments.
//  - Two constructors taking the same number of arguments usually hide that
//    number (reported as no constructor di::Probe can see); when overload
//    resolution prefers one of them, that one is recovered.
//  - A parameter of a type that converts from many types is reported as one
//    di::Probe cannot recover (std::any, std::variant, a converting
//    constructor template), or hides its constructor's number of arguments
//    when its conversion is constrained (std::optional).
//  - `T&&` is recovered as `T`, `const folly::not_null_shared_ptr<T>&` as
//    `folly::not_null_shared_ptr<T>`, and `folly::not_null<T*>` as `T*`.
//
// How: a parameter is recovered from the conversion operator template that
// overload resolution picks for it. `operator T&()` serves lvalue references
// (and, picking `T = const X`, `const X&`); `operator T()` serves values. Each
// records its T with a friend function defined on instantiation, read back
// with decltype. First the number of arguments is found without recording
// anything, so only one constructor call records.

#include <bit>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <type_traits>
#include <utility>

#include <di/Bind.h>
#include <di/Module.h>
#include <di/detail/List.h>
#include <di/detail/Recipe.h>
#include <di/detail/TypeName.h>
#include <folly/Portability.h>
#include <folly/memory/not_null.h>

namespace facebook::di {

// Recipe modifier: probe Impl's constructor (see above).
struct Probe {};

namespace detail {

template <>
struct IsRecipeMod<Probe> : std::true_type {};

inline constexpr std::size_t kMaxProbedArity = 24;

template <class T>
struct IsNotNull : std::false_type {};
template <class Ptr, class Handler>
struct IsNotNull<folly::not_null<Ptr, Handler>> : std::true_type {};

// Copy and move constructors never take part. Nor does folly::not_null: its
// converting constructor template takes anything convertible to its pointer,
// so converting to it directly would be ambiguous. Its parameters are
// recovered as the pointer, then told apart (see NotNullOf). Nor does
// std::nullptr_t: no injected parameter takes it, and every smart pointer's
// constructors ask for it, which would mark the parameter conflicted.
template <class Impl, class T>
concept ProbeTarget = !std::is_same_v<std::remove_cv_t<T>, Impl> &&
    !IsNotNull<std::remove_cv_t<T>>::value &&
    !std::is_null_pointer_v<std::remove_cv_t<T>>;

// Finds the number of arguments: converts to any parameter type, recording
// nothing.
template <class Impl>
struct ProbeAny {
  template <class T, class = std::enable_if_t<ProbeTarget<Impl, T>>>
  operator T&() const;
  template <class T, class = std::enable_if_t<ProbeTarget<Impl, T>>>
  operator T();
};
template <class Impl, std::size_t>
using ProbeAnyAt = ProbeAny<Impl>;
// Converts to nothing: a constructor taking it takes anything.
struct ProbePoison {};
template <class X>
struct ProbePrvalue {
  operator X() const;
};

template <class Impl, std::size_t... I>
consteval bool probeViable(std::index_sequence<I...>) {
  return std::is_constructible_v<Impl, ProbeAnyAt<Impl, I>...>;
}
// Bit A is set when Impl is constructible from A arguments.
template <class Impl, std::size_t... A>
consteval std::uint32_t probeArities(std::index_sequence<A...>) {
  return (
      0u | ... |
      (detail::probeViable<Impl>(std::make_index_sequence<A>{}) ? 1u << A
                                                                : 0u));
}

// A parameter of a type that converts from anything (a converting constructor
// template) makes ProbeAny ambiguous there, so its constructor shows no
// arity. Found by putting ProbePoison, which converts to nothing, in its
// place: the first parameter position (of any arity) where that makes Impl
// constructible, or kMaxProbedArity when there is none.
template <class Impl, std::size_t J, std::size_t... I>
consteval bool probeTakesAnythingAt(std::index_sequence<I...>) {
  return std::is_constructible_v<
      Impl,
      std::conditional_t<I == J, ProbePoison, ProbeAny<Impl>>...>;
}
template <class Impl, std::size_t A, std::size_t... J>
consteval std::size_t probeAnythingIn(std::index_sequence<J...>) {
  const bool takes[] = {
      detail::probeTakesAnythingAt<Impl, J>(std::make_index_sequence<A>{})...,
      true};
  std::size_t j = 0;
  while (!takes[j]) {
    ++j;
  }
  return j;
}
template <class Impl, std::size_t... A>
consteval std::size_t probeAnythingParam(std::index_sequence<A...>) {
  const std::size_t at[] = {
      detail::probeAnythingIn<Impl, A>(std::make_index_sequence<A>{})..., 0};
  const std::size_t arity[] = {A..., 0};
  for (std::size_t i = 0; i < sizeof...(A); ++i) {
    if (at[i] < arity[i]) {
      return at[i];
    }
  }
  return kMaxProbedArity;
}

// The search above runs only for a class with no arity found. A consteval
// function named in either arm of `?:` is instantiated even when that arm is
// not taken; a function named only in a discarded `if constexpr` branch is not.
template <class Impl, std::uint32_t Arities>
consteval std::size_t probeAnythingParamIfNoArity() {
  if constexpr (Arities == 0) {
    return detail::probeAnythingParam<Impl>(
        std::make_index_sequence<kMaxProbedArity + 1>{});
  } else {
    return kMaxProbedArity;
  }
}

// What a parameter's conversion recorded: `T&` for a non-const T, for a const
// T, or `T`.
enum class ProbeFlavor : unsigned char { Ref, ConstRef, Value };
template <class Impl, std::size_t I, ProbeFlavor F, bool Conflict = false>
struct ProbeSlot {};

// The recording friend is declared under one of 64 names, picked by Impl's
// hash: clang walks every redeclaration of a name, so one name for every
// probed class makes probing quadratic.
template <std::size_t K>
struct ProbeName;

FOLLY_PUSH_WARNING
FOLLY_CLANG_DISABLE_WARNING("-Wundefined-inline")

#define FACEBOOK_DI_PROBE_NAME(K)                                           \
  template <class S>                                                        \
  struct ProbeReader##K {                                                   \
    friend auto diProbed##K(ProbeReader##K);                                \
  };                                                                        \
  template <class S, class T>                                               \
  struct ProbeWriter##K {                                                   \
    friend auto diProbed##K(ProbeReader##K<S>) {                            \
      return std::type_identity<T>{};                                       \
    }                                                                       \
  };                                                                        \
  template <>                                                               \
  struct ProbeName<K> {                                                     \
    template <class S, class T>                                             \
    using writer = ProbeWriter##K<S, T>;                                    \
    template <class S, class Asker = void>                                  \
    static constexpr bool recorded =                                        \
        requires { diProbed##K(ProbeReader##K<S>{}); };                     \
    template <class S>                                                      \
    using read = typename decltype(diProbed##K(ProbeReader##K<S>{}))::type; \
  };
#define FACEBOOK_DI_PROBE_NAMES8(K) \
  FACEBOOK_DI_PROBE_NAME(K##0)      \
  FACEBOOK_DI_PROBE_NAME(K##1)      \
  FACEBOOK_DI_PROBE_NAME(K##2)      \
  FACEBOOK_DI_PROBE_NAME(K##3)      \
  FACEBOOK_DI_PROBE_NAME(K##4)      \
  FACEBOOK_DI_PROBE_NAME(K##5)      \
  FACEBOOK_DI_PROBE_NAME(K##6)      \
  FACEBOOK_DI_PROBE_NAME(K##7)

// Names 10..17, 20..27, ..., 80..87: two pasted digits.
FACEBOOK_DI_PROBE_NAMES8(1)
FACEBOOK_DI_PROBE_NAMES8(2)
FACEBOOK_DI_PROBE_NAMES8(3)
FACEBOOK_DI_PROBE_NAMES8(4)
FACEBOOK_DI_PROBE_NAMES8(5)
FACEBOOK_DI_PROBE_NAMES8(6)
FACEBOOK_DI_PROBE_NAMES8(7)
FACEBOOK_DI_PROBE_NAMES8(8)

#undef FACEBOOK_DI_PROBE_NAMES8
#undef FACEBOOK_DI_PROBE_NAME

template <class Impl>
using ProbeNameOf =
    ProbeName<10 * (1 + hash_v<Impl> / 8 % 8) + hash_v<Impl> % 8>;

// A slot records the first type it is asked for. Conversions checked inside
// the conversion being probed (a converting constructor's constraints or
// noexcept) may ask for other types, before or after the parameter's own; a
// slot asked for two types is marked conflicted, and its parameter reported as
// unrecovered, where a second definition would be an error and the first type
// could be wrong. `recorded<S, T>` is evaluated anew for each T.
struct ProbeNoWrite {};
template <bool Recorded, class Impl, std::size_t I, ProbeFlavor F, class T>
struct ProbeWriteFor {
  using type =
      typename ProbeNameOf<Impl>::template writer<ProbeSlot<Impl, I, F>, T>;
};
template <class Impl, std::size_t I, ProbeFlavor F, class T>
struct ProbeWriteFor<true, Impl, I, F, T> {
  using type = std::conditional_t<
      std::is_same_v<
          typename ProbeNameOf<Impl>::template read<ProbeSlot<Impl, I, F>>,
          T>,
      ProbeNoWrite,
      typename ProbeNameOf<
          Impl>::template writer<ProbeSlot<Impl, I, F, true>, void>>;
};
template <class Impl, std::size_t I, ProbeFlavor F, class T>
using ProbeWrite = typename ProbeWriteFor<
    ProbeNameOf<Impl>::template recorded<ProbeSlot<Impl, I, F>, T>,
    Impl,
    I,
    F,
    T>::type;

template <class T>
inline constexpr ProbeFlavor kRefFlavor =
    std::is_const_v<T> ? ProbeFlavor::ConstRef : ProbeFlavor::Ref;

// Stands in for argument I of the probed constructor and records the type it
// converts to.
template <class Impl, std::size_t I>
struct ProbeInjector {
  template <
      class T,
      class = std::enable_if_t<ProbeTarget<Impl, T>>,
      std::size_t = sizeof(ProbeWrite<Impl, I, kRefFlavor<T>, T>)>
  operator T&() const;
  template <
      class T,
      class = std::enable_if_t<ProbeTarget<Impl, T>>,
      std::size_t = sizeof(ProbeWrite<Impl, I, ProbeFlavor::Value, T>)>
  operator T();
};

FOLLY_POP_WARNING

template <class Impl, std::size_t... I>
consteval bool probeInject(std::index_sequence<I...>) {
  return requires { Impl(ProbeInjector<Impl, I>{}...); };
}

// Whether parameter I accepts a prvalue X: `X` rather than `X&`;
// `not_null<X>` rather than `X`.
template <class Impl, std::size_t I, class X, std::size_t... J>
consteval bool probeTakesPrvalue(std::index_sequence<J...>) {
  return std::is_constructible_v<
      Impl,
      std::conditional_t<J == I, ProbePrvalue<X>, ProbeAny<Impl>>...>;
}

// The folly::not_null a pointer parameter may really be.
template <class V>
struct NotNullOf {
  using type = void;
};
template <class Y>
struct NotNullOf<std::shared_ptr<Y>> {
  using type = folly::not_null_shared_ptr<Y>;
};
template <class Y, class D>
struct NotNullOf<std::unique_ptr<Y, D>> {
  using type = folly::not_null_unique_ptr<Y, D>;
};
template <class Impl, std::size_t I, std::size_t A, class V>
consteval auto probeValue() {
  using NotNull = typename NotNullOf<V>::type;
  if constexpr (std::is_void_v<NotNull>) {
    return std::type_identity<V>{};
  } else if constexpr (detail::probeTakesPrvalue<Impl, I, NotNull>(
                           std::make_index_sequence<A>{})) {
    return std::type_identity<NotNull>{};
  } else {
    return std::type_identity<V>{};
  }
}

struct ProbeUnrecovered {};

// Read only after the constructor call recorded (Injected names that call).
template <class Impl, std::size_t I, std::size_t A, bool Injected>
struct ProbedParam {
  using Name = ProbeNameOf<Impl>;
  using RefSlot = ProbeSlot<Impl, I, ProbeFlavor::Ref>;
  using ConstRefSlot = ProbeSlot<Impl, I, ProbeFlavor::ConstRef>;
  using ValueSlot = ProbeSlot<Impl, I, ProbeFlavor::Value>;
  template <ProbeFlavor F>
  static constexpr bool conflicted =
      Name::template recorded<ProbeSlot<Impl, I, F, true>>;
  // `operator T&()` is a candidate for a by-value parameter too (it copies);
  // only a by-value parameter also takes a prvalue. The first flavor recorded
  // decides; a conflict there leaves the parameter unrecovered.
  static consteval auto pick() {
    if constexpr (
        (Name::template recorded<RefSlot> && conflicted<ProbeFlavor::Ref>) ||
        (!Name::template recorded<RefSlot> &&
         Name::template recorded<ConstRefSlot> &&
         conflicted<ProbeFlavor::ConstRef>) ||
        (!Name::template recorded<RefSlot> &&
         !Name::template recorded<ConstRefSlot> &&
         conflicted<ProbeFlavor::Value>)) {
      return std::type_identity<ProbeUnrecovered>{};
    } else if constexpr (Name::template recorded<RefSlot>) {
      using X = typename Name::template read<RefSlot>;
      if constexpr (detail::probeTakesPrvalue<Impl, I, X>(
                        std::make_index_sequence<A>{})) {
        return detail::probeValue<Impl, I, A, X>();
      } else {
        return std::type_identity<X&>{};
      }
    } else if constexpr (Name::template recorded<ConstRefSlot>) {
      return std::type_identity<typename Name::template read<ConstRefSlot>&>{};
    } else if constexpr (Name::template recorded<ValueSlot>) {
      return detail::
          probeValue<Impl, I, A, typename Name::template read<ValueSlot>>();
    } else {
      return std::type_identity<ProbeUnrecovered>{};
    }
  }
  using type = typename decltype(pick())::type;
};

template <class Impl, std::size_t A, class Seq = std::make_index_sequence<A>>
struct ProbedCtor;
template <class Impl, std::size_t A, std::size_t... I>
struct ProbedCtor<Impl, A, std::index_sequence<I...>> {
  static constexpr bool injected =
      detail::probeInject<Impl>(std::index_sequence<I...>{});
  using params = List<typename ProbedParam<Impl, I, A, injected>::type...>;
  using ctor = Ctor<typename ProbedParam<Impl, I, A, injected>::type...>;
  // The first parameter not recovered; A when all are.
  static constexpr std::size_t unrecovered =
      detail::indexIn<ProbeUnrecovered>(params{});
  // Phase 1 found this arity with the same conversions, so the recording call
  // is well-formed unless a parameter defeats them.
  static_assert(
      injected || unrecovered < A,
      "di::Probe: the recording constructor call failed with every parameter "
      "recovered");
};

// Diagnostics describe `probed` (the recovered di::Ctor, void when Impl::Deps
// won) in place of di::Probe. `probeDetail`: the arities found
// (ProbeMultiArity) or the unrecovered parameter (ProbeUndeduced).
template <class Base, class Probed, std::uint32_t Detail = 0>
struct ProbeRecipe : Base {
  using probed = Probed;
  static constexpr std::uint32_t probeDetail = Detail;
};
template <RecipeError E, class Impl, std::uint32_t Detail = 0>
using ProbeError = ProbeRecipe<ErrorRecipe<E, Impl>, Ctor<>, Detail>;

template <class Impl, std::uint32_t Arities, bool IsInline>
consteval auto probeRecipeAt() {
  constexpr std::size_t arity = std::countr_zero(Arities);
  using Probed = ProbedCtor<Impl, arity>;
  if constexpr (Probed::unrecovered < arity) {
    return std::type_identity<ProbeError<
        RecipeError::ProbeUndeduced,
        Impl,
        static_cast<std::uint32_t>(Probed::unrecovered)>>{};
  } else {
    using Explicit = ExplicitRecipe<Impl, typename Probed::ctor, IsInline>;
    return std::type_identity<
        ProbeRecipe<typename Explicit::type, typename Probed::ctor>>{};
  }
}

template <class Impl, bool IsInline>
consteval auto probeRecipe() {
  if constexpr (HasDeps<Impl>) {
    return std::type_identity<
        ProbeRecipe<typename DeducedRecipe<Impl>::type, void>>{};
  } else if constexpr (std::is_aggregate_v<Impl>) {
    return std::type_identity<ProbeError<RecipeError::ProbeAggregate, Impl>>{};
  } else if constexpr (std::is_constructible_v<Impl, ProbePoison>) {
    return std::type_identity<ProbeError<RecipeError::ProbeGreedy, Impl>>{};
  } else {
    constexpr std::uint32_t arities = detail::probeArities<Impl>(
        std::make_index_sequence<kMaxProbedArity + 1>{});
    constexpr std::size_t anything =
        detail::probeAnythingParamIfNoArity<Impl, arities>();
    if constexpr (anything < kMaxProbedArity) {
      return std::type_identity<ProbeError<
          RecipeError::ProbeUndeduced,
          Impl,
          static_cast<std::uint32_t>(anything)>>{};
    } else if constexpr (arities == 0) {
      return std::type_identity<ProbeError<RecipeError::ProbeNone, Impl>>{};
    } else if constexpr (arities == (1u << (kMaxProbedArity + 1)) - 1) {
      // Every arity: a constrained constructor template.
      return std::type_identity<ProbeError<RecipeError::ProbeGreedy, Impl>>{};
    } else if constexpr (std::popcount(arities) > 1) {
      return std::type_identity<
          ProbeError<RecipeError::ProbeMultiArity, Impl, arities>>{};
    } else {
      return detail::probeRecipeAt<Impl, arities, IsInline>();
    }
  }
}

template <class Impl, bool IsInline>
struct ExplicitRecipe<Impl, Probe, IsInline> {
  using type = typename decltype(detail::probeRecipe<Impl, IsInline>())::type;
};

} // namespace detail
} // namespace facebook::di
