/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// The type adapter: impls instantiated from policies bound with
// di::BindType. TemplateModules.cpp is the owner TU.

#include <di/Bind.h>
#include <di/Container.h>
#include <di/Fwd.h>
#include <di/Module.h>
#include <di/testing/TestContainer.h>

namespace di_template_test {

namespace di = facebook::di;

struct Config {
  int seed = 1;
};

struct IRateLimiter {
  virtual ~IRateLimiter() = default;
  virtual int now() const = 0;
};
struct IBurstLimiter {
  virtual ~IBurstLimiter() = default;
  virtual int now() const = 0;
};

// Policy keys: names, never objects.
struct ClockPolicy;
struct RngPolicy;

// Policies: static members only, so no virtual call reaches them.
struct SystemClock {
  static int now() {
    return 1000;
  }
};
struct FakeClock {
  static int now() {
    return 7;
  }
};
struct OtherClock {
  static int now() {
    return 42;
  }
};
struct Rng {};

template <class Clock, class R>
class TokenBucket : public IRateLimiter {
 public:
  explicit TokenBucket(const Config&) {}
  int now() const override {
    return Clock::now();
  }
};
template <class Clock>
class SlowBurst : public IBurstLimiter {
 public:
  int now() const override {
    return Clock::now() + 1;
  }
};
template <class Clock>
class Burst : public IBurstLimiter {
 public:
  Burst() = default;
  int now() const override {
    return Clock::now();
  }
};

struct LimiterModule
    : di::Module<
          di::BindType<ClockPolicy, SystemClock>,
          di::BindType<RngPolicy, Rng>,
          di::Instance<Config>,
          di::Bind<
              IRateLimiter,
              di::Template<TokenBucket, ClockPolicy, RngPolicy>,
              di::Ctor<const Config&>>,
          di::SyncOnly> {};
struct FakeClockHarness
    : di::Module<LimiterModule, di::Override<ClockPolicy, FakeClock>> {};

// Two templates share one policy.
struct TwoLimiters : di::Module<
                         LimiterModule,
                         di::Bind<
                             IBurstLimiter,
                             di::Template<Burst, ClockPolicy>,
                             di::Ctor<>>> {};
struct TwoLimitersHarness
    : di::Module<TwoLimiters, di::Override<ClockPolicy, FakeClock>> {};

// A scope binds its own policies, apart from the enclosing module's.
struct Request {
  int id = 0;
};
struct RequestScope
    : di::Module<
          di::BindType<ClockPolicy, FakeClock>,
          di::Bind<IBurstLimiter, di::Template<Burst, ClockPolicy>, di::Ctor<>>,
          di::Instance<Request>> {};
using RequestFactory = di::ScopeFactory<RequestScope(Request)>;
struct ScopedLimiters : di::Module<LimiterModule, di::Scope<RequestScope>> {};
// An enclosing override puts a template in a scope that has none: the scope's
// policies instantiate it.
struct PlainScope : di::Module<
                        di::BindType<ClockPolicy, FakeClock>,
                        di::Bind<IBurstLimiter, Burst<FakeClock>, di::Ctor<>>,
                        di::Instance<Request>> {};
using PlainFactory = di::ScopeFactory<PlainScope(Request)>;
struct ScopedHarness : di::Module<
                           LimiterModule,
                           di::Scope<PlainScope>,
                           di::Override<
                               IBurstLimiter,
                               di::Template<SlowBurst, ClockPolicy>,
                               di::Ctor<>>> {};
// An enclosing module's policy override reaches the scope's templates too.
struct ScopedLimitersHarness
    : di::Module<ScopedLimiters, di::Override<ClockPolicy, OtherClock>> {};
// Only the scope binds the policy; an enclosing harness still overrides it.
struct BareRoot : di::Module<di::Scope<RequestScope>, di::SyncOnly> {};
struct BareRootHarness
    : di::Module<BareRoot, di::Override<ClockPolicy, OtherClock>> {};
// A template an enclosing override puts in a scope uses a policy only the
// scope binds.
struct BarePlainHarness : di::Module<
                              di::Scope<PlainScope>,
                              di::Override<
                                  IBurstLimiter,
                                  di::Template<SlowBurst, ClockPolicy>,
                                  di::Ctor<>>,
                              di::SyncOnly> {};
// A scope's template names a policy only the enclosing module binds.
struct InheritingScope
    : di::Module<
          di::Bind<IBurstLimiter, di::Template<Burst, ClockPolicy>, di::Ctor<>>,
          di::Instance<Request>> {};
using InheritingFactory = di::ScopeFactory<InheritingScope(Request)>;
struct InheritedLimiters
    : di::Module<LimiterModule, di::Scope<InheritingScope>> {};
struct InheritedHarness
    : di::Module<InheritedLimiters, di::Override<ClockPolicy, FakeClock>> {};

struct LimiterTestBase : di::testing::TestBase<LimiterModule> {};

} // namespace di_template_test

extern template class facebook::di::Container<di_template_test::LimiterModule>;
extern template class facebook::di::Container<
    di_template_test::FakeClockHarness>;
extern template class facebook::di::Container<di_template_test::TwoLimiters>;
extern template class facebook::di::Container<
    di_template_test::TwoLimitersHarness>;
extern template class facebook::di::Container<di_template_test::ScopedLimiters>;
extern template class facebook::di::Container<di_template_test::ScopedHarness>;
extern template class facebook::di::Container<
    di_template_test::ScopedLimitersHarness>;
extern template class facebook::di::Container<
    di_template_test::BareRootHarness>;
extern template class facebook::di::Container<
    di_template_test::BarePlainHarness>;
extern template class facebook::di::Container<
    di_template_test::InheritedLimiters>;
extern template class facebook::di::Container<
    di_template_test::InheritedHarness>;
extern template class facebook::di::testing::TestContainer<
    di_template_test::LimiterTestBase>;
