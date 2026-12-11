/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/ContainerImpl.h>

namespace di = facebook::di;

namespace di_diag_test {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wnon-virtual-dtor"
struct IToken {
  virtual int serial() const = 0;
};
struct Token : IToken {
  int serial() const override {
    return 1;
  }
};
#pragma clang diagnostic pop
struct Mod : di::Module<di::Bind<IToken, Token, di::Ctor<>, di::Transient>> {};
} // namespace di_diag_test

template class facebook::di::Container<di_diag_test::Mod>;
