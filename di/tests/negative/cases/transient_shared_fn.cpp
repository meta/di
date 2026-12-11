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
struct Token : IToken {};
inline std::shared_ptr<Token> makeToken() {
  return std::make_shared<Token>();
}
struct Mod
    : di::Module<di::Bind<IToken, Token, di::Fn<&makeToken>, di::Transient>> {};
} // namespace di_diag_test

template class facebook::di::Container<di_diag_test::Mod>;
