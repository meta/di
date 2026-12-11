/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace facebook::di::detail {

constexpr std::uint64_t fnv1a(std::string_view s) {
  std::uint64_t h = 14695981039346656037ULL;
  for (char c : s) {
    h ^= static_cast<unsigned char>(c);
    h *= 1099511628211ULL;
  }
  return h;
}

// The argument named T in a clang __PRETTY_FUNCTION__: "... [T = <arg>]". A
// raw scan: std::string_view::find runs far slower in the constant evaluator,
// and this is evaluated once per key in every TU that uses get<T>().
consteval std::string_view prettyArgT(const char* f, std::size_t len) {
  std::size_t begin = 0;
  while (f[begin] != 'T' || f[begin + 1] != ' ' || f[begin + 2] != '=') {
    ++begin;
  }
  begin += 4;
  return {f + begin, len - 1 - begin};
}

template <class T>
consteval std::string_view typeName() {
  return detail::prettyArgT(
      __PRETTY_FUNCTION__, sizeof(__PRETTY_FUNCTION__) - 1);
}

// A class template's name, without arguments.
template <template <class...> class T>
consteval std::string_view templateName() {
  return detail::prettyArgT(
      __PRETTY_FUNCTION__, sizeof(__PRETTY_FUNCTION__) - 1);
}

// One evaluation per key type (rule R4).
template <class T>
inline constexpr std::uint64_t hash_v = fnv1a(typeName<T>());

} // namespace facebook::di::detail
