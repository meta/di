/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <stdexcept>

#include <di/tests/ProviderModules.h>
#include <folly/portability/GTest.h>

namespace di = facebook::di;
namespace t = di_provider_test;

TEST(ProviderTest, GetReturnsTheBoundObject) {
  di::Container<t::SharedModule> c;
  c.build();
  EXPECT_EQ(&c.get<t::IUser>().store().get(), &c.get<t::IStore>());
}

TEST(ProviderTest, SharedSharesOwnership) {
  di::Container<t::SharedModule> c;
  c.build();
  EXPECT_EQ(c.get<t::IUser>().store().shared(), c.shared<t::IStore>());
}

TEST(ProviderTest, ReadableInTheConsumerConstructor) {
  di::Container<t::SharedModule> c;
  c.build();
  EXPECT_EQ(c.get<t::IUser>().idSeenAtConstruction(), 3);
}

TEST(ProviderTest, NamedProvider) {
  di::Container<t::SharedModule> c;
  c.build();
  EXPECT_EQ(c.get<t::IScheduler>().lanes(), 4);
}

TEST(ProviderTest, InlineKeyServesReferences) {
  di::Container<t::InlineModule> c;
  c.build();
  EXPECT_EQ(&c.get<t::IUser>().store().get(), &c.get<t::IStore>());
}

TEST(ProviderTest, SharedOfInlineKeyThrows) {
  di::Container<t::InlineModule> c;
  c.build();
  EXPECT_THROW(c.get<t::IUser>().store().shared(), std::logic_error);
}

TEST(ProviderTest, ModuleOverrideReachesTheProvider) {
  di::Container<t::HarnessModule> c;
  c.build();
  EXPECT_EQ(c.get<t::IUser>().store().get().id(), 5);
  EXPECT_EQ(c.get<t::IUser>().idSeenAtConstruction(), 5);
}
