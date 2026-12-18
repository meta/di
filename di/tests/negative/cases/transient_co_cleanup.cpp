/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/ContainerImpl.h>

#include <folly/coro/Cleanup.h>
#include <folly/coro/Task.h>

namespace di = facebook::di;

namespace di_diag_test {
struct IToken {
  virtual ~IToken() = default;
};
struct Token : IToken {
  friend folly::coro::movable_task<void> tag_invoke(
      folly::coro::co_cleanup_fn,
      Token&&) {
    co_return;
  }
};
struct Mod : di::Module<di::Bind<IToken, Token, di::Ctor<>, di::Transient>> {};
} // namespace di_diag_test

template class facebook::di::Container<di_diag_test::Mod>;
