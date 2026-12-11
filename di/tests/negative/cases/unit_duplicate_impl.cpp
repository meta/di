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
struct IA2 {
  virtual ~IA2() = default;
};
class Shared;
struct UnitA
    : di::Module<di::Bind<IA, Shared, di::Ctor<>>, di::Export<IA, Shared>> {};
struct UnitB
    : di::Module<di::Bind<IA2, Shared, di::Ctor<>>, di::Export<IA2, Shared>> {};
struct App : di::Module<UnitA, UnitB> {};
} // namespace di_diag_test

template class facebook::di::Container<di_diag_test::App>;
