/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/UnitImpl.h>

namespace di = facebook::di;

namespace di_diag_test {
struct IFoo {
  virtual ~IFoo() = default;
};
struct FooA : IFoo {};
struct FooB : IFoo {};
struct Unit
    : di::Module<di::Bind<IFoo, FooB, di::Ctor<>>, di::Export<IFoo, FooA>> {};
} // namespace di_diag_test

template class facebook::di::Unit<di_diag_test::Unit>;
