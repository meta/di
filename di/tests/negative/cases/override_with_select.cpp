/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/ContainerImpl.h>

namespace di = facebook::di;

namespace di_diag_test {
struct IFoo {
  virtual ~IFoo() = default;
};
struct FooA : IFoo {};
struct FooB : IFoo {};
inline bool flag() {
  return true;
}
using FooSelect =
    di::Select<&flag, di::Alt<FooA, di::Ctor<>>, di::Alt<FooB, di::Ctor<>>>;
struct FooC : IFoo {};
struct Plain : di::Module<di::Bind<IFoo, FooC, di::Ctor<>>> {};
struct App : di::Module<Plain, di::Override<IFoo, FooSelect>> {};
} // namespace di_diag_test

template class facebook::di::Container<di_diag_test::App>;
