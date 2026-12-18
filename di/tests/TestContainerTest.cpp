/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <algorithm>
#include <atomic>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <vector>

#include <di/Errors.h>
#include <di/GraphInfo.h>
#include <di/Observer.h>
#include <di/tests/TestBaseModules.h>
#include <folly/coro/CurrentExecutor.h>
#include <folly/coro/Task.h>
#include <folly/portability/GMock.h>
#include <folly/portability/GTest.h>
#include <gtest/gtest-spi.h>

namespace di = facebook::di;
namespace t = di_testc;
using di::testing::TestContainer;
using testing::_;
using testing::Return;

static_assert(!std::is_move_constructible_v<TestContainer<t::DedupBase>>);
static_assert(!std::is_move_assignable_v<TestContainer<t::DedupBase>>);

namespace {

// The node events of one container, as "<event> <key>".
class EventLog final : public di::Observer {
 public:
  std::vector<std::string> events() const {
    const std::lock_guard lock(mutex_);
    return events_;
  }
  std::size_t count(const std::string& event) const {
    const auto all = events();
    return static_cast<std::size_t>(std::count(all.begin(), all.end(), event));
  }

  void onBuildBegin(const di::GraphEvent&) noexcept override {}
  void onBuildEnd(
      const di::GraphEvent&,
      const folly::exception_wrapper*) noexcept override {}
  void onTeardownBegin(const di::GraphEvent&) noexcept override {}
  void onTeardownEnd(
      const di::GraphEvent&,
      const folly::exception_wrapper*) noexcept override {}
  void onNodeBuildStarted(const di::NodeEvent& e) noexcept override {
    add("build", e);
  }
  void onNodeBuildFinished(const di::NodeEvent&) noexcept override {}
  void onNodeBuildFailed(
      const di::NodeEvent&,
      const folly::exception_wrapper&) noexcept override {}
  void onDrainStarted(const di::NodeEvent&) noexcept override {}
  void onBackgroundDrained(const di::NodeEvent&) noexcept override {}
  void onCleanupStarted(const di::NodeEvent& e) noexcept override {
    add("cleanup", e);
  }
  void onCleanupFinished(const di::NodeEvent&) noexcept override {}
  void onDestroyStarted(const di::NodeEvent&) noexcept override {}
  void onDestroyed(const di::NodeEvent& e) noexcept override {
    add("destroyed", e);
  }

 private:
  void add(const char* what, const di::NodeEvent& e) {
    const std::lock_guard lock(mutex_);
    events_.push_back(std::string(what) + " " + std::string(e.key));
  }

  mutable std::mutex mutex_;
  std::vector<std::string> events_;
};

// The edges of the graph each teardown reports, as "consumer -> dependency".
class TeardownGraphLog final : public di::Observer {
 public:
  std::vector<std::string> edges;

  void onBuildBegin(const di::GraphEvent&) noexcept override {}
  void onBuildEnd(
      const di::GraphEvent&,
      const folly::exception_wrapper*) noexcept override {}
  void onTeardownBegin(const di::GraphEvent& e) noexcept override {
    for (const auto& edge : e.graph->edges) {
      edges.push_back(
          std::string(e.graph->nodes[edge.consumer].key) + " -> " +
          std::string(e.graph->nodes[edge.dependency].key));
    }
  }
  void onTeardownEnd(
      const di::GraphEvent&,
      const folly::exception_wrapper*) noexcept override {}
  void onNodeBuildStarted(const di::NodeEvent&) noexcept override {}
  void onNodeBuildFinished(const di::NodeEvent&) noexcept override {}
  void onNodeBuildFailed(
      const di::NodeEvent&,
      const folly::exception_wrapper&) noexcept override {}
  void onDrainStarted(const di::NodeEvent&) noexcept override {}
  void onBackgroundDrained(const di::NodeEvent&) noexcept override {}
  void onCleanupStarted(const di::NodeEvent&) noexcept override {}
  void onCleanupFinished(const di::NodeEvent&) noexcept override {}
  void onDestroyStarted(const di::NodeEvent&) noexcept override {}
  void onDestroyed(const di::NodeEvent&) noexcept override {}
};

std::size_t at(const std::vector<std::string>& events, const std::string& e) {
  return static_cast<std::size_t>(
      std::find(events.begin(), events.end(), e) - events.begin());
}

// Test-local fakes, compiled in this TU only.
struct FakeStoreDeps {
  t::IClock& clock;
};
struct FakeStore : t::IStore {
  using Deps = FakeStoreDeps;
  explicit FakeStore(FakeStoreDeps deps) : clock(deps.clock) {}
  bool has(int) const override {
    return clock.now() == 42;
  }
  t::IClock& clock;
};
folly::coro::movable_task<std::unique_ptr<FakeStore>> makeFakeStore(
    t::IClock& clock) {
  co_await folly::coro::co_reschedule_on_current_executor;
  co_return std::make_unique<FakeStore>(FakeStoreDeps{clock});
}

// Not bound in any base.
struct IAuditLog {
  virtual ~IAuditLog() = default;
  virtual void record(int key) = 0;
};
std::atomic<int> auditLogMocksMade{0};
struct MockAuditLog : IAuditLog {
  MockAuditLog() {
    ++auditLogMocksMade;
  }
  MOCK_METHOD(void, record, (int), (override));
};
struct AuditedStore : t::IStore {
  explicit AuditedStore(IAuditLog& log) : log_(log) {}
  bool has(int key) const override {
    log_.record(key);
    return true;
  }

 private:
  IAuditLog& log_;
};

struct LoopStore : t::IStore {
  explicit LoopStore(t::IDeduper&) {}
  bool has(int) const override {
    return false;
  }
};

} // namespace

template <>
struct facebook::di::testing::MockFor<IAuditLog> {
  using type = MockAuditLog;
};

TEST(TestContainerTest, MocksByDefault) {
  TestContainer<t::DedupBase> c;
  EXPECT_CALL(c.mock<t::IStore>(), has(_)).WillOnce(Return(true));
  EXPECT_TRUE(c.get<t::IDeduper>().isDuplicate(1));
}

TEST(TestContainerTest, RealFlipsANode) {
  TestContainer<t::DedupBase> c;
  c.real<t::IStore>();
  EXPECT_TRUE(c.get<t::IDeduper>().isDuplicate(2));
  EXPECT_FALSE(c.get<t::IDeduper>().isDuplicate(3));
}

TEST(TestContainerTest, StrictMockFailsOnUninterestingCall) {
  TestContainer<t::DedupBase> c;
  c.strict<t::IStore>();
  auto& deduper = c.get<t::IDeduper>();
  EXPECT_NONFATAL_FAILURE(
      deduper.isDuplicate(1), "Uninteresting mock function call");
}

TEST(TestContainerTest, ConfigurationAfterFirstGetThrows) {
  TestContainer<t::DedupBase> c;
  c.get<t::IDeduper>();
  try {
    c.real<t::IStore>();
    FAIL() << "real<>() after get<>() must throw";
  } catch (const std::logic_error& e) {
    EXPECT_TRUE(std::string(e.what()).starts_with("di: real<")) << e.what();
  }
}

TEST(TestContainerTest, MockOfRealedKeyThrows) {
  TestContainer<t::DedupBase> c;
  c.real<t::IStore>();
  EXPECT_THROW(c.mock<t::IStore>(), std::logic_error);
}

TEST(TestContainerTest, MockDoesNotFreezeConfiguration) {
  TestContainer<t::DedupBase> c;
  EXPECT_CALL(c.mock<t::IStore>(), has(_)).WillOnce(Return(true));
  c.real<t::IAudit>();
  const auto& deduper = c.get<t::IDeduper>();
  EXPECT_TRUE(deduper.isDuplicate(1));
  EXPECT_EQ(deduper.auditName(), "real");
}

TEST(TestContainerTest, BothShapesSeeOneMock) {
  TestContainer<t::DedupBase> c;
  const t::IStore* mock = &c.mock<t::IStore>();
  const auto& deduper = c.get<t::IDeduper>();
  EXPECT_EQ(deduper.storeByRef(), mock);
  EXPECT_EQ(deduper.storeByShared(), mock);
}

TEST(TestContainerTest, UnusedContainerIsQuiet) {
  auto log = std::make_shared<EventLog>();
  {
    TestContainer<t::DedupBase> c{{.observer = log}};
    c.real<t::IStore>();
    c.strict<t::IAudit>();
  }
  EXPECT_TRUE(log->events().empty());
}

TEST(TestContainerTest, FailedRealNodeKeepsOthersUsable) {
  auto log = std::make_shared<EventLog>();
  {
    TestContainer<t::DedupBase> c{{.observer = log}};
    EXPECT_THROW(c.get<t::IThrows>(), di::StartupError);
    EXPECT_THROW(c.get<t::IThrows>(), di::StartupError);
    EXPECT_FALSE(c.get<t::IDeduper>().isDuplicate(1));
  }
  EXPECT_EQ(log->count("destroyed di_testc::IDeduper"), 1u);
  EXPECT_EQ(log->count("destroyed di_testc::IThrows"), 0u);
}

TEST(TestContainerTest, TeardownRunsOnceInReverse) {
  auto log = std::make_shared<EventLog>();
  {
    TestContainer<t::DedupBase> c{{.observer = log}};
    c.real<t::IStore>();
    c.get<t::IDeduper>();
  }
  const auto events = log->events();
  for (const char* key : {"IStore", "IAudit", "IClock", "IDeduper"}) {
    EXPECT_EQ(log->count(std::string("destroyed di_testc::") + key), 1u) << key;
  }
  for (const char* key : {"IStore", "IAudit", "IClock"}) {
    EXPECT_LT(
        at(events, "destroyed di_testc::IDeduper"),
        at(events, std::string("destroyed di_testc::") + key))
        << key;
  }
}

TEST(TestContainerTest, MockOfCoCleanupTypeHasNoAsyncTeardown) {
  auto log = std::make_shared<EventLog>();
  {
    TestContainer<t::DedupBase> c{{.observer = log}};
    c.get<t::IDeduper>();
  }
  EXPECT_EQ(log->count("destroyed di_testc::IStore"), 1u);
  EXPECT_EQ(log->count("cleanup di_testc::IStore"), 0u);
}

TEST(TestContainerTest, RealCoCleanupIsAwaited) {
  auto log = std::make_shared<EventLog>();
  {
    TestContainer<t::DedupBase> c{{.observer = log}};
    c.real<t::IStore>();
    c.get<t::IDeduper>();
  }
  EXPECT_EQ(log->count("cleanup di_testc::IStore"), 1u);
}

TEST(TestContainerTest, StopErrorIsATestFailure) {
  EXPECT_NONFATAL_FAILURE(
      {
        TestContainer<t::DedupBase> c;
        c.get<t::IFailingCleanup>();
      },
      "flush failed");
}

// A mocked node has no dependencies in the test's graph.
TEST(TestContainerTest, TeardownEventsCarryTheTestGraph) {
  auto log = std::make_shared<TeardownGraphLog>();
  {
    TestContainer<t::DedupAllMockedBase> c{{.observer = log}};
    c.get<t::IDeduper>();
  }
  for (const auto& edge : log->edges) {
    EXPECT_FALSE(edge.starts_with("di_testc::IDeduper ->")) << edge;
  }
  log->edges.clear();
  {
    TestContainer<t::DedupBase> real{{.observer = log}};
    real.get<t::IDeduper>();
  }
  EXPECT_NE(
      std::find(
          log->edges.begin(),
          log->edges.end(),
          "di_testc::IDeduper -> di_testc::IStore"),
      log->edges.end());
}

TEST(TestContainerTest, DefaultsFillInstances) {
  TestContainer<t::ConfigBase> c;
  EXPECT_EQ(c.get<t::IUser>().configName(), "test");
}

TEST(TestContainerTest, ProvideReplacesTheDefault) {
  TestContainer<t::ConfigBase> c;
  c.provide(t::Config{"mine"});
  EXPECT_EQ(c.get<t::IUser>().configName(), "mine");
}

TEST(TestContainerTest, ProvidedInstanceWithoutDefault) {
  TestContainer<t::NoDefaultBase> c;
  c.provide(t::Config{"given"});
  EXPECT_EQ(c.get<t::IUser>().configName(), "given");
}

TEST(TestContainerTest, MissingInstanceNamesTheRequesterPath) {
  TestContainer<t::NoDefaultBase> c;
  try {
    c.get<t::IUser>();
    FAIL() << "a missing Instance must throw";
  } catch (const std::logic_error& e) {
    EXPECT_EQ(
        std::string(e.what()),
        "di: no value for Instance `di_testc::Config`\n"
        "  path: `di_testc::IUser` -> `di_testc::IConfigured` -> "
        "`di_testc::Config`\n"
        "  fix:  `c.provide(di_testc::Config{...})`, or add a "
        "`di::testing::Defaults<&f>` to the base");
  }
}

TEST(TestContainerTest, ProvideAfterFirstGetThrows) {
  TestContainer<t::ConfigBase> c;
  c.get<t::IUser>();
  EXPECT_THROW(c.provide(t::Config{"late"}), std::logic_error);
}

TEST(TestContainerTest, OverrideReachesATransitiveDependency) {
  TestContainer<t::GroupBase> c;
  c.override<t::IGroupStore>(std::make_shared<t::FakeGroupStore>());
  EXPECT_EQ(c.get<t::ITop>().total(), 4);
}

TEST(TestContainerTest, GroupOverrideServesEveryKeyWithOneObject) {
  TestContainer<t::GroupBase> c;
  const auto fake = std::make_shared<t::FakeGroupStore>();
  c.override<t::IGroupStore, t::IGroupReadable>(fake);
  const auto& reader = c.get<t::IReader>();
  EXPECT_EQ(reader.store(), static_cast<const t::IGroupStore*>(fake.get()));
  EXPECT_EQ(
      reader.readable(), static_cast<const t::IGroupReadable*>(fake.get()));
}

TEST(TestContainerTest, AliasesFollowAnOverriddenKey) {
  TestContainer<t::GroupBase> c;
  const auto fake = std::make_shared<t::FakeGroupStore>();
  c.override<t::IGroupStore>(fake);
  EXPECT_EQ(
      c.get<t::IReader>().readable(),
      static_cast<const t::IGroupReadable*>(fake.get()));
}

TEST(TestContainerTest, PerKeyOverrideSplitsTheGroup) {
  TestContainer<t::GroupBase> c;
  c.override<t::IGroupReadable, di::PerKey>(
      std::make_shared<t::FakeReadable>());
  EXPECT_CALL(c.mock<t::IGroupStore>(), value()).WillOnce(Return(3));
  EXPECT_EQ(c.get<t::ITop>().total(), 8);
}

TEST(TestContainerTest, PerKeyOverrideOfOwnerWithRealSiblingThrows) {
  TestContainer<t::GroupRealReadableBase> c;
  c.override<t::IGroupStore, di::PerKey>(std::make_shared<t::FakeGroupStore>());
  EXPECT_THROW(c.get<t::ITop>(), std::logic_error);
}

TEST(TestContainerTest, OverrideAfterFirstGetThrows) {
  TestContainer<t::GroupBase> c;
  c.get<t::ITop>();
  EXPECT_THROW(
      c.override<t::IGroupStore>(std::make_shared<t::FakeGroupStore>()),
      std::logic_error);
}

TEST(TestContainerTest, ContainersShareNoMocks) {
  TestContainer<t::DedupBase> overridden;
  TestContainer<t::DedupBase> mocked;
  struct AlwaysHas : t::IStore {
    bool has(int) const override {
      return true;
    }
  };
  overridden.override<t::IStore>(std::make_shared<AlwaysHas>());
  EXPECT_NE(&mocked.mock<t::IStore>(), nullptr);
  EXPECT_NE(&overridden.mock<t::IAudit>(), &mocked.mock<t::IAudit>());
  EXPECT_TRUE(overridden.get<t::IDeduper>().isDuplicate(1));
  EXPECT_FALSE(mocked.get<t::IDeduper>().isDuplicate(1));
}

TEST(TestContainerTest, FailedFirstResolutionIsTerminal) {
  TestContainer<t::GroupRealReadableBase> c;
  c.override<t::IGroupStore, di::PerKey>(std::make_shared<t::FakeGroupStore>());
  EXPECT_THROW(c.get<t::ITop>(), std::logic_error);
  EXPECT_THROW(
      (c.override<t::IGroupReadable, di::PerKey>(
          std::make_shared<t::FakeReadable>())),
      std::logic_error);
  EXPECT_THROW(c.get<t::ITop>(), std::logic_error);
}

TEST(TestContainerTest, OverrideWithNullThrows) {
  TestContainer<t::DedupBase> c;
  EXPECT_THROW(
      c.override<t::IStore>(std::shared_ptr<t::IStore>()), std::logic_error);
}

TEST(TestContainerTest, OverrideAfterRealOrStrictThrows) {
  TestContainer<t::DedupBase> c;
  c.real<t::IStore>();
  c.strict<t::IAudit>();
  EXPECT_THROW(
      c.override<t::IStore>(std::make_shared<t::Store>()), std::logic_error);
  EXPECT_THROW(
      c.override<t::IAudit>(std::make_shared<t::Audit>()), std::logic_error);
}

TEST(TestContainerTest, MockOfAnOverriddenKeySaysSo) {
  TestContainer<t::DedupBase> c;
  c.override<t::IStore>(std::make_shared<t::Store>());
  try {
    c.mock<t::IStore>();
    FAIL() << "mock<>() of an overridden key must throw";
  } catch (const std::logic_error& e) {
    EXPECT_NE(std::string(e.what()).find("overridden"), std::string::npos)
        << e.what();
  }
}

TEST(TestContainerTest, FakeRecipeReadsBaseKeys) {
  TestContainer<t::DedupBase> c;
  c.overrideType<t::IStore, FakeStore>();
  EXPECT_TRUE(c.get<t::IDeduper>().isDuplicate(1));
}

TEST(TestContainerTest, CoFnFakeIsAwaited) {
  TestContainer<t::DedupBase> c;
  c.overrideType<t::IStore, FakeStore, di::CoFn<&makeFakeStore>>();
  EXPECT_TRUE(c.get<t::IDeduper>().isDuplicate(1));
}

TEST(TestContainerTest, AbsentKeyBecomesATestLocalMock) {
  TestContainer<t::DedupBase> c;
  c.overrideType<t::IStore, AuditedStore, di::Ctor<IAuditLog&>>();
  EXPECT_CALL(c.mock<IAuditLog>(), record(7));
  EXPECT_TRUE(c.get<t::IDeduper>().isDuplicate(7));
}

TEST(TestContainerTest, OverrideCycleThrowsCycleError) {
  TestContainer<t::DedupBase> c;
  c.overrideType<t::IStore, LoopStore, di::Ctor<t::IDeduper&>>();
  try {
    c.get<t::IDeduper>();
    FAIL() << "a cycle through a fake must throw";
  } catch (const di::CycleError& e) {
    const std::vector<std::string> path{
        "di_testc::IStore", "di_testc::IDeduper", "di_testc::IStore"};
    EXPECT_EQ(e.path, path);
    EXPECT_EQ(
        std::string(e.what()),
        "di: cycle through test overrides: `di_testc::IStore` -> "
        "`di_testc::IDeduper` -> `di_testc::IStore`");
  }
}

TEST(TestContainerTest, ConfiguredContainerMakesNoMocks) {
  const int audits = t::mockAuditsMade;
  const int auditLogs = auditLogMocksMade;
  {
    TestContainer<t::DedupBase> c;
    c.strict<t::IAudit>();
    c.overrideType<t::IStore, AuditedStore, di::Ctor<IAuditLog&>>();
  }
  EXPECT_EQ(t::mockAuditsMade, audits);
  EXPECT_EQ(auditLogMocksMade, auditLogs);
}

TEST(TestContainerTest, OverrideTypeAliasesFollow) {
  TestContainer<t::GroupBase> c;
  c.overrideType<t::IGroupStore, t::FakeGroupStore, di::Ctor<>>();
  EXPECT_EQ(c.get<t::ITop>().total(), 4);
}

TEST(TestContainerTest, OverrideTypeAliasesFollowWithARealSibling) {
  TestContainer<t::GroupRealReadableBase> c;
  c.overrideType<t::IGroupStore, t::FakeGroupStore, di::Ctor<>>();
  EXPECT_EQ(c.get<t::ITop>().total(), 4);
}

TEST(TestContainerTest, StrictTestLocalMock) {
  TestContainer<t::DedupBase> c;
  c.overrideType<t::IStore, AuditedStore, di::Ctor<IAuditLog&>>();
  c.strict<IAuditLog>();
  auto& deduper = c.get<t::IDeduper>();
  EXPECT_NONFATAL_FAILURE(
      deduper.isDuplicate(7), "Uninteresting mock function call");
}

TEST(TestContainerTest, OverrideTypeAfterRealThrows) {
  TestContainer<t::DedupBase> c;
  c.real<t::IStore>();
  EXPECT_THROW((c.overrideType<t::IStore, FakeStore>()), std::logic_error);
}

TEST(TestContainerTest, MockOfAFakedKeySaysSo) {
  TestContainer<t::DedupBase> c;
  c.overrideType<t::IStore, FakeStore>();
  try {
    c.mock<t::IStore>();
    FAIL() << "mock<>() of a faked key must throw";
  } catch (const std::logic_error& e) {
    EXPECT_NE(std::string(e.what()).find("overridden"), std::string::npos)
        << e.what();
  }
}
