/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <memory>

#include <di/Bind.h>
#include <di/testing/TestContainer.h>

namespace di = facebook::di;

namespace di_diag_test {
struct IA {
  virtual ~IA() = default;
};
struct IB {
  virtual ~IB() = default;
};
struct Both : IA, IB {};
struct FakeA : IA {};
// Two bindings of one impl: one object serves IA and IB.
struct Mod : di::Module<
                 di::Bind<IA, Both, di::Ctor<>>,
                 di::Bind<IB, Both, di::Ctor<>>> {};
struct Base : di::testing::TestBase<Mod> {};
} // namespace di_diag_test

void use(di::testing::TestContainer<di_diag_test::Base>& c) {
  c.override<di_diag_test::IA>(std::make_shared<di_diag_test::FakeA>());
}
