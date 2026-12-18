/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Modules for MoveOnlyTest: every recipe kind building impls that are
// move-only or not movable at all. MoveOnlyModules.cpp is their owner TU.

#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <di/Bind.h>
#include <di/Container.h>
#include <di/Module.h>
#include <folly/coro/Cleanup.h>
#include <folly/coro/Task.h>

namespace di_move_test {

namespace di = facebook::di;

// Owned by each test and provided as a di::Instance, never a global.
struct Log {
  struct State {
    std::vector<std::string> lines;
    int failAt = -1;
  };
  std::shared_ptr<State> state = std::make_shared<State>();

  void add(std::string line) const {
    state->lines.push_back(std::move(line));
  }
  void maybeFail(int k) const {
    if (state->failAt == k) {
      throw std::runtime_error("node " + std::to_string(k));
    }
  }
};

template <int K>
struct I {
  virtual ~I() = default;
};

// Neither copyable nor movable.
template <int K>
class Pinned : public I<K> {
 public:
  explicit Pinned(const Log& log) : log_(log) {
    log_.maybeFail(K);
    log_.add("+" + std::to_string(K));
  }
  Pinned(const Pinned&) = delete;
  Pinned& operator=(const Pinned&) = delete;
  ~Pinned() override {
    log_.add("-" + std::to_string(K));
  }

 private:
  Log log_;
  std::mutex mutex_;
};

// Movable, not copyable. A moved-from instance logs nothing, so every
// constructed object logs "-K" exactly once however often it was moved.
template <int K>
class MoveOnly : public I<K> {
 public:
  explicit MoveOnly(const Log& log)
      : log_(log), token_(std::make_unique<int>(K)) {
    log_.maybeFail(K);
    log_.add("+" + std::to_string(K));
  }
  MoveOnly(MoveOnly&&) noexcept = default;
  ~MoveOnly() override {
    if (token_) {
      log_.add("-" + std::to_string(K));
    }
  }

 private:
  Log log_;
  std::unique_ptr<int> token_;
};

struct PinnedDeps {
  const Log& log;
};
template <int K>
class PinnedFromDeps : public I<K> {
 public:
  using Deps = PinnedDeps;
  explicit PinnedFromDeps(PinnedDeps deps) : pinned_(deps.log) {}

 private:
  Pinned<K> pinned_;
};

template <int K>
struct Aggregate {
  const Log& log;
};

// Its only field lives in an aggregate base.
struct LogField {
  const Log& log;
};
template <int K>
struct BaseFieldAggregate : LogField {};

template <int K>
std::shared_ptr<Pinned<K>> makePinnedShared(const Log& log) {
  return std::make_shared<Pinned<K>>(log);
}
template <int K>
folly::coro::movable_task<std::shared_ptr<Pinned<K>>> makePinnedSharedAsync(
    const Log& log) {
  co_return std::make_shared<Pinned<K>>(log);
}

template <int K>
Pinned<K> makePinned(const Log& log) {
  return Pinned<K>(log);
}
template <int K>
MoveOnly<K> makeMoveOnly(const Log& log) {
  return MoveOnly<K>(log);
}
template <int K>
std::unique_ptr<Pinned<K>> makePinnedPtr(const Log& log) {
  return std::make_unique<Pinned<K>>(log);
}
template <int K>
folly::coro::movable_task<MoveOnly<K>> makeMoveOnlyAsync(const Log& log) {
  co_return MoveOnly<K>(log);
}
template <int K>
folly::coro::movable_task<std::unique_ptr<Pinned<K>>> makePinnedAsync(
    const Log& log) {
  co_return std::make_unique<Pinned<K>>(log);
}

// Not movable, with an async teardown step.
template <int K>
class PinnedCleanup : public I<K> {
 public:
  explicit PinnedCleanup(const Log& log) : pinned_(log), log_(log) {}

  friend folly::coro::movable_task<void> tag_invoke(
      folly::coro::co_cleanup_fn,
      PinnedCleanup&& self) {
    self.log_.add("c" + std::to_string(K));
    co_return;
  }

 private:
  Pinned<K> pinned_;
  Log log_;
};

template <int K>
using PinnedCtor = di::Bind<I<K>, Pinned<K>, di::Ctor<const Log&>>;

// One node per recipe kind, all shared storage.
struct SharedModule
    : di::Module<
          di::Instance<Log>,
          PinnedCtor<0>,
          di::Bind<I<1>, PinnedFromDeps<1>>,
          di::Bind<Aggregate<2>, Aggregate<2>>,
          di::Bind<I<3>, Pinned<3>, di::Fn<&makePinned<3>>>,
          di::Bind<I<4>, MoveOnly<4>, di::Fn<&makeMoveOnly<4>>>,
          di::Bind<I<5>, Pinned<5>, di::Fn<&makePinnedPtr<5>>>,
          di::Bind<I<6>, MoveOnly<6>, di::CoFn<&makeMoveOnlyAsync<6>>>,
          di::Bind<I<7>, Pinned<7>, di::CoFn<&makePinnedAsync<7>>>,
          di::Bind<I<8>, Pinned<8>, di::Fn<[](const Log& log) {
                     return std::make_unique<Pinned<8>>(log);
                   }>>,
          di::Bind<I<9>, PinnedCleanup<9>, di::Ctor<const Log&>>,
          di::Bind<
              I<10>,
              Pinned<10>,
              di::CoFn<
                  [](const Log& log) -> folly::coro::movable_task<
                                         std::unique_ptr<Pinned<10>>> {
                    co_return std::make_unique<Pinned<10>>(log);
                  }>>,
          di::Bind<I<11>, Pinned<11>, di::Fn<&makePinnedShared<11>>>,
          di::Bind<I<12>, Pinned<12>, di::CoFn<&makePinnedSharedAsync<12>>>,
          di::Bind<BaseFieldAggregate<13>, BaseFieldAggregate<13>>> {};

// The recipe kinds that allow di::Inline storage.
struct InlineModule
    : di::Module<
          di::Instance<Log>,
          di::Bind<I<0>, Pinned<0>, di::Ctor<const Log&>, di::Inline>,
          di::Bind<I<1>, PinnedFromDeps<1>, di::Inline>,
          di::Bind<Aggregate<2>, Aggregate<2>, di::Inline>,
          di::Bind<I<3>, Pinned<3>, di::Fn<&makePinned<3>>, di::Inline>,
          di::Bind<I<4>, MoveOnly<4>, di::Fn<&makeMoveOnly<4>>, di::Inline>,
          di::Bind<BaseFieldAggregate<5>, BaseFieldAggregate<5>, di::Inline>,
          di::SyncOnly> {};

// The same Inline nodes without the SyncOnly claim, so co_build and the
// destructor run them through the scheduler's step functions.
struct InlineAsyncModule
    : di::Module<
          di::Instance<Log>,
          di::Bind<I<0>, Pinned<0>, di::Ctor<const Log&>, di::Inline>,
          di::Bind<I<1>, PinnedFromDeps<1>, di::Inline>,
          di::Bind<Aggregate<2>, Aggregate<2>, di::Inline>,
          di::Bind<I<3>, Pinned<3>, di::Fn<&makePinned<3>>, di::Inline>,
          di::Bind<I<4>, MoveOnly<4>, di::Fn<&makeMoveOnly<4>>, di::Inline>> {};

// A Named shared_ptr taken by const reference: the reference must outlive the
// constructor call.
struct INamedUser {
  virtual ~INamedUser() = default;
  virtual const std::shared_ptr<I<20>>& held() const = 0;
};
class NamedUser : public INamedUser {
 public:
  explicit NamedUser(di::Named<const std::shared_ptr<I<20>>&, "pinned"> p)
      : held_(p.get()) {}
  const std::shared_ptr<I<20>>& held() const override {
    return held_;
  }

 private:
  std::shared_ptr<I<20>> held_;
};
struct NamedSharedModule
    : di::Module<
          di::Instance<Log>,
          di::Bind<
              di::Named<I<20>, "pinned">,
              Pinned<20>,
              di::Ctor<const Log&>>,
          di::Bind<
              INamedUser,
              NamedUser,
              di::Ctor<di::Named<const std::shared_ptr<I<20>>&, "pinned">>>,
          di::SyncOnly> {};

// A provided value that is move-only, under a plain and a qualified key.
struct Secret {
  std::unique_ptr<int> value;
};
using NamedSecret = di::Named<Secret, "named">;
struct ISecrets {
  virtual ~ISecrets() = default;
  virtual int sum() const = 0;
};
class Secrets : public ISecrets {
 public:
  Secrets(const Secret& plain, di::Named<const Secret&, "named"> named)
      : sum_(*plain.value + *named.get().value) {}
  int sum() const override {
    return sum_;
  }

 private:
  int sum_;
};
struct SecretModule
    : di::Module<
          di::Instance<Secret>,
          di::Instance<NamedSecret>,
          di::Bind<
              ISecrets,
              Secrets,
              di::Ctor<const Secret&, di::Named<const Secret&, "named">>>,
          di::SyncOnly> {};

// Logs "-tracked" once when the live (not moved-from) instance dies.
struct Tracked {
  Log log;
  std::unique_ptr<int> live = std::make_unique<int>(0);
  Tracked(Tracked&&) noexcept = default;
  explicit Tracked(Log l) : log(std::move(l)) {}
  ~Tracked() {
    if (live) {
      log.add("-tracked");
    }
  }
};
// Its move constructor throws once `moves` moves are used up.
struct ThrowsOnMove {
  int moves;
  explicit ThrowsOnMove(int n) : moves(n) {}
  ThrowsOnMove(ThrowsOnMove&& other) : moves(other.moves - 1) {
    if (other.moves == 0) {
      throw std::runtime_error("move");
    }
  }
};
struct TwoInstancesModule : di::Module<
                                di::Instance<Tracked>,
                                di::Instance<ThrowsOnMove>,
                                di::SyncOnly> {};

} // namespace di_move_test

extern template class facebook::di::Container<di_move_test::SharedModule>;
extern template class facebook::di::Container<di_move_test::InlineModule>;
extern template class facebook::di::Container<di_move_test::InlineAsyncModule>;
extern template class facebook::di::Container<di_move_test::NamedSharedModule>;
extern template class facebook::di::Container<di_move_test::SecretModule>;
extern template class facebook::di::Container<di_move_test::TwoInstancesModule>;
