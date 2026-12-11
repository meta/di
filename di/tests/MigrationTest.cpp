/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/tests/MigrationModules.h>
#include <folly/portability/GMock.h>
#include <folly/portability/GTest.h>

namespace m = di_migration;
using facebook::di::testing::TestContainer;
using testing::Return;

// The same test bodies run against the sync base and against the base where
// IMigStore became a CoFn with an async teardown step.
template <class Base>
class MigrationTest : public testing::Test {};
using Bases = testing::Types<m::SyncMigrationBase, m::AsyncMigrationBase>;
TYPED_TEST_SUITE(MigrationTest, Bases);

TYPED_TEST(MigrationTest, RealStoreServesTheSut) {
  TestContainer<TypeParam> c;
  c.template real<m::IMigStore>();
  EXPECT_EQ(c.template get<m::IMigService>().lookup(3), 6);
}

TYPED_TEST(MigrationTest, MockedStoreIsUnchanged) {
  TestContainer<TypeParam> c;
  EXPECT_CALL(c.template mock<m::IMigStore>(), get(3)).WillOnce(Return(9));
  EXPECT_EQ(c.template get<m::IMigService>().lookup(3), 9);
}
