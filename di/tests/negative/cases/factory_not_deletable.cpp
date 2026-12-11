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
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wnon-virtual-dtor"
struct IConn {
  virtual int id() const = 0;
};
struct ConnDeps {
  IPool& pool;
};
struct Conn : IConn {
  using Deps = ConnDeps;
  Conn(ConnDeps, Endpoint) {}
  int id() const override {
    return 1;
  }
};
#pragma clang diagnostic pop
struct Mod : di::Module<
                 di::Bind<IPool, Pool, di::Ctor<>>,
                 di::Bind<di::Factory<di::Owned<IConn>(Endpoint)>, Conn>> {};
} // namespace di_diag_test

template class facebook::di::Container<di_diag_test::Mod>;
