/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Modules for the LazyContainer tests. LazyModules.cpp is their owner TU.

#include <atomic>
#include <chrono>
#include <map>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <di/Background.h>
#include <di/Bind.h>
#include <di/LazyContainer.h>
#include <di/Module.h>
#include <di/tests/ExecutionModules.h>
#include <folly/CancellationToken.h>
#include <folly/OperationCancelled.h>
#include <folly/coro/Baton.h>
#include <folly/coro/Cleanup.h>
#include <folly/coro/CurrentExecutor.h>
#include <folly/coro/Sleep.h>
#include <folly/coro/Task.h>
#include <folly/coro/WithCancellation.h>

namespace di_lazy_test {

namespace di = facebook::di;

struct Injected : std::runtime_error {
  explicit Injected(int k)
      : std::runtime_error("injected " + std::to_string(k)), node(k) {}
  int node;
};

// Owned by each test and provided as a di::Instance.
struct Probe {
  struct State {
    std::mutex mutex;
    std::vector<std::string> log;
    int failAt = -1;
    std::map<int, int> attempts;
    // Async factories wait on these before constructing.
    std::map<int, folly::coro::Baton*> gates;
    // co_cleanup steps wait on these, then the one at failCleanupAt throws.
    std::map<int, folly::coro::Baton*> cleanupGates;
    int failCleanupAt = -1;
    // Constructors currently running, and the most ever at once.
    std::atomic<int> active{0};
    std::atomic<int> maxActive{0};
  };
  std::shared_ptr<State> state = std::make_shared<State>();

  void add(std::string line) const {
    const std::lock_guard lock(state->mutex);
    state->log.push_back(std::move(line));
  }
  std::vector<std::string> log() const {
    const std::lock_guard lock(state->mutex);
    return state->log;
  }
  int attempts(int k) const {
    const std::lock_guard lock(state->mutex);
    const auto it = state->attempts.find(k);
    return it == state->attempts.end() ? 0 : it->second;
  }
  // Counts the attempt, holds the constructor open briefly so overlapping
  // constructors would be seen, and throws when K is failAt.
  void construct(int k) const {
    const int now = ++state->active;
    int seen = state->maxActive.load();
    while (now > seen && !state->maxActive.compare_exchange_weak(seen, now)) {
    }
    {
      const std::lock_guard lock(state->mutex);
      ++state->attempts[k];
    }
    std::this_thread::sleep_for(std::chrono::microseconds(200));
    --state->active;
    if (state->failAt == k) {
      throw Injected(k);
    }
    add("+" + std::to_string(k));
  }
};

template <int K>
struct I {
  virtual ~I() = default;
};

template <int K, int... D>
class Node : public I<K> {
 public:
  explicit Node(const Probe& probe, I<D>&...) : probe_(probe) {
    probe_.construct(K);
  }
  ~Node() override {
    probe_.add("-" + std::to_string(K));
  }

 private:
  Probe probe_;
};

template <int K>
class AsyncNode : public I<K> {
 public:
  explicit AsyncNode(const Probe& probe) : probe_(probe) {
    probe_.construct(K);
  }
  ~AsyncNode() override {
    probe_.add("-" + std::to_string(K));
  }

 private:
  Probe probe_;
};

template <int K, int... D>
folly::coro::movable_task<std::unique_ptr<AsyncNode<K>>> makeAsync(
    const Probe& probe,
    I<D>&...) {
  co_return std::make_unique<AsyncNode<K>>(probe);
}

// Logs "start K", waits on its gate (if the test set one), then constructs;
// logs "cancelled K" if it saw its token cancelled.
template <int K, int... D>
folly::coro::movable_task<std::unique_ptr<AsyncNode<K>>> makeGated(
    const Probe& probe,
    I<D>&...) {
  probe.add("start " + std::to_string(K));
  if (auto gate = probe.state->gates.find(K);
      gate != probe.state->gates.end()) {
    co_await *gate->second;
  }
  co_await folly::coro::co_reschedule_on_current_executor;
  if ((co_await folly::coro::co_current_cancellation_token)
          .isCancellationRequested()) {
    probe.add("cancelled " + std::to_string(K));
  }
  co_return std::make_unique<AsyncNode<K>>(probe);
}

// Logs "cK" when its co_cleanup runs.
template <int K, int... D>
class CleanupNode : public I<K> {
 public:
  explicit CleanupNode(const Probe& probe, I<D>&...) : probe_(probe) {
    probe_.construct(K);
  }
  ~CleanupNode() override {
    probe_.add("-" + std::to_string(K));
  }

  friend folly::coro::movable_task<void> tag_invoke(
      folly::coro::co_cleanup_fn,
      CleanupNode&& self) {
    const Probe probe = self.probe_;
    probe.add("c" + std::to_string(K));
    folly::coro::Baton* gate = nullptr;
    {
      const std::lock_guard lock(probe.state->mutex);
      if (auto it = probe.state->cleanupGates.find(K);
          it != probe.state->cleanupGates.end()) {
        gate = it->second;
      }
    }
    if (gate != nullptr) {
      co_await *gate;
    }
    if (probe.state->failCleanupAt == K) {
      throw Injected(K);
    }
  }

 private:
  Probe probe_;
};

// Logs "waiting K", then fails with OperationCancelled once its build is
// cancelled.
template <int K>
folly::coro::movable_task<std::unique_ptr<AsyncNode<K>>> makeUntilCancelled(
    const Probe& probe) {
  folly::coro::Baton cancelled;
  const folly::CancellationCallback onCancel(
      co_await folly::coro::co_current_cancellation_token,
      [&] { cancelled.post(); });
  probe.add("waiting " + std::to_string(K));
  co_await cancelled;
  throw folly::OperationCancelled{};
}

// Logs "stubborn K", then sleeps without looking at its token.
template <int K>
folly::coro::movable_task<std::unique_ptr<AsyncNode<K>>> makeStubborn(
    const Probe& probe) {
  probe.add("stubborn " + std::to_string(K));
  co_await folly::coro::co_withCancellation(
      folly::CancellationToken{}, folly::coro::sleep(std::chrono::seconds(2)));
  co_return std::make_unique<AsyncNode<K>>(probe);
}

inline folly::coro::movable_task<void> loopUntilCancelled(Probe probe, int k) {
  try {
    while (true) {
      co_await folly::coro::sleep(std::chrono::milliseconds(1));
    }
  } catch (const folly::OperationCancelled&) {
  }
  probe.add("loop " + std::to_string(k) + " exit");
}

// Starts a Background loop, then fails.
template <int K>
folly::coro::movable_task<std::unique_ptr<AsyncNode<K>>> makeFailingWithLoop(
    const Probe& probe,
    di::Background& background) {
  background.add(loopUntilCancelled(probe, K));
  co_await folly::coro::co_reschedule_on_current_executor;
  throw Injected(K);
}

template <int K, int... D>
using SyncBind =
    di::Bind<I<K>, Node<K, D...>, di::Ctor<const Probe&, I<D>&...>>;
template <int K, int... D>
using AsyncBind = di::Bind<I<K>, AsyncNode<K>, di::CoFn<&makeAsync<K, D...>>>;

// 0 <- 1 <- 2, and an unrelated 3.
struct LazySync : di::Module<
                      SyncBind<0>,
                      SyncBind<1, 0>,
                      SyncBind<2, 1>,
                      SyncBind<3>,
                      di::Instance<Probe>> {};

// 0 <- 1 (async) and 0 <- 2.
struct LazyMixed : di::Module<
                       SyncBind<0>,
                       AsyncBind<1, 0>,
                       SyncBind<2, 0>,
                       di::Instance<Probe>> {};

template <int K, int... D>
using GatedBind = di::Bind<I<K>, AsyncNode<K>, di::CoFn<&makeGated<K, D...>>>;

// 0 <- 1 (gated async); 2 and 3 gated async leaves; 4 <- {2, 3}.
struct LazyAsync : di::Module<
                       SyncBind<0>,
                       GatedBind<1, 0>,
                       GatedBind<2>,
                       GatedBind<3>,
                       SyncBind<4, 2, 3>,
                       di::Instance<Probe>> {};

// 0 (co_cleanup) <- {1, 2} <- 3; 6 waits for cancellation.
struct LazyStop
    : di::Module<
          di::Bind<I<0>, CleanupNode<0>, di::Ctor<const Probe&>>,
          SyncBind<1, 0>,
          SyncBind<2, 0>,
          SyncBind<3, 1, 2>,
          di::Bind<I<6>, AsyncNode<6>, di::CoFn<&makeUntilCancelled<6>>>,
          SyncBind<7, 6>,
          di::Instance<Probe>> {};

struct LazyStubborn
    : di::Module<
          di::Bind<I<8>, AsyncNode<8>, di::CoFn<&makeStubborn<8>>>,
          di::Instance<Probe>> {};

struct LazyBackground
    : di::Module<
          di::Bind<I<5>, AsyncNode<5>, di::CoFn<&makeFailingWithLoop<5>>>,
          di::Instance<Probe>> {};

// An event loop and a server placed on it, as in ExecutionModules.h.
struct LazyOn
    : di::Module<
          di::Instance<di_exec_test::Trace>,
          di::Bind<
              di_exec_test::IoLoop,
              di_exec_test::IoLoop,
              di::Ctor<const di_exec_test::Trace&>>,
          di::Bind<
              di_exec_test::IServer,
              di_exec_test::Server,
              di::Ctor<const di_exec_test::Trace&, di_exec_test::IoLoop&>,
              di::On<di_exec_test::IoLoop>>> {};

// 1 <- 0, with only 1 a root; 0 is consumed only by reference.
struct LazyRooted : di::Module<
                        SyncBind<0>,
                        SyncBind<1, 0>,
                        di::Roots<I<1>>,
                        di::Instance<Probe>> {};
struct LazyRootedForTesting : di::Module<LazyRooted, di::detail::ForTesting> {};

} // namespace di_lazy_test

extern template class facebook::di::LazyContainer<
    di_lazy_test::LazyRootedForTesting>;
extern template class facebook::di::LazyContainer<di_lazy_test::LazySync>;
extern template class facebook::di::LazyContainer<di_lazy_test::LazyMixed>;
extern template class facebook::di::LazyContainer<di_lazy_test::LazyAsync>;
extern template class facebook::di::LazyContainer<di_lazy_test::LazyBackground>;
extern template class facebook::di::LazyContainer<di_lazy_test::LazyOn>;
extern template class facebook::di::LazyContainer<di_lazy_test::LazyStop>;
extern template class facebook::di::LazyContainer<di_lazy_test::LazyStubborn>;
