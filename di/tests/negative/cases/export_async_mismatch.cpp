/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <memory>

#include <folly/coro/Task.h>

#include <di/UnitImpl.h>

namespace di = facebook::di;

namespace di_diag_test {
struct ICache {
  virtual ~ICache() = default;
};
struct Cache : ICache {};
inline folly::coro::movable_task<std::unique_ptr<Cache>> makeCache() {
  co_return std::make_unique<Cache>();
}
struct Unit : di::Module<
                  di::Bind<ICache, Cache, di::CoFn<&makeCache>>,
                  di::Export<ICache, Cache>> {};
} // namespace di_diag_test

template class facebook::di::Unit<di_diag_test::Unit>;
