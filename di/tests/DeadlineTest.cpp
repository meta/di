/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <string>
#include <thread>

#include <di/ContainerImpl.h>
#include <di/Errors.h>
#include <di/tests/AsyncTestModules.h>
#include <folly/coro/BlockingWait.h>
#include <folly/coro/Cleanup.h>
#include <folly/coro/GtestHelpers.h>
#include <folly/coro/Task.h>
#include <folly/coro/safe/NowTask.h>
#include <folly/portability/GTest.h>

namespace t = di_async_test;
namespace di = facebook::di;

namespace di_deadline_test {
// A legacy destructor that blocks well past any teardown deadline, on the
// container's blocking pool.
struct StuckDestructor {
  explicit StuckDestructor(const t::Probe&) {}
  ~StuckDestructor() {
    std::this_thread::sleep_for(std::chrono::seconds(5));
  }
};
struct StuckBlockingModule : di::Module<
                                 di::Instance<t::Probe>,
                                 di::Bind<
                                     StuckDestructor,
                                     StuckDestructor,
                                     di::Ctor<const t::Probe&>,
                                     di::Blocking>> {};
} // namespace di_deadline_test

template class facebook::di::Container<di_deadline_test::StuckBlockingModule>;
using std::chrono::milliseconds;

namespace {

std::size_t count(const t::Probe& probe, const std::string& line) {
  const auto& log = probe.state->log;
  return static_cast<std::size_t>(std::count(log.begin(), log.end(), line));
}

// Builds, then tears down, a container of M with the given options.
template <class M>
void buildAndTearDown(di::BuildOptions options) {
  t::Probe probe;
  di::Container<M> c{di::provide(probe)};
  folly::coro::blockingWait([&]() -> folly::coro::now_task<void> {
    co_await c.co_build(std::move(options));
    co_await folly::coro::co_cleanup(std::move(c));
  }());
}

} // namespace

CO_TEST(DeadlineTest, BuildDeadlineFailsAndRollsBack) {
  t::Probe probe;
  di::Container<t::CancellableModule> c{di::provide(probe)};
  auto result = co_await folly::coro::co_awaitTry(
      c.co_build({.buildDeadline = milliseconds(50)}));
  const auto* error = result.tryGetExceptionObject<di::StartupError>();
  CO_ASSERT_NE(error, nullptr);
  EXPECT_NE(error->primary.get_exception<di::DeadlineExceeded>(), nullptr);
  EXPECT_EQ(error->failingKey, "");
  EXPECT_EQ(count(probe, "cancelled 1"), 1u);
  EXPECT_EQ(count(probe, "-0"), 1u);
}

TEST(DeadlineDeathTest, TeardownDeadlineAborts) {
  EXPECT_DEATH(
      buildAndTearDown<t::SleepyModule>({.teardownDeadline = milliseconds(50)}),
      "tearing down .* exceeded its 50ms deadline; still running: "
      "`di_async_test::I<1>` on `folly::StrandExecutor` "
      "\\(thread [1-9][0-9]*\\)");
}

TEST(DeadlineDeathTest, TeardownDeadlineNamesTheBlockingPool) {
  EXPECT_DEATH(
      buildAndTearDown<di_deadline_test::StuckBlockingModule>(
          {.teardownDeadline = milliseconds(50)}),
      "tearing down .* exceeded its 50ms deadline; still running: "
      "`di_deadline_test::StuckDestructor` on "
      "`folly::CPUThreadPoolExecutor` \\(thread [1-9][0-9]*\\)");
}

TEST(DeadlineDeathTest, BackgroundIgnoringCancellationAbortsTeardown) {
  EXPECT_DEATH(
      buildAndTearDown<t::StubbornBackgroundModule>(
          {.teardownDeadline = milliseconds(50)}),
      "tearing down .* exceeded its 50ms deadline; still running: "
      "`di_async_test::I<3>`");
}

TEST(DeadlineDeathTest, RollbackDeadlineAborts) {
  EXPECT_DEATH(
      ({
        t::Probe probe;
        probe.state->failAt = 5;
        di::Container<t::StubbornRollbackModule> c{di::provide(probe)};
        folly::coro::blockingWait(
            c.co_build({.rollbackDeadline = milliseconds(50)}));
      }),
      "rolling back .* exceeded its 50ms deadline; still running: "
      "`di_async_test::I<4>`");
}

// The strand is blocked, so the build deadline cannot start the rollback;
// the bound on both still holds.
TEST(DeadlineDeathTest, BlockedBuildAbortsAfterBothDeadlines) {
  EXPECT_DEATH(
      buildAndTearDown<t::HungBuildModule>(
          {.buildDeadline = milliseconds(50),
           .rollbackDeadline = milliseconds(50)}),
      "building and rolling back .* exceeded its 100ms deadline; still "
      "running: `di_async_test::I<9>`");
}
