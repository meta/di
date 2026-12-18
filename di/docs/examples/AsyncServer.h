/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Guide 03: start a server with async initialization.

#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include <di/Background.h>
#include <di/Bind.h>
#include <di/Container.h>
#include <di/Module.h>
#include <folly/CancellationToken.h>
#include <folly/coro/Cleanup.h>
#include <folly/coro/Sleep.h>
#include <folly/coro/Task.h>
#include <folly/coro/safe/NowTask.h>

namespace server {

namespace di = facebook::di;

// A thread-safe record of what happened, in order.
struct Events {
  struct State {
    std::mutex mutex;
    std::vector<std::string> lines;
    std::atomic<int> refreshes{0};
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

// [doc:database]
// Connecting is a remote call, so the database comes from an async factory.
// Its teardown flushes asynchronously too: folly's co_cleanup customization,
// which the container awaits before running the destructor.
class Database {
 public:
  explicit Database(Events events) : events_(std::move(events)) {}
  ~Database() {
    events_.add("~Database");
  }

  friend folly::coro::now_task<void> tag_invoke(
      folly::coro::co_cleanup_fn,
      Database&& self) {
    co_await folly::coro::sleep(std::chrono::milliseconds(1));
    self.events_.add("Database flushed");
  }

 private:
  Events events_;
};

inline folly::coro::movable_task<std::unique_ptr<Database>> connectDatabase(
    const Events& events) {
  co_await folly::coro::sleep(std::chrono::milliseconds(5));
  events.add("Database connected");
  co_return std::make_unique<Database>(events);
}
// [/doc:database]

// [doc:refresher]
// A background loop owned by its node: started in the constructor, cancelled
// and joined by the container before the node is destroyed.
class CacheRefresher {
 public:
  CacheRefresher(Database&, const Events& events, di::Background& background)
      : events_(events) {
    background.add(loop(events));
  }
  ~CacheRefresher() {
    events_.add("~CacheRefresher");
  }

 private:
  static folly::coro::movable_task<void> loop(Events events) {
    while (true) {
      ++events.state->refreshes;
      co_await folly::coro::sleep(std::chrono::milliseconds(1));
    }
  }
  Events events_;
};
// [/doc:refresher]

// [doc:module]
class Server {
 public:
  Server(Database&, CacheRefresher&, const Events& events) : events_(events) {
    events_.add("Server ready");
  }
  ~Server() {
    events_.add("~Server");
  }
  std::string serve() const {
    return "serving";
  }

 private:
  Events events_;
};

struct ServerModule
    : di::Module<
          di::Instance<Events>,
          di::Bind<Database, Database, di::CoFn<&connectDatabase>>,
          di::Bind<
              CacheRefresher,
              CacheRefresher,
              di::Ctor<Database&, const Events&, di::Background&>>,
          di::Bind<
              Server,
              Server,
              di::Ctor<Database&, CacheRefresher&, const Events&>>> {};
// [/doc:module]

} // namespace server

extern template class facebook::di::Container<server::ServerModule>;
