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
struct IBar {
  virtual ~IBar() = default;
};
struct Bar : IBar {
  explicit Bar(IFoo&) {}
};
struct Inner
    : di::Module<di::Bind<IFoo, Foo, di::Ctor<>>, di::Export<IFoo, Foo>> {};
struct Outer : di::Module<
                   Inner,
                   di::Bind<IBar, Bar, di::Ctor<IFoo&>>,
                   di::Export<IBar, Bar, di::Needs<IFoo>>> {};
} // namespace di_diag_test

template class facebook::di::Unit<di_diag_test::Outer>;
