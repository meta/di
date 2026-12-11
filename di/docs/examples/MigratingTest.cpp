/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/docs/examples/Migrating.h>

#include <di/ContainerImpl.h>
#include <folly/portability/GTest.h>

template class facebook::di::Container<migrate::GatewayModule>;
template class facebook::di::Container<migrate::AppModule>;

namespace {

namespace di = facebook::di;

TEST(Migrating, EveryFieldOfAWideDepsIsInjected) {
  di::Container<migrate::GatewayModule> c;
  c.build();
  EXPECT_EQ(c.get<migrate::Gateway>().last(), &c.get<migrate::IService<11>>());
}

TEST(Migrating, FormerSingletonIsAnInjectedDependency) {
  di::Container<migrate::AppModule> app;
  app.build();
  EXPECT_TRUE(app.get<migrate::FeatureFlags>().enabled("new_ui"));
}

} // namespace
