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
struct RngPolicy;
struct Rng {};
template <class Clock, class R>
struct Bucket : IRateLimiter {};
struct Limits : di::Module<di::Bind<
                    IRateLimiter,
                    di::Template<Bucket, ClockPolicy, RngPolicy>,
                    di::Ctor<>>> {};
struct App : di::Module<Limits, di::BindType<RngPolicy, Rng>> {};
} // namespace di_diag_test

template class facebook::di::Container<di_diag_test::App>;
