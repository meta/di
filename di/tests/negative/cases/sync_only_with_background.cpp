/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/ContainerImpl.h>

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
struct UsesBackground : I<0> {
  explicit UsesBackground(di::Background&) {}
};
struct SyncOnlyBackground
    : di::Module<
          di::Bind<I<0>, UsesBackground, di::Ctor<di::Background&>>,
          di::SyncOnly> {};
} // namespace di_diag_test

template class facebook::di::Container<di_diag_test::SyncOnlyBackground>;
