/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/docs/examples/Pitch.h>

#include <chrono>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include <di/ContainerImpl.h>
#include <di/Graph.h>
#include <di/LazyContainerImpl.h>
#include <di/StartupRecorder.h>
#include <folly/coro/Cleanup.h>
#include <folly/coro/GtestHelpers.h>
#include <folly/portability/GTest.h>

template class facebook::di::Container<pitch::Injected>;
template class facebook::di::Container<pitch::MediaBinary>;
template class facebook::di::Container<pitch::ServerModule>;
template class facebook::di::LazyContainer<pitch::Cli>;

namespace {

namespace di = facebook::di;
using std::chrono::milliseconds;

struct FakeStore : pitch::IStore {
  std::string get(std::string_view) const override {
    return "fake";
  }
};

TEST(Pitch, InjectedHandlerTakesItsDependencies) {
  di::Container<pitch::Injected> app;
  app.build();
  EXPECT_EQ(app.get<pitch::Handler>().handle(), "hello");

  // A test hands the same class a fake; the singleton version cannot.
  FakeStore fake;
  pitch::Handler handler{{fake}};
  EXPECT_EQ(handler.handle(), "fake");
  EXPECT_EQ(pitch::GlobalHandler{}.handle(), "hello");
}

TEST(Pitch, MediaBinaryUploads) {
  di::Container<pitch::MediaBinary> media;
  media.build();
  EXPECT_TRUE(media.get<pitch::MediaUploader>().upload("blob"));
}

CO_TEST(Pitch, StartupTakesTheCriticalPath) {
  auto recorder = di::StartupRecorder::make();
  di::Container<pitch::ServerModule> server;
  co_await server.co_build({.observer = recorder});
  co_await folly::coro::co_cleanup(std::move(server));

  const di::CriticalPath path = recorder->criticalPath();
  const std::vector<std::string> expected{
      "pitch::Config", "pitch::Database", "pitch::Cache", "pitch::Server"};
  EXPECT_EQ(path.keys, expected);

  const int critical = pitch::kConfigMs + pitch::kDatabaseMs + pitch::kCacheMs;
  const int sum =
      critical + pitch::kDiscoveryMs + pitch::kAuthMs + pitch::kClientsMs;
  EXPECT_GE(path.wall, milliseconds(critical));
  EXPECT_LT(path.wall, milliseconds(sum));
}

TEST(Pitch, LevelsAreComputedAtCompileTime) {
  const di::GraphInfo& info = di::graphInfo<pitch::ServerModule>();
  std::map<std::string_view, std::uint32_t> levels;
  for (const di::GraphNode& node : info.nodes) {
    if (node.kind == di::NodeKind::Binding) {
      levels[node.key] = node.level;
    }
  }
  const std::map<std::string_view, std::uint32_t> expected{
      {"pitch::Config", 0},
      {"pitch::Discovery", 1},
      {"pitch::Database", 1},
      {"pitch::AuthToken", 2},
      {"pitch::Cache", 2},
      {"pitch::ThriftClients", 3},
      {"pitch::Server", 4},
  };
  EXPECT_EQ(levels, expected);
}

CO_TEST(Pitch, BranchesOverlap) {
  auto recorder = di::StartupRecorder::make();
  di::Container<pitch::ServerModule> server;
  co_await server.co_build({.observer = recorder});
  co_await folly::coro::co_cleanup(std::move(server));

  std::map<std::string, di::TimelineEntry> built;
  for (const di::TimelineEntry& entry : recorder->timeline()) {
    if (entry.phase == di::StepPhase::Build) {
      built[entry.key] = entry;
    }
  }
  const auto& config = built.at("pitch::Config");
  const auto& discovery = built.at("pitch::Discovery");
  const auto& database = built.at("pitch::Database");
  const auto& clients = built.at("pitch::ThriftClients");
  const auto& cache = built.at("pitch::Cache");
  EXPECT_GE(discovery.start, config.end);
  EXPECT_GE(database.start, config.end);
  // The Discovery branch runs while Database and Cache are in flight.
  EXPECT_LT(discovery.start, database.end);
  EXPECT_LT(clients.start, cache.end);
}

TEST(Pitch, SubcommandBuildsOnlyItsClosure) {
  pitch::Built built;
  di::LazyContainer<pitch::Cli> cli{di::provide(built)};
  cli.get<pitch::UploadCommand>();
  const std::vector<std::string> expected{"BlobStore"};
  EXPECT_EQ(*built.names, expected);
}

} // namespace
