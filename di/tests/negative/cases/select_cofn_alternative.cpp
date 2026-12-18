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
inline folly::coro::movable_task<std::unique_ptr<FooA>> makeFooA() {
  co_return std::make_unique<FooA>();
}
struct App : di::Module<di::Bind<
                 IFoo,
                 di::Select<
                     &flag,
                     di::Alt<FooA, di::CoFn<&makeFooA>>,
                     di::Alt<FooB, di::Ctor<>>>>> {};
} // namespace di_diag_test

template class facebook::di::Container<di_diag_test::App>;
