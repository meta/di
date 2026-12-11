/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/ContainerImpl.h>
#include <di/Unit.h>

namespace di = facebook::di;

namespace di_diag_test {
struct IA {
  virtual ~IA() = default;
};
struct IB {
  virtual ~IB() = default;
};
class A;
class B;
struct UnitA : di::Module<
                   di::Bind<IA, A, di::Ctor<IB&>>,
                   di::Export<IA, A, di::Needs<IB>>> {};
struct UnitB : di::Module<
                   di::Bind<IB, B, di::Ctor<IA&>>,
                   di::Export<IB, B, di::Needs<IA>>> {};
struct App : di::Module<UnitA, UnitB> {};
} // namespace di_diag_test

template class facebook::di::Container<di_diag_test::App>;
