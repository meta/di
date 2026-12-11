/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/docs/examples/Placement.h>

#include <string>
#include <vector>

#include <di/ContainerImpl.h>
#include <folly/coro/Cleanup.h>
#include <folly/coro/GtestHelpers.h>
#include <folly/portability/GTest.h>

template class facebook::di::Container<placement::NetworkModule>;
template class facebook::di::Container<placement::LegacyModule>;

namespace {

namespace di = facebook::di;

CO_TEST(Placement, OnBuildsOnTheLoop) {
  placement::Events events;
  di::Container<placement::NetworkModule> app{di::provide(events)};
  co_await app.co_build();
  co_await folly::coro::co_cleanup(std::move(app));
  const std::vector<std::string> expected{
      "built on the loop", "destroyed on the loop"};
  EXPECT_EQ(events.lines(), expected);
}

CO_TEST(Placement, BlockingConstructorDoesNotHoldUpOthers) {
  placement::Events events;
  di::Container<placement::LegacyModule> app{di::provide(events)};
  co_await app.co_build();
  co_await folly::coro::co_cleanup(std::move(app));
  // The async factory finished while the blocking constructor was still
  // sleeping off the strand.
  const std::vector<std::string> expected{
      "metrics connected",
      "legacy client connected",
      "legacy client closed on the pool"};
  EXPECT_EQ(events.lines(), expected);
}

} // namespace
