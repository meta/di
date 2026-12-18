/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Modules for AsyncContainerTest. AsyncTestModules.cpp is their owner TU.

#include <atomic>
#include <chrono>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <di/Background.h>
#include <di/Bind.h>
#include <di/Container.h>
#include <di/Module.h>
#include <folly/CancellationToken.h>
#include <folly/OperationCancelled.h>
#include <folly/coro/Baton.h>
#include <folly/coro/Cleanup.h>
#include <folly/coro/CurrentExecutor.h>
#include <folly/coro/Sleep.h>
#include <folly/coro/Task.h>
#include <folly/coro/WithCancellation.h>

namespace di_async_test {

namespace di = facebook::di;

struct Injected : std::runtime_error {
  explicit Injected(int k)
      : std::runtime_error("injected " + std::to_string(k)), node(k) {}
  int node;
};

// Owned by each test and provided as a di::Instance, never a global.
struct Probe {
  struct State {
    // Constructors may overlap under Serialize::ByExecutor.
    std::mutex mutex;
    std::vector<std::string> log;
    int failAt = -1;
    std::map<int, folly::coro::Baton*> gates;
    // Async factories that started and have not finished.
    std::set<int> inFlight;
    std::map<int, folly::coro::Baton*> cleanupGates;
    // co_cleanup steps that started and have not finished.
    std::set<int> cleaning;
    std::atomic<int> ticks{0};
    std::atomic<int> active{0};
    std::atomic<int> maxActive{0};
  };
  std::shared_ptr<State> state = std::make_shared<State>();

  // Brackets every stretch of constructor or factory code; the strand must
  // never run two at once.
  void enter() const {
    const int now = ++state->active;
    int seen = state->maxActive.load();
    while (now > seen && !state->maxActive.compare_exchange_weak(seen, now)) {
    }
  }
  void exit() const {
    --state->active;
  }
  void add(std::string line) const {
    const std::lock_guard lock(state->mutex);
    state->log.push_back(std::move(line));
  }
  void mark(std::set<int>& set, int k, bool in) const {
    const std::lock_guard lock(state->mutex);
    if (in) {
      set.insert(k);
    } else {
      set.erase(k);
    }
  }
};

template <int K>
struct I {
  virtual ~I() = default;
};

// Logs "+K" when built and "-K" when destroyed; throws when K is failAt.
template <int K>
class Lifetime {
 public:
  explicit Lifetime(const Probe& probe) : probe_(probe) {
    probe_.enter();
    if (probe_.state->failAt == K) {
      probe_.exit();
      throw Injected(K);
    }
    probe_.add("+" + std::to_string(K));
    probe_.exit();
  }
  Lifetime(const Lifetime&) = delete;
  Lifetime& operator=(const Lifetime&) = delete;
  ~Lifetime() {
    probe_.add("-" + std::to_string(K));
  }

 private:
  Probe probe_;
};

template <int K, int... D>
class SyncNode : public I<K> {
 public:
  explicit SyncNode(const Probe& probe, I<D>&...) : lifetime_(probe) {}

 private:
  Lifetime<K> lifetime_;
};

// Logs "cK" when its co_cleanup starts, then suspends on its cleanup gate (if
// the test set one) and once more on the executor.
template <int K, int... D>
class CleanupNode : public I<K> {
 public:
  explicit CleanupNode(const Probe& probe, I<D>&...)
      : probe_(probe), lifetime_(probe) {}

  friend folly::coro::movable_task<void> tag_invoke(
      folly::coro::co_cleanup_fn,
      CleanupNode&& self) {
    const Probe probe = self.probe_;
    probe.enter();
    probe.mark(probe.state->cleaning, K, true);
    probe.add("c" + std::to_string(K));
    probe.exit();
    if (auto gate = probe.state->cleanupGates.find(K);
        gate != probe.state->cleanupGates.end()) {
      co_await *gate->second;
    }
    co_await folly::coro::co_reschedule_on_current_executor;
    probe.enter();
    probe.mark(probe.state->cleaning, K, false);
    probe.exit();
  }

 private:
  Probe probe_;
  Lifetime<K> lifetime_;
};

template <int K>
class AsyncNode : public I<K> {
 public:
  explicit AsyncNode(const Probe& probe) : lifetime_(probe) {}

 private:
  Lifetime<K> lifetime_;
};

// Suspends on its gate (if the test set one) and once more on the executor,
// so other ready nodes can run in between.
template <int K, int... D>
folly::coro::movable_task<std::unique_ptr<AsyncNode<K>>> makeAsyncNode(
    const Probe& probe,
    I<D>&...) {
  probe.enter();
  probe.mark(probe.state->inFlight, K, true);
  probe.exit();
  if (auto gate = probe.state->gates.find(K);
      gate != probe.state->gates.end()) {
    co_await *gate->second;
  }
  co_await folly::coro::co_reschedule_on_current_executor;
  probe.enter();
  probe.mark(probe.state->inFlight, K, false);
  probe.exit();
  co_return std::make_unique<AsyncNode<K>>(probe);
}

// Suspends until the build is cancelled, then fails with OperationCancelled.
template <int K>
folly::coro::movable_task<std::unique_ptr<AsyncNode<K>>> makeUntilCancelled(
    const Probe& probe) {
  folly::coro::Baton cancelled;
  const folly::CancellationCallback onCancel(
      co_await folly::coro::co_current_cancellation_token,
      [&] { cancelled.post(); });
  co_await cancelled;
  probe.add("cancelled " + std::to_string(K));
  throw folly::OperationCancelled{};
}

template <int K, int... D>
using SyncBind =
    di::Bind<I<K>, SyncNode<K, D...>, di::Ctor<const Probe&, I<D>&...>>;
template <int K, int... D>
using AsyncBind =
    di::Bind<I<K>, AsyncNode<K>, di::CoFn<&makeAsyncNode<K, D...>>>;
template <int K, int... D>
using CleanupBind =
    di::Bind<I<K>, CleanupNode<K, D...>, di::Ctor<const Probe&, I<D>&...>>;

// 0 and 1 are leaves; 2 <- {0, 1}; 3 <- 0; 4 <- {2, 3}; 5 <- 4.
// 1, 3 and 5 are built asynchronously; 4 has an async teardown step.
struct MixedModule : di::Module<
                         SyncBind<0>,
                         AsyncBind<1>,
                         SyncBind<2, 0, 1>,
                         AsyncBind<3, 0>,
                         CleanupBind<4, 2, 3>,
                         AsyncBind<5, 4>,
                         di::Instance<Probe>> {};

inline const std::vector<std::vector<int>>
    kMixedDeps{{}, {}, {0, 1}, {0}, {2, 3}, {4}};
inline const std::vector<bool>
    kMixedAsync{false, true, false, true, false, true};

// 0 <- {1, 2} <- 3, every node with an async teardown step.
struct CleanupDiamond : di::Module<
                            CleanupBind<0>,
                            CleanupBind<1, 0>,
                            CleanupBind<2, 0>,
                            CleanupBind<3, 1, 2>,
                            di::Instance<Probe>> {};

inline const std::vector<std::vector<int>> kDiamondDeps{{}, {0}, {0}, {1, 2}};

// Ticks until its Background is cancelled, then logs its exit.
inline folly::coro::movable_task<void> tickUntilCancelled(Probe probe, int k) {
  try {
    while (true) {
      ++probe.state->ticks;
      co_await folly::coro::sleep(std::chrono::milliseconds(1));
    }
  } catch (const folly::OperationCancelled&) {
  }
  probe.add("loop " + std::to_string(k) + " exit");
}

template <int K>
class LoopNode : public I<K> {
 public:
  LoopNode(const Probe& probe, di::Background& background) : probe_(probe) {
    background.add(tickUntilCancelled(probe, K));
    probe_.add("+" + std::to_string(K));
  }
  ~LoopNode() override {
    probe_.add("-" + std::to_string(K));
  }

 private:
  Probe probe_;
};

// Starts a Background loop, then fails.
inline folly::coro::movable_task<std::unique_ptr<AsyncNode<2>>>
makeFailingWithLoop(const Probe& probe, di::Background& background) {
  background.add(tickUntilCancelled(probe, 2));
  co_await folly::coro::co_reschedule_on_current_executor;
  throw Injected(2);
}

// Keeps its Background and uses it after the drain: in co_cleanup and in its
// destructor.
template <int K>
class KeepsBackground : public I<K> {
 public:
  KeepsBackground(const Probe& probe, di::Background& background)
      : probe_(probe), background_(background) {}
  ~KeepsBackground() override {
    probe_.add(
        background_.cancellationToken().isCancellationRequested()
            ? "-" + std::to_string(K) + " cancelled"
            : "-" + std::to_string(K) + " live");
  }

  friend folly::coro::movable_task<void> tag_invoke(
      folly::coro::co_cleanup_fn,
      KeepsBackground&& self) {
    try {
      self.background_.add(
          []() -> folly::coro::movable_task<void> { co_return; }());
      self.probe_.add("added");
    } catch (const std::logic_error&) {
      self.probe_.add("refused");
    }
    co_return;
  }

 private:
  Probe probe_;
  di::Background& background_;
};

// Requests its Background under a name.
template <int K>
class NamedLoopNode : public I<K> {
 public:
  NamedLoopNode(
      const Probe& probe,
      di::Named<di::Background&, "loop"> background) {
    background.get().add(tickUntilCancelled(probe, K));
  }
};

struct BackgroundModule
    : di::Module<
          di::Bind<I<1>, LoopNode<1>, di::Ctor<const Probe&, di::Background&>>,
          di::Instance<Probe>> {};
struct KeepsBackgroundModule : di::Module<
                                   di::Bind<
                                       I<6>,
                                       KeepsBackground<6>,
                                       di::Ctor<const Probe&, di::Background&>>,
                                   di::Instance<Probe>> {};
struct NamedBackgroundModule
    : di::Module<
          di::Bind<
              I<7>,
              NamedLoopNode<7>,
              di::Ctor<const Probe&, di::Named<di::Background&, "loop">>>,
          di::Instance<Probe>> {};
struct FailingBackgroundModule
    : di::Module<
          di::Bind<I<2>, AsyncNode<2>, di::CoFn<&makeFailingWithLoop>>,
          di::Instance<Probe>> {};

// Its destructor outlives any reasonable teardown deadline.
template <int K>
class SleepyDestructor : public I<K> {
 public:
  explicit SleepyDestructor(const Probe&) {}
  ~SleepyDestructor() override {
    std::this_thread::sleep_for(std::chrono::seconds(2));
  }
};
// Blocks the strand far past any reasonable build deadline.
template <int K>
class SleepyConstructor : public I<K> {
 public:
  explicit SleepyConstructor(const Probe&) {
    std::this_thread::sleep_for(std::chrono::seconds(2));
  }
};
// Sleeps without looking at its cancellation token.
inline folly::coro::movable_task<void> sleepIgnoringCancellation() {
  co_await folly::coro::co_withCancellation(
      folly::CancellationToken{}, folly::coro::sleep(std::chrono::seconds(10)));
}
template <int K>
class StubbornLoopNode : public I<K> {
 public:
  StubbornLoopNode(const Probe&, di::Background& background) {
    background.add(sleepIgnoringCancellation());
  }
};
template <int K>
folly::coro::movable_task<std::unique_ptr<AsyncNode<K>>> makeStubborn(
    const Probe& probe) {
  co_await sleepIgnoringCancellation();
  co_return std::make_unique<AsyncNode<K>>(probe);
}

struct SleepyModule
    : di::Module<
          SyncBind<0>,
          di::Bind<I<1>, SleepyDestructor<1>, di::Ctor<const Probe&>>,
          di::Instance<Probe>> {};
struct HungBuildModule
    : di::Module<
          di::Bind<I<9>, SleepyConstructor<9>, di::Ctor<const Probe&>>,
          di::Instance<Probe>> {};
struct StubbornBackgroundModule
    : di::Module<
          di::Bind<
              I<3>,
              StubbornLoopNode<3>,
              di::Ctor<const Probe&, di::Background&>>,
          di::Instance<Probe>> {};
// 4 never finishes on its own; 5 fails (failAt = 5), so rollback must wait.
struct StubbornRollbackModule
    : di::Module<
          di::Bind<I<4>, AsyncNode<4>, di::CoFn<&makeStubborn<4>>>,
          SyncBind<5>,
          di::Instance<Probe>> {};

// 1 waits for cancellation; 0 is built first.
struct CancellableModule
    : di::Module<
          SyncBind<0>,
          di::Bind<I<1>, AsyncNode<1>, di::CoFn<&makeUntilCancelled<1>>>,
          di::Instance<Probe>> {};

// Async factories but no async teardown: the destructor tears it down.
// 0 <- 3 -> {1, 2}; 1 and 2 are built asynchronously.
struct AsyncBuildOnly : di::Module<
                            SyncBind<0>,
                            AsyncBind<1>,
                            AsyncBind<2>,
                            SyncBind<3, 0, 1, 2>,
                            di::Instance<Probe>> {};

// Built as a node of OuterModule.
struct InnerModule
    : di::Module<CleanupBind<10>, SyncBind<11, 10>, di::Instance<Probe>> {};

} // namespace di_async_test

extern template class facebook::di::Container<di_async_test::InnerModule>;

namespace di_async_test {

inline folly::coro::movable_task<std::unique_ptr<di::Container<InnerModule>>>
makeInner(const Probe& probe) {
  auto inner = std::make_unique<di::Container<InnerModule>>(di::provide(probe));
  co_await inner->co_build();
  co_return inner;
}

// The inner container and 20 are independent.
struct OuterModule : di::Module<
                         di::Bind<
                             di::Container<InnerModule>,
                             di::Container<InnerModule>,
                             di::CoFn<&makeInner>>,
                         CleanupBind<20>,
                         di::Instance<Probe>> {};

} // namespace di_async_test

extern template class facebook::di::Container<di_async_test::MixedModule>;
extern template class facebook::di::Container<di_async_test::CleanupDiamond>;
extern template class facebook::di::Container<di_async_test::AsyncBuildOnly>;
extern template class facebook::di::Container<di_async_test::CancellableModule>;
extern template class facebook::di::Container<di_async_test::BackgroundModule>;
extern template class facebook::di::Container<
    di_async_test::KeepsBackgroundModule>;
extern template class facebook::di::Container<
    di_async_test::NamedBackgroundModule>;
extern template class facebook::di::Container<di_async_test::SleepyModule>;
extern template class facebook::di::Container<di_async_test::HungBuildModule>;
extern template class facebook::di::Container<
    di_async_test::StubbornBackgroundModule>;
extern template class facebook::di::Container<
    di_async_test::StubbornRollbackModule>;
extern template class facebook::di::Container<
    di_async_test::FailingBackgroundModule>;
extern template class facebook::di::Container<di_async_test::OuterModule>;
