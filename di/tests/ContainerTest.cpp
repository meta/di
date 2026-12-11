/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <stdexcept>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

#include <di/tests/TestModules.h>
#include <folly/portability/GTest.h>

namespace t = di_container_test;
namespace di = facebook::di;

static_assert(!std::is_move_constructible_v<di::Container<t::ChainModule>>);
static_assert(!std::is_move_assignable_v<di::Container<t::ChainModule>>);
static_assert(
    !std::is_move_constructible_v<di::detail::Storage<t::ChainModule>>);
static_assert(!std::is_move_assignable_v<di::detail::Storage<t::ChainModule>>);

using Lines = std::vector<std::string>;

TEST(ContainerTest, BuildsInTopologicalOrder) {
  t::Log log;
  di::Container<t::ChainModule> c{di::provide(log)};
  c.build();
  EXPECT_EQ(*log.lines, (Lines{"+0", "+1", "+2", "+3", "+4"}));
}

TEST(ContainerTest, DestroysInReverseOrder) {
  t::Log log;
  {
    di::Container<t::ChainModule> c{di::provide(log)};
    c.build();
  }
  EXPECT_EQ(
      *log.lines,
      (Lines{"+0", "+1", "+2", "+3", "+4", "-4", "-3", "-2", "-1", "-0"}));
}

TEST(ContainerTest, BuildRollsBackOnThrow) {
  t::Log log;
  log.throwAt = 2;
  {
    di::Container<t::ChainModule> c{di::provide(log)};
    EXPECT_THROW(c.build(), std::runtime_error);
    EXPECT_EQ(*log.lines, (Lines{"+0", "+1", "-1", "-0"}));
  }
  EXPECT_EQ(*log.lines, (Lines{"+0", "+1", "-1", "-0"}));
}

TEST(ContainerTest, GetReturnsSameInstance) {
  t::Log log;
  di::Container<t::ChainModule> c{di::provide(log)};
  c.build();
  EXPECT_EQ(&c.get<t::I<4>>(), &c.get<t::I<4>>());
  EXPECT_EQ(&c.get<t::I<4>>(), c.shared<t::I<4>>().get());
  EXPECT_EQ(c.get<t::I<4>>().id(), 4);
}

TEST(ContainerTest, ContainersAreIndependent) {
  t::Log first;
  t::Log second;
  di::Container<t::ChainModule> a{di::provide(first)};
  di::Container<t::ChainModule> b{di::provide(second)};
  a.build();
  b.build();
  EXPECT_NE(&a.get<t::I<4>>(), &b.get<t::I<4>>());
  EXPECT_EQ(first.lines->size(), 5u);
  EXPECT_EQ(second.lines->size(), 5u);
}

TEST(ContainerTest, ParallelContainers) {
  std::vector<t::Log> logs(16);
  std::vector<std::thread> threads;
  for (auto& log : logs) {
    threads.emplace_back([&log] {
      di::Container<t::ChainModule> c{di::provide(log)};
      c.build();
      log.add(std::to_string(c.get<t::I<4>>().id()));
    });
  }
  for (auto& thread : threads) {
    thread.join();
  }
  for (const auto& log : logs) {
    EXPECT_EQ(log.lines->size(), 11u);
  }
}

TEST(ContainerTest, GetBeforeBuildThrows) {
  t::Log log;
  di::Container<t::ChainModule> c{di::provide(log)};
  EXPECT_THROW(c.get<t::I<4>>(), std::logic_error);
}

TEST(ContainerTest, InstancesProvided) {
  di::Container<t::ConfigModule> c{di::provide(t::Config{42})};
  c.build();
  EXPECT_EQ(c.get<t::IUsesConfig>().value(), 42);
}

TEST(ContainerTest, RootsBuildOnlyReachable) {
  t::Log log;
  di::Container<t::PartialModule> c{di::provide(log)};
  c.build();
  EXPECT_EQ(*log.lines, (Lines{"+0"}));
}

template <int... K>
void expectFieldsBound(
    di::Container<t::Deps57Module>& c,
    std::integer_sequence<int, K...>) {
  const auto& root = dynamic_cast<const t::Root57&>(c.get<t::IRoot57>());
  const void* bound[] = {static_cast<const void*>(&c.get<t::J<K>>())...};
  for (int k = 0; k < 57; ++k) {
    EXPECT_EQ(root.addrs[k], bound[k]) << "field " << k;
  }
}

TEST(ContainerTest, Deps57FieldsReceiveBoundObjects) {
  di::Container<t::Deps57Module> c;
  c.build();
  expectFieldsBound(c, std::make_integer_sequence<int, 57>{});
}

TEST(ContainerTest, InlineStorage) {
  t::Log log;
  di::Container<t::InlineModule> c{di::provide(log)};
  c.build();
  EXPECT_EQ(c.get<t::IConsumer>().seen(), &c.get<t::I<0>>());
}

TEST(ContainerTest, FnNullThrows) {
  t::Log log;
  di::Container<t::NullFnModule> c{di::provide(log)};
  EXPECT_THROW(c.build(), std::invalid_argument);
}

TEST(ContainerTest, CommonParameterSpellingsReceiveTheBoundObject) {
  t::Log log;
  di::Container<t::SpellingsModule> c{di::provide(log)};
  c.build();
  const auto& spellings =
      dynamic_cast<const t::Spellings&>(c.get<t::ISpellings>());
  const t::I<0>* bound = &c.get<t::I<0>>();
  for (const t::I<0>* seen : spellings.seen) {
    EXPECT_EQ(seen, bound);
  }
}

TEST(ContainerTest, KeepAliveRequestHoldsTheBoundExecutor) {
  di::Container<t::KeepAliveModule> c;
  c.build();
  EXPECT_EQ(c.get<t::UsesExecutor>().executor.get(), &c.get<folly::Executor>());
}

TEST(ContainerTest, NamedInstance) {
  di::Container<t::NamedInstanceModule> c{di::provide(t::Port{t::Config{80}})};
  c.build();
  EXPECT_EQ(c.get<t::IUsesConfig>().value(), 80);
  t::Config& port = c.get<t::Port>();
  EXPECT_EQ(port.value, 80);
  EXPECT_EQ(c.shared<t::Port>().get(), &port);
}
