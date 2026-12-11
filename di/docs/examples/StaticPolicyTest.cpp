/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/docs/examples/StaticPolicy.h>

#include <typeinfo>

#include <di/ContainerImpl.h>
#include <folly/portability/GTest.h>

template class facebook::di::Container<policy::LimiterModule>;
template class facebook::di::Container<policy::FrozenTimeHarness>;

namespace {

namespace di = facebook::di;

TEST(StaticPolicy, ProductionUsesTheSystemClock) {
  di::Container<policy::LimiterModule> c;
  c.build();
  policy::IRateLimiter& limiter = c.get<policy::IRateLimiter>();
  EXPECT_EQ(typeid(limiter), typeid(policy::TokenBucket<policy::SystemClock>));
}

TEST(StaticPolicy, HarnessFreezesTime) {
  di::Container<policy::FrozenTimeHarness> c;
  c.build();
  policy::IRateLimiter& limiter = c.get<policy::IRateLimiter>();
  EXPECT_EQ(typeid(limiter), typeid(policy::TokenBucket<policy::FrozenClock>));
  EXPECT_TRUE(limiter.allow());
  // Time does not move, so the bucket never refills.
  EXPECT_FALSE(limiter.allow());
}

} // namespace
