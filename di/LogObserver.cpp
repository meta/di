/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/LogObserver.h>

#include <string>

namespace facebook::di {

LogObserver::LogObserver(folly::LogLevel level) : level_(level) {}

void LogObserver::log(
    std::string_view module,
    std::string_view what,
    std::string_view key,
    const folly::exception_wrapper* error) noexcept {
  std::string message =
      "di: `" + std::string(module) + "` " + std::string(what);
  if (!key.empty()) {
    message += " `" + std::string(key) + "`";
  }
  if (error != nullptr && *error) {
    message += ": " + error->what().toStdString();
  }
  FB_LOG_RAW(logger_, level_, __FILE__, __LINE__, __func__, message);
}

void LogObserver::onBuildBegin(const GraphEvent& event) noexcept {
  log(event.module, "build begin");
}
void LogObserver::onBuildEnd(
    const GraphEvent& event,
    const folly::exception_wrapper* error) noexcept {
  log(event.module, "build end", {}, error);
}
void LogObserver::onTeardownBegin(const GraphEvent& event) noexcept {
  log(event.module, "teardown begin");
}
void LogObserver::onTeardownEnd(
    const GraphEvent& event,
    const folly::exception_wrapper* error) noexcept {
  log(event.module, "teardown end", {}, error);
}
void LogObserver::onNodeBuildStarted(const NodeEvent& event) noexcept {
  log(event.module, "build started", event.key);
}
void LogObserver::onNodeBuildFinished(const NodeEvent& event) noexcept {
  log(event.module, "build finished", event.key);
}
void LogObserver::onNodeBuildFailed(
    const NodeEvent& event,
    const folly::exception_wrapper& error) noexcept {
  log(event.module, "build failed", event.key, &error);
}
void LogObserver::onDrainStarted(const NodeEvent& event) noexcept {
  log(event.module, "drain started", event.key);
}
void LogObserver::onBackgroundDrained(const NodeEvent& event) noexcept {
  log(event.module, "background drained", event.key);
}
void LogObserver::onCleanupStarted(const NodeEvent& event) noexcept {
  log(event.module, "cleanup started", event.key);
}
void LogObserver::onCleanupFinished(const NodeEvent& event) noexcept {
  log(event.module, "cleanup finished", event.key);
}
void LogObserver::onDestroyStarted(const NodeEvent& event) noexcept {
  log(event.module, "destroy started", event.key);
}
void LogObserver::onDestroyed(const NodeEvent& event) noexcept {
  log(event.module, "destroyed", event.key);
}

} // namespace facebook::di
