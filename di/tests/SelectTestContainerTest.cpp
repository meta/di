/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <memory>
#include <stdexcept>

#include <di/testing/TestContainer.h>
#include <di/tests/SelectTestBases.h>
#include <folly/portability/GMock.h>
#include <folly/portability/GTest.h>

namespace di = facebook::di;
namespace t = di_select_tb;

using ::testing::HasSubstr;
using ::testing::Return;
using ::testing::StrEq;
using ::testing::ThrowsMessage;

TEST(SelectTestContainerTest, RealSelectRunsThePick) {
  di::testing::TestContainer<t::FooBase> c;
  c.real<t::IFoo>();
  EXPECT_EQ(c.get<t::IFoo>().name(), "FooA");
}

TEST(SelectTestContainerTest, OverrideSelectorForcesAlternative) {
  di::testing::TestContainer<t::FooBase> c;
  c.real<t::IFoo>();
  c.override<di::SelectorOf<t::IFoo>>(
      std::make_shared<di::Choice>(di::Choice{1}));
  EXPECT_EQ(c.get<t::IFoo>().name(), "FooB");
  EXPECT_EQ(c.tryGet<t::IFooADep>(), nullptr);
}

TEST(SelectTestContainerTest, MockedSelectNeedsNoSelector) {
  t::Log log;
  di::testing::TestContainer<t::FooBase> c;
  c.provide(log);
  ON_CALL(c.mock<t::IFoo>(), name()).WillByDefault(Return("mock"));
  EXPECT_EQ(c.get<t::IFoo>().name(), "mock");
  EXPECT_FALSE(log.has("pick"));
}

TEST(SelectTestContainerTest, GetOfSkippedKeyThrows) {
  di::testing::TestContainer<t::FooBase> c;
  c.real<t::IFoo>();
  c.override<di::SelectorOf<t::IFoo>>(
      std::make_shared<di::Choice>(di::Choice{1}));
  EXPECT_THAT(
      [&] { c.get<t::IFooADep>(); },
      ThrowsMessage<std::logic_error>(StrEq(
          "di: `di_select_tb::IFooADep` was skipped: alternative 1 of "
          "`di::Select` for `di_select_tb::IFoo` was chosen\n"
          "  fix:  `c.tryGet<di_select_tb::IFooADep>()`, or override "
          "`di::SelectorOf<di_select_tb::IFoo>`")));
}

TEST(SelectTestContainerTest, OutOfRangeSelectorOverrideFails) {
  di::testing::TestContainer<t::FooBase> c;
  c.real<t::IFoo>();
  c.override<di::SelectorOf<t::IFoo>>(
      std::make_shared<di::Choice>(di::Choice{5}));
  EXPECT_THAT(
      [&] { c.get<t::IFoo>(); },
      ThrowsMessage<std::exception>(
          HasSubstr("chose alternative 5, but `di_select_tb::IFoo` has 2")));
}

TEST(SelectTestContainerTest, SkippedTransientIsNotCreated) {
  di::testing::TestContainer<t::GateBase> c;
  c.override<di::SelectorOf<t::IGate>>(
      std::make_shared<di::Choice>(di::Choice{1}));
  EXPECT_FALSE(c.get<t::IGate>().open());
  EXPECT_EQ(c.tryCreate<t::IToken>(), nullptr);
  EXPECT_THAT(
      [&] { c.create<t::IToken>(); },
      ThrowsMessage<std::logic_error>(
          HasSubstr("fix:  `c.tryCreate<di_select_tb::IToken>()`")));
}

TEST(SelectTestContainerTest, ChosenTransientIsCreated) {
  di::testing::TestContainer<t::GateBase> c;
  EXPECT_TRUE(c.get<t::IGate>().open());
  EXPECT_NE(c.tryCreate<t::IToken>(), nullptr);
}
