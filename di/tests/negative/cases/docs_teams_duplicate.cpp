/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

// docs/guide/02-modules.md: two teams' modules bind the same key.

#include <di/ContainerImpl.h>

namespace di = facebook::di;

namespace di_diag_test {
struct IStore {
  virtual ~IStore() = default;
};
struct SqlStore : IStore {};
struct MemoryStore : IStore {};
struct StorageModule : di::Module<di::Bind<IStore, SqlStore, di::Ctor<>>> {};
struct MessagingModule : di::Module<di::Bind<IStore, MemoryStore, di::Ctor<>>> {
};
struct App : di::Module<StorageModule, MessagingModule> {};
} // namespace di_diag_test

template class facebook::di::Container<di_diag_test::App>;
