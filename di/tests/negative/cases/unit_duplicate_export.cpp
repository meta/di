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
class A1;
class A2;
struct UnitA : di::Module<di::Bind<IA, A1, di::Ctor<>>, di::Export<IA, A1>> {};
struct UnitB : di::Module<di::Bind<IA, A2, di::Ctor<>>, di::Export<IA, A2>> {};
struct App : di::Module<UnitA, UnitB> {};
} // namespace di_diag_test

template class facebook::di::Container<di_diag_test::App>;
