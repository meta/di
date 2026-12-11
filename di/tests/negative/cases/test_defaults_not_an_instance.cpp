/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/Bind.h>
#include <di/testing/TestContainerImpl.h>

namespace di = facebook::di;

namespace di_diag_test {
struct Config {};
struct Other {};
inline Other makeOther() {
  return {};
}
struct Mod : di::Module<di::Instance<Config>> {};
struct Base : di::testing::TestBase<Mod, di::testing::Defaults<&makeOther>> {};
} // namespace di_diag_test

template class facebook::di::testing::TestContainer<di_diag_test::Base>;
