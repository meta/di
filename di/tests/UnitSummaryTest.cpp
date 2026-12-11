/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/UnitImpl.h>
#include <di/tests/UnitSummaryModules.h>
#include <folly/portability/GTest.h>

namespace di = facebook::di;
namespace d = facebook::di::detail;
namespace t = di_unit_summary;

TEST(UnitSummaryTest, SummariesMatchTheirPlans) {
  EXPECT_TRUE(d::unitOk_v<t::StoreUnit>);
  EXPECT_TRUE(d::unitOk_v<t::MessengerUnit>);
  EXPECT_TRUE(d::unitOk_v<t::AsyncUnit>);
  EXPECT_TRUE(d::unitOk_v<t::PrivateUnit>);
}

TEST(UnitSummaryTest, UnitIsDetectedFromExports) {
  static_assert(di::IsUnit<t::StoreUnit>);
  static_assert(!di::IsUnit<t::PlainModule>);
}
