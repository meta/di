/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/ContainerImpl.h>
#include <di/LazyContainerImpl.h>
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
struct App : di::Module<StorageUnit> {};
} // namespace di_diag_test

template class facebook::di::LazyContainer<di_diag_test::App>;
