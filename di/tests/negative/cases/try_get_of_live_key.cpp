/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/Bind.h>
#include <di/Container.h>

namespace di = facebook::di;

namespace di_diag_test {
struct Flags {
  bool fast = true;
};
struct ICache {
  virtual ~ICache() = default;
};
struct Cache;
struct IStore {
  virtual ~IStore() = default;
};
struct Store;
struct IPath {
  virtual ~IPath() = default;
};
struct FastPath;
struct SlowPath;
bool fast(const Flags& flags);
using PathSelect = di::Select<
    &fast,
    di::Alt<FastPath, di::Ctor<ICache&>>,
    di::Alt<SlowPath, di::Ctor<>>>;
struct App : di::Module<
                 di::Instance<Flags>,
                 di::Bind<ICache, Cache, di::Ctor<>>,
                 di::Bind<IStore, Store, di::Ctor<>>,
                 di::Bind<IPath, PathSelect>,
                 di::MaySkip<ICache>,
                 di::SyncOnly> {};
} // namespace di_diag_test

extern template class facebook::di::Container<di_diag_test::App>;

void use(di::Container<di_diag_test::App>& c) {
  c.tryGet<di_diag_test::IStore>();
}
