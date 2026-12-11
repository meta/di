/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/Observer.h>

#include <algorithm>
#include <utility>

namespace facebook::di {

Observers::Observers(std::vector<std::shared_ptr<Observer>> observers)
    : observers_(std::move(observers)) {}

template <class F>
void Observers::each(F&& f) noexcept {
  std::ranges::for_each(
      observers_, [&](const std::shared_ptr<Observer>& o) { f(*o); });
}

void Observers::onBuildBegin(const GraphEvent& event) noexcept {
  each([&](Observer& o) { o.onBuildBegin(event); });
}
void Observers::onBuildEnd(
    const GraphEvent& event,
    const folly::exception_wrapper* error) noexcept {
  each([&](Observer& o) { o.onBuildEnd(event, error); });
}
void Observers::onTeardownBegin(const GraphEvent& event) noexcept {
  each([&](Observer& o) { o.onTeardownBegin(event); });
}
void Observers::onTeardownEnd(
    const GraphEvent& event,
    const folly::exception_wrapper* error) noexcept {
  each([&](Observer& o) { o.onTeardownEnd(event, error); });
}
void Observers::onNodeBuildStarted(const NodeEvent& event) noexcept {
  each([&](Observer& o) { o.onNodeBuildStarted(event); });
}
void Observers::onNodeBuildFinished(const NodeEvent& event) noexcept {
  each([&](Observer& o) { o.onNodeBuildFinished(event); });
}
void Observers::onNodeBuildFailed(
    const NodeEvent& event,
    const folly::exception_wrapper& error) noexcept {
  each([&](Observer& o) { o.onNodeBuildFailed(event, error); });
}
void Observers::onDrainStarted(const NodeEvent& event) noexcept {
  each([&](Observer& o) { o.onDrainStarted(event); });
}
void Observers::onDestroyStarted(const NodeEvent& event) noexcept {
  each([&](Observer& o) { o.onDestroyStarted(event); });
}
void Observers::onBackgroundDrained(const NodeEvent& event) noexcept {
  each([&](Observer& o) { o.onBackgroundDrained(event); });
}
void Observers::onCleanupStarted(const NodeEvent& event) noexcept {
  each([&](Observer& o) { o.onCleanupStarted(event); });
}
void Observers::onCleanupFinished(const NodeEvent& event) noexcept {
  each([&](Observer& o) { o.onCleanupFinished(event); });
}
void Observers::onDestroyed(const NodeEvent& event) noexcept {
  each([&](Observer& o) { o.onDestroyed(event); });
}

} // namespace facebook::di
