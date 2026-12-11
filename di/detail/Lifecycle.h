/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

#include <folly/coro/Cleanup.h>

namespace facebook::di::detail {

// An impl opts into awaited teardown only through folly's co_cleanup CPO
// (`friend Task<void> tag_invoke(folly::coro::co_cleanup_fn, Impl&&)`), never
// by method name, so there are no false positives.
template <class Impl>
inline constexpr bool hasCoCleanup =
    folly::is_tag_invocable_v<folly::coro::co_cleanup_fn, Impl&&>;

} // namespace facebook::di::detail
