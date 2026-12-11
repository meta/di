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
struct IFoo {
  virtual ~IFoo() = default;
};
struct FooA : IFoo {};
struct FooB : IFoo {};
bool flag();
struct Mod : di::Module<di::Bind<
                 IFoo,
                 di::Select<
                     &flag,
                     di::Alt<FooA, di::Ctor<>>,
                     di::Alt<FooB, di::Ctor<>>>>> {};
struct Base : di::testing::TestBase<Mod> {};
} // namespace di_diag_test

void use(di::testing::TestContainer<di_diag_test::Base>& c) {
  c.mock<di::SelectorOf<di_diag_test::IFoo>>();
}
