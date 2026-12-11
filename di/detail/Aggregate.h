/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

#include <cstddef>
#include <type_traits>

#include <di/detail/List.h>
#include <folly/Portability.h>

namespace facebook::di::detail {

// Every clang the floor in Fwd.h admits has P1061 packs in C++17 and later.
#if !defined(__cpp_structured_bindings) || __cpp_structured_bindings < 202411L
#error \
    "facebook::di needs C++26 structured-binding packs (P1061): build with -std=gnu++20"
#endif

FOLLY_PUSH_WARNING
FOLLY_CLANG_DISABLE_WARNING("-Wc++26-extensions")
// P1061 packs recover the exact declared field types, references and const
// included; boost.pfr-style probing drops references. Only named in decltype.
template <class T>
auto fieldTypesOf(T* p) {
  auto& [... fields] = *p;
  return List<decltype(fields)...>{};
}
FOLLY_POP_WARNING

template <class T>
concept StructuredBindable = requires { __builtin_structured_binding_size(T); };

template <class T>
inline constexpr bool isDecomposableAggregate =
    std::is_class_v<T> && std::is_aggregate_v<T> && StructuredBindable<T>;

template <class T>
using FieldTypes = decltype(detail::fieldTypesOf(static_cast<T*>(nullptr)));

template <class T>
inline constexpr std::size_t fieldCount = __builtin_structured_binding_size(T);

template <class... F>
constexpr bool anyCArray(List<F...>) {
  constexpr bool isArray[] = {
      false, std::is_array_v<std::remove_reference_t<F>>...};
  for (bool b : isArray) {
    if (b) {
      return true;
    }
  }
  return false;
}

template <class T>
inline constexpr bool hasCArrayField = detail::anyCArray(FieldTypes<T>{});

} // namespace facebook::di::detail
