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
struct IB {
  virtual ~IB() = default;
};
struct Config {};
struct BothDeps {
  const Config& config;
};
struct Both : IA, IB {
  using Deps = BothDeps;
  Both() = default;
  explicit Both(BothDeps) {}
};
struct Conflicting : di::Module<
                         di::Bind<IA, Both, di::Ctor<>>,
                         di::Bind<IB, Both>,
                         di::Bind<Config, Config, di::Ctor<>>> {};
} // namespace di_diag_test

void construct() {
  di::Container<di_diag_test::Conflicting> c;
}
