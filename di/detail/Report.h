/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Reporting compiled once, so container TUs never include logging.

#include <string>
#include <string_view>

#include <folly/ExceptionWrapper.h>

namespace facebook::di::detail {

[[noreturn]] void fatalAsyncTeardownPending(
    std::string_view module,
    std::string_view nodes);
[[noreturn]] void fatalTeardownWithoutErrorChannel(
    const folly::exception_wrapper& error);
void logDroppedTeardownError(const folly::exception_wrapper& error);
[[noreturn]] void fatalDeadlineExceeded(const std::string& message);
void logHang(const std::string& message);
[[noreturn]] void fatalLazyNotTornDown(std::string_view module);
[[noreturn]] void fatalScopeNotTornDown(std::string_view scope);
void logBackgroundFailure(
    std::string_view key,
    const folly::exception_wrapper& error);

} // namespace facebook::di::detail
