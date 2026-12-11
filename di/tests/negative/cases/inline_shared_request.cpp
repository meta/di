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
struct SharedUser : I<1> {
  explicit SharedUser(std::shared_ptr<I<0>>) {}
};
struct InlineSharedModule
    : di::Module<
          di::Bind<I<0>, Leaf<0>, di::Ctor<>, di::Inline>,
          di::Bind<I<1>, SharedUser, di::Ctor<std::shared_ptr<I<0>>>>> {};
} // namespace di_diag_test

template class facebook::di::Container<di_diag_test::InlineSharedModule>;
