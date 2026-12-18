/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

#include <atomic>
#include <cstddef>
#include <limits>
#include <string_view>

#include <folly/coro/Baton.h>
#include <folly/coro/Task.h>

namespace facebook::di::detail {

// The live products of one `di::Factory` node, and whether its teardown
// started. Products are released on any thread; the node's teardown runs on
// the container's. One atomic holds both, so a release decides alone whether
// it is the one that ends a waiting teardown, and touches nothing after it
// let a teardown through.
class ProductCount {
 public:
  // False once the factory's teardown started; nothing is counted then.
  bool acquire() noexcept;
  void release() noexcept;
  bool stopped() const noexcept;
  // Refuses new products without waiting (an uncounted factory's teardown).
  void stop() noexcept;
  // Refuses new products, then completes once every product is destroyed.
  folly::coro::movable_task<void> co_stop();

  static void releaseFrom(void* count) noexcept;

 private:
  static constexpr std::size_t kStopped = std::size_t{1}
      << (std::numeric_limits<std::size_t>::digits - 1);

  std::atomic<std::size_t> state_{0};
  folly::coro::Baton drained_;
};

[[noreturn]] void throwFactoryStopped(std::string_view key);

} // namespace facebook::di::detail
