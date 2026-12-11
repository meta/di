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
struct IStore {
  virtual ~IStore() = default;
};
struct IReadable {
  virtual ~IReadable() = default;
};
struct Store : IStore, IReadable {};
// Implements IStore only, but IReadable follows IStore.
struct FakeStore : IStore {};
struct Mod : di::Module<
                 di::Bind<IStore, Store, di::Ctor<>>,
                 di::Alias<IReadable, IStore>> {};
struct Base : di::testing::TestBase<Mod> {};
} // namespace di_diag_test

void use(di::testing::TestContainer<di_diag_test::Base>& c) {
  c.override<di_diag_test::IStore>(std::make_shared<di_diag_test::FakeStore>());
}
