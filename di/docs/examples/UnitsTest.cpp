/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

// [doc:root_owner]
// The root's owner TU: the units' headers only, never their impls.
#include <di/docs/examples/Units.h>

#include <di/ContainerImpl.h>

template class facebook::di::Container<units::App>;
// [/doc:root_owner]

#include <folly/portability/GTest.h>

namespace {

namespace di = facebook::di;

TEST(Units, RootServesTheUnitsExport) {
  di::Container<units::App> app{di::provide(units::StoreConfig{"main"})};
  app.build();
  EXPECT_EQ(app.get<units::Feed>().render(), "feed: main/posts");
}

} // namespace
