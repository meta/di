/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Modules for ExecutionTest: nodes placed with di::On, di::Parallel and
// di::Blocking. ExecutionModules.cpp is their owner TU.

#include <atomic>
#include <chrono>
#include <cstdint>
#include <latch>
#include <map>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include <di/Background.h>
#include <di/Bind.h>
#include <di/Container.h>
#include <di/Module.h>
#include <folly/coro/Cleanup.h>
#include <folly/coro/Sleep.h>
#include <folly/coro/Task.h>
#include <folly/io/async/AsyncServerSocket.h>
#include <folly/io/async/ScopedEventBaseThread.h>
#include <folly/system/ThreadId.h>
#include <folly/system/ThreadName.h>

namespace di_exec_test {

namespace di = facebook::di;

// Owned by each test and provided as a di::Instance. Records, per event, the
// thread it happened on.
struct Trace {
  struct State {
    std::mutex mutex;
    std::vector<std::string> log;
    std::map<std::string, std::uint64_t> threads;
    std::map<std::string, std::string> threadNames;
    std::atomic<int> active{0};
    std::atomic<int> maxActive{0};
    int failAt = -1;
    // Both Parallel constructors must be inside at once to pass it.
    std::latch parallelMeet{2};
    std::atomic<int> parallelMet{0};
  };
  std::shared_ptr<State> state = std::make_shared<State>();

  void record(const std::string& event) const {
    const std::lock_guard lock(state->mutex);
    state->log.push_back(event);
    state->threads[event] = folly::getOSThreadID();
    state->threadNames[event] = folly::getCurrentThreadName().value_or("");
  }
  void maybeFail(int k) const {
    if (state->failAt == k) {
      throw std::runtime_error("node " + std::to_string(k));
    }
  }
};

// The event loop thread the Server runs on.
class IoLoop : public folly::ScopedEventBaseThread {
 public:
  explicit IoLoop(const Trace& trace) : trace_(trace) {
    getEventBase()->runInEventBaseThreadAndWait(
        [this] { trace_.record("io thread"); });
  }
  IoLoop(const IoLoop&) = delete;
  IoLoop& operator=(const IoLoop&) = delete;
  ~IoLoop() override {
    trace_.record("-io");
  }

 private:
  Trace trace_;
};

struct IServer {
  virtual ~IServer() = default;
};
// Owns a listening socket, which must be created and destroyed on its loop.
class Server : public IServer {
 public:
  Server(const Trace& trace, IoLoop& io)
      : trace_(trace), evb_(io.getEventBase()) {
    if (!evb_->isInEventBaseThread()) {
      throw std::logic_error("Server built off its event loop");
    }
    socket_ = folly::AsyncServerSocket::newSocket(evb_);
    socket_->bind(0);
    trace_.record("+server");
  }
  ~Server() override {
    trace_.record(evb_->isInEventBaseThread() ? "-server" : "-server off loop");
  }

  friend folly::coro::movable_task<void> tag_invoke(
      folly::coro::co_cleanup_fn,
      Server&& self) {
    self.trace_.record(
        self.evb_->isInEventBaseThread() ? "cserver" : "cserver off loop");
    co_return;
  }

 private:
  Trace trace_;
  folly::EventBase* evb_;
  std::shared_ptr<folly::AsyncServerSocket> socket_;
};

template <int K>
struct I {
  virtual ~I() = default;
};

struct ITicker {
  virtual ~ITicker() = default;
};
// Starts a Background task; it runs on the node's executor (the loop).
class Ticker : public ITicker {
 public:
  Ticker(const Trace& trace, di::Background& background) {
    background.add([](Trace trace) -> folly::coro::movable_task<void> {
      trace.record("ticker task");
      co_return;
    }(trace));
  }
};

// Waits (bounded) until both Parallel constructors are inside at once.
template <int K>
class ParallelNode : public I<K> {
 public:
  explicit ParallelNode(const Trace& trace) : trace_(trace) {
    trace_.maybeFail(K);
    trace_.state->parallelMeet.count_down();
    if (trace_.state->parallelMeet.try_wait() ||
        waitFor(std::chrono::seconds(2))) {
      ++trace_.state->parallelMet;
    }
    trace_.record("+" + std::to_string(K));
  }
  ~ParallelNode() override {
    trace_.record("-" + std::to_string(K));
  }

 private:
  bool waitFor(std::chrono::seconds limit) const {
    const auto until = std::chrono::steady_clock::now() + limit;
    while (std::chrono::steady_clock::now() < until) {
      if (trace_.state->parallelMeet.try_wait()) {
        return true;
      }
      std::this_thread::yield();
    }
    return false;
  }
  Trace trace_;
};

template <int K>
class BlockingNode : public I<K> {
 public:
  explicit BlockingNode(const Trace& trace) : trace_(trace) {
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    trace_.record("+" + std::to_string(K));
  }
  ~BlockingNode() override {
    trace_.record("-" + std::to_string(K));
  }

 private:
  Trace trace_;
};

// Counts overlapping construction on the strand.
template <int K, int... D>
class StrandNode : public I<K> {
 public:
  explicit StrandNode(const Trace& trace, I<D>&...) : trace_(trace) {
    const int now = ++trace_.state->active;
    int seen = trace_.state->maxActive.load();
    while (now > seen &&
           !trace_.state->maxActive.compare_exchange_weak(seen, now)) {
    }
    trace_.maybeFail(K);
    trace_.record("+" + std::to_string(K));
    --trace_.state->active;
  }
  ~StrandNode() override {
    trace_.record("-" + std::to_string(K));
  }

 private:
  Trace trace_;
};

// io <- server (On io); parallel 1 and 2; blocking 3; 4 <- {1, 2}; 5 <- 3.
struct ExecModule
    : di::Module<
          di::Instance<Trace>,
          di::Bind<IoLoop, IoLoop, di::Ctor<const Trace&>>,
          di::Bind<
              IServer,
              Server,
              di::Ctor<const Trace&, IoLoop&>,
              di::On<IoLoop>>,
          di::Bind<
              ITicker,
              Ticker,
              di::Ctor<const Trace&, di::Background&>,
              di::On<IoLoop>>,
          di::Bind<I<1>, ParallelNode<1>, di::Ctor<const Trace&>, di::Parallel>,
          di::Bind<I<2>, ParallelNode<2>, di::Ctor<const Trace&>, di::Parallel>,
          di::Bind<I<3>, BlockingNode<3>, di::Ctor<const Trace&>, di::Blocking>,
          di::Bind<
              I<4>,
              StrandNode<4, 1, 2>,
              di::Ctor<const Trace&, I<1>&, I<2>&>>,
          di::Bind<I<5>, StrandNode<5, 3>, di::Ctor<const Trace&, I<3>&>>> {};

struct ISlow {
  virtual ~ISlow() = default;
};
// Blocks its thread, as a legacy constructor doing synchronous I/O would.
class SlowConstructor : public ISlow {
 public:
  explicit SlowConstructor(const Trace& trace) {
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    trace.record("+slow");
  }
};

struct IAwaiting {
  virtual ~IAwaiting() = default;
};
class Awaiting : public IAwaiting {};
inline folly::coro::movable_task<std::unique_ptr<Awaiting>> makeAwaiting(
    const Trace& trace) {
  trace.record("awaiting");
  co_await folly::coro::sleep(std::chrono::milliseconds(150));
  co_return std::make_unique<Awaiting>();
}

struct LivenessModule
    : di::Module<
          di::Instance<Trace>,
          di::Bind<ISlow, SlowConstructor, di::Ctor<const Trace&>>,
          di::Bind<IAwaiting, Awaiting, di::CoFn<&makeAwaiting>>> {};

} // namespace di_exec_test

extern template class facebook::di::Container<di_exec_test::ExecModule>;
extern template class facebook::di::Container<di_exec_test::LivenessModule>;
