/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <type_traits>

#include <folly/Function.h>

namespace facebook::di::detail {

// Calls `onExpiry` on its own thread once `deadline` passes, unless it is
// destroyed first. Never scheduled on a graph executor, so a blocked strand or
// a stuck destructor cannot delay it.
class Watchdog {
 public:
  Watchdog(
      std::chrono::milliseconds deadline,
      folly::Function<void()> onExpiry);
  Watchdog(const Watchdog&) = delete;
  Watchdog& operator=(const Watchdog&) = delete;
  Watchdog(Watchdog&&) = delete;
  Watchdog& operator=(Watchdog&&) = delete;
  // Disarms and joins; waits for an `onExpiry` already running.
  ~Watchdog();

 private:
  std::mutex mutex_;
  std::condition_variable disarm_;
  bool disarmed_ = false;
  std::thread thread_;
};

static_assert(!std::is_move_constructible_v<Watchdog>);
static_assert(!std::is_move_assignable_v<Watchdog>);

} // namespace facebook::di::detail
