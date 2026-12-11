/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/ContainerImpl.h>

namespace di = facebook::di;

namespace di_diag_test {
struct Config {};
struct User {
  explicit User(Config) {}
};
struct Mod : di::Module<
                 di::Bind<Config, Config, di::Ctor<>>,
                 di::Bind<User, User, di::Ctor<Config>>> {};
} // namespace di_diag_test

template class facebook::di::Container<di_diag_test::Mod>;
