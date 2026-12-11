/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

#include <di/LogObserver.h>
#include <di/Observer.h>
#include <di/tests/AsyncTestModules.h>
#include <folly/coro/Cleanup.h>
#include <folly/coro/GtestHelpers.h>
#include <folly/logging/LogCategory.h>
#include <folly/logging/LoggerDB.h>
#include <folly/logging/testing/TestLogHandler.h>
#include <folly/portability/GTest.h>

namespace t = di_async_test;
namespace di = facebook::di;

namespace {

// Counts the events it receives, to check the log has one line per event.
class Counter final : public di::Observer {
 public:
  int count = 0;

  void onBuildBegin(const di::GraphEvent&) noexcept override {
    ++count;
  }
  void onBuildEnd(
      const di::GraphEvent&,
      const folly::exception_wrapper*) noexcept override {
    ++count;
  }
  void onTeardownBegin(const di::GraphEvent&) noexcept override {
    ++count;
  }
  void onTeardownEnd(
      const di::GraphEvent&,
      const folly::exception_wrapper*) noexcept override {
    ++count;
  }
  void onNodeBuildStarted(const di::NodeEvent&) noexcept override {
    ++count;
  }
  void onNodeBuildFinished(const di::NodeEvent&) noexcept override {
    ++count;
  }
  void onNodeBuildFailed(
      const di::NodeEvent&,
      const folly::exception_wrapper&) noexcept override {
    ++count;
  }
  void onDrainStarted(const di::NodeEvent&) noexcept override {
    ++count;
  }
  void onBackgroundDrained(const di::NodeEvent&) noexcept override {
    ++count;
  }
  void onCleanupStarted(const di::NodeEvent&) noexcept override {
    ++count;
  }
  void onCleanupFinished(const di::NodeEvent&) noexcept override {
    ++count;
  }
  void onDestroyStarted(const di::NodeEvent&) noexcept override {
    ++count;
  }
  void onDestroyed(const di::NodeEvent&) noexcept override {
    ++count;
  }
};

// Captures `facebook.di` for the test's lifetime.
class CapturedLog {
 public:
  CapturedLog()
      : category_(folly::LoggerDB::get().getCategory("facebook.di")),
        handler_(std::make_shared<folly::TestLogHandler>()) {
    folly::LoggerDB::get().setLevel("facebook.di", folly::LogLevel::DBG);
    category_->addHandler(handler_);
  }
  CapturedLog(const CapturedLog&) = delete;
  CapturedLog& operator=(const CapturedLog&) = delete;
  ~CapturedLog() {
    category_->clearHandlers();
  }

  std::vector<std::string> messages() const {
    return handler_->getMessageValues();
  }

 private:
  folly::LogCategory* category_;
  std::shared_ptr<folly::TestLogHandler> handler_;
};

bool contains(const std::vector<std::string>& lines, const std::string& line) {
  return std::ranges::find(lines, line) != lines.end();
}

} // namespace

CO_TEST(LogObserverTest, LogsEveryEventOfABuild) {
  const CapturedLog log;
  auto counter = std::make_shared<Counter>();
  t::Probe probe;
  di::Container<t::MixedModule> c{di::provide(probe)};
  co_await c.co_build(
      {.observer = std::make_shared<di::Observers>(
           std::vector<std::shared_ptr<di::Observer>>{
               counter, std::make_shared<di::LogObserver>()})});
  co_await folly::coro::co_cleanup(std::move(c));
  const auto lines = log.messages();
  EXPECT_EQ(lines.size(), counter->count);
  EXPECT_TRUE(contains(
      lines,
      "di: `di_async_test::MixedModule` build started `di_async_test::I<1>`"));
  EXPECT_TRUE(contains(
      lines,
      "di: `di_async_test::MixedModule` build finished `di_async_test::I<1>`"));
  EXPECT_TRUE(contains(lines, "di: `di_async_test::MixedModule` build begin"));
}

TEST(LogObserverTest, AppendsTheFailure) {
  const CapturedLog log;
  di::LogObserver observer;
  const auto error = folly::make_exception_wrapper<std::runtime_error>("boom");
  observer.onNodeBuildFailed({.key = "K", .module = "M"}, error);
  const std::vector<std::string> expected{
      "di: `M` build failed `K`: std::runtime_error: boom"};
  EXPECT_EQ(log.messages(), expected);
}
