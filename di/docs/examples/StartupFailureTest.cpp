/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/docs/examples/StartupFailure.h>

#include <chrono>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include <di/ContainerImpl.h>
#include <di/Errors.h>
#include <di/HangDetector.h>
#include <folly/coro/GtestHelpers.h>
#include <folly/portability/GTest.h>

template class facebook::di::Container<failing::Failing>;
template class facebook::di::Container<failing::Stuck>;
template class facebook::di::Container<failing::Slow>;

namespace {

namespace di = facebook::di;
using std::chrono::milliseconds;

CO_TEST(StartupFailure, FailedBuildRollsBack) {
  failing::Events events;
  di::Container<failing::Failing> app{di::provide(events)};
  // [doc:catch]
  try {
    co_await app.co_build();
  } catch (const di::StartupError& e) {
    // e.failingKey names the node; e.primary is its exception. Everything
    // the build had made is already torn down.
    events.add("failed: " + e.failingKey);
  }
  // [/doc:catch]
  const std::vector<std::string> expected{
      "Cache built", "~Cache", "failed: failing::Database"};
  EXPECT_EQ(events.lines(), expected);
}

CO_TEST(StartupFailure, DeadlineFailsTheBuild) {
  di::Container<failing::Stuck> app;
  // [doc:build_deadline]
  auto result = co_await folly::coro::co_awaitTry(
      app.co_build({.buildDeadline = std::chrono::milliseconds(50)}));
  // [/doc:build_deadline]
  CO_ASSERT_TRUE(result.hasException<di::StartupError>());
  const auto* error = result.tryGetExceptionObject<di::StartupError>();
  EXPECT_TRUE(error->primary.is_compatible_with<di::DeadlineExceeded>());
}

CO_TEST(StartupFailure, HangDetectorNamesTheSlowNode) {
  auto reports = std::make_shared<std::vector<di::HangStep>>();
  auto mutex = std::make_shared<std::mutex>();
  // [doc:hang_detector]
  auto detector = std::make_shared<di::HangDetector>(
      milliseconds(50), [reports, mutex](const di::HangReport& report) {
        std::lock_guard lock(*mutex);
        for (const di::HangStep& step : report.steps) {
          reports->push_back(step);
        }
      });
  di::Container<failing::Slow> app;
  co_await app.co_build({.observer = detector});
  // [/doc:hang_detector]
  co_await folly::coro::co_cleanup(std::move(app));
  std::lock_guard lock(*mutex);
  CO_ASSERT_EQ(reports->size(), 1u);
  EXPECT_EQ(reports->front().key, "failing::WarmCache");
  const std::vector<std::string> blocked{"failing::Feed"};
  EXPECT_EQ(reports->front().blocked, blocked);
}

} // namespace
