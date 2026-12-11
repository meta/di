/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/tests/OptionalModules.h>
#include <folly/portability/GTest.h>

namespace di = facebook::di;
namespace t = di_optional_test;

TEST(OptionalTest, BoundKeyIsPresent) {
  di::Container<t::PresentModule> c;
  c.build();
  EXPECT_EQ(c.get<t::IUser>().now(), 7);
}

TEST(OptionalTest, AbsentKeyIsNull) {
  di::Container<t::AbsentModule> c;
  c.build();
  EXPECT_EQ(c.get<t::IUser>().now(), -1);
}

TEST(OptionalTest, OverrideSuppliesAnAbsentKey) {
  di::Container<t::HarnessModule> c;
  c.build();
  EXPECT_EQ(c.get<t::IUser>().now(), 7);
}

TEST(OptionalTest, LazyContainerReadsOptional) {
  di::LazyContainer<t::AbsentModule> c;
  EXPECT_EQ(c.get<t::IUser>().now(), -1);
}
