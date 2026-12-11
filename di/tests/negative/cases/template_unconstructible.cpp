/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/ContainerImpl.h>

namespace di = facebook::di;

namespace di_diag_test {
struct Config {};
struct IRateLimiter {
  virtual ~IRateLimiter() = default;
};
struct ClockPolicy;
struct SystemClock {
  using Input = Config;
};
// The fake clock's bucket is built from an int, not a Config.
struct FakeClock {
  using Input = int;
};
template <class Clock>
struct Bucket : IRateLimiter {
  explicit Bucket(const typename Clock::Input&) {}
};
struct Base : di::Module<
                  di::BindType<ClockPolicy, SystemClock>,
                  di::Instance<Config>,
                  di::Bind<
                      IRateLimiter,
                      di::Template<Bucket, ClockPolicy>,
                      di::Ctor<const Config&>>> {};
struct App : di::Module<Base, di::Override<ClockPolicy, FakeClock>> {};
} // namespace di_diag_test

template class facebook::di::Container<di_diag_test::App>;
