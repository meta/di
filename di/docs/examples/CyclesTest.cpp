/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/docs/examples/Cycles.h>

#include <vector>

#include <di/ContainerImpl.h>
#include <folly/portability/GTest.h>

template class facebook::di::Container<cycles::SplitModule>;
template class facebook::di::Container<cycles::CallbackModule>;
template class facebook::di::Container<cycles::MatchModule>;

namespace {

namespace di = facebook::di;

TEST(Cycles, SplitInterfaceRemovesTheBackEdge) {
  di::Container<cycles::SplitModule> c;
  c.build();
  EXPECT_EQ(c.get<cycles::SessionManager>().describe(1), "user 1 is online");
}

TEST(Cycles, CallbackReachesTheManager) {
  di::Container<cycles::CallbackModule> c;
  c.build();
  c.get<cycles::Notifications>().changed(4);
  const std::vector<int> expected{4};
  EXPECT_EQ(c.get<cycles::Manager>().changes(), expected);
}

TEST(Cycles, ProjectServesBothPartsOfOneComposite) {
  di::Container<cycles::MatchModule> c;
  c.build();
  EXPECT_EQ(c.get<cycles::IPlayer>().opponent(), "black");
  EXPECT_EQ(
      static_cast<const cycles::IOpponent*>(&c.get<cycles::Match>().black),
      &c.get<cycles::IOpponent>());
}

} // namespace
