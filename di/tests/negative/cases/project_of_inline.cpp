/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/ContainerImpl.h>

namespace di = facebook::di;

namespace di_diag_test {
struct IA {
  virtual ~IA() = default;
};
struct PartA : IA {};
struct Pair {
  Pair() {}
  PartA a;
};
struct ProjectOfInline : di::Module<
                             di::Bind<Pair, Pair, di::Ctor<>, di::Inline>,
                             di::Project<IA, &Pair::a>> {};
} // namespace di_diag_test

void construct() {
  di::Container<di_diag_test::ProjectOfInline> c;
}
