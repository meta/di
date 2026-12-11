/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <algorithm>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>

#include <di/Errors.h>
#include <di/tests/LazyModules.h>
#include <folly/portability/GMock.h>
#include <folly/portability/GTest.h>

namespace t = di_lazy_test;
namespace di = facebook::di;

static_assert(!std::is_move_constructible_v<di::LazyContainer<t::LazySync>>);
static_assert(!std::is_move_assignable_v<di::LazyContainer<t::LazySync>>);

namespace {

std::size_t count(const std::vector<std::string>& log, const std::string& e) {
  return static_cast<std::size_t>(std::count(log.begin(), log.end(), e));
}

} // namespace

// A test base sees every key, root or not, in both shapes.
TEST(LazyContainerTest, ForTestingExposesBothShapes) {
  t::Probe probe;
  di::LazyContainer<t::LazyRootedForTesting> c{di::provide(probe)};
  const auto shared = c.shared<t::I<0>>();
  ASSERT_NE(shared, nullptr);
  EXPECT_EQ(shared.get(), &c.get<t::I<0>>());
}

TEST(LazyContainerTest, BuildsOnlyTheClosure) {
  t::Probe probe;
  di::LazyContainer<t::LazySync> c{di::provide(probe)};
  c.get<t::I<2>>();
  const std::vector<std::string> expected{"+0", "+1", "+2"};
  EXPECT_EQ(probe.log(), expected);
}

TEST(LazyContainerTest, EachNodeIsBuiltOnce) {
  t::Probe probe;
  di::LazyContainer<t::LazySync> c{di::provide(probe)};
  auto& first = c.get<t::I<2>>();
  auto& second = c.get<t::I<2>>();
  c.get<t::I<1>>();
  EXPECT_EQ(&first, &second);
  EXPECT_EQ(probe.attempts(1), 1);
  EXPECT_EQ(count(probe.log(), "+1"), 1u);
}

TEST(LazyContainerTest, AsyncClosureIsARuntimeError) {
  t::Probe probe;
  di::LazyContainer<t::LazyMixed> c{di::provide(probe)};
  try {
    c.get<t::I<1>>();
    ADD_FAILURE() << "get<I<1>>() built an async node";
  } catch (const std::logic_error& e) {
    EXPECT_THAT(
        e.what(),
        testing::HasSubstr("`di_lazy_test::I<1>` is built by a di::CoFn"));
    EXPECT_THAT(e.what(), testing::HasSubstr("use co_get"));
  }
  c.get<t::I<2>>();
  const std::vector<std::string> expected{"+0", "+2"};
  EXPECT_EQ(probe.log(), expected);
}

TEST(LazyContainerTest, FailedNodeIsPoisoned) {
  t::Probe probe;
  probe.state->failAt = 1;
  di::LazyContainer<t::LazySync> c{di::provide(probe)};
  for (int i = 0; i < 2; ++i) {
    try {
      c.get<t::I<1>>();
      ADD_FAILURE() << "get<I<1>>() succeeded";
    } catch (const di::StartupError& e) {
      EXPECT_EQ(e.failingKey, "di_lazy_test::I<1>");
      const auto* injected = e.primary.get_exception<t::Injected>();
      ASSERT_NE(injected, nullptr);
      EXPECT_EQ(injected->node, 1);
    }
  }
  EXPECT_EQ(probe.attempts(1), 1);
}

TEST(LazyContainerTest, DependentIsNotPoisoned) {
  t::Probe probe;
  probe.state->failAt = 1;
  di::LazyContainer<t::LazySync> c{di::provide(probe)};
  for (int i = 0; i < 2; ++i) {
    try {
      c.get<t::I<2>>();
      ADD_FAILURE() << "get<I<2>>() succeeded";
    } catch (const di::StartupError& e) {
      EXPECT_EQ(e.failingKey, "di_lazy_test::I<1>");
    }
  }
  const auto log = probe.log();
  EXPECT_EQ(count(log, "+0"), 1u);
  EXPECT_EQ(count(log, "+2"), 0u);
  EXPECT_EQ(probe.attempts(2), 0);
}

TEST(LazyContainerTest, DestructorTearsDownInReverse) {
  t::Probe probe;
  {
    di::LazyContainer<t::LazySync> c{di::provide(probe)};
    c.get<t::I<2>>();
  }
  const std::vector<std::string> expected{"+0", "+1", "+2", "-2", "-1", "-0"};
  EXPECT_EQ(probe.log(), expected);
}

TEST(LazyContainerTest, ConcurrentGetsBuildOnce) {
  t::Probe probe;
  di::LazyContainer<t::LazySync> c{di::provide(probe)};
  std::vector<std::thread> threads;
  for (int i = 0; i < 16; ++i) {
    threads.emplace_back([&] { c.get<t::I<2>>(); });
  }
  for (auto& thread : threads) {
    thread.join();
  }
  const auto log = probe.log();
  for (const std::string node : {"+0", "+1", "+2"}) {
    EXPECT_EQ(count(log, node), 1u) << node;
  }
  EXPECT_EQ(probe.state->maxActive.load(), 1);
}
