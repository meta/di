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
struct IClock {
  virtual ~IClock() = default;
};
struct Clock : IClock {};
struct IStore {
  virtual ~IStore() = default;
};
struct Store : IStore {};
struct FakeStore : IStore {
  explicit FakeStore(std::shared_ptr<IClock>) {}
};
struct Mod : di::Module<
                 di::Bind<IClock, Clock, di::Ctor<>, di::Inline>,
                 di::Bind<IStore, Store, di::Ctor<>>> {};
struct Base : di::testing::TestBase<Mod> {};
} // namespace di_diag_test

void use(di::testing::TestContainer<di_diag_test::Base>& c) {
  c.overrideType<
      di_diag_test::IStore,
      di_diag_test::FakeStore,
      di::Ctor<std::shared_ptr<di_diag_test::IClock>>>();
}
