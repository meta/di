/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/docs/examples/Gate.h>

#include <string>
#include <vector>

#include <di/ContainerImpl.h>
#include <folly/portability/GTest.h>

template class facebook::di::Container<gate::Feed>;

namespace {

namespace di = facebook::di;

TEST(Gate, OnUsesTheNewImplementation) {
  gate::Built built;
  di::Container<gate::Feed> feed{
      di::provide(gate::Flags{.mlRanking = true}), di::provide(built)};
  feed.build();
  EXPECT_EQ(feed.get<gate::IRanker>().rank(), "ml");
  EXPECT_NE(feed.tryGet<gate::IModelStore>(), nullptr);
}

TEST(Gate, OffSkipsWhatOnlyTheNewImplementationNeeds) {
  gate::Built built;
  di::Container<gate::Feed> feed{
      di::provide(gate::Flags{.mlRanking = false}), di::provide(built)};
  feed.build();
  EXPECT_EQ(feed.get<gate::IRanker>().rank(), "chronological");
  // [doc:try_get]
  // The model store may have been skipped, so it is read with tryGet.
  gate::IModelStore* models = feed.tryGet<gate::IModelStore>();
  // [/doc:try_get]
  EXPECT_EQ(models, nullptr);
  EXPECT_TRUE(built.names->empty());
}

} // namespace
