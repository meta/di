/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/detail/Watchdog.h>

#include <utility>

namespace facebook::di::detail {

Watchdog::Watchdog(
    std::chrono::milliseconds deadline,
    folly::Function<void()> onExpiry)
    : thread_([this, deadline, onExpiry = std::move(onExpiry)]() mutable {
        std::unique_lock lock(mutex_);
        if (!disarm_.wait_for(lock, deadline, [this] { return disarmed_; })) {
          lock.unlock();
          onExpiry();
        }
      }) {}

Watchdog::~Watchdog() {
  {
    const std::lock_guard lock(mutex_);
    disarmed_ = true;
  }
  disarm_.notify_one();
  thread_.join();
}

} // namespace facebook::di::detail
