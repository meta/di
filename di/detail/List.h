/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

#include <cstddef>

namespace facebook::di::detail {

template <class... T>
struct List {};

template <class... T>
constexpr std::size_t size(List<T...>) {
  return sizeof...(T);
}

} // namespace facebook::di::detail
