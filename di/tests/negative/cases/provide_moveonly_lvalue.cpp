/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <memory>

#include <di/Container.h>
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
struct Secret {
  std::unique_ptr<int> value;
};
struct WithSecret : di::Module<di::Instance<Secret>, di::SyncOnly> {};
} // namespace di_diag_test

extern template class facebook::di::Container<di_diag_test::WithSecret>;

void provideLvalue() {
  di_diag_test::Secret secret;
  di::Container<di_diag_test::WithSecret> c{di::provide(secret)};
}
