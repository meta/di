/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <algorithm>
#include <cstdint>
#include <string_view>

#include <di/ContainerImpl.h>
#include <di/Graph.h>
#include <di/tests/ScopeModules.h>
#include <folly/portability/GTest.h>

namespace di = facebook::di;
namespace d = facebook::di::detail;
namespace t = di_scope_test;

namespace {

std::uint32_t nodeKeyed(const di::GraphInfo& g, std::string_view key) {
  const auto it = std::find_if(
      g.nodes.begin(), g.nodes.end(), [&](auto& n) { return n.key == key; });
  return static_cast<std::uint32_t>(it - g.nodes.begin());
}

} // namespace

TEST(ScopeAnalysisTest, ScopeNodeDependsOnTheParentKeysItReads) {
  const di::GraphInfo& g = di::graphInfo<t::App>();
  const std::uint32_t scope = nodeKeyed(
      g,
      "di::ScopeFactory<di_scope_test::RequestScope(di_scope_test::Request)>");
  const std::uint32_t store = nodeKeyed(g, "di_scope_test::IStore");
  ASSERT_LT(scope, g.nodes.size());
  ASSERT_LT(store, g.nodes.size());
  EXPECT_TRUE(std::any_of(g.edges.begin(), g.edges.end(), [&](auto& e) {
    return e.consumer == scope && e.dependency == store;
  }));
}

TEST(ScopeAnalysisTest, ScopeReadsParentTransientAndAbsentKeys) {
  if constexpr (!d::ok_v<t::DynamicApp>) {
    ADD_FAILURE() << d::message_v<t::DynamicApp>.view();
  }
}
