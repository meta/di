/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <memory>

#include <folly/coro/Task.h>

#include <di/ContainerImpl.h>
#include <di/Unit.h>

namespace di = facebook::di;

namespace di_diag_test {
struct ICache {
  virtual ~ICache() = default;
};
class Cache;
folly::coro::movable_task<std::unique_ptr<Cache>> makeCache();
struct CacheUnit : di::Module<
                       di::Bind<ICache, Cache, di::CoFn<&makeCache>>,
                       di::Export<ICache, Cache, di::Async>> {};
struct App : di::Module<CacheUnit, di::SyncOnly> {};
} // namespace di_diag_test

template class facebook::di::Container<di_diag_test::App>;
