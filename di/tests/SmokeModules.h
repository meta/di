/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// An example server for SmokeTest. SmokeModules.cpp is its owner TU.

#include <atomic>
#include <chrono>
#include <memory>
#include <stdexcept>

#include <di/Background.h>
#include <di/Bind.h>
#include <di/Container.h>
#include <di/GraphInfo.h>
#include <di/Module.h>
#include <folly/OperationCancelled.h>
#include <folly/coro/Cleanup.h>
#include <folly/coro/Sleep.h>
#include <folly/coro/Task.h>

namespace di_smoke {

namespace di = facebook::di;
using std::chrono::milliseconds;

struct Config {
  bool failServer = false;
};

struct IStore {
  virtual ~IStore() = default;
};
struct ICache {
  virtual ~ICache() = default;
};
struct IIndex {
  virtual ~IIndex() = default;
};
struct IMetrics {
  virtual ~IMetrics() = default;
};
struct IServer {
  virtual ~IServer() = default;
};

// Flushes asynchronously on teardown.
template <class I>
class Flushing : public I {
 public:
  friend folly::coro::movable_task<void> tag_invoke(
      folly::coro::co_cleanup_fn,
      Flushing&&) {
    co_await folly::coro::sleep(milliseconds(30));
  }
};

using Store = Flushing<IStore>;
using Cache = Flushing<ICache>;

inline folly::coro::movable_task<std::unique_ptr<Store>> makeStore(
    const Config&) {
  co_await folly::coro::sleep(milliseconds(5));
  co_return std::make_unique<Store>();
}

inline folly::coro::movable_task<std::unique_ptr<Cache>> makeCache(
    const Config&) {
  co_await folly::coro::sleep(milliseconds(5));
  co_return std::make_unique<Cache>();
}

class Index : public IIndex {};

// Slow enough for a 20 ms HangDetector threshold.
inline folly::coro::movable_task<std::unique_ptr<Index>> makeIndex(IStore&) {
  co_await folly::coro::sleep(milliseconds(80));
  co_return std::make_unique<Index>();
}

// Samples until its Background is cancelled.
class Metrics : public IMetrics {
 public:
  explicit Metrics(di::Background& background) {
    background.add(sample(samples_));
  }

 private:
  static folly::coro::movable_task<void> sample(
      std::shared_ptr<std::atomic<int>> n) {
    try {
      while (true) {
        ++*n;
        co_await folly::coro::sleep(milliseconds(1));
      }
    } catch (const folly::OperationCancelled&) {
    }
  }

  std::shared_ptr<std::atomic<int>> samples_ =
      std::make_shared<std::atomic<int>>(0);
};

class Server : public IServer {
 public:
  Server(IIndex&, ICache&, IMetrics&, const Config& config) {
    if (config.failServer) {
      throw std::runtime_error("server failed to bind");
    }
  }
};

struct SmokeModule
    : di::Module<
          di::Instance<Config>,
          di::Bind<IStore, Store, di::CoFn<&makeStore>>,
          di::Bind<ICache, Cache, di::CoFn<&makeCache>>,
          di::Bind<IIndex, Index, di::CoFn<&makeIndex>>,
          di::Bind<IMetrics, Metrics, di::Ctor<di::Background&>>,
          di::Bind<
              IServer,
              Server,
              di::Ctor<IIndex&, ICache&, IMetrics&, const Config&>>> {};

// Defined in the owner TU, where the plan is visible.
const di::GraphInfo& smokeGraph();

} // namespace di_smoke

extern template class facebook::di::Container<di_smoke::SmokeModule>;
