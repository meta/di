/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <algorithm>
#include <string>
#include <vector>

#include <di/tests/TransientModules.h>
#include <folly/portability/GTest.h>

namespace di = facebook::di;
namespace t = di_transient_test;

TEST(TransientTest, EachRequestGetsAFreshObject) {
  di::Container<t::TokenModule> c{di::provide(t::Log{})};
  c.build();
  EXPECT_NE(c.get<t::IUser>().serial(), c.get<t::IAuditor>().serial());
  auto first = c.create<t::IToken>();
  auto second = c.create<t::IToken>();
  EXPECT_NE(first.get(), second.get());
  EXPECT_NE(first->serial(), second->serial());
}

TEST(TransientTest, SharedPtrRequestGetsAFreshObject) {
  di::Container<t::TokenModule> c{di::provide(t::Log{})};
  c.build();
  const int shared = c.get<t::ISharedUser>().serial();
  EXPECT_NE(shared, c.get<t::IUser>().serial());
  EXPECT_NE(shared, c.get<t::IAuditor>().serial());
}

TEST(TransientTest, NotNullUniqueRequest) {
  di::Container<t::TokenModule> c{di::provide(t::Log{})};
  c.build();
  EXPECT_GT(c.get<t::INotNullUser>().serial(), 0);
}

TEST(TransientTest, ProductDependenciesOutliveConsumers) {
  t::Log log;
  {
    di::Container<t::TokenModule> c{di::provide(log)};
    c.build();
  }
  const std::vector<std::string>& lines = *log.lines;
  // The user's own token dies with it, after its destructor body; every token
  // dies before the store the tokens were made from.
  const auto user = std::find(lines.begin(), lines.end(), "-User");
  ASSERT_NE(user, lines.end());
  ASSERT_NE(user + 1, lines.end());
  EXPECT_EQ(*(user + 1), "-Token");
  const auto store = std::find(lines.begin(), lines.end(), "-Store");
  EXPECT_EQ(std::find(store, lines.end(), "-Token"), lines.end());
}

TEST(TransientTest, OverrideChangesTheRecipe) {
  di::Container<t::HarnessModule> c{di::provide(t::Log{})};
  c.build();
  EXPECT_GT(c.create<t::IToken>()->serial(), 100);
  EXPECT_GT(c.get<t::IUser>().serial(), 100);
}

TEST(TransientTest, LazyCreate) {
  di::LazyContainer<t::TokenModule> c{di::provide(t::Log{})};
  auto first = c.create<t::IToken>();
  auto second = c.create<t::IToken>();
  EXPECT_NE(first->serial(), second->serial());
}

TEST(TransientTest, ValueRequestGetsAFreshCopy) {
  di::Container<t::TokenModule> c{di::provide(t::Log{})};
  c.build();
  const auto& user = c.get<t::IValueUser>();
  EXPECT_NE(user.first(), user.second());
}
