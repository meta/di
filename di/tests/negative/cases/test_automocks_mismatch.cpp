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
struct IClock {
  virtual ~IClock() = default;
};
struct Clock : IClock {};
struct IStore {
  virtual ~IStore() = default;
};
struct Store : IStore {};
struct MockStore : IStore {};
struct INotBound {};
struct Mod : di::Module<
                 di::Bind<IClock, Clock, di::Ctor<>>,
                 di::Bind<IStore, Store, di::Ctor<>>> {};
struct Base
    : di::testing::TestBase<Mod, di::testing::AutoMocks<IClock, INotBound>> {};
} // namespace di_diag_test

template <>
struct facebook::di::testing::MockFor<di_diag_test::IStore> {
  using type = di_diag_test::MockStore;
};

template class facebook::di::testing::TestContainer<di_diag_test::Base>;
