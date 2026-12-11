/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <stdexcept>

#include <di/tests/LazyEdgeModules.h>
#include <folly/portability/GTest.h>

namespace di = facebook::di;
namespace t = di_lazy_edge_test;

TEST(LazyEdgeTest, ABuiltGraphMayBeRecursiveThroughALazy) {
  di::Container<t::RecursiveModule> c;
  c.build();
  EXPECT_EQ(c.get<t::IChild>().parentId(), 7);
}

TEST(LazyEdgeTest, SharedSharesOwnership) {
  di::Container<t::RecursiveModule> c;
  c.build();
  auto& child = static_cast<t::Child&>(c.get<t::IChild>());
  EXPECT_EQ(child.sharedParent(), c.shared<t::IParent>());
}

TEST(LazyEdgeTest, ReadingBeforeTheNodeIsBuiltThrows) {
  di::Container<t::EagerModule> c;
  EXPECT_ANY_THROW(c.build());
}
