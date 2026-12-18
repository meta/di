/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <algorithm>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include <di/Errors.h>
#include <di/Observer.h>
#include <di/Scope.h>
#include <di/tests/AsyncScopeModules.h>
#include <folly/coro/Baton.h>
#include <folly/coro/BlockingWait.h>
#include <folly/coro/Cleanup.h>
#include <folly/coro/Collect.h>
#include <folly/coro/CurrentExecutor.h>
#include <folly/coro/GtestHelpers.h>
#include <folly/coro/Task.h>
#include <folly/coro/safe/NowTask.h>
#include <folly/portability/GTest.h>

namespace di = facebook::di;
namespace t = di_async_scope_test;

namespace {

constexpr int kSettleRounds = 50;

folly::coro::now_task<void> settle() {
  for (int i = 0; i < kSettleRounds; ++i) {
    co_await folly::coro::co_reschedule_on_current_executor;
  }
}

// Builds on the test's own executor, so settle() drives the container.
folly::coro::now_task<di::BuildOptions> onCurrentExecutor() {
  co_return di::BuildOptions{
      .executor =
          folly::getKeepAliveToken(co_await folly::coro::co_current_executor)};
}

class GraphEventRecorder final : public di::Observer {
 public:
  std::vector<std::string> events;

  void onBuildBegin(const di::GraphEvent& e) noexcept override {
    events.push_back("build " + std::string(e.module));
  }
  void onBuildEnd(
      const di::GraphEvent&,
      const folly::exception_wrapper*) noexcept override {}
  void onTeardownBegin(const di::GraphEvent&) noexcept override {}
  void onTeardownEnd(
      const di::GraphEvent& e,
      const folly::exception_wrapper*) noexcept override {
    events.push_back("teardown " + std::string(e.module));
  }
  void onNodeBuildStarted(const di::NodeEvent&) noexcept override {}
  void onNodeBuildFinished(const di::NodeEvent&) noexcept override {}
  void onNodeBuildFailed(
      const di::NodeEvent&,
      const folly::exception_wrapper&) noexcept override {}
  void onDrainStarted(const di::NodeEvent&) noexcept override {}
  void onBackgroundDrained(const di::NodeEvent&) noexcept override {}
  void onCleanupStarted(const di::NodeEvent&) noexcept override {}
  void onCleanupFinished(const di::NodeEvent&) noexcept override {}
  void onDestroyStarted(const di::NodeEvent&) noexcept override {}
  void onDestroyed(const di::NodeEvent&) noexcept override {}
};

} // namespace

CO_TEST(AsyncScopeTest, OwnedHandleOutlivesTheEnteringCoroutine) {
  t::Log log;
  di::Container<t::App> c{di::provide(log)};
  co_await c.co_build();
  auto& factory = c.get<t::RequestFactory>();
  std::optional<di::AsyncEntered<t::AsyncRequestScope>> registry;
  co_await [&]() -> folly::coro::now_task<void> {
    registry.emplace(co_await factory.co_enter(t::Request{7}));
  }();
  EXPECT_EQ(registry->get<t::ILoaded>().requestId(), 7);
  co_await folly::coro::co_cleanup(std::move(*registry));
  EXPECT_TRUE(log.has("cleanup Flushed"));
  EXPECT_TRUE(log.has("-Flushed"));
  co_await folly::coro::co_cleanup(std::move(c));
}

TEST(AsyncScopeDeathTest, DroppedWithoutTeardown) {
  EXPECT_DEATH(
      folly::coro::blockingWait([]() -> folly::coro::now_task<void> {
        di::Container<t::App> c{di::provide(t::Log{})};
        co_await c.co_build();
        auto scope =
            co_await c.get<t::RequestFactory>().co_enter(t::Request{1});
      }()),
      "di: `di_async_scope_test::AsyncRequestScope` was destroyed without "
      "awaiting its teardown");
}

CO_TEST(AsyncScopeTest, CoFnScopedNodeIsAwaited) {
  di::Container<t::App> c{di::provide(t::Log{})};
  co_await c.co_build();
  const int id = co_await c.get<t::RequestFactory>().co_withScope(
      t::Request{3},
      [](di::AsyncEntered<t::AsyncRequestScope>& s)
          -> folly::coro::movable_task<int> {
        co_return s.get<t::ILoaded>().requestId();
      });
  EXPECT_EQ(id, 3);
  co_await folly::coro::co_cleanup(std::move(c));
}

CO_TEST(AsyncScopeTest, TeardownAwaitsScopedCoCleanup) {
  t::Log log;
  di::Container<t::App> c{di::provide(log)};
  co_await c.co_build();
  co_await c.get<t::RequestFactory>().co_withScope(
      t::Request{1},
      [&](di::AsyncEntered<t::AsyncRequestScope>&)
          -> folly::coro::movable_task<void> {
        EXPECT_FALSE(log.has("cleanup Flushed"));
        co_return;
      });
  EXPECT_TRUE(log.has("cleanup Flushed"));
  co_await folly::coro::co_cleanup(std::move(c));
}

CO_TEST(AsyncScopeTest, BodyFailureTearsDownThenRethrows) {
  t::Log log;
  di::Container<t::App> c{di::provide(log)};
  co_await c.co_build();
  auto result =
      co_await folly::coro::co_awaitTry(c.get<t::RequestFactory>().co_withScope(
          t::Request{1},
          [](di::AsyncEntered<t::AsyncRequestScope>&)
              -> folly::coro::movable_task<void> {
            throw std::runtime_error("boom");
            co_return;
          }));
  CO_ASSERT_TRUE(result.hasException());
  EXPECT_EQ(
      result.exception().what().toStdString(), "std::runtime_error: boom");
  EXPECT_TRUE(log.has("-Flushed"));
  co_await folly::coro::co_cleanup(std::move(c));
}

CO_TEST(AsyncScopeTest, BuildFailureRollsBackWithStartupError) {
  di::Container<t::App> c{di::provide(t::Log{})};
  co_await c.co_build();
  auto& factory = c.get<t::RequestFactory>();
  auto failed =
      co_await folly::coro::co_awaitTry(factory.co_enter(t::Request{-1}));
  CO_ASSERT_TRUE(failed.hasException());
  EXPECT_TRUE(failed.exception().is_compatible_with<di::StartupError>());
  const int id = co_await factory.co_withScope(
      t::Request{2},
      [](di::AsyncEntered<t::AsyncRequestScope>& s)
          -> folly::coro::movable_task<int> {
        co_return s.get<t::ILoaded>().requestId();
      });
  EXPECT_EQ(id, 2);
  co_await folly::coro::co_cleanup(std::move(c));
}

CO_TEST(AsyncScopeTest, ContainerTeardownWaitsForLiveScopes) {
  di::Container<t::App> c{di::provide(t::Log{})};
  co_await c.co_build(co_await onCurrentExecutor());
  auto& factory = c.get<t::RequestFactory>();
  folly::coro::Baton release;
  bool tornDown = false;
  auto scope = [&]() -> folly::coro::now_task<void> {
    co_await factory.co_withScope(
        t::Request{1},
        [&](di::AsyncEntered<t::AsyncRequestScope>&)
            -> folly::coro::movable_task<void> { co_await release; });
  };
  auto teardown = [&]() -> folly::coro::now_task<void> {
    co_await settle();
    co_await folly::coro::co_cleanup(std::move(c));
    tornDown = true;
  };
  auto script = [&]() -> folly::coro::now_task<void> {
    co_await settle();
    co_await settle();
    EXPECT_FALSE(tornDown);
    auto late =
        co_await folly::coro::co_awaitTry(factory.co_enter(t::Request{2}));
    EXPECT_TRUE(late.hasException<di::StoppedError>());
    release.post();
  };
  co_await folly::coro::collectAll(scope(), teardown(), script());
  EXPECT_TRUE(tornDown);
}

CO_TEST(AsyncScopeTest, ObserverSeesScopeBuildAndTeardown) {
  auto recorder = std::make_shared<GraphEventRecorder>();
  di::Container<t::App> c{di::provide(t::Log{})};
  co_await c.co_build({.observer = recorder});
  co_await c.get<t::RequestFactory>().co_withScope(
      t::Request{1},
      [](di::AsyncEntered<t::AsyncRequestScope>&)
          -> folly::coro::movable_task<void> { co_return; });
  const auto& events = recorder->events;
  EXPECT_NE(
      std::find(
          events.begin(),
          events.end(),
          "build di_async_scope_test::AsyncRequestScope"),
      events.end());
  EXPECT_NE(
      std::find(
          events.begin(),
          events.end(),
          "teardown di_async_scope_test::AsyncRequestScope"),
      events.end());
  co_await folly::coro::co_cleanup(std::move(c));
}
