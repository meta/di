/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <algorithm>
#include <cstddef>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <di/Errors.h>
#include <di/tests/MoveOnlyModules.h>
#include <folly/coro/Cleanup.h>
#include <folly/coro/GtestHelpers.h>
#include <folly/coro/Task.h>
#include <folly/portability/GTest.h>

namespace t = di_move_test;
namespace di = facebook::di;

namespace {

std::size_t count(const t::Log& log, const std::string& line) {
  const auto& lines = log.state->lines;
  return static_cast<std::size_t>(std::count(lines.begin(), lines.end(), line));
}

// Every listed node was constructed exactly once, and destroyed exactly once
// if `destroyed`.
void expectExactlyOnce(
    const t::Log& log,
    const std::vector<int>& nodes,
    bool destroyed) {
  for (const int k : nodes) {
    EXPECT_EQ(count(log, "+" + std::to_string(k)), 1u) << k;
    EXPECT_EQ(count(log, "-" + std::to_string(k)), destroyed ? 1u : 0u) << k;
  }
}

const std::vector<int> kSharedLogging{0, 1, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
const std::vector<int> kInlineLogging{0, 1, 3, 4};

} // namespace

CO_TEST(MoveOnlyTest, EveryRecipeBuildsSharedImpls) {
  t::Log log;
  {
    di::Container<t::SharedModule> c{di::provide(log)};
    co_await c.co_build();
    expectExactlyOnce(log, kSharedLogging, /*destroyed=*/false);
    EXPECT_EQ(c.get<t::Aggregate<2>>().log.state, log.state);
    EXPECT_EQ(c.get<t::BaseFieldAggregate<13>>().log.state, log.state);
    co_await folly::coro::co_cleanup(std::move(c));
  }
  expectExactlyOnce(log, kSharedLogging, /*destroyed=*/true);
  EXPECT_EQ(count(log, "c9"), 1u);
}

TEST(MoveOnlyTest, EveryInlineRecipeBuildsInPlace) {
  t::Log log;
  {
    di::Container<t::InlineModule> c{di::provide(log)};
    c.build();
    expectExactlyOnce(log, kInlineLogging, /*destroyed=*/false);
    EXPECT_EQ(c.get<t::Aggregate<2>>().log.state, log.state);
    EXPECT_EQ(c.get<t::BaseFieldAggregate<5>>().log.state, log.state);
  }
  expectExactlyOnce(log, kInlineLogging, /*destroyed=*/true);
}

TEST(MoveOnlyTest, InlineRollbackDestroysBuiltNodes) {
  for (const int failAt : kInlineLogging) {
    t::Log log;
    log.state->failAt = failAt;
    {
      di::Container<t::InlineModule> c{di::provide(log)};
      EXPECT_THROW(c.build(), std::runtime_error) << failAt;
    }
    EXPECT_EQ(count(log, "+" + std::to_string(failAt)), 0u);
    for (const int k : kInlineLogging) {
      const std::string n = std::to_string(k);
      EXPECT_EQ(count(log, "-" + n), count(log, "+" + n))
          << failAt << ": " << k;
    }
  }
}

TEST(MoveOnlyTest, BuildRetriesAfterFailure) {
  t::Log log;
  log.state->failAt = 3;
  {
    di::Container<t::InlineModule> c{di::provide(log)};
    EXPECT_THROW(c.build(), std::runtime_error);
    log.state->failAt = -1;
    log.state->lines.clear();
    c.build();
    expectExactlyOnce(log, kInlineLogging, /*destroyed=*/false);
  }
  expectExactlyOnce(log, kInlineLogging, /*destroyed=*/true);
}

TEST(MoveOnlyTest, SecondBuildThrows) {
  t::Log log;
  di::Container<t::InlineModule> c{di::provide(log)};
  c.build();
  EXPECT_THROW(c.build(), std::logic_error);
  expectExactlyOnce(log, kInlineLogging, /*destroyed=*/false);
}

TEST(MoveOnlyTest, MoveOnlyInstances) {
  di::Container<t::SecretModule> c{
      di::provide(t::Secret{std::make_unique<int>(2)}),
      di::provide(t::NamedSecret{t::Secret{std::make_unique<int>(40)}})};
  c.build();
  EXPECT_EQ(c.get<t::ISecrets>().sum(), 42);
  EXPECT_EQ(*c.get<t::NamedSecret>().value, 40);
}

TEST(MoveOnlyTest, ConstructorReleasesInstancesIfALaterOneThrows) {
  t::Log log;
  // ThrowsOnMove survives the move into di::provide and throws on the one
  // into its slot, after Tracked is stored.
  EXPECT_THROW(
      di::Container<t::TwoInstancesModule>(
          di::provide(t::Tracked{log}), di::provide(t::ThrowsOnMove{1})),
      std::runtime_error);
  EXPECT_EQ(count(log, "-tracked"), 1u);
}

CO_TEST(MoveOnlyTest, SharedRollbackAtEveryNode) {
  for (const int failAt : kSharedLogging) {
    t::Log log;
    log.state->failAt = failAt;
    {
      di::Container<t::SharedModule> c{di::provide(log)};
      auto result = co_await folly::coro::co_awaitTry(c.co_build());
      EXPECT_TRUE(result.hasException<di::StartupError>()) << failAt;
    }
    EXPECT_EQ(count(log, "+" + std::to_string(failAt)), 0u) << failAt;
    for (const int k : kSharedLogging) {
      const std::string n = std::to_string(k);
      EXPECT_EQ(count(log, "-" + n), count(log, "+" + n))
          << failAt << ": " << k;
    }
  }
}

CO_TEST(MoveOnlyTest, InlineNodesBuildThroughTheScheduler) {
  t::Log log;
  {
    di::Container<t::InlineAsyncModule> c{di::provide(log)};
    co_await c.co_build();
    expectExactlyOnce(log, kInlineLogging, /*destroyed=*/false);
  }
  expectExactlyOnce(log, kInlineLogging, /*destroyed=*/true);
}

TEST(MoveOnlyTest, NamedSharedPtrByConstReference) {
  t::Log log;
  di::Container<t::NamedSharedModule> c{di::provide(log)};
  c.build();
  const auto pinned = c.shared<di::Named<t::I<20>, "pinned">>();
  EXPECT_EQ(c.get<t::INamedUser>().held(), pinned);
}
