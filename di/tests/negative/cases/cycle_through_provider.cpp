/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/ContainerImpl.h>

namespace di = facebook::di;

namespace di_diag_test {
struct IA {
  virtual ~IA() = default;
};
struct IB {
  virtual ~IB() = default;
};
struct A : IA {
  explicit A(di::Provider<IB>) {}
};
struct B : IB {
  explicit B(IA&) {}
};
struct Mod : di::Module<
                 di::Bind<IA, A, di::Ctor<di::Provider<IB>>>,
                 di::Bind<IB, B, di::Ctor<IA&>>> {};
} // namespace di_diag_test

template class facebook::di::Container<di_diag_test::Mod>;
