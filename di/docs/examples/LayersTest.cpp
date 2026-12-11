/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/docs/examples/Layers.h>

#include <di/ContainerImpl.h>
#include <folly/portability/GTest.h>

template class facebook::di::Container<layers::App>;

namespace {

namespace di = facebook::di;

TEST(Layers, LayeredHandlerCompilesAndServes) {
  di::Container<layers::App> app;
  app.build();
  EXPECT_EQ(app.get<layers::ProfileHandler>().handle(3), "rows for user 3");
}

} // namespace
