/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/ContainerImpl.h>

namespace di = facebook::di;

namespace di_diag_test {
struct IA {
  virtual ~IA() = default;
};
struct IB {
  virtual ~IB() = default;
};
struct Both : IA, IB {};
struct Other : IA, IB {};
struct Base : di::Module<di::Bind<IA, Both, di::Ctor<>>> {};
struct Inner : di::Module<Base, di::Override<IA, Other, di::Ctor<>>> {};
struct Outer : di::Module<Inner, di::Override<IA, Both, di::Ctor<>>> {};
} // namespace di_diag_test

void construct() {
  di::Container<di_diag_test::Outer> c;
}
