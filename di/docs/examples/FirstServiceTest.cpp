/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/docs/examples/FirstService.h>

// [doc:owner]
#include <di/ContainerImpl.h>

template class facebook::di::Container<first::App>;
// [/doc:owner]

#include <di/Graph.h>
#include <folly/portability/GTest.h>

#include <string_view>
#include <vector>

std::string greet(facebook::di::Container<first::App>& app);

namespace {

namespace di = facebook::di;

TEST(FirstService, HandlerGetsItsDependencies) {
  // [doc:main]
  di::Container<first::App> app;
  app.build();
  std::string reply = app.get<first::Handler>().handle("greeting");
  // [/doc:main]
  EXPECT_EQ(reply, "hello @1700000000000");
}

TEST(FirstService, HolderReadsWithoutTheRecipes) {
  di::Container<first::App> app;
  app.build();
  EXPECT_EQ(greet(app), "hello @1700000000000");
}

TEST(FirstService, BuildsInTheComputedOrder) {
  const di::GraphInfo& info = di::graphInfo<first::App>();
  std::vector<std::string_view> built;
  for (std::uint32_t node : info.order) {
    if (info.nodes[node].kind == di::NodeKind::Binding) {
      built.push_back(info.nodes[node].key);
    }
  }
  EXPECT_EQ(
      built,
      (std::vector<std::string_view>{
          "first::IClock", "first::IStore", "first::Handler"}));
}

TEST(FirstService, OneObjectPerKey) {
  di::Container<first::App> app;
  app.build();
  EXPECT_EQ(&app.get<first::IStore>(), &app.get<first::IStore>());
}

} // namespace
