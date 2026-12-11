/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/ContainerImpl.h>

namespace di = facebook::di;

namespace di_diag_test {
struct IToken {
  virtual ~IToken() = default;
};
struct IAudited {
  virtual ~IAudited() = default;
};
struct Token : IToken, IAudited {};
struct Mod : di::Module<
                 di::Bind<IToken, Token, di::Ctor<>, di::Transient>,
                 di::Alias<IAudited, IToken>> {};
} // namespace di_diag_test

template class facebook::di::Container<di_diag_test::Mod>;
