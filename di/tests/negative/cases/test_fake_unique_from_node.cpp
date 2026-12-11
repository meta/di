/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <memory>

#include <di/Bind.h>
#include <di/testing/TestContainer.h>

namespace di = facebook::di;

namespace di_diag_test {
struct IToken {
  virtual ~IToken() = default;
};
struct Token : IToken {};
struct IClock {
  virtual ~IClock() = default;
};
struct IStore {
  virtual ~IStore() = default;
};
struct Store : IStore {};
struct IUser {
  virtual ~IUser() = default;
};
struct User : IUser {};
struct Mod : di::Module<
                 di::Bind<IToken, Token, di::Ctor<>, di::Transient>,
                 di::Absent<IClock>,
                 di::Bind<IStore, Store, di::Ctor<>>,
                 di::Bind<IUser, User, di::Ctor<>>> {};
struct Base : di::testing::TestBase<Mod> {};
struct FakeUser : IUser {
  explicit FakeUser(std::unique_ptr<IStore>) {}
};
} // namespace di_diag_test

void use(di::testing::TestContainer<di_diag_test::Base>& c) {
  c.overrideType<
      di_diag_test::IUser,
      di_diag_test::FakeUser,
      di::Ctor<std::unique_ptr<di_diag_test::IStore>>>();
}
