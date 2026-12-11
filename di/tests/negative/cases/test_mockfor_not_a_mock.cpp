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
struct Store : IStore {};
struct NotAMock {};
struct Mod : di::Module<di::Bind<IStore, Store, di::Ctor<>>> {};
struct Base : di::testing::TestBase<Mod> {};
} // namespace di_diag_test

template <>
struct facebook::di::testing::MockFor<di_diag_test::IStore> {
  using type = di_diag_test::NotAMock;
};

void use(di::testing::TestContainer<di_diag_test::Base>& c) {
  c.mock<di_diag_test::IStore>();
}
