/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/detail/Report.h>

#include <folly/logging/xlog.h>

namespace facebook::di::detail {

void fatalAsyncTeardownPending(
    std::string_view module,
    std::string_view nodes) {
  XLOG(FATAL) << "di: `" << module
              << "` destroyed before its async teardown; built nodes with an "
                 "async teardown step:"
              << nodes
              << "\n  fix:  co_await folly::coro::co_cleanup(std::move(c)) "
                 "before destroying it, or use di::co_withBuilt or "
                 "folly::coro::co_scope_exit";
}

void fatalTeardownWithoutErrorChannel(const folly::exception_wrapper& error) {
  XLOG(FATAL) << "di: container teardown failed under async_closure, which "
                 "has no error channel: "
              << error.what();
}

void logDroppedTeardownError(const folly::exception_wrapper& error) {
  XLOG(ERR) << "di: container teardown failed after the body failed; "
               "rethrowing the body's error. Teardown error: "
            << error.what();
}

void logBackgroundFailure(
    std::string_view key,
    const folly::exception_wrapper& error) {
  XLOG(ERR) << "di: a di::Background task of `" << key
            << "` failed: " << error.what();
}

void fatalDeadlineExceeded(const std::string& message) {
  XLOG(FATAL) << message;
}

void logHang(const std::string& message) {
  XLOG(WARN) << message;
}

void fatalLazyNotTornDown(std::string_view module) {
  XLOG(FATAL) << "di: `" << module
              << "` served co_get but is destroyed without its teardown; "
                 "await folly::coro::co_cleanup(std::move(container)) first";
}

void fatalScopeNotTornDown(std::string_view scope) {
  XLOG(FATAL) << "di: `" << scope
              << "` was destroyed without awaiting its teardown; await "
                 "`folly::coro::co_cleanup(std::move(scope))`, or use "
                 "`co_withScope`";
}

} // namespace facebook::di::detail
