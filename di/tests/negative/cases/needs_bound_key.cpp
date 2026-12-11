/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/UnitImpl.h>

namespace di = facebook::di;

namespace di_diag_test {
struct IClock {
  virtual ~IClock() = default;
};
struct Clock : IClock {};
struct IFoo {
  virtual ~IFoo() = default;
};
struct Foo : IFoo {
  explicit Foo(IClock&) {}
};
struct Unit : di::Module<
                  di::Bind<IClock, Clock, di::Ctor<>>,
                  di::Bind<IFoo, Foo, di::Ctor<IClock&>>,
                  di::Export<IFoo, Foo, di::Needs<IClock>>> {};
} // namespace di_diag_test

template class facebook::di::Unit<di_diag_test::Unit>;
