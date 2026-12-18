/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <memory>

#include <di/ContainerImpl.h>
#include <folly/coro/Cleanup.h>
#include <folly/coro/Task.h>

namespace di = facebook::di;

namespace di_diag_test {
template <int K>
struct I {
  virtual ~I() = default;
};
template <int K>
struct Leaf : I<K> {};
template <int K, int D>
struct Dep : I<K> {
  explicit Dep(I<D>&) {}
};
template <int K>
using LeafBind = di::Bind<I<K>, Leaf<K>, di::Ctor<>>;
template <int K, int D>
using DepBind = di::Bind<I<K>, Dep<K, D>, di::Ctor<I<D>&>>;
struct Conn : I<0> {
  friend folly::coro::movable_task<void> tag_invoke(
      folly::coro::co_cleanup_fn,
      Conn&&) {
    co_return;
  }
};
struct SyncOnlyCleanup
    : di::Module<di::Bind<I<0>, Conn, di::Ctor<>>, di::SyncOnly> {};
} // namespace di_diag_test

template class facebook::di::Container<di_diag_test::SyncOnlyCleanup>;
