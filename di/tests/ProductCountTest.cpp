/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <memory>
#include <thread>

#include <di/detail/Factory.h>
#include <folly/coro/BlockingWait.h>
#include <folly/portability/GTest.h>

using facebook::di::detail::ProductCount;

// The last product released on another thread while teardown stops the count:
// once co_stop() completes, the count may be destroyed at once, so release()
// must not touch it after it let the stop through. Meaningful under ASAN/TSAN.
TEST(ProductCountTest, CountDestroyedRightAfterStopWhileReleasing) {
  constexpr int kRounds = 20000;
  for (int i = 0; i < kRounds; ++i) {
    auto count = std::make_unique<ProductCount>();
    ASSERT_TRUE(count->acquire());
    std::thread releaser([&] { count->release(); });
    folly::coro::blockingWait(count->co_stop());
    count.reset();
    releaser.join();
  }
}

TEST(ProductCountTest, StoppedCountRefusesProducts) {
  ProductCount count;
  folly::coro::blockingWait(count.co_stop());
  EXPECT_FALSE(count.acquire());
}
