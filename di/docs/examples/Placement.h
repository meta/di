/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Guide 08: run work off the strand.

#include <chrono>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <di/Bind.h>
#include <di/Container.h>
#include <di/Module.h>
#include <folly/coro/Sleep.h>
#include <folly/coro/Task.h>
#include <folly/io/async/EventBase.h>
#include <folly/io/async/ScopedEventBaseThread.h>
#include <folly/system/ThreadName.h>

namespace placement {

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

// [doc:on]
// The event loop is a node like any other; it is an executor, so other nodes
// can be placed on it.
class IoLoop : public folly::ScopedEventBaseThread {
 public:
  IoLoop() = default;
};

// A listener must be created and destroyed on its loop's thread.
class Listener {
 public:
  Listener(IoLoop& io, const Events& events) : io_(io), events_(events) {
    events_.add(onLoop() ? "built on the loop" : "built off the loop");
  }
  ~Listener() {
    events_.add(onLoop() ? "destroyed on the loop" : "destroyed off the loop");
  }

 private:
  bool onLoop() const {
    return io_.getEventBase()->isInEventBaseThread();
  }
  IoLoop& io_;
  Events events_;
};

struct NetworkModule : di::Module<
                           di::Instance<Events>,
                           di::Bind<IoLoop, IoLoop, di::Ctor<>>,
                           di::Bind<
                               Listener,
                               Listener,
                               di::Ctor<IoLoop&, const Events&>,
                               di::On<IoLoop>>> {};
// [/doc:on]

// [doc:blocking]
// A legacy client whose constructor blocks on the network. di::Blocking runs
// it on a small pool owned by the container, so it does not hold up the
// strand that resumes everyone else.
class LegacyClient {
 public:
  explicit LegacyClient(const Events& events) : events_(events) {
    std::this_thread::sleep_for(std::chrono::milliseconds(60));
    events_.add("legacy client connected");
  }
  ~LegacyClient() {
    events_.add(
        folly::getCurrentThreadName().value_or("").starts_with("di-blocking")
            ? "legacy client closed on the pool"
            : "legacy client closed off the pool");
  }

 private:
  Events events_;
};

struct Metrics {};

inline folly::coro::movable_task<std::unique_ptr<Metrics>> connectMetrics(
    const Events& events) {
  co_await folly::coro::sleep(std::chrono::milliseconds(5));
  events.add("metrics connected");
  co_return std::make_unique<Metrics>();
}

struct LegacyModule
    : di::Module<
          di::Instance<Events>,
          di::Bind<
              LegacyClient,
              LegacyClient,
              di::Ctor<const Events&>,
              di::Blocking>,
          di::Bind<Metrics, Metrics, di::CoFn<&connectMetrics>>> {};
// [/doc:blocking]

} // namespace placement

extern template class facebook::di::Container<placement::NetworkModule>;
extern template class facebook::di::Container<placement::LegacyModule>;
