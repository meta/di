/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <typeinfo>

#include <di/Scope.h>
#include <di/testing/TestContainer.h>
#include <di/tests/TemplateModules.h>
#include <folly/portability/GTest.h>

namespace di = facebook::di;
namespace t = di_template_test;

TEST(TemplateTest, BindsTheInstantiatedImpl) {
  di::Container<t::LimiterModule> c{di::provide(t::Config{})};
  c.build();
  const t::IRateLimiter& limiter = c.get<t::IRateLimiter>();
  EXPECT_EQ(typeid(limiter), typeid(t::TokenBucket<t::SystemClock, t::Rng>));
  EXPECT_EQ(limiter.now(), 1000);
}

TEST(TemplateTest, HarnessOverrideSwapsTheType) {
  di::Container<t::FakeClockHarness> c{di::provide(t::Config{})};
  c.build();
  const t::IRateLimiter& limiter = c.get<t::IRateLimiter>();
  EXPECT_EQ(typeid(limiter), typeid(t::TokenBucket<t::FakeClock, t::Rng>));
  EXPECT_EQ(limiter.now(), 7);
}

TEST(TemplateTest, HarnessOverrideSwapsEveryUse) {
  di::Container<t::TwoLimitersHarness> c{di::provide(t::Config{})};
  c.build();
  EXPECT_EQ(c.get<t::IRateLimiter>().now(), 7);
  EXPECT_EQ(c.get<t::IBurstLimiter>().now(), 7);
  di::Container<t::TwoLimiters> production{di::provide(t::Config{})};
  production.build();
  EXPECT_EQ(production.get<t::IBurstLimiter>().now(), 1000);
}

TEST(TemplateTest, ScopeResolvesItsOwnPolicies) {
  di::Container<t::ScopedLimiters> c{di::provide(t::Config{})};
  c.build();
  auto s = c.get<t::RequestFactory>().enter(t::Request{1});
  const t::IBurstLimiter& scoped = s.get<t::IBurstLimiter>();
  EXPECT_EQ(typeid(scoped), typeid(t::Burst<t::FakeClock>));
  EXPECT_EQ(c.get<t::IRateLimiter>().now(), 1000);
}

TEST(TemplateTest, OverrideIntoAScopeUsesTheScopesPolicies) {
  di::Container<t::ScopedHarness> c{di::provide(t::Config{})};
  c.build();
  auto s = c.get<t::PlainFactory>().enter(t::Request{1});
  const t::IBurstLimiter& scoped = s.get<t::IBurstLimiter>();
  EXPECT_EQ(typeid(scoped), typeid(t::SlowBurst<t::FakeClock>));
}

TEST(TemplateTest, EnclosingPolicyOverrideReachesScopeTemplates) {
  di::Container<t::ScopedLimitersHarness> c{di::provide(t::Config{})};
  c.build();
  auto s = c.get<t::RequestFactory>().enter(t::Request{1});
  const t::IBurstLimiter& scoped = s.get<t::IBurstLimiter>();
  EXPECT_EQ(typeid(scoped), typeid(t::Burst<t::OtherClock>));
  EXPECT_EQ(c.get<t::IRateLimiter>().now(), 42);
}

TEST(TemplateTest, EnclosingOverrideOfAPolicyOnlyAScopeBinds) {
  di::Container<t::BareRootHarness> c;
  c.build();
  auto s = c.get<t::RequestFactory>().enter(t::Request{1});
  const t::IBurstLimiter& scoped = s.get<t::IBurstLimiter>();
  EXPECT_EQ(typeid(scoped), typeid(t::Burst<t::OtherClock>));
}

TEST(TemplateTest, OverrideIntoAScopeUsesAPolicyOnlyTheScopeBinds) {
  di::Container<t::BarePlainHarness> c;
  c.build();
  auto s = c.get<t::PlainFactory>().enter(t::Request{1});
  const t::IBurstLimiter& scoped = s.get<t::IBurstLimiter>();
  EXPECT_EQ(typeid(scoped), typeid(t::SlowBurst<t::FakeClock>));
}

TEST(TemplateTest, ScopeInheritsEnclosingPolicies) {
  di::Container<t::InheritedLimiters> c{di::provide(t::Config{})};
  c.build();
  auto s = c.get<t::InheritingFactory>().enter(t::Request{1});
  const t::IBurstLimiter& scoped = s.get<t::IBurstLimiter>();
  EXPECT_EQ(typeid(scoped), typeid(t::Burst<t::SystemClock>));

  di::Container<t::InheritedHarness> harness{di::provide(t::Config{})};
  harness.build();
  auto h = harness.get<t::InheritingFactory>().enter(t::Request{1});
  const t::IBurstLimiter& overridden = h.get<t::IBurstLimiter>();
  EXPECT_EQ(typeid(overridden), typeid(t::Burst<t::FakeClock>));
}

TEST(TemplateTest, TestContainerBuildsTheInstantiatedImpl) {
  di::testing::TestContainer<t::LimiterTestBase> c;
  c.provide(t::Config{});
  const t::IRateLimiter& limiter = c.get<t::IRateLimiter>();
  EXPECT_EQ(typeid(limiter), typeid(t::TokenBucket<t::SystemClock, t::Rng>));
}
