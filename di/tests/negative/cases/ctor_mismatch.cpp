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
template <int K>
using LeafBind = di::Bind<I<K>, Leaf<K>, di::Ctor<>>;
struct NeedsZero : I<1> {
  explicit NeedsZero(I<0>&) {}
};
struct CtorMismatch
    : di::Module<LeafBind<0>, di::Bind<I<1>, NeedsZero, di::Ctor<I<2>&>>> {};
} // namespace di_diag_test

template class facebook::di::Container<di_diag_test::CtorMismatch>;
