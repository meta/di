/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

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
struct MockStore : IStore {};
struct Mod : di::Module<
                 di::Bind<IStore, Store, di::Ctor<>>,
                 di::Alias<IReadable, IStore>> {};
struct Base : di::testing::TestBase<Mod, di::testing::Real<IReadable>> {};
} // namespace di_diag_test

template <>
struct facebook::di::testing::MockFor<di_diag_test::IStore> {
  using type = di_diag_test::MockStore;
};

void use(di::testing::TestContainer<di_diag_test::Base>& c) {
  c.mock<di_diag_test::IStore>();
}
