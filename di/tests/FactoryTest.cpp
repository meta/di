/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <memory>
#include <string>
#include <thread>
#include <utility>

#include <di/Errors.h>
#include <di/tests/FactoryModules.h>
#include <folly/coro/Cleanup.h>
#include <folly/coro/Collect.h>
#include <folly/coro/CurrentExecutor.h>
#include <folly/coro/GtestHelpers.h>
#include <folly/coro/Task.h>
#include <folly/coro/safe/NowTask.h>
#include <folly/portability/GTest.h>

namespace di = facebook::di;
namespace t = di_factory_test;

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

} // namespace

CO_TEST(FactoryTest, CallsBuildFreshProductsWithRuntimeArguments) {
  di::Container<t::FactoryModule> c{di::provide(t::Log{})};
  co_await di::co_withBuilt(c, {}, [&]() -> folly::coro::movable_task<void> {
    auto& factory = c.get<t::ConnFactory>();
    auto x = factory(t::Endpoint{"x", 1});
    auto y = factory(t::Endpoint{"y", 2});
    EXPECT_NE(x.get(), y.get());
    EXPECT_EQ(x->describe(), "x:1@9");
    EXPECT_EQ(y->describe(), "y:2@9");
    co_return;
  });
}

CO_TEST(FactoryTest, ProductsReadTheFactoryDependencies) {
  di::Container<t::FactoryModule> c{di::provide(t::Log{})};
  co_await di::co_withBuilt(c, {}, [&]() -> folly::coro::movable_task<void> {
    EXPECT_EQ(c.get<t::IClient>().describe(), "a:1@9");
    co_return;
  });
}

CO_TEST(FactoryTest, TeardownWaitsForLiveProducts) {
  t::Log log;
  di::Container<t::FactoryModule> c{di::provide(log)};
  co_await c.co_build(co_await onCurrentExecutor());
  auto& factory = c.get<t::ConnFactory>();
  auto held = factory(t::Endpoint{"held", 1});
  bool tornDown = false;
  auto teardown = [&]() -> folly::coro::now_task<void> {
    co_await folly::coro::co_cleanup(std::move(c));
    tornDown = true;
  };
  auto script = [&]() -> folly::coro::now_task<void> {
    co_await settle();
    EXPECT_FALSE(tornDown);
    EXPECT_THROW(factory(t::Endpoint{"late", 2}), di::StoppedError);
    held.reset();
    co_await settle();
    EXPECT_TRUE(tornDown);
  };
  co_await folly::coro::collectAll(teardown(), script());
  EXPECT_TRUE(tornDown);
  EXPECT_EQ(log.lines->back(), "-Conn held");
}

CO_TEST(FactoryTest, ProductReleasedOnAnotherThreadEndsTeardown) {
  di::Container<t::FactoryModule> c{di::provide(t::Log{})};
  co_await c.co_build(co_await onCurrentExecutor());
  auto& factory = c.get<t::ConnFactory>();
  auto held = factory(t::Endpoint{"held", 1});
  auto release = [&]() -> folly::coro::now_task<void> {
    co_await settle();
    // Teardown is waiting for `held`: the factory already refuses calls.
    EXPECT_THROW(factory(t::Endpoint{"late", 2}), di::StoppedError);
    std::thread([&] { held.reset(); }).join();
  };
  co_await folly::coro::collectAll(
      folly::coro::co_cleanup(std::move(c)), release());
  EXPECT_EQ(held, nullptr);
}

TEST(FactoryTest, UncountedUniquePtrFactory) {
  di::Container<t::UncountedModule> c{di::provide(t::Log{})};
  c.build();
  std::unique_ptr<t::IConn> conn =
      c.get<t::UncountedConnFactory>()(t::Endpoint{"u", 3});
  EXPECT_EQ(conn->describe(), "u:3@9");
}

CO_TEST(FactoryTest, OverrideChangesTheProduct) {
  di::Container<t::HarnessModule> c{di::provide(t::Log{})};
  co_await di::co_withBuilt(c, {}, [&]() -> folly::coro::movable_task<void> {
    EXPECT_EQ(
        c.get<t::ConnFactory>()(t::Endpoint{"o", 4})->describe(), "other o");
    co_return;
  });
}

TEST(FactoryTest, HandBuiltOwnedNeedsNoFactory) {
  struct Local : t::IConn {
    std::string describe() const override {
      return "local";
    }
  };
  di::Owned<t::IConn> conn(new Local);
  EXPECT_EQ(conn->describe(), "local");
  conn.reset();
  EXPECT_EQ(conn, nullptr);
}

TEST(FactoryTest, UncountedFactoryCalledAfterTeardownThrows) {
  std::shared_ptr<t::UncountedConnFactory> factory;
  {
    di::Container<t::UncountedModule> c{di::provide(t::Log{})};
    c.build();
    factory = c.shared<t::UncountedConnFactory>();
  }
  EXPECT_THROW((*factory)(t::Endpoint{"late", 1}), di::StoppedError);
}
