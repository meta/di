/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/ContainerImpl.h>

namespace di = facebook::di;

namespace di_diag_test {
struct Config {};
struct FakeConfig : Config {};
struct Base : di::Module<di::Instance<Config>> {};
struct Harness
    : di::Module<Base, di::Override<Config, FakeConfig, di::Ctor<>>> {};
} // namespace di_diag_test

void construct() {
  di::Container<di_diag_test::Harness> c{di::provide(di_diag_test::Config{})};
}
