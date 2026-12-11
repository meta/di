/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/LazyContainer.h>

namespace di = facebook::di;

namespace di_diag_test {
struct Config {
  int value = 0;
};
struct WithInstance : di::Module<di::Instance<Config>> {};
} // namespace di_diag_test

extern template class facebook::di::LazyContainer<di_diag_test::WithInstance>;

void construct() {
  di::LazyContainer<di_diag_test::WithInstance> c;
}
