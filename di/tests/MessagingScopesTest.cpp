/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <stdexcept>

#include <di/Errors.h>
#include <di/Scope.h>
#include <di/tests/MessagingScopes.h>
#include <folly/coro/Cleanup.h>
#include <folly/coro/GtestHelpers.h>
#include <folly/coro/Task.h>
#include <folly/portability/GTest.h>

namespace di = facebook::di;
namespace t = di_messaging_test;

CO_TEST(MessagingScopesTest, RequestSeesItsAccountAndTheBinary) {
  di::Container<t::Service> c{di::provide(t::Log{})};
  co_await c.co_build();
  auto& registry = c.get<t::AccountRegistry>();
  co_await registry.add(t::AccountId{1});
  co_await registry.add(t::AccountId{2});
  {
    auto request = registry.at(2).get<t::RequestFactory>().enter(t::Request{5});
    EXPECT_EQ(request.get<t::SendHandler>().account(), 2);
    EXPECT_EQ(&request.get<t::SendHandler>().store(), &c.get<t::IStore>());
  }
  EXPECT_EQ(
      registry.at(1).get<t::AccountState>().send(t::RequestContext{7}),
      "account 1 request 7");
  co_await folly::coro::co_cleanup(std::move(c));
}

CO_TEST(MessagingScopesTest, RemovingAnAccountTearsItDown) {
  t::Log log;
  di::Container<t::Service> c{di::provide(log)};
  co_await c.co_build();
  auto& registry = c.get<t::AccountRegistry>();
  co_await registry.add(t::AccountId{1});
  co_await registry.add(t::AccountId{2});
  co_await registry.remove(1);
  auto again = co_await folly::coro::co_awaitTry(registry.remove(1));
  EXPECT_TRUE(again.hasException<std::out_of_range>());
  EXPECT_TRUE(log.has("cleanup Session 1"));
  EXPECT_TRUE(log.has("-Session 1"));
  EXPECT_FALSE(log.has("-Session 2"));
  EXPECT_EQ(registry.at(2).get<t::IAccountSession>().account(), 2);
  co_await folly::coro::co_cleanup(std::move(c));
}

CO_TEST(MessagingScopesTest, TeardownOrderAcrossThreeLevels) {
  t::Log log;
  di::Container<t::Service> c{di::provide(log)};
  co_await c.co_build();
  auto& registry = c.get<t::AccountRegistry>();
  co_await registry.add(t::AccountId{1});
  registry.at(1).get<t::AccountState>().startRequest(t::Request{9});
  co_await folly::coro::co_cleanup(std::move(c));
  // Request objects, then the account's, then the binary's.
  EXPECT_LT(log.at("-SendHandler 9"), log.at("-RequestLogger 9"));
  EXPECT_LT(log.at("-RequestLogger 9"), log.at("cleanup Session 1"));
  EXPECT_LT(log.at("cleanup Session 1"), log.at("-Session 1"));
  EXPECT_LT(log.at("-Session 1"), log.at("-Store"));
  EXPECT_TRUE(log.has("-Store"));
}

CO_TEST(MessagingScopesTest, AccountSetupFailureRollsBack) {
  di::Container<t::Service> c{di::provide(t::Log{})};
  co_await c.co_build();
  auto& registry = c.get<t::AccountRegistry>();
  auto failed =
      co_await folly::coro::co_awaitTry(registry.add(t::AccountId{13}));
  EXPECT_TRUE(failed.hasException<di::StartupError>());
  EXPECT_FALSE(registry.contains(13));
  co_await registry.add(t::AccountId{2});
  EXPECT_EQ(registry.at(2).get<t::IAccountSession>().account(), 2);
  co_await folly::coro::co_cleanup(std::move(c));
}
