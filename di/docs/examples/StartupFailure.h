/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Guide 04: when startup fails.

#include <chrono>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <vector>

#include <di/Bind.h>
#include <di/Container.h>
#include <di/Module.h>
#include <folly/coro/Sleep.h>
#include <folly/coro/Task.h>

namespace failing {

namespace di = facebook::di;

struct Events {
  struct State {
    std::mutex mutex;
    std::vector<std::string> lines;
  };
  std::shared_ptr<State> state = std::make_shared<State>();
  void add(std::string line) const {
    std::lock_guard lock(state->mutex);
    state->lines.push_back(std::move(line));
  }
  std::vector<std::string> lines() const {
    std::lock_guard lock(state->mutex);
    return state->lines;
  }
};

// [doc:rollback]
// The cache comes up; then the database connection fails.
class Cache {
 public:
  explicit Cache(const Events& events) : events_(events) {
    events_.add("Cache built");
  }
  ~Cache() {
    events_.add("~Cache");
  }

 private:
  Events events_;
};

struct Database {};

inline folly::coro::movable_task<std::unique_ptr<Database>> connectDatabase(
    const Events&,
    Cache&) {
  co_await folly::coro::sleep(std::chrono::milliseconds(1));
  throw std::runtime_error("connection refused");
}

struct Server {
  Server(Database&, const Events& events) {
    events.add("Server built");
  }
};

struct Failing
    : di::Module<
          di::Instance<Events>,
          di::Bind<Cache, Cache, di::Ctor<const Events&>>,
          di::Bind<Database, Database, di::CoFn<&connectDatabase>>,
          di::Bind<Server, Server, di::Ctor<Database&, const Events&>>> {};
// [/doc:rollback]

// [doc:deadline]
// A dependency that never answers: discovery waits until it is cancelled.
struct Discovery {};

inline folly::coro::movable_task<std::unique_ptr<Discovery>> discover() {
  co_await folly::coro::sleep(std::chrono::hours(1));
  co_return std::make_unique<Discovery>();
}

struct Stuck : di::Module<di::Bind<Discovery, Discovery, di::CoFn<&discover>>> {
};
// [/doc:deadline]

// [doc:slow]
// Slow but not stuck: a warm-up that takes longer than it should.
struct WarmCache {};

inline folly::coro::movable_task<std::unique_ptr<WarmCache>> warmUp() {
  co_await folly::coro::sleep(std::chrono::milliseconds(200));
  co_return std::make_unique<WarmCache>();
}

struct Feed {
  explicit Feed(WarmCache&) {}
};

struct Slow : di::Module<
                  di::Bind<WarmCache, WarmCache, di::CoFn<&warmUp>>,
                  di::Bind<Feed, Feed, di::Ctor<WarmCache&>>> {};
// [/doc:slow]

} // namespace failing

extern template class facebook::di::Container<failing::Failing>;
extern template class facebook::di::Container<failing::Stuck>;
extern template class facebook::di::Container<failing::Slow>;
