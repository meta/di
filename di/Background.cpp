/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/Background.h>

#include <stdexcept>
#include <utility>

#include <di/detail/Report.h>
#include <folly/OperationCancelled.h>
#include <folly/coro/ViaIfAsync.h>
#include <folly/coro/WithCancellation.h>

namespace facebook::di {
namespace {

// Nothing escapes into the scope, whose unhandled failures are fatal.
folly::coro::movable_task<void> logFailure(
    folly::coro::movable_task<void> task,
    std::string key) {
  auto result = co_await folly::coro::co_awaitTry(std::move(task));
  if (result.hasException() &&
      !result.exception().is_compatible_with<folly::OperationCancelled>()) {
    detail::logBackgroundFailure(key, result.exception());
  }
}

} // namespace

Background::Background(
    folly::Executor::KeepAlive<> executor,
    std::string_view key)
    : executor_(std::move(executor)), key_(key) {}

Background::~Background() = default;

void Background::add(folly::coro::movable_task<void> task) {
  const std::lock_guard lock(mutex_);
  if (closed_) {
    throw std::logic_error(
        "di: `" + key_ +
        "` added work to its di::Background after its teardown started");
  }
  scope_.add(
      folly::coro::co_withExecutor(
          executor_,
          folly::coro::co_withCancellation(
              cancel_.getToken(), logFailure(std::move(task), key_))));
}

folly::CancellationToken Background::cancellationToken() const {
  return cancel_.getToken();
}

folly::coro::movable_task<void> Background::cancelAndJoin() {
  {
    const std::lock_guard lock(mutex_);
    if (closed_) {
      co_return;
    }
    closed_ = true;
  }
  cancel_.requestCancellation();
  co_await scope_.joinAsync();
  // The node's executor may be a node whose destructor waits for its
  // KeepAlives.
  executor_ = {};
}

namespace detail {

std::unique_ptr<Background> BackgroundAccess::create(
    folly::Executor::KeepAlive<> executor,
    std::string_view key) {
  return std::unique_ptr<Background>(new Background(std::move(executor), key));
}

folly::coro::movable_task<void> BackgroundAccess::cancelAndJoin(
    Background& background) {
  return background.cancelAndJoin();
}

} // namespace detail
} // namespace facebook::di
