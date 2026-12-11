/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/Bind.h>
#include <di/testing/TestContainer.h>

namespace di = facebook::di;

namespace di_diag_test {
struct IUser {
  virtual ~IUser() = default;
};
struct User : IUser {};
struct Config {};
struct Mod : di::Module<
                 di::Bind<Config, Config, di::Ctor<>>,
                 di::Bind<IUser, User, di::Ctor<>>> {};
struct Base : di::testing::TestBase<Mod> {};
struct FakeUser : IUser {
  explicit FakeUser(Config) {}
};
} // namespace di_diag_test

void use(di::testing::TestContainer<di_diag_test::Base>& c) {
  c.overrideType<
      di_diag_test::IUser,
      di_diag_test::FakeUser,
      di::Ctor<di_diag_test::Config>>();
}
