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
struct IUser {
  virtual ~IUser() = default;
};
struct User : IUser {
  explicit User(IClock&) {}
};
struct Mod
    : di::Module<di::Absent<IClock>, di::Bind<IUser, User, di::Ctor<IClock&>>> {
};
} // namespace di_diag_test

template class facebook::di::Container<di_diag_test::Mod>;
