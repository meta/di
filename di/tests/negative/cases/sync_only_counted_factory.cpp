/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/ContainerImpl.h>

namespace di = facebook::di;

namespace di_diag_test {
struct Endpoint {};
struct IPool {
  virtual ~IPool() = default;
};
struct Pool : IPool {};
struct IConn {
  virtual ~IConn() = default;
};
struct ConnDeps {
  IPool& pool;
};
struct Conn : IConn {
  using Deps = ConnDeps;
  Conn(ConnDeps, Endpoint) {}
};
struct Mod : di::Module<
                 di::Bind<IPool, Pool, di::Ctor<>>,
                 di::Bind<di::Factory<di::Owned<IConn>(Endpoint)>, Conn>,
                 di::SyncOnly> {};
} // namespace di_diag_test

template class facebook::di::Container<di_diag_test::Mod>;
