/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/ContainerImpl.h>

namespace di = facebook::di;

namespace di_diag_test {
struct IRateLimiter {
  virtual ~IRateLimiter() = default;
};
struct ClockPolicy;
struct SystemClock {};
struct FakeClock {};
struct OtherClock {};
template <class Clock>
struct Bucket : IRateLimiter {};
struct Base : di::Module<
                  di::BindType<ClockPolicy, SystemClock>,
                  di::Bind<
                      IRateLimiter,
                      di::Template<Bucket, ClockPolicy>,
                      di::Ctor<>>> {};
struct App : di::Module<
                 Base,
                 di::Override<ClockPolicy, FakeClock>,
                 di::Override<ClockPolicy, OtherClock>> {};
} // namespace di_diag_test

template class facebook::di::Container<di_diag_test::App>;
