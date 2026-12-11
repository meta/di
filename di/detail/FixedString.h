/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

#include <cstddef>
#include <string_view>

namespace facebook::di::detail {

// A structural type so string literals can be template arguments
// (`di::Named<IExecutor, "io">`); folly::FixedString has private members and
// cannot be an NTTP.
template <std::size_t N>
struct FixedString {
  char data[N]{};

  consteval FixedString(const char (&s)[N]) {
    for (std::size_t i = 0; i < N; ++i) {
      data[i] = s[i];
    }
  }

  constexpr std::string_view view() const {
    return {data, N - 1};
  }
};

} // namespace facebook::di::detail
