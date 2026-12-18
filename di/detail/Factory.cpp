/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/detail/Factory.h>

#include <string>

#include <di/Errors.h>

namespace facebook::di::detail {

bool ProductCount::acquire() noexcept {
  std::size_t state = state_.load();
  do {
    if ((state & kStopped) != 0) {
      return false;
    }
  } while (!state_.compare_exchange_weak(state, state + 1));
  return true;
}

void ProductCount::release() noexcept {
  // Only the last release after the stop posts: the stop saw this product
  // live, so it is waiting (or about to) and keeps the count alive until then.
  if (state_.fetch_sub(1) == (kStopped | 1)) {
    drained_.post();
  }
}

bool ProductCount::stopped() const noexcept {
  return (state_.load() & kStopped) != 0;
}

void ProductCount::stop() noexcept {
  state_.fetch_or(kStopped);
}

folly::coro::movable_task<void> ProductCount::co_stop() {
  if ((state_.fetch_or(kStopped) & ~kStopped) == 0) {
    co_return;
  }
  co_await drained_;
}

void ProductCount::releaseFrom(void* count) noexcept {
  static_cast<ProductCount*>(count)->release();
}

void throwFactoryStopped(std::string_view key) {
  throw StoppedError(
      "di: `" + std::string(key) + "` was called after its teardown started");
}

} // namespace facebook::di::detail
