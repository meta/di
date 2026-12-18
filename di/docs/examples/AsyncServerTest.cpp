/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/docs/examples/AsyncServer.h>

#include <algorithm>
#include <stdexcept>
#include <string>
#include <vector>

#include <di/ContainerImpl.h>
#include <di/Errors.h>
#include <folly/CancellationToken.h>
#include <folly/coro/Collect.h>
#include <folly/coro/GtestHelpers.h>
#include <folly/coro/WithCancellation.h>
#include <folly/coro/safe/NowTask.h>
#include <folly/portability/GTest.h>

template class facebook::di::Container<server::ServerModule>;

namespace {

namespace di = facebook::di;

std::ptrdiff_t indexOf(
    const std::vector<std::string>& lines,
    const std::string& line) {
  return std::find(lines.begin(), lines.end(), line) - lines.begin();
}

CO_TEST(AsyncServer, ServeThenTearDown) {
  server::Events events;
  // [doc:serve]
  di::Container<server::ServerModule> app{di::provide(events)};
  std::string reply = co_await di::co_withBuilt(
      app, di::BuildOptions{}, [&]() -> folly::coro::movable_task<std::string> {
        co_return app.get<server::Server>().serve();
      });
  // [/doc:serve]
  EXPECT_EQ(reply, "serving");

  const std::vector<std::string> lines = events.lines();
  // Built dependencies first.
  EXPECT_LT(
      indexOf(lines, "Database connected"), indexOf(lines, "Server ready"));
  // Torn down dependents first; the database's async cleanup runs before its
  // destructor, after everything that uses it is gone.
  EXPECT_LT(indexOf(lines, "~Server"), indexOf(lines, "~CacheRefresher"));
  EXPECT_LT(
      indexOf(lines, "~CacheRefresher"), indexOf(lines, "Database flushed"));
  EXPECT_LT(indexOf(lines, "Database flushed"), indexOf(lines, "~Database"));
}

CO_TEST(AsyncServer, BackgroundLoopStopsAtTeardown) {
  server::Events events;
  di::Container<server::ServerModule> app{di::provide(events)};
  co_await di::co_withBuilt(
      app, di::BuildOptions{}, [&]() -> folly::coro::movable_task<void> {
        co_await folly::coro::sleep(std::chrono::milliseconds(10));
      });
  const int afterTeardown = events.state->refreshes.load();
  EXPECT_GT(afterTeardown, 0);
  co_await folly::coro::sleep(std::chrono::milliseconds(5));
  EXPECT_EQ(events.state->refreshes.load(), afterTeardown);
}

CO_TEST(AsyncServer, FailingBodyStillTearsDown) {
  server::Events events;
  di::Container<server::ServerModule> app{di::provide(events)};
  auto result = co_await folly::coro::co_awaitTry(
      di::co_withBuilt(
          app, di::BuildOptions{}, [&]() -> folly::coro::movable_task<void> {
            throw std::runtime_error("serve failed");
            co_return;
          }));
  EXPECT_TRUE(result.hasException<std::runtime_error>());
  const std::vector<std::string> lines = events.lines();
  EXPECT_NE(
      indexOf(lines, "~Database"), static_cast<std::ptrdiff_t>(lines.size()));
}

CO_TEST(AsyncServer, CancelledStartupRollsBack) {
  server::Events events;
  di::Container<server::ServerModule> app{di::provide(events)};
  // [doc:cancel]
  folly::CancellationSource shutdown;
  auto [built, cancelled] = co_await folly::coro::collectAll(
      folly::coro::co_awaitTry(
          folly::coro::co_withCancellation(
              shutdown.getToken(), app.co_build())),
      [&]() -> folly::coro::now_task<void> {
        // What a SIGTERM handler does.
        shutdown.requestCancellation();
        co_return;
      }());
  // [/doc:cancel]
  const auto* error = built.tryGetExceptionObject<di::StartupError>();
  CO_ASSERT_NE(error, nullptr);
  EXPECT_EQ(error->failingKey, "");
  const std::vector<std::string> lines = events.lines();
  EXPECT_EQ(indexOf(lines, "Server ready"), std::ssize(lines));
}

} // namespace
