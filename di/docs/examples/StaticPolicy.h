/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Guide 12: swap a static policy such as a clock.

#include <cstdint>

#include <di/Bind.h>
#include <di/Container.h>
#include <di/Module.h>

namespace policy {

namespace di = facebook::di;

// [doc:template]
// The rate limiter takes its clock as a template parameter: calls to
// Clock::nowMs() are static, inlined, and never virtual.
struct IRateLimiter {
  virtual ~IRateLimiter() = default;
  virtual bool allow() = 0;
};

template <class Clock>
class TokenBucket : public IRateLimiter {
 public:
  bool allow() override {
    const std::int64_t now = Clock::nowMs();
    const bool allowed = now - last_ >= 1000;
    if (allowed) {
      last_ = now;
    }
    return allowed;
  }

 private:
  std::int64_t last_ = -1000;
};

struct SystemClock {
  static std::int64_t nowMs() {
    return 1700000000000;
  }
};

// A policy key: a name, never an object.
struct ClockPolicy;

struct LimiterModule : di::Module<
                           di::BindType<ClockPolicy, SystemClock>,
                           di::Bind<
                               IRateLimiter,
                               di::Template<TokenBucket, ClockPolicy>,
                               di::Ctor<>>,
                           di::SyncOnly> {};
// [/doc:template]

// [doc:harness]
// Tests freeze time by swapping the type, not by mocking a virtual clock.
struct FrozenClock {
  static std::int64_t nowMs() {
    return 0;
  }
};

struct FrozenTimeHarness
    : di::Module<LimiterModule, di::Override<ClockPolicy, FrozenClock>> {};
// [/doc:harness]

} // namespace policy

extern template class facebook::di::Container<policy::LimiterModule>;
extern template class facebook::di::Container<policy::FrozenTimeHarness>;
