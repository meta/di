/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <chrono>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <vector>

#include <di/Errors.h>
#include <di/Export.h>
#include <di/HangDetector.h>
#include <di/Observer.h>
#include <di/StartupRecorder.h>
#include <di/tests/SmokeModules.h>
#include <folly/coro/Cleanup.h>
#include <folly/coro/GtestHelpers.h>
#include <folly/portability/GTest.h>

namespace di = facebook::di;
namespace s = di_smoke;
using std::chrono::milliseconds;

namespace {

class HangKeys {
 public:
  void add(const di::HangReport& report) {
    const std::lock_guard lock(mutex_);
    for (const auto& step : report.steps) {
      keys_.insert(step.key);
    }
  }
  std::set<std::string> keys() const {
    const std::lock_guard lock(mutex_);
    return keys_;
  }

 private:
  mutable std::mutex mutex_;
  std::set<std::string> keys_;
};

std::shared_ptr<di::Observer> observe(
    const std::shared_ptr<di::StartupRecorder>& recorder,
    const std::shared_ptr<HangKeys>& hangs) {
  return std::make_shared<di::Observers>(
      std::vector<std::shared_ptr<di::Observer>>{
          recorder,
          std::make_shared<di::HangDetector>(
              milliseconds(20),
              [hangs](const di::HangReport& report) { hangs->add(report); })});
}

const di::TimelineEntry* find(
    const std::vector<di::TimelineEntry>& timeline,
    const std::string& key,
    di::StepPhase phase) {
  for (const auto& entry : timeline) {
    if (entry.key == key && entry.phase == phase) {
      return &entry;
    }
  }
  return nullptr;
}

std::set<std::string> keysIn(
    const std::vector<di::TimelineEntry>& timeline,
    di::StepPhase phase) {
  std::set<std::string> keys;
  for (const auto& entry : timeline) {
    if (entry.phase == phase && !entry.failed) {
      keys.insert(entry.key);
    }
  }
  return keys;
}

} // namespace

CO_TEST(SmokeTest, ServerStartsReportsAndStopsConcurrently) {
  auto recorder = di::StartupRecorder::make();
  auto hangs = std::make_shared<HangKeys>();
  {
    di::Container<s::SmokeModule> server{di::provide(s::Config{})};
    co_await server.co_build({.observer = observe(recorder, hangs)});
    co_await folly::coro::co_cleanup(std::move(server));
  }

  const auto timeline = recorder->timeline();
  const auto* store =
      find(timeline, "di_smoke::IStore", di::StepPhase::Cleanup);
  const auto* cache =
      find(timeline, "di_smoke::ICache", di::StepPhase::Cleanup);
  CO_ASSERT_NE(store, nullptr);
  CO_ASSERT_NE(cache, nullptr);
  EXPECT_LT(store->start, cache->end);
  EXPECT_LT(cache->start, store->end);

  EXPECT_TRUE(hangs->keys().contains("di_smoke::IIndex"));
  EXPECT_EQ(recorder->criticalPath().keys.back(), "di_smoke::IServer");

  const di::GraphInfo& graph = s::smokeGraph();
  const std::string exports[] = {
      di::toDot(graph), di::toMermaid(graph), di::toJson(graph)};
  for (const auto& node : graph.nodes) {
    if (node.kind == di::NodeKind::Inert) {
      continue;
    }
    for (const auto& text : exports) {
      EXPECT_NE(text.find(node.key), std::string::npos) << node.key;
    }
  }
}

CO_TEST(SmokeTest, InjectedFailureRollsBack) {
  auto recorder = di::StartupRecorder::make();
  auto hangs = std::make_shared<HangKeys>();
  di::Container<s::SmokeModule> server{
      di::provide(s::Config{.failServer = true})};
  auto result = co_await folly::coro::co_awaitTry(
      server.co_build({.observer = observe(recorder, hangs)}));
  const auto* error = result.tryGetExceptionObject<di::StartupError>();
  CO_ASSERT_NE(error, nullptr);
  EXPECT_EQ(error->failingKey, "di_smoke::IServer");
  const auto timeline = recorder->timeline();
  const auto built = keysIn(timeline, di::StepPhase::Build);
  EXPECT_FALSE(built.empty());
  EXPECT_FALSE(built.contains("di_smoke::IServer"));
  EXPECT_EQ(keysIn(timeline, di::StepPhase::Destroy), built);
}
