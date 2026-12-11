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
struct FakeClock {};
template <class Clock>
struct Bucket : IRateLimiter {};
struct App
    : di::Module<
          di::Bind<IRateLimiter, di::Template<Bucket, ClockPolicy>, di::Ctor<>>,
          di::Override<ClockPolicy, FakeClock>> {};
} // namespace di_diag_test

template class facebook::di::Container<di_diag_test::App>;
