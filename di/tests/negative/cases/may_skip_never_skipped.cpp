/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/ContainerImpl.h>

namespace di = facebook::di;

namespace di_diag_test {
struct Flags {
  bool fast = true;
};
struct ICache {
  virtual ~ICache() = default;
};
struct Cache : ICache {};
struct IStore {
  virtual ~IStore() = default;
};
struct Store : IStore {};
struct IPath {
  virtual ~IPath() = default;
};
struct FastPath : IPath {
  explicit FastPath(ICache&) {}
};
struct SlowPath : IPath {};
inline bool fast(const Flags& flags) {
  return flags.fast;
}
using PathSelect = di::Select<
    &fast,
    di::Alt<FastPath, di::Ctor<ICache&>>,
    di::Alt<SlowPath, di::Ctor<>>>;
struct App : di::Module<
                 di::Instance<Flags>,
                 di::Bind<ICache, Cache, di::Ctor<>>,
                 di::Bind<IStore, Store, di::Ctor<>>,
                 di::Bind<IPath, PathSelect>,
                 di::MaySkip<ICache, IStore>,
                 di::SyncOnly> {};
} // namespace di_diag_test

template class facebook::di::Container<di_diag_test::App>;
