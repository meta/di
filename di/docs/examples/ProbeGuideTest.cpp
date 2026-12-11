/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/docs/examples/ProbeGuide.h>

#include <di/ContainerImpl.h>
#include <folly/portability/GTest.h>

template class facebook::di::Container<probed::App>;

namespace {

namespace di = facebook::di;

TEST(ProbeGuide, ProbedConstructorGetsItsDependencies) {
  di::Container<probed::App> app;
  app.build();
  EXPECT_EQ(app.get<probed::Notifier>().via(), "sender");
  EXPECT_TRUE(app.get<probed::Notifier>().hasMetrics());
}

} // namespace
