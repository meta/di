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
inline folly::coro::movable_task<std::unique_ptr<Dep<1, 0>>> makeCache(
    I<0>& conn) {
  co_return std::make_unique<Dep<1, 0>>(conn);
}
struct SyncOnlyAsync : di::Module<
                           LeafBind<0>,
                           di::Bind<I<1>, Dep<1, 0>, di::CoFn<&makeCache>>,
                           di::SyncOnly> {};
} // namespace di_diag_test

template class facebook::di::Container<di_diag_test::SyncOnlyAsync>;
