/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <type_traits>

#include <folly/CancellationToken.h>
#include <folly/Executor.h>
#include <folly/coro/AsyncScope.h>
#include <folly/coro/Task.h>

namespace facebook::di {

namespace detail {
struct BackgroundAccess;
} // namespace detail

// A node's own scope for long-running work, requested as `di::Background&`.
// What a constructor or factory starts here runs on the node's executor until
// the node's teardown, or the rollback of a failed build, cancels and joins
// it, before the node's co_cleanup and destructor. The object itself stays
// valid until the node is destroyed. Created by the container only.
class Background {
 public:
  Background(const Background&) = delete;
  Background& operator=(const Background&) = delete;
  Background(Background&&) = delete;
  Background& operator=(Background&&) = delete;
  ~Background();

  // Starts `task` on the node's executor. A failure other than cancellation
  // is logged, never rethrown. Throws std::logic_error once the node's
  // teardown or rollback has started.
  void add(folly::coro::movable_task<void> task);
  // Cancelled when the node's teardown or rollback starts.
  folly::CancellationToken cancellationToken() const;

 private:
  friend struct detail::BackgroundAccess;
  Background(folly::Executor::KeepAlive<> executor, std::string_view key);
  folly::coro::movable_task<void> cancelAndJoin();

  folly::Executor::KeepAlive<> executor_;
  std::string key_;
  folly::CancellationSource cancel_;
  folly::coro::AsyncScope scope_;
  std::mutex mutex_;
  bool closed_ = false;
};

static_assert(!std::is_move_constructible_v<Background>);
static_assert(!std::is_move_assignable_v<Background>);

namespace detail {
struct BackgroundAccess {
  static std::unique_ptr<Background> create(
      folly::Executor::KeepAlive<> executor,
      std::string_view key);
  static folly::coro::movable_task<void> cancelAndJoin(Background& background);
};
} // namespace detail

} // namespace facebook::di
