/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/Container.h>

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
struct InlineGetModule
    : di::Module<di::Bind<I<0>, Leaf<0>, di::Ctor<>, di::Inline>> {};
} // namespace di_diag_test

extern template class facebook::di::Container<di_diag_test::InlineGetModule>;

void read(di::Container<di_diag_test::InlineGetModule>& c) {
  c.shared<di_diag_test::I<0>>();
}
