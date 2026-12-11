/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/Bind.h>
#include <di/testing/TestBase.h>

namespace di = facebook::di;

namespace di_diag_test {
struct IStore {
  virtual ~IStore() = default;
};
struct Store : IStore {};
struct IStroe {};
struct Mod : di::Module<di::Bind<IStore, Store, di::Ctor<>>> {};
struct Base : di::testing::TestBase<Mod, di::testing::Real<IStroe>> {};
} // namespace di_diag_test

di_diag_test::Base base;
