/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/docs/examples/UnitTests.h>

// [doc:owner]
#include <di/testing/TestContainerImpl.h>

template class facebook::di::testing::TestContainer<unit::MessagingTestBase>;
// [/doc:owner]
template class facebook::di::testing::TestContainer<unit::RequestTestBase>;

#include <folly/portability/GTest.h>
#include <gtest/gtest-spi.h>

namespace {

namespace di = facebook::di;
using testing::Return;

// [doc:mock_test]
TEST(DeduperTest, DuplicateWhenTheStoreHasIt) {
  di::testing::TestContainer<unit::MessagingTestBase> c;
  EXPECT_CALL(c.mock<unit::IMessageStore>(), hasMessage(7))
      .WillOnce(Return(true));
  EXPECT_TRUE(c.get<unit::IDeduper>().isDuplicate(7));
}
// [/doc:mock_test]

// [doc:real_test]
TEST(DeduperTest, WithTheRealStore) {
  di::testing::TestContainer<unit::MessagingTestBase> c;
  c.real<unit::IMessageStore>();
  EXPECT_TRUE(c.get<unit::IDeduper>().isDuplicate(2));
  EXPECT_FALSE(c.get<unit::IDeduper>().isDuplicate(3));
}
// [/doc:real_test]

// [doc:strict_test]
TEST(DeduperTest, StrictStoreRejectsUnexpectedCalls) {
  di::testing::TestContainer<unit::MessagingTestBase> c;
  c.strict<unit::IMessageStore>();
  auto& deduper = c.get<unit::IDeduper>();
  EXPECT_NONFATAL_FAILURE(
      deduper.isDuplicate(1), "Uninteresting mock function call");
}
// [/doc:strict_test]

TEST(DeduperTest, KeysWithAMockStartMocked) {
  di::testing::TestContainer<unit::MessagingTestBase> c;
  EXPECT_NE(
      dynamic_cast<unit::MockMessageStore*>(&c.get<unit::IMessageStore>()),
      nullptr);
  EXPECT_NE(dynamic_cast<unit::SystemClock*>(&c.get<unit::IClock>()), nullptr);
  EXPECT_NE(dynamic_cast<unit::Deduper*>(&c.get<unit::IDeduper>()), nullptr);
}

TEST(RequestTest, HandlerReadsTheMockedStore) {
  // [doc:scope_test]
  di::testing::TestContainer<unit::RequestTestBase> c;
  c.provide(scopes::Request{.user = 7});
  ON_CALL(c.mock<scopes::IStore>(), profile(7))
      .WillByDefault(Return("mocked profile 7"));
  EXPECT_EQ(c.get<scopes::RequestHandler>().handle(), "mocked profile 7");
  // [/doc:scope_test]
}

} // namespace
