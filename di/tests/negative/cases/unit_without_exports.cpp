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
struct Foo : IFoo {};
struct Plain : di::Module<di::Bind<IFoo, Foo, di::Ctor<>>> {};
} // namespace di_diag_test

template class facebook::di::Unit<di_diag_test::Plain>;
