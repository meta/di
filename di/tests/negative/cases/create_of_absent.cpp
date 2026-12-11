/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/Container.h>

namespace di = facebook::di;

namespace di_diag_test {
struct IClock {
  virtual ~IClock() = default;
};
struct Mod : di::Module<di::Absent<IClock>> {};
} // namespace di_diag_test

void make(di::Container<di_diag_test::Mod>& c) {
  c.create<di_diag_test::IClock>();
}
