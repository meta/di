/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// A generated 100-node graph for SweepTest: node K depends on K-1 and K/2.
// K % 3 == 0 is a CoFn that starts a di::Background loop and then awaits a
// cancellable sleep; K % 3 == 1 has a co_cleanup step; the rest are sync.
// SweepModules.cpp is the owner TU.

#include <chrono>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <di/Background.h>
#include <di/Bind.h>
#include <di/Container.h>
#include <di/Module.h>
#include <folly/OperationCancelled.h>
#include <folly/coro/Cleanup.h>
#include <folly/coro/Sleep.h>
#include <folly/coro/Task.h>

namespace di_sweep_test {

namespace di = facebook::di;

inline constexpr int kNodes = 100;

// Owned by each test and provided as a di::Instance.
struct Log {
  struct State {
    std::mutex mutex;
    std::vector<std::string> lines;
    int failAt = -1;
  };
  std::shared_ptr<State> state = std::make_shared<State>();

  void add(std::string line) const {
    const std::lock_guard lock(state->mutex);
    state->lines.push_back(std::move(line));
  }
};

template <int K>
struct I {
  virtual ~I() = default;
};

template <int K>
class Lifetime {
 public:
  explicit Lifetime(const Log& log) : log_(log) {
    if (log_.state->failAt == K) {
      throw std::runtime_error("node " + std::to_string(K));
    }
    log_.add("+" + std::to_string(K));
  }
  Lifetime(const Lifetime&) = delete;
  Lifetime& operator=(const Lifetime&) = delete;
  ~Lifetime() {
    log_.add("-" + std::to_string(K));
  }

 private:
  Log log_;
};

template <int K, int... D>
class SyncNode : public I<K> {
 public:
  explicit SyncNode(const Log& log, I<D>&...) : lifetime_(log) {}

 private:
  Lifetime<K> lifetime_;
};

template <int K, int... D>
class CleanupNode : public I<K> {
 public:
  explicit CleanupNode(const Log& log, I<D>&...) : log_(log), lifetime_(log) {}

  friend folly::coro::movable_task<void> tag_invoke(
      folly::coro::co_cleanup_fn,
      CleanupNode&& self) {
    self.log_.add("c" + std::to_string(K));
    co_return;
  }

 private:
  Log log_;
  Lifetime<K> lifetime_;
};

template <int K>
class AsyncNode : public I<K> {
 public:
  explicit AsyncNode(const Log& log) : lifetime_(log) {}

 private:
  Lifetime<K> lifetime_;
};

inline folly::coro::movable_task<void> spinUntilCancelled() {
  try {
    while (true) {
      co_await folly::coro::sleep(std::chrono::milliseconds(1));
    }
  } catch (const folly::OperationCancelled&) {
  }
}

template <int K, int... D>
folly::coro::movable_task<std::unique_ptr<AsyncNode<K>>>
makeAsync(const Log& log, di::Background& background, I<D>&...) {
  background.add(spinUntilCancelled());
  co_await folly::coro::sleep(std::chrono::milliseconds(1));
  co_return std::make_unique<AsyncNode<K>>(log);
}

template <int K, int... D>
struct Kinds {
  using sync =
      di::Bind<I<K>, SyncNode<K, D...>, di::Ctor<const Log&, I<D>&...>>;
  using cleanup =
      di::Bind<I<K>, CleanupNode<K, D...>, di::Ctor<const Log&, I<D>&...>>;
  using async = di::Bind<I<K>, AsyncNode<K>, di::CoFn<&makeAsync<K, D...>>>;
  using type = std::conditional_t<
      K % 3 == 0,
      async,
      std::conditional_t<K % 3 == 1, cleanup, sync>>;
};
template <int K>
struct BindOf : Kinds<K, K - 1, K / 2> {};
template <>
struct BindOf<0> : Kinds<0> {};
template <>
struct BindOf<1> : Kinds<1, 0> {};
template <>
struct BindOf<2> : Kinds<2, 1> {};

// The dependencies of node k, as the test's own copy of the graph.
inline std::vector<int> depsOf(int k) {
  if (k == 0) {
    return {};
  }
  if (k <= 2) {
    return {k - 1};
  }
  return {k - 1, k / 2};
}

template <class Seq>
struct SweepOf;
template <int... K>
struct SweepOf<std::integer_sequence<int, K...>> {
  using type = di::Module<di::Instance<Log>, typename BindOf<K>::type...>;
};
struct SweepModule : SweepOf<std::make_integer_sequence<int, kNodes>>::type {};

// Eight independent leaves under one root, so every leaf is ready at once.
// The sweep graph has no such ties: K - 1 makes it a chain.
template <class Seq>
struct WideOf;
template <int... K>
struct WideOf<std::integer_sequence<int, K...>> {
  using type = di::Module<
      di::Instance<Log>,
      typename Kinds<K>::sync...,
      typename Kinds<8, K...>::sync>;
};
struct WideModule : WideOf<std::make_integer_sequence<int, 8>>::type {};

} // namespace di_sweep_test

extern template class facebook::di::Container<di_sweep_test::SweepModule>;
extern template class facebook::di::Container<di_sweep_test::WideModule>;
