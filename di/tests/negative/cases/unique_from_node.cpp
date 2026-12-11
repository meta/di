/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/ContainerImpl.h>

#include <memory>

namespace di = facebook::di;

namespace di_diag_test {
struct IToken {
  virtual ~IToken() = default;
};
struct IStore {
  virtual ~IStore() = default;
};
struct Store : IStore {};
struct User {
  explicit User(std::unique_ptr<IStore>) {}
};
struct Mod : di::Module<
                 di::Bind<IStore, Store, di::Ctor<>>,
                 di::Bind<User, User, di::Ctor<std::unique_ptr<IStore>>>> {};
} // namespace di_diag_test

template class facebook::di::Container<di_diag_test::Mod>;
