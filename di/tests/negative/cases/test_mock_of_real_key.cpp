/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/Bind.h>
#include <di/testing/TestContainer.h>

namespace di = facebook::di;

namespace di_diag_test {
struct IClock {
  virtual ~IClock() = default;
};
struct Clock : IClock {};
struct MockClock : IClock {};
struct Mod : di::Module<di::Bind<IClock, Clock, di::Ctor<>>> {};
struct Base : di::testing::TestBase<Mod, di::testing::Real<IClock>> {};
} // namespace di_diag_test

template <>
struct facebook::di::testing::MockFor<di_diag_test::IClock> {
  using type = di_diag_test::MockClock;
};

void use(di::testing::TestContainer<di_diag_test::Base>& c) {
  c.mock<di_diag_test::IClock>();
}
