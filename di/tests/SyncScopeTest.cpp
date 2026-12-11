/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <algorithm>
#include <atomic>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include <di/Scope.h>
#include <di/tests/SyncScopeModules.h>
#include <folly/portability/GTest.h>

namespace di = facebook::di;
namespace t = di_sync_scope_test;

namespace {

std::ptrdiff_t indexOf(const t::Log& log, const std::string& line) {
  const auto& lines = *log.lines;
  return std::find(lines.begin(), lines.end(), line) - lines.begin();
}

} // namespace

TEST(SyncScopeTest, EnterBuildsTheScope) {
  di::Container<t::App> c{di::provide(t::Log{})};
  c.build();
  auto s = c.get<t::RequestFactory>().enter(t::Request{7, nullptr});
  EXPECT_EQ(s.get<t::IHandler>().requestId(), 7);
}

TEST(SyncScopeTest, EachEnterIsFresh) {
  di::Container<t::App> c{di::provide(t::Log{})};
  c.build();
  auto& factory = c.get<t::RequestFactory>();
  auto first = factory.enter(t::Request{1, nullptr});
  auto second = factory.enter(t::Request{2, nullptr});
  EXPECT_NE(&first.get<t::IHandler>(), &second.get<t::IHandler>());
  EXPECT_EQ(first.get<t::IHandler>().requestId(), 1);
  EXPECT_EQ(second.get<t::IHandler>().requestId(), 2);
}

TEST(SyncScopeTest, ScopeReadsTheParentObject) {
  di::Container<t::App> c{di::provide(t::Log{})};
  c.build();
  auto s = c.get<t::RequestFactory>().enter(t::Request{1, nullptr});
  EXPECT_EQ(s.get<t::IHandler>().store(), &c.get<t::IStore>());
}

TEST(SyncScopeTest, HandleMovesOwnership) {
  t::Log log;
  di::Container<t::App> c{di::provide(log)};
  c.build();
  auto s = c.get<t::RequestFactory>().enter(t::Request{1, log.lines});
  const t::IHandler* handler = &s.get<t::IHandler>();
  std::map<int, di::Entered<t::RequestScope>> owned;
  // A moved-from handle is empty, and using it throws.
  // NOLINTBEGIN(bugprone-use-after-move)
  owned.emplace(1, std::move(s));
  EXPECT_FALSE(s);
  EXPECT_THROW(s.get<t::IHandler>(), std::logic_error);
  // NOLINTEND(bugprone-use-after-move)
  EXPECT_TRUE(owned.at(1));
  EXPECT_EQ(&owned.at(1).get<t::IHandler>(), handler);
  EXPECT_EQ(indexOf(log, "-Handler"), std::ssize(*log.lines));
  owned.erase(1);
  EXPECT_LT(indexOf(log, "-Handler"), std::ssize(*log.lines));
}

TEST(SyncScopeTest, TeardownOrderInsideTheScope) {
  t::Log log;
  di::Container<t::App> c{di::provide(log)};
  c.build();
  {
    auto s = c.get<t::RequestFactory>().enter(t::Request{1, log.lines});
  }
  EXPECT_LT(indexOf(log, "-Audit"), indexOf(log, "-Handler"));
  EXPECT_LT(indexOf(log, "-Handler"), indexOf(log, "-Request"));
  EXPECT_LT(indexOf(log, "-Request"), std::ssize(*log.lines));
  EXPECT_EQ(indexOf(log, "-Store"), std::ssize(*log.lines));
}

TEST(SyncScopeTest, FailedEnterRollsBack) {
  t::Log log;
  di::Container<t::App> c{di::provide(log)};
  c.build();
  auto& factory = c.get<t::RequestFactory>();
  EXPECT_THROW(factory.enter(t::Request{-1, log.lines}), std::runtime_error);
  // Built nodes go in reverse build order, then the seed.
  EXPECT_LT(indexOf(log, "-Handler"), indexOf(log, "-Request"));
  EXPECT_LT(indexOf(log, "-Request"), std::ssize(*log.lines));
  if (indexOf(log, "-Audit") < std::ssize(*log.lines)) {
    EXPECT_LT(indexOf(log, "-Audit"), indexOf(log, "-Handler"));
  }
  auto s = factory.enter(t::Request{2, nullptr});
  EXPECT_EQ(s.get<t::IHandler>().requestId(), 2);
}

TEST(SyncScopeTest, ConcurrentEntersAreIndependent) {
  di::Container<t::App> c{di::provide(t::Log{})};
  c.build();
  auto& factory = c.get<t::RequestFactory>();
  constexpr int kThreads = 8;
  constexpr int kRounds = 1000;
  std::atomic<int> mismatches{0};
  std::vector<std::thread> threads;
  for (int thread = 0; thread < kThreads; ++thread) {
    threads.emplace_back([&, thread] {
      for (int i = 0; i < kRounds; ++i) {
        const int id = thread * kRounds + i;
        auto s = factory.enter(t::Request{id, nullptr});
        if (s.get<t::IHandler>().requestId() != id) {
          ++mismatches;
        }
      }
    });
  }
  for (auto& thread : threads) {
    thread.join();
  }
  EXPECT_EQ(mismatches.load(), 0);
}

TEST(SyncScopeTest, ParentOverrideReachesScopedKey) {
  di::Container<t::Harness> c{di::provide(t::Log{})};
  c.build();
  auto s = c.get<t::RequestFactory>().enter(t::Request{7, nullptr});
  EXPECT_EQ(s.get<t::IHandler>().requestId(), -7);
}

TEST(SyncScopeTest, NestedScopeReadsAllLevels) {
  di::Container<t::App> c{di::provide(t::Log{})};
  c.build();
  auto account = c.get<t::AccountFactory>().enter(t::AccountId{5});
  auto request =
      account.get<t::AccountRequestFactory>().enter(t::Request{3, nullptr});
  const auto& handler = request.get<t::ISendHandler>();
  EXPECT_EQ(handler.session().account(), 5);
  EXPECT_EQ(&handler.session(), &account.get<t::IAccountSession>());
  EXPECT_EQ(&handler.store(), &c.get<t::IStore>());
}

TEST(SyncScopeDeathTest, EscapedScopeOutlivesContainer) {
  EXPECT_DEATH(
      {
        auto* escaped = new di::Entered<t::RequestScope>();
        di::Container<t::App> c{di::provide(t::Log{})};
        c.build();
        *escaped = c.get<t::RequestFactory>().enter(t::Request{1, nullptr});
      },
      "di: 1 live scope of `di_sync_scope_test::RequestScope` outlives its "
      "factory");
}

TEST(SyncScopeTest, ScopeReadsParentDynamicKeys) {
  di::Container<t::App> c{di::provide(t::Log{})};
  c.build();
  auto s = c.get<t::DynamicFactory>().enter(t::Request{1, nullptr});
  const auto& reader = s.get<t::DynamicReader>();
  EXPECT_EQ(reader.uniqueId, 7);
  EXPECT_EQ(reader.valueId, 7);
  EXPECT_FALSE(reader.hasMetrics);
  EXPECT_EQ(reader.store, &c.get<t::IStore>());
}

TEST(SyncScopeDeathTest, EnterRacingTeardownAbortsInsteadOfUsingFreedParents) {
  EXPECT_DEATH(
      {
        folly::Baton<> entered;
        folly::Baton<> proceed;
        auto c = std::make_unique<di::Container<t::App>>(di::provide(t::Log{}));
        c->build();
        auto factory = c->shared<t::GateFactory>();
        std::thread entering([&] {
          try {
            auto s = factory->enter(t::Gate{&entered, &proceed});
          } catch (...) {
          }
        });
        entered.wait();
        c.reset();
        proceed.post();
        entering.join();
      },
      "di: 1 live scope of `di_sync_scope_test::GateScope` outlives its "
      "factory");
}
