/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Recovers X from a constructor `Impl(X)` or `Impl(const X&)` where X is a
// decomposable aggregate: the Deps struct of a class that does not declare
// `using Deps = X;`. Probed only for classes with neither an aggregate nor a
// Deps recipe, so valid modules never pay for it.
//
// How: Impl is constructed from an argument whose conversion operator
// templates accept only aggregates; deducing one records its T with a friend
// function defined on instantiation, read back with decltype. A second,
// different T (two such constructors) marks the probe conflicted.

#include <cstddef>
#include <type_traits>

#include <di/detail/Aggregate.h>
#include <folly/Portability.h>

namespace facebook::di::detail {

template <class T>
concept CompleteType = requires { sizeof(T); };

// Copy and move constructors never take part.
template <class Impl, class T>
concept CtorDepsCandidate = std::is_class_v<T> && CompleteType<T> &&
    !std::is_same_v<T, Impl> && isDecomposableAggregate<T>;

template <class Impl, bool Conflict = false>
struct CtorDepsSlot {};

FOLLY_PUSH_WARNING
FOLLY_CLANG_DISABLE_WARNING("-Wundefined-inline")
template <class S>
struct CtorDepsReader {
  friend auto diCtorDeps(CtorDepsReader);
};
template <class S, class T>
struct CtorDepsWriter {
  friend auto diCtorDeps(CtorDepsReader<S>) {
    return std::type_identity<T>{};
  }
};
FOLLY_POP_WARNING

// Evaluated anew for each Asker.
template <class S, class Asker>
inline constexpr bool ctorDepsRecorded =
    requires { diCtorDeps(CtorDepsReader<S>{}); };
template <class S>
using CtorDepsRecorded =
    typename decltype(diCtorDeps(CtorDepsReader<S>{}))::type;

struct CtorDepsNoWrite {};
template <bool Recorded, class Impl, class T>
struct CtorDepsWriteFor {
  using type = CtorDepsWriter<CtorDepsSlot<Impl>, T>;
};
template <class Impl, class T>
struct CtorDepsWriteFor<true, Impl, T> {
  using type = std::conditional_t<
      std::is_same_v<CtorDepsRecorded<CtorDepsSlot<Impl>>, T>,
      CtorDepsNoWrite,
      std::conditional_t<
          ctorDepsRecorded<CtorDepsSlot<Impl, true>, T>,
          CtorDepsNoWrite,
          CtorDepsWriter<CtorDepsSlot<Impl, true>, void>>>;
};
template <class Impl, class T>
using CtorDepsWrite = typename CtorDepsWriteFor<
    ctorDepsRecorded<CtorDepsSlot<Impl>, T>,
    Impl,
    T>::type;

// `operator T()` is non-const so a by-value parameter prefers it over
// `operator T&() const`.
template <class Impl>
struct CtorDepsArg {
  template <
      class T,
      class = std::enable_if_t<CtorDepsCandidate<Impl, T>>,
      std::size_t = sizeof(CtorDepsWrite<Impl, T>)>
  operator T();
  template <
      class T,
      class = std::enable_if_t<CtorDepsCandidate<Impl, std::remove_cv_t<T>>>,
      std::size_t = sizeof(CtorDepsWrite<Impl, std::remove_cv_t<T>>)>
  operator T&() const;
};

template <class S, bool Recorded>
struct CtorDepsRead {
  using type = void;
};
template <class S>
struct CtorDepsRead<S, true> {
  using type = CtorDepsRecorded<S>;
};

template <
    class Impl,
    bool Viable = std::is_constructible_v<Impl, CtorDepsArg<Impl>>>
struct CtorDepsProbe {
  using type = void;
};
template <class Impl>
struct CtorDepsProbe<Impl, true> {
  using type = typename CtorDepsRead<
      CtorDepsSlot<Impl>,
      ctorDepsRecorded<CtorDepsSlot<Impl>, CtorDepsProbe> &&
          !ctorDepsRecorded<CtorDepsSlot<Impl, true>, CtorDepsProbe>>::type;
};

// X for `Impl(X)` or `Impl(const X&)`, or void.
template <class Impl>
using CtorDepsOf = typename CtorDepsProbe<Impl>::type;

} // namespace facebook::di::detail
