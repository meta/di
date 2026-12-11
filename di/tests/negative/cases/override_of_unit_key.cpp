/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/ContainerImpl.h>
#include <di/Unit.h>

namespace di = facebook::di;

namespace di_diag_test {
struct IStore {
  virtual ~IStore() = default;
};
class Store;
struct StorageUnit : di::Module<
                         di::Bind<IStore, Store, di::Ctor<>>,
                         di::Export<IStore, Store>> {};
struct FakeStore : IStore {};
struct App
    : di::Module<StorageUnit, di::Override<IStore, FakeStore, di::Ctor<>>> {};
} // namespace di_diag_test

template class facebook::di::Container<di_diag_test::App>;
