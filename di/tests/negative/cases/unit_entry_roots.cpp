/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/UnitImpl.h>

namespace di = facebook::di;

namespace di_diag_test {
struct IToken {
  virtual ~IToken() = default;
};
struct Token : IToken {};
struct Unit : di::Module<
                  di::Bind<IToken, Token, di::Ctor<>>,
                  di::Roots<IToken>,
                  di::Export<IToken, Token>> {};
} // namespace di_diag_test

template class facebook::di::Unit<di_diag_test::Unit>;
