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
struct First : di::Module<di::Bind<IFoo, FooSelect>> {};
struct Second : di::Module<di::Bind<IFoo, FooSelect>> {};
struct App : di::Module<First, Second> {};
} // namespace di_diag_test

template class facebook::di::Container<di_diag_test::App>;
