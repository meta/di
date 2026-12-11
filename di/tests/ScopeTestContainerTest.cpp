/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <memory>
#include <stdexcept>

#include <di/Scope.h>
#include <di/testing/TestContainer.h>
#include <di/tests/ScopeTestBases.h>
#include <folly/portability/GMock.h>
#include <folly/portability/GTest.h>

namespace di = facebook::di;
namespace t = di_scope_testc;

using ::testing::Return;
using ::testing::StrEq;
using ::testing::ThrowsMessage;

TEST(ScopeTestContainerTest, ScopedSutWithMockedParentKeys) {
  di::testing::TestContainer<t::RequestBase> c;
  c.real<t::IHandler>();
  c.provide(t::Request{3});
  ON_CALL(c.mock<t::IStore>(), load(3)).WillByDefault(Return("mocked 3"));
  EXPECT_EQ(c.get<t::IHandler>().handle(), "mocked 3");
}

TEST(ScopeTestContainerTest, OverrideTypeOfAScopedKey) {
  di::testing::TestContainer<t::RequestBase> c;
  c.overrideType<t::IHandler, t::FakeHandler, di::Ctor<t::Request&>>();
  c.provide(t::Request{4});
  EXPECT_EQ(c.get<t::IHandler>().handle(), "fake 4");
}

TEST(ScopeTestContainerTest, ParentKeyWithoutMockForFailsAtFirstUse) {
  di::testing::TestContainer<t::RequestBase> c;
  c.provide(t::Request{1});
  EXPECT_THAT(
      [&] { c.get<t::Auditor>(); },
      ThrowsMessage<std::logic_error>(StrEq(
          "di: parent key `di_scope_testc::Config` of scope "
          "`di_scope_testc::RequestScope` has no MockFor and this test does "
          "not override it\n"
          "  fix:  `c.override<di_scope_testc::Config>(instance)`, or include "
          "the header that specializes "
          "`di::testing::MockFor<di_scope_testc::Config>`")));
}

TEST(ScopeTestContainerTest, OverriddenParentKeyServesTheScope) {
  di::testing::TestContainer<t::RequestBase> c;
  c.override<t::Config>(std::make_shared<t::Config>(t::Config{.prefix = "x"}));
  c.provide(t::Request{2});
  EXPECT_EQ(c.get<t::Auditor>().line, "x 2");
}

TEST(ScopeTestContainerTest, RealOfAParentKeyThrows) {
  di::testing::TestContainer<t::RequestBase> c;
  EXPECT_THAT(
      [&] { c.real<t::IStore>(); },
      ThrowsMessage<std::logic_error>(StrEq(
          "di: real<di_scope_testc::IStore>() on a parent key of scope "
          "`di_scope_testc::RequestScope`, which has no recipe in this test\n"
          "  fix:  keep its auto-mock, or `c.override<di_scope_testc::IStore>"
          "(instance)`")));
}

TEST(ScopeTestContainerTest, AppBaseEntersRealScopes) {
  di::testing::TestContainer<t::AppBase> c;
  ON_CALL(c.mock<t::IStore>(), load(5)).WillByDefault(Return("mocked 5"));
  auto scope = c.get<t::RequestFactory>().enter(t::Request{5});
  EXPECT_EQ(scope.get<t::IHandler>().handle(), "mocked 5");
  EXPECT_EQ(scope.get<t::Auditor>().line, "default 5");
}

TEST(ScopeTestContainerTest, ParentAbsentKeyStartsAbsent) {
  di::testing::TestContainer<t::DynamicBase> c;
  c.overrideType<t::Ticket, t::Ticket, di::Ctor<>, di::Transient>();
  c.provide(t::Request{1});
  EXPECT_FALSE(c.get<t::DynamicReader>().hasMetrics);
  EXPECT_EQ(c.get<t::DynamicReader>().ticketId, 7);
}

TEST(ScopeTestContainerTest, ParentTransientKeyWithoutOverrideFailsAtFirstUse) {
  di::testing::TestContainer<t::DynamicBase> c;
  c.provide(t::Request{1});
  EXPECT_THAT(
      [&] { c.get<t::DynamicReader>(); },
      ThrowsMessage<std::logic_error>(StrEq(
          "di: parent key `di_scope_testc::Ticket` of scope "
          "`di_scope_testc::DynamicScope` is `di::Transient` and this test "
          "does not override it\n"
          "  fix:  `c.overrideType<di_scope_testc::Ticket, Fake, "
          "di::Transient>()`")));
}

TEST(ScopeTestContainerTest, UnboundKeyStartsAsItsAutoMock) {
  di::testing::TestContainer<t::UnboundBase> c;
  EXPECT_CALL(c.mock<t::IStore>(), load(3)).WillOnce(Return("mocked"));
  EXPECT_EQ(c.get<t::IHandler>().handle(), "mocked");
}

TEST(ScopeTestContainerTest, OverriddenUnboundKeyServesTheModule) {
  di::testing::TestContainer<t::UnboundBase> c;
  c.override<t::IStore>(std::make_shared<t::Store>());
  EXPECT_EQ(c.get<t::IHandler>().handle(), "stored 3");
}

TEST(ScopeTestContainerTest, UnboundKeyWithoutMockForFailsAtFirstUse) {
  di::testing::TestContainer<t::UnboundBase> c;
  EXPECT_THAT(
      [&] { c.get<t::Auditor>(); },
      ThrowsMessage<std::logic_error>(StrEq(
          "di: unbound key `di_scope_testc::Config` of test base "
          "`di_scope_testc::UnboundBase` has no MockFor and this test does "
          "not override it\n"
          "  fix:  `c.override<di_scope_testc::Config>(instance)`, or include "
          "the header that specializes "
          "`di::testing::MockFor<di_scope_testc::Config>`")));
}

TEST(ScopeTestContainerTest, OverriddenUnboundKeyWithoutMockFor) {
  di::testing::TestContainer<t::UnboundBase> c;
  c.override<t::Config>(std::make_shared<t::Config>(t::Config{.prefix = "x"}));
  EXPECT_EQ(c.get<t::Auditor>().line, "x 3");
}
