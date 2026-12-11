/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <stdexcept>
#include <string>

#include <di/Errors.h>
#include <di/tests/SelectModules.h>
#include <folly/coro/Cleanup.h>
#include <folly/coro/GtestHelpers.h>
#include <folly/portability/GMock.h>
#include <folly/portability/GTest.h>

namespace di = facebook::di;
namespace t = di_select_test;

using ::testing::HasSubstr;

namespace {

di::Container<t::App>* makeApp(
    std::unique_ptr<di::Container<t::App>>& holder,
    const t::Log& log,
    t::Flags flags) {
  holder = std::make_unique<di::Container<t::App>>(
      di::provide(log), di::provide(flags));
  return holder.get();
}

} // namespace

TEST(SelectTest, BoolPickChoosesFirstWhenTrue) {
  std::unique_ptr<di::Container<t::App>> c;
  makeApp(c, t::Log{}, t::Flags{.fast = true})->build();
  EXPECT_EQ(c->get<t::IFoo>().name(), "FooA");
}

TEST(SelectTest, BoolPickChoosesSecondWhenFalse) {
  std::unique_ptr<di::Container<t::App>> c;
  makeApp(c, t::Log{}, t::Flags{.fast = false})->build();
  EXPECT_EQ(c->get<t::IFoo>().name(), "FooB");
}

TEST(SelectTest, IndexPickChoosesThatAlternative) {
  std::unique_ptr<di::Container<t::App>> c;
  makeApp(c, t::Log{}, t::Flags{.mode = 1})->build();
  EXPECT_EQ(c->get<t::IMode>().name(), "ModeB");
}

TEST(SelectTest, AltWrapperGivesAnExplicitRecipe) {
  std::unique_ptr<di::Container<t::App>> c;
  makeApp(c, t::Log{}, t::Flags{.mode = 2})->build();
  EXPECT_EQ(c->get<t::IMode>().name(), "ModeC");
}

TEST(SelectTest, SelectorKeyIsReadable) {
  std::unique_ptr<di::Container<t::App>> c;
  makeApp(c, t::Log{}, t::Flags{.fast = false})->build();
  EXPECT_EQ(c->get<di::SelectorOf<t::IFoo>>().index, 1u);
}

TEST(SelectTest, OutOfRangeChoiceRollsBack) {
  t::Log log;
  std::unique_ptr<di::Container<t::App>> c;
  makeApp(c, log, t::Flags{.mode = 7});
  try {
    c->build();
    FAIL() << "build succeeded";
  } catch (const std::out_of_range& e) {
    EXPECT_THAT(
        e.what(),
        HasSubstr(
            "di: the selector of `di_select_test::IMode` chose "
            "alternative 7, but `di_select_test::IMode` has 3"));
  }
  EXPECT_TRUE(log.has("-Store"));
}

TEST(SelectTest, ThrowingPickRollsBack) {
  t::Log log;
  di::Container<t::ThrowingApp> c{di::provide(log)};
  EXPECT_THROW(c.build(), std::runtime_error);
  EXPECT_TRUE(log.has("-Store"));
}

CO_TEST(SelectTest, AsyncContainerSelects) {
  di::Container<t::AsyncApp> c{
      di::provide(t::Log{}), di::provide(t::Flags{.fast = false})};
  co_await c.co_build();
  EXPECT_EQ(c.get<t::IFoo>().name(), "FooB");
  co_await folly::coro::co_cleanup(std::move(c));
}

CO_TEST(SelectTest, AsyncOutOfRangeIsAStartupError) {
  t::Log log;
  di::Container<t::AsyncApp> c{
      di::provide(log), di::provide(t::Flags{.mode = 7})};
  auto built = co_await folly::coro::co_awaitTry(c.co_build());
  CO_ASSERT_TRUE(built.hasException<di::StartupError>());
  EXPECT_THAT(
      built.exception().what().toStdString(),
      HasSubstr(
          "di: the selector of `di_select_test::IMode` chose "
          "alternative 7, but `di_select_test::IMode` has 3"));
  EXPECT_TRUE(log.has("-Store"));
}

TEST(SelectTest, OverriddenSelectorOutOfRangeFails) {
  t::Log log;
  di::Container<t::OutOfRangeHarness> c{
      di::provide(log), di::provide(t::Flags{})};
  try {
    c.build();
    FAIL() << "build succeeded";
  } catch (const std::out_of_range& e) {
    EXPECT_THAT(
        e.what(),
        HasSubstr(
            "di: the selector of `di_select_test::IFoo` chose "
            "alternative 5, but `di_select_test::IFoo` has 2"));
  }
}

TEST(SelectTest, OverridingTheKeyDropsItsSelector) {
  t::Log log;
  di::Container<t::DropsSelectorHarness> c{di::provide(log)};
  c.build();
  EXPECT_EQ(c.get<t::IFoo>().name(), "Replaced");
  EXPECT_FALSE(log.has("pick"));
}

TEST(SelectTest, ASelectsNodeIsItsOwn) {
  di::Container<t::PetApp> c{di::provide(t::Flags{.fast = true})};
  c.build();
  EXPECT_EQ(c.get<t::IAnimal>().sound(), "woof");
  EXPECT_NE(
      static_cast<const void*>(&c.get<t::IPet>()),
      static_cast<const void*>(static_cast<t::IPet*>(&c.get<t::IAnimal>())));
}

TEST(SelectTest, HarnessOverridesTheSelect) {
  di::Container<t::SelectHarness> c{
      di::provide(t::Log{}), di::provide(t::Flags{.fast = true})};
  c.build();
  EXPECT_EQ(c.get<t::IFoo>().name(), "Fake");
}

TEST(SelectTest, HarnessOverridesTheSelector) {
  di::Container<t::SelectorHarness> c{
      di::provide(t::Log{}), di::provide(t::Flags{.fast = true})};
  c.build();
  EXPECT_EQ(c.get<t::IFoo>().name(), "FooB");
}
