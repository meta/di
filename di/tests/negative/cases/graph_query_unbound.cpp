/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/Graph.h>

namespace di = facebook::di;

namespace di_diag_test {
template <int K>
struct I {
  virtual ~I() = default;
};
template <int K>
struct Leaf : I<K> {};
struct Chain : di::Module<di::Bind<I<0>, Leaf<0>, di::Ctor<>>> {};
} // namespace di_diag_test

static_assert(di::buildsBefore<
              di_diag_test::Chain,
              di_diag_test::I<9>,
              di_diag_test::I<0>>());
