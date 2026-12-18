/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/ContainerImpl.h>

#include <folly/coro/Cleanup.h>
#include <folly/coro/Task.h>

namespace di = facebook::di;

namespace di_diag_test {
struct IConn {
  virtual ~IConn() = default;
};
struct Endpoint {};
struct IPool {
  virtual ~IPool() = default;
};
struct Pool : IPool {};
struct ConnDeps {
  IPool& pool;
};
struct Conn : IConn {
  using Deps = ConnDeps;
  Conn(ConnDeps, Endpoint) {}
  friend folly::coro::movable_task<void> tag_invoke(
      folly::coro::co_cleanup_fn,
      Conn&&) {
    co_return;
  }
};
struct Mod : di::Module<
                 di::Bind<IPool, Pool, di::Ctor<>>,
                 di::Bind<di::Factory<di::Owned<IConn>(Endpoint)>, Conn>> {};
} // namespace di_diag_test

template class facebook::di::Container<di_diag_test::Mod>;
