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
struct IC {
  virtual ~IC() = default;
};
struct Both : IA, IB, IC {};
struct Other : IA, IB, IC {};
struct Base : di::Module<
                  di::Bind<IA, Both, di::Ctor<>>,
                  di::Bind<IC, Both, di::Ctor<>>,
                  di::Alias<IB, IC>> {};
struct Harness : di::Module<Base, di::Override<IA, Other, di::Ctor<>>> {};
} // namespace di_diag_test

void construct() {
  di::Container<di_diag_test::Harness> c;
}
