/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Modules for IdentityTest: several keys served by one object.
// IdentityModules.cpp is their owner TU.

#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include <di/Bind.h>
#include <di/Container.h>
#include <di/Module.h>
#include <folly/coro/Task.h>

namespace di_identity_test {

namespace di = facebook::di;

// Owned by each test and provided as a di::Instance.
struct Log {
  struct State {
    std::mutex mutex;
    std::vector<std::string> lines;
  };
  std::shared_ptr<State> state = std::make_shared<State>();

  void add(std::string line) const {
    const std::lock_guard lock(state->mutex);
    state->lines.push_back(std::move(line));
  }
  std::vector<std::string> lines() const {
    const std::lock_guard lock(state->mutex);
    return state->lines;
  }
};

struct IA {
  virtual ~IA() = default;
};
struct IB {
  virtual ~IB() = default;
};
struct IC {
  virtual ~IC() = default;
};

// One implementation of three interfaces.
class Both : public IA, public IB, public IC {
 public:
  explicit Both(const Log& log) : log_(log) {
    log_.add("+Both");
  }
  ~Both() override {
    log_.add("-Both");
  }

 private:
  Log log_;
};

inline folly::coro::movable_task<std::unique_ptr<Both>> makeBoth(
    const Log& log) {
  co_return std::make_unique<Both>(log);
}

class UsesA {
 public:
  UsesA(const Log& log, IA& a) : log_(log), a_(a) {
    log_.add("+UsesA");
  }
  ~UsesA() {
    log_.add("-UsesA");
  }
  IA& a() const {
    return a_;
  }

 private:
  Log log_;
  IA& a_;
};

class UsesB {
 public:
  UsesB(const Log& log, IB& b) : log_(log), b_(b) {
    log_.add("+UsesB");
  }
  ~UsesB() {
    log_.add("-UsesB");
  }
  IB& b() const {
    return b_;
  }

 private:
  Log log_;
  IB& b_;
};

struct PartB;
struct IA2 {
  virtual ~IA2() = default;
};
struct IX {
  virtual ~IX() = default;
};
struct Leaf : IX {};
// Two parts that need each other, built together by one composite.
struct PartA : IA, IA2 {
  PartB* peer = nullptr;
  Leaf leaf;
};
struct PartB : IB {
  PartA* peer = nullptr;
};
class Pair {
 public:
  explicit Pair(const Log& log) : log_(log) {
    a.peer = &b;
    b.peer = &a;
    log_.add("+Pair");
  }
  ~Pair() {
    log_.add("-Pair");
  }
  PartA a;
  PartB b;

 private:
  Log log_;
};

// Another implementation of both interfaces, and one of IA only.
class Other : public IA, public IB {
 public:
  explicit Other(const Log& log) {
    log.add("+Other");
  }
};
class OtherA : public IA {
 public:
  explicit OtherA(const Log& log) {
    log.add("+OtherA");
  }
};

struct IStore {
  virtual ~IStore() = default;
  virtual int value() const = 0;
};
struct RealStore : IStore {
  int value() const override {
    return 1;
  }
};
struct FakeStore : IStore {
  int value() const override {
    return 2;
  }
};
class Reader {
 public:
  explicit Reader(IStore& store) : store_(store) {}
  int read() const {
    return store_.value();
  }

 private:
  IStore& store_;
};

using BothA = di::Bind<IA, Both, di::Ctor<const Log&>>;
using BothB = di::Bind<IB, Both, di::Ctor<const Log&>>;

struct SharedImpl : di::Module<
                        BothA,
                        BothB,
                        di::Bind<UsesA, UsesA, di::Ctor<const Log&, IA&>>,
                        di::Bind<UsesB, UsesB, di::Ctor<const Log&, IB&>>,
                        di::Instance<Log>,
                        di::SyncOnly> {};

struct QualifiedImpl
    : di::Module<
          BothA,
          di::Bind<di::Named<IB, "x">, Both, di::Ctor<const Log&>>,
          di::Instance<Log>,
          di::SyncOnly> {};

struct AliasModule : di::Module<
                         BothA,
                         di::Alias<IB, IA>,
                         di::Bind<UsesA, UsesA, di::Ctor<const Log&, IA&>>,
                         di::Bind<UsesB, UsesB, di::Ctor<const Log&, IB&>>,
                         di::Instance<Log>,
                         di::SyncOnly> {};

// IC -> IB -> IA.
struct AliasChainModule : di::Module<
                              BothA,
                              di::Alias<IC, IB>,
                              di::Alias<IB, IA>,
                              di::Instance<Log>,
                              di::SyncOnly> {};

struct ProjectModule : di::Module<
                           di::Bind<Pair, Pair, di::Ctor<const Log&>>,
                           di::Project<IA, &Pair::a>,
                           di::Project<IB, &Pair::b>,
                           di::Bind<UsesA, UsesA, di::Ctor<const Log&, IA&>>,
                           di::Bind<UsesB, UsesB, di::Ctor<const Log&, IB&>>,
                           di::Instance<Log>,
                           di::SyncOnly> {};

// An alias of a projection, and a projection of a projection.
struct ProjectChainModule : di::Module<
                                di::Bind<Pair, Pair, di::Ctor<const Log&>>,
                                di::Project<PartA, &Pair::a>,
                                di::Project<IX, &PartA::leaf>,
                                di::Project<IA, &Pair::a>,
                                di::Alias<IA2, IA>,
                                di::Instance<Log>,
                                di::SyncOnly> {};
struct Production : di::Module<
                        di::Bind<IStore, RealStore, di::Ctor<>>,
                        di::Bind<Reader, Reader, di::Ctor<IStore&>>,
                        di::SyncOnly> {};
struct Harness
    : di::Module<Production, di::Override<IStore, FakeStore, di::Ctor<>>> {};

struct BothModule : di::Module<BothA, BothB, di::Instance<Log>, di::SyncOnly> {
};
struct OverrideBoth : di::Module<
                          BothModule,
                          di::Override<IA, Other, di::Ctor<const Log&>>,
                          di::Override<IB, Other, di::Ctor<const Log&>>> {};
struct SplitBoth
    : di::Module<
          BothModule,
          di::Override<IA, OtherA, di::Ctor<const Log&>, di::PerKey>> {};

// An alias follows the key it names, through an override of that key.
struct AliasBase
    : di::Module<BothA, di::Alias<IB, IA>, di::Instance<Log>, di::SyncOnly> {};
struct OverrideAliased
    : di::Module<AliasBase, di::Override<IA, Other, di::Ctor<const Log&>>> {};

struct SharedAsyncImpl : di::Module<
                             di::Bind<IA, Both, di::CoFn<&makeBoth>>,
                             di::Bind<IB, Both, di::CoFn<&makeBoth>>,
                             di::Instance<Log>> {};

} // namespace di_identity_test

extern template class facebook::di::Container<di_identity_test::SharedImpl>;
extern template class facebook::di::Container<di_identity_test::QualifiedImpl>;
extern template class facebook::di::Container<
    di_identity_test::SharedAsyncImpl>;
extern template class facebook::di::Container<di_identity_test::AliasModule>;
extern template class facebook::di::Container<di_identity_test::ProjectModule>;
extern template class facebook::di::Container<
    di_identity_test::AliasChainModule>;
extern template class facebook::di::Container<
    di_identity_test::ProjectChainModule>;
extern template class facebook::di::Container<di_identity_test::Harness>;
extern template class facebook::di::Container<di_identity_test::OverrideBoth>;
extern template class facebook::di::Container<di_identity_test::SplitBoth>;
extern template class facebook::di::Container<
    di_identity_test::OverrideAliased>;
