/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/ContainerImpl.h>

namespace di = facebook::di;

namespace di_diag_test {
struct Settings {};
struct User {
  explicit User(Settings) {}
};
struct Mod : di::Module<di::Bind<User, User, di::Ctor<Settings>>> {};
} // namespace di_diag_test

template class facebook::di::Container<di_diag_test::Mod>;
