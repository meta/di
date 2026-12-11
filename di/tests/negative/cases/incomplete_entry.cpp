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
struct Missing;
struct WithMissing : di::Module<LeafBind<0>, Missing> {};
} // namespace di_diag_test

template class facebook::di::Container<di_diag_test::WithMissing>;
