/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <memory>
#include <stdexcept>

#include <di/tests/DynamicTestBases.h>
#include <folly/portability/GTest.h>

namespace di = facebook::di;
namespace t = di_dyn_test;

using Container = di::testing::TestContainer<t::DynamicBase>;

TEST(TestContainerDynamicTest, AbsentStaysAbsentByDefault) {
  Container c;
  EXPECT_EQ(c.get<t::IUser>().now(), -1);
}

TEST(TestContainerDynamicTest, OverrideSuppliesAnAbsentKey) {
  Container c;
  c.override<t::IClock>(std::make_shared<t::Clock>());
  EXPECT_EQ(c.get<t::IUser>().now(), 7);
}

TEST(TestContainerDynamicTest, TransientStaysRealByDefault) {
  Container c;
  const auto& holder = c.get<t::IHolder>();
  EXPECT_LT(holder.first(), 100);
  EXPECT_LT(holder.second(), 100);
  EXPECT_NE(holder.first(), holder.second());
}

TEST(TestContainerDynamicTest, TransientFakeIsFreshPerRequest) {
  Container c;
  c.overrideType<
      t::IToken,
      t::FakeToken,
      di::Ctor<t::Counter&>,
      di::Transient>();
  const auto& holder = c.get<t::IHolder>();
  EXPECT_GT(holder.first(), 100);
  EXPECT_GT(holder.second(), 100);
  EXPECT_NE(holder.first(), holder.second());
  auto made = c.create<t::IToken>();
  EXPECT_GT(made->serial(), 100);
  EXPECT_NE(made->serial(), holder.first());
  EXPECT_NE(made->serial(), holder.second());
}

TEST(TestContainerDynamicTest, FactoryFakeProduct) {
  Container c;
  c.overrideType<t::ConnFactory, t::FakeConn>();
  auto& factory = c.get<t::ConnFactory>();
  EXPECT_EQ(factory(t::Endpoint{"x"})->describe(), "fake x #1");
  EXPECT_EQ(factory(t::Endpoint{"y"})->describe(), "fake y #2");
}

TEST(TestContainerDynamicTest, FactoryStaysRealByDefault) {
  Container c;
  EXPECT_EQ(c.get<t::ConnFactory>()(t::Endpoint{"x"})->describe(), "real x");
}

TEST(TestContainerDynamicTest, OverrideReachesProviderAndOptional) {
  Container c;
  auto store = std::make_shared<t::FakeStore>();
  c.override<t::IStore>(store);
  const auto& reader = c.get<t::IReader>();
  EXPECT_EQ(reader.viaRef(), store.get());
  EXPECT_EQ(reader.viaProvider(), store.get());
  EXPECT_EQ(reader.viaOptional(), store.get());
}

TEST(TestContainerDynamicTest, NamedKeyOverride) {
  Container c;
  c.override<t::IoExec>(std::make_shared<t::FakeExec>());
  EXPECT_EQ(c.get<t::IScheduler>().lanes(), 1);
}

TEST(TestContainerDynamicTest, GetOfAnAbsentKeyThrows) {
  Container c;
  EXPECT_THROW(c.get<t::IClock>(), std::logic_error);
}

TEST(TestContainerDynamicTest, GetOfAnOverriddenAbsentKey) {
  Container c;
  auto clock = std::make_shared<t::Clock>();
  c.override<t::IClock>(clock);
  EXPECT_EQ(&c.get<t::IClock>(), clock.get());
}
