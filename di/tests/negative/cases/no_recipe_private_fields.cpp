/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/ContainerImpl.h>

namespace di = facebook::di;

namespace di_diag_test {
struct IClock {
  virtual ~IClock() = default;
};
struct Clock : IClock {};
class Store {
 public:
  int ticks() const {
    return ticks_;
  }

 private:
  int ticks_ = 0;
};
struct Mod : di::Module<di::Bind<Store, Store>> {};
} // namespace di_diag_test

template class facebook::di::Container<di_diag_test::Mod>;
