/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <future>
#include <string>
#include <vector>

#include <di/Errors.h>
#include <di/Scope.h>
#include <di/StartupRecorder.h>
#include <di/tests/units/App.h>
#include <folly/coro/BlockingWait.h>
#include <folly/coro/Cleanup.h>
#include <folly/coro/safe/NowTask.h>
#include <folly/portability/GMock.h>
#include <folly/portability/GTest.h>

namespace di = facebook::di;
namespace t = di_unit_test;

using ::testing::AnyOf;
using ::testing::Contains;
using ::testing::Each;
using ::testing::Eq;
using ::testing::HasSubstr;

namespace {

std::ptrdiff_t at(const std::vector<std::string>& lines, const std::string& s) {
  return std::find(lines.begin(), lines.end(), s) - lines.begin();
}

} // namespace

TEST(UnitTest, RootBuildsAcrossUnits) {
  t::Config config;
  const auto log = config.log;
  di::Container<t::AppModule> c{di::provide(config)};
  folly::coro::blockingWait([&]() -> folly::coro::now_task<void> {
    co_await c.co_build();
    EXPECT_EQ(c.get<t::IApp>().run(), 42);
    EXPECT_EQ(c.get<t::IMessenger>().send(), 42);
    co_await folly::coro::co_cleanup(std::move(c));
  }());
  const auto lines = log->lines();
  // Build follows the dependencies across units, teardown reverses them.
  EXPECT_LT(at(lines, "+Store"), at(lines, "+Messenger"));
  EXPECT_LT(at(lines, "+Messenger"), at(lines, "+Jobs"));
  EXPECT_LT(at(lines, "+Jobs"), at(lines, "+App"));
  EXPECT_LT(at(lines, "-App"), at(lines, "-Jobs"));
  EXPECT_LT(at(lines, "-Jobs"), at(lines, "-Messenger"));
  EXPECT_LT(at(lines, "-Messenger"), at(lines, "-Store"));
  EXPECT_LT(at(lines, "-Jobs"), at(lines, "-IoLoop"));
  EXPECT_EQ(log->count("+Store"), 1u);
  EXPECT_EQ(log->count("-Store"), 1u);
}

TEST(UnitTest, SyncRootOverSyncUnits) {
  t::Config config;
  di::Container<t::SyncAppModule> c{di::provide(config)};
  c.build();
  EXPECT_EQ(c.get<t::IMessenger>().send(), 42);
}

TEST(UnitTest, ExportAndImportServeEveryShape) {
  t::Config config;
  di::Container<t::ShapesApp> c{di::provide(config)};
  c.build();
  const t::IStore* store = &c.get<t::IStore>();
  EXPECT_THAT(c.get<t::IRootShapes>().stores(), Each(Eq(store)));
  EXPECT_THAT(c.get<t::IShapes>().stores(), Each(Eq(store)));
}

TEST(UnitTest, DiamondSplicesOnce) {
  t::Config config;
  di::Container<t::DiamondApp> c{di::provide(config)};
  c.build();
  EXPECT_EQ(c.get<t::IA>().store(), c.get<t::IB>().store());
  EXPECT_EQ(config.log->count("+Store"), 1u);
}

TEST(UnitTest, TeardownOrderSpansModules) {
  t::Config config;
  di::Container<t::AppModule> c{di::provide(config)};
  folly::coro::blockingWait([&]() -> folly::coro::now_task<void> {
    co_await c.co_build();
    co_await folly::coro::co_cleanup(std::move(c));
  }());
  EXPECT_THAT(config.log->lines(), Contains("~Jobs app=gone messenger=alive"));
}

TEST(UnitTest, UnitFailureRollsBackEverything) {
  t::Config config;
  config.failMessenger = true;
  di::Container<t::AppModule> c{di::provide(config)};
  try {
    folly::coro::blockingWait(c.co_build());
    FAIL() << "co_build succeeded";
  } catch (const di::StartupError& e) {
    EXPECT_THAT(e.what(), HasSubstr("di_unit_test::IMessenger"));
  }
  const auto& log = *config.log;
  EXPECT_EQ(log.count("+Store"), log.count("-Store"));
  EXPECT_EQ(log.count("+Clock"), log.count("-Clock"));
  EXPECT_EQ(log.count("+IoLoop"), log.count("-IoLoop"));
  EXPECT_EQ(log.count("+Jobs"), 0u);
  EXPECT_EQ(log.count("+App"), 0u);
}

TEST(UnitTest, TwoRootsShareNothing) {
  t::Config one;
  t::Config two;
  di::Container<t::SyncAppModule> a{di::provide(one)};
  di::Container<t::SyncAppModule> b{di::provide(two)};
  a.build();
  b.build();
  EXPECT_NE(&a.get<t::IStore>(), &b.get<t::IStore>());
  EXPECT_EQ(one.log->count("+Store"), 1u);
  EXPECT_EQ(two.log->count("+Store"), 1u);
}

TEST(UnitTest, ObserversSeeTheWholeGraph) {
  t::Config config;
  auto recorder = di::StartupRecorder::make();
  di::Container<t::AppModule> c{di::provide(config)};
  folly::coro::blockingWait([&]() -> folly::coro::now_task<void> {
    co_await c.co_build({.observer = recorder});
    co_await folly::coro::co_cleanup(std::move(c));
  }());
  std::vector<std::string> built;
  for (const auto& entry : recorder->timeline()) {
    if (entry.phase == di::StepPhase::Build) {
      built.push_back(entry.key);
    }
  }
  // Every unit's nodes appear under their own keys.
  for (const char* key :
       {"di_unit_test::IStore",
        "di::Named<di_unit_test::IClock, \"wall\">",
        "di_unit_test::IoLoop",
        "di_unit_test::IMessenger",
        "di_unit_test::IJobs",
        "di_unit_test::IApp"}) {
    EXPECT_THAT(built, Contains(key));
  }
  // The critical path runs from Storage's nodes through Messaging's to
  // Jobs's: across three units.
  const auto path = recorder->criticalPath().keys;
  EXPECT_THAT(
      path,
      Contains(AnyOf(
          "di_unit_test::IStore",
          "di::Named<di_unit_test::IClock, \"wall\">",
          "di_unit_test::IoLoop")));
  EXPECT_THAT(path, Contains("di_unit_test::IMessenger"));
  EXPECT_THAT(path, Contains("di_unit_test::IJobs"));
}

TEST(UnitTest, FailedBuildWithRootBlockingNodeReturns) {
  t::Config config;
  config.failMessenger = true;
  di::Container<t::BlockingApp> c{di::provide(config)};
  auto build = std::async(std::launch::async, [&] {
    try {
      folly::coro::blockingWait(c.co_build());
      return std::string("built");
    } catch (const di::StartupError&) {
      return std::string("StartupError");
    }
  });
  if (build.wait_for(std::chrono::seconds(60)) != std::future_status::ready) {
    ADD_FAILURE() << "co_build did not return after its failure";
    std::abort();
  }
  EXPECT_EQ(build.get(), "StartupError");
  EXPECT_EQ(config.log->count("+Disk"), config.log->count("-Disk"));
}

TEST(UnitTest, ImportServedByRootBindingInEveryShape) {
  di::Container<t::RootServedShapesApp> c;
  c.build();
  const t::IStore* store = &c.get<t::IStore>();
  EXPECT_THAT(c.get<t::IShapes>().stores(), Each(Eq(store)));
}

TEST(UnitTest, RootProviderOutlivesTheUnitNode) {
  t::Config config;
  {
    di::Container<t::SyncEarlyApp> c{di::provide(config)};
    c.build();
    EXPECT_EQ(c.get<t::ILate>().earlyName(), "early");
  }
  const auto lines = config.log->lines();
  EXPECT_LT(at(lines, "+Early"), at(lines, "+Late"));
  EXPECT_LT(at(lines, "-Late"), at(lines, "-Early"));
}

TEST(UnitTest, FailureRollsBackRootNodes) {
  t::Config config;
  config.failLate = true;
  di::Container<t::EarlyApp> c{di::provide(config)};
  EXPECT_THROW(folly::coro::blockingWait(c.co_build()), di::StartupError);
  EXPECT_EQ(config.log->count("+Early"), 1u);
  EXPECT_EQ(config.log->count("-Early"), 1u);
}

TEST(UnitTest, SyncFailureRollsBack) {
  t::Config config;
  config.failLate = true;
  di::Container<t::SyncEarlyApp> c{di::provide(config)};
  EXPECT_THROW(c.build(), std::runtime_error);
  EXPECT_EQ(config.log->count("+Early"), 1u);
  EXPECT_EQ(config.log->count("-Early"), 1u);
}

TEST(UnitTest, RebuildAfterTeardown) {
  t::Config config;
  di::Container<t::EarlyApp> c{di::provide(config)};
  folly::coro::blockingWait([&]() -> folly::coro::now_task<void> {
    // co_cleanup tears the container down in place, ready to build again.
    // NOLINTBEGIN(bugprone-use-after-move)
    for (int i = 0; i < 2; ++i) {
      co_await c.co_build();
      EXPECT_EQ(c.get<t::ILate>().earlyName(), "early");
      co_await folly::coro::co_cleanup(std::move(c));
    }
    // NOLINTEND(bugprone-use-after-move)
  }());
  EXPECT_EQ(config.log->count("+Late"), 2u);
  EXPECT_EQ(config.log->count("-Late"), 2u);
}

TEST(UnitTest, RootOverrideReachesTheUnit) {
  t::Config config;
  di::Container<t::OverrideEarlyApp> c{di::provide(config)};
  c.build();
  EXPECT_EQ(c.get<t::ILate>().earlyName(), "other");
}

TEST(UnitTest, UnitUsesRootFactory) {
  di::Container<t::FactoryApp> c;
  c.build();
  EXPECT_EQ(c.get<t::IWidgets>().total(), 6);
}

TEST(UnitTest, ScopeReadsAUnitExport) {
  t::Config config;
  di::Container<t::ScopeOverUnitsApp> c{di::provide(config)};
  c.build();
  auto scope = c.get<t::ReadFactory>().enter();
  EXPECT_EQ(scope.get<t::IReader>().store(), &c.get<t::IStore>());
}

TEST(UnitTest, OneUnitExportsTwoKeysOfOneObject) {
  di::Container<t::ReadWriteApp> c;
  c.build();
  EXPECT_EQ(
      dynamic_cast<const void*>(&c.get<t::IReader2>()),
      dynamic_cast<const void*>(&c.get<t::IWriter2>()));
}
