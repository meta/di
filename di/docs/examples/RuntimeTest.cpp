/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/docs/examples/Runtime.h>

#include <di/ContainerImpl.h>
#include <folly/coro/Cleanup.h>
#include <folly/coro/GtestHelpers.h>
#include <folly/portability/GTest.h>

template class facebook::di::Container<runtime::RouterModule>;
template class facebook::di::Container<runtime::JobModule>;
template class facebook::di::Container<runtime::SchedulerModule>;

namespace {

namespace di = facebook::di;

CO_TEST(Runtime, FactoryMakesOnePerCall) {
  di::Container<runtime::RouterModule> c;
  co_await c.co_build();
  {
    // [doc:open]
    auto& router = c.get<runtime::Router>();
    di::Owned<runtime::IConnection> a = router.open("db1");
    di::Owned<runtime::IConnection> b = router.open("db2");
    // [/doc:open]
    EXPECT_EQ(a->describe(), "db1 via pool 9");
    EXPECT_EQ(b->describe(), "db2 via pool 9");
    EXPECT_NE(a.get(), b.get());
  }
  // Both connections are released above, so the factory's teardown has
  // nothing to wait for.
  co_await folly::coro::co_cleanup(std::move(c));
}

TEST(Runtime, TransientGivesEveryRequesterItsOwn) {
  di::Container<runtime::JobModule> c;
  c.build();
  EXPECT_NE(
      c.get<runtime::IngestJob>().trace(), c.get<runtime::ExportJob>().trace());
}

TEST(Runtime, ProviderReadsTheContainersObject) {
  di::Container<runtime::SchedulerModule> c;
  c.build();
  EXPECT_EQ(c.get<runtime::Scheduler>().runJob(), "job read rows");
}

} // namespace
