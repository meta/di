/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/ContainerImpl.h>

#include <folly/Executor.h>

namespace di = facebook::di;

namespace di_diag_test {
struct IToken {
  virtual ~IToken() = default;
};
struct Token : IToken {};
struct Mod
    : di::Module<
          di::Bind<IToken, Token, di::Ctor<>, di::Transient, di::Parallel>> {};
} // namespace di_diag_test

template class facebook::di::Container<di_diag_test::Mod>;
