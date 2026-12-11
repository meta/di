/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

#include <string_view>

#include <di/Observer.h>
#include <folly/logging/LogLevel.h>
#include <folly/logging/Logger.h>

namespace facebook::di {

// Logs every event to the `facebook.di` category as
// "di: `<module>` <event> `<key>`", with the error appended for failures.
class LogObserver final : public Observer {
 public:
  explicit LogObserver(folly::LogLevel level = folly::LogLevel::INFO);

  void onBuildBegin(const GraphEvent& event) noexcept override;
  void onBuildEnd(
      const GraphEvent& event,
      const folly::exception_wrapper* error) noexcept override;
  void onTeardownBegin(const GraphEvent& event) noexcept override;
  void onTeardownEnd(
      const GraphEvent& event,
      const folly::exception_wrapper* error) noexcept override;
  void onNodeBuildStarted(const NodeEvent& event) noexcept override;
  void onNodeBuildFinished(const NodeEvent& event) noexcept override;
  void onNodeBuildFailed(
      const NodeEvent& event,
      const folly::exception_wrapper& error) noexcept override;
  void onDrainStarted(const NodeEvent& event) noexcept override;
  void onBackgroundDrained(const NodeEvent& event) noexcept override;
  void onCleanupStarted(const NodeEvent& event) noexcept override;
  void onCleanupFinished(const NodeEvent& event) noexcept override;
  void onDestroyStarted(const NodeEvent& event) noexcept override;
  void onDestroyed(const NodeEvent& event) noexcept override;

 private:
  void log(
      std::string_view module,
      std::string_view what,
      std::string_view key = {},
      const folly::exception_wrapper* error = nullptr) noexcept;

  const folly::LogLevel level_;
  folly::Logger logger_{"facebook.di"};
};

} // namespace facebook::di
