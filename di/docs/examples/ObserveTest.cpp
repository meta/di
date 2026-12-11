/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

// Guides 15 and 16: see your graph, your startup order and your timeline.

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include <di/ContainerImpl.h>
#include <di/Export.h>
#include <di/Graph.h>
#include <di/LogObserver.h>
#include <di/StartupRecorder.h>
#include <di/docs/examples/FirstService.h>
#include <di/docs/examples/Pitch.h>
#include <folly/coro/Cleanup.h>
#include <folly/coro/GtestHelpers.h>
#include <folly/json/json.h>
#include <folly/portability/GTest.h>

namespace {

namespace di = facebook::di;

TEST(Observe, ExportersPrintTheGraph) {
  // [doc:print_graph]
  const di::GraphInfo& graph = di::graphInfo<first::App>();
  std::string mermaid = di::toMermaid(graph);
  std::string dot = di::toDot(graph);
  std::string json = di::toJson(graph);
  // [/doc:print_graph]
  EXPECT_TRUE(mermaid.starts_with("graph BT"));
  EXPECT_NE(mermaid.find("first::Handler"), std::string::npos);
  EXPECT_TRUE(dot.starts_with("digraph"));
  EXPECT_NE(json.find("\"order\""), std::string::npos);
  std::map<std::string, std::int64_t> levels;
  const folly::dynamic parsed = folly::parseJson(json);
  for (const folly::dynamic& node : parsed["nodes"]) {
    levels[node["key"].asString()] = node["level"].asInt();
  }
  const std::map<std::string, std::int64_t> expected{
      {"first::IClock", 0}, {"first::IStore", 0}, {"first::Handler", 1}};
  EXPECT_EQ(levels, expected);
}

TEST(Observe, BuildOrderIsComputedAtCompileTime) {
  // [doc:order]
  const di::GraphInfo& graph = di::graphInfo<pitch::ServerModule>();
  std::vector<std::string> order;
  for (std::uint32_t n : graph.order) {
    if (graph.nodes[n].kind != di::NodeKind::Inert) {
      order.emplace_back(graph.nodes[n].key);
    }
  }
  // [/doc:order]
  EXPECT_EQ(order.front(), "pitch::Config");
  EXPECT_EQ(order.back(), "pitch::Server");
  EXPECT_EQ(order.size(), 7u);
}

CO_TEST(Observe, ObserversComposeAndRecordTheTimeline) {
  di::Container<pitch::ServerModule> server;
  // [doc:observers]
  auto recorder = di::StartupRecorder::make();
  auto observers = std::make_shared<di::Observers>(
      std::vector<std::shared_ptr<di::Observer>>{
          recorder, std::make_shared<di::LogObserver>()});
  co_await server.co_build({.observer = observers});
  // [/doc:observers]
  co_await folly::coro::co_cleanup(std::move(server));

  // [doc:timeline]
  for (const di::TimelineEntry& step : recorder->timeline()) {
    // step.key, step.phase (build, drain, cleanup, destroy), step.start,
    // step.end: one bar of a startup or shutdown chart.
    EXPECT_LE(step.start, step.end);
  }
  const di::CriticalPath path = recorder->criticalPath();
  // path.keys: the chain that decided when startup finished.
  // path.serializedSync: the part of it spent in constructors.
  // [/doc:timeline]
  EXPECT_EQ(path.keys.back(), "pitch::Server");
  EXPECT_FALSE(recorder->timeline().empty());
}

} // namespace
