/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Modules for SelectTest: di::Select bindings with bool and index selectors.
// SelectModules.cpp is their owner TU.

#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <di/Bind.h>
#include <di/Container.h>
#include <di/Fwd.h>
#include <di/LazyContainer.h>
#include <di/Module.h>
#include <di/Scope.h>
#include <folly/coro/Cleanup.h>
#include <folly/coro/Task.h>
#include <folly/io/async/ScopedEventBaseThread.h>

namespace di_select_test {

namespace di = facebook::di;

struct Log {
  std::shared_ptr<std::vector<std::string>> lines =
      std::make_shared<std::vector<std::string>>();
  std::shared_ptr<std::mutex> mutex = std::make_shared<std::mutex>();

  void add(std::string line) const {
    const std::lock_guard<std::mutex> lock(*mutex);
    lines->push_back(std::move(line));
  }
  bool has(const std::string& line) const {
    const std::lock_guard<std::mutex> lock(*mutex);
    for (const auto& l : *lines) {
      if (l == line) {
        return true;
      }
    }
    return false;
  }
};

struct Flags {
  bool fast = true;
  int mode = 0;
};

struct IStore {
  virtual ~IStore() = default;
};
struct Store : IStore {
  explicit Store(const Log& log) : log_(log) {}
  ~Store() override {
    log_.add("-Store");
  }

 private:
  Log log_;
};

struct IFoo {
  virtual ~IFoo() = default;
  virtual std::string name() const = 0;
};
struct FooA : IFoo {
  explicit FooA(IStore&) {}
  std::string name() const override {
    return "FooA";
  }
};
struct FooB : IFoo {
  std::string name() const override {
    return "FooB";
  }
};
inline bool pickFast(const Flags& flags) {
  return flags.fast;
}

struct IMode {
  virtual ~IMode() = default;
  virtual std::string name() const = 0;
};
// Alternatives with deduced recipes (a Deps aggregate) and an explicit one.
struct ModeADeps {
  IStore& store;
};
struct ModeA : IMode {
  using Deps = ModeADeps;
  explicit ModeA(ModeADeps) {}
  std::string name() const override {
    return "ModeA";
  }
};
struct ModeBDeps {};
struct ModeB : IMode {
  using Deps = ModeBDeps;
  explicit ModeB(ModeBDeps) {}
  std::string name() const override {
    return "ModeB";
  }
};
struct ModeC : IMode {
  explicit ModeC(IStore&) {}
  std::string name() const override {
    return "ModeC";
  }
};
// Reads the store, so the store is built before the selector runs.
inline int pickMode(const Flags& flags, IStore&) {
  return flags.mode;
}

using FooSelect = di::Select<
    &pickFast,
    di::Alt<FooA, di::Ctor<IStore&>>,
    di::Alt<FooB, di::Ctor<>>>;
using ModeSelect =
    di::Select<&pickMode, ModeA, ModeB, di::Alt<ModeC, di::Ctor<IStore&>>>;

struct App : di::Module<
                 di::Instance<Log>,
                 di::Instance<Flags>,
                 di::Bind<IStore, Store, di::Ctor<const Log&>>,
                 di::Bind<IFoo, FooSelect>,
                 di::Bind<IMode, ModeSelect>,
                 di::SyncOnly> {};

inline bool throwingPick(IStore&) {
  throw std::runtime_error("boom");
}
struct ThrowingApp : di::Module<
                         di::Instance<Log>,
                         di::Bind<IStore, Store, di::Ctor<const Log&>>,
                         di::Bind<
                             IFoo,
                             di::Select<
                                 &throwingPick,
                                 di::Alt<FooA, di::Ctor<IStore&>>,
                                 di::Alt<FooB, di::Ctor<>>>>,
                         di::SyncOnly> {};

// A harness forcing an index the Select does not have.
struct FifthChoice : di::Choice {};
inline FifthChoice chooseFifth() {
  return FifthChoice{{5}};
}
struct OutOfRangeHarness : di::Module<
                               App,
                               di::Override<
                                   di::SelectorOf<IFoo>,
                                   FifthChoice,
                                   di::Fn<&chooseFifth>>> {};

// Overriding the Select key drops its selector: pick never runs.
inline bool loggedPick(const Log& log) {
  log.add("pick");
  return true;
}
struct LoggedPickApp : di::Module<
                           di::Instance<Log>,
                           di::Bind<IStore, Store, di::Ctor<const Log&>>,
                           di::Bind<
                               IFoo,
                               di::Select<
                                   &loggedPick,
                                   di::Alt<FooA, di::Ctor<IStore&>>,
                                   di::Alt<FooB, di::Ctor<>>>>,
                           di::SyncOnly> {};
struct ReplacedFoo : IFoo {
  std::string name() const override {
    return "Replaced";
  }
};
struct DropsSelectorHarness
    : di::Module<LoggedPickApp, di::Override<IFoo, ReplacedFoo, di::Ctor<>>> {};

// A Select's node is its own: another binding whose impl is the Select's key
// type does not merge with it.
struct IPet {
  virtual ~IPet() = default;
};
struct IAnimal : IPet {
  virtual std::string sound() const = 0;
};
struct Dog : IAnimal {
  std::string sound() const override {
    return "woof";
  }
};
struct Cat : IAnimal {
  std::string sound() const override {
    return "meow";
  }
};
inline std::unique_ptr<IAnimal> makePet() {
  return std::make_unique<Cat>();
}
struct PetApp : di::Module<
                    di::Instance<Flags>,
                    di::Bind<
                        IAnimal,
                        di::Select<
                            &pickFast,
                            di::Alt<Dog, di::Ctor<>>,
                            di::Alt<Cat, di::Ctor<>>>>,
                    di::Bind<IPet, IAnimal, di::Fn<&makePet>>,
                    di::SyncOnly> {};

// An async graph around a Select.
struct IClock {
  virtual ~IClock() = default;
};
struct Clock : IClock {};
inline folly::coro::movable_task<std::unique_ptr<Clock>> makeClock() {
  co_return std::make_unique<Clock>();
}
struct AsyncApp : di::Module<
                      di::Instance<Log>,
                      di::Instance<Flags>,
                      di::Bind<IStore, Store, di::Ctor<const Log&>>,
                      di::Bind<IClock, Clock, di::CoFn<&makeClock>>,
                      di::Bind<IFoo, FooSelect>,
                      di::Bind<IMode, ModeSelect>> {};

// Harnesses: one replaces the whole Select, one forces its choice.
struct FakeFoo : IFoo {
  std::string name() const override {
    return "Fake";
  }
};
struct SelectHarness
    : di::Module<App, di::Override<IFoo, FakeFoo, di::Ctor<>>> {};
struct SecondChoice : di::Choice {};
inline SecondChoice chooseSecond() {
  return SecondChoice{{1}};
}
struct SelectorHarness : di::Module<
                             App,
                             di::Override<
                                 di::SelectorOf<IFoo>,
                                 SecondChoice,
                                 di::Fn<&chooseSecond>>> {};

// ---- Guards ----
// Logs its construction and destruction under `name`.
struct Logged {
  Logged(const Log& log, std::string name) : log_(log), name_(std::move(name)) {
    log_.add("+" + name_);
  }
  ~Logged() {
    log_.add("-" + name_);
  }

 private:
  Log log_;
  std::string name_;
};

struct IImplDep {
  virtual ~IImplDep() = default;
};
struct ImplDep : IImplDep, Logged {
  explicit ImplDep(const Log& log) : Logged(log, "ImplDep") {}
};
struct IFeature {
  virtual ~IFeature() = default;
  virtual bool real() const = 0;
};
struct Impl : IFeature, Logged {
  Impl(IImplDep&, const Log& log) : Logged(log, "Impl") {}
  bool real() const override {
    return true;
  }
};
struct NullImpl : IFeature {
  bool real() const override {
    return false;
  }
};
inline bool gate(const Flags& flags) {
  return flags.fast;
}
using FeatureSelect = di::Select<
    &gate,
    di::Alt<Impl, di::Ctor<IImplDep&, const Log&>>,
    di::Alt<NullImpl, di::Ctor<>>>;
struct GatedApp : di::Module<
                      di::Instance<Log>,
                      di::Instance<Flags>,
                      di::Bind<IImplDep, ImplDep, di::Ctor<const Log&>>,
                      di::Bind<IFeature, FeatureSelect>,
                      di::MaySkip<IImplDep>,
                      di::SyncOnly> {};

// Async: the gated dependency has an async factory and an awaited cleanup.
struct IAsyncDep {
  virtual ~IAsyncDep() = default;
};
struct AsyncDep : IAsyncDep, Logged {
  explicit AsyncDep(const Log& log) : Logged(log, "AsyncDep"), log_(log) {}
  friend folly::coro::movable_task<void> tag_invoke(
      folly::coro::co_cleanup_fn,
      AsyncDep&& self) {
    self.log_.add("cleanup AsyncDep");
    co_return;
  }

 private:
  Log log_;
};
inline folly::coro::movable_task<std::unique_ptr<AsyncDep>> makeAsyncDep(
    const Log& log) {
  log.add("make AsyncDep");
  co_return std::make_unique<AsyncDep>(log);
}
struct AsyncImpl : IFeature {
  explicit AsyncImpl(IAsyncDep&) {}
  bool real() const override {
    return true;
  }
};
struct AsyncGatedApp
    : di::Module<
          di::Instance<Log>,
          di::Instance<Flags>,
          di::Bind<IAsyncDep, AsyncDep, di::CoFn<&makeAsyncDep>>,
          di::Bind<
              IFeature,
              di::Select<
                  &gate,
                  di::Alt<AsyncImpl, di::Ctor<IAsyncDep&>>,
                  di::Alt<NullImpl, di::Ctor<>>>>,
          di::MaySkip<IAsyncDep>> {};

// A dependency of both alternatives of one selector is always built; one
// needed under two selectors is built whenever the graph is (conservative).
struct IShared {
  virtual ~IShared() = default;
};
struct Shared : IShared, Logged {
  explicit Shared(const Log& log) : Logged(log, "Shared") {}
};
struct IShared2 {
  virtual ~IShared2() = default;
};
struct Shared2 : IShared2, Logged {
  explicit Shared2(const Log& log) : Logged(log, "Shared2") {}
};
struct UsesShared : IFeature {
  UsesShared(IShared&, IShared2&) {}
  bool real() const override {
    return true;
  }
};
struct AlsoUsesShared : IFeature {
  explicit AlsoUsesShared(IShared&) {}
  bool real() const override {
    return false;
  }
};
struct IOther {
  virtual ~IOther() = default;
};
struct OtherA : IOther {
  explicit OtherA(IShared2&) {}
};
struct OtherB : IOther {};
inline bool otherGate(const Flags& flags) {
  return flags.mode == 1;
}
struct SharedApp
    : di::Module<
          di::Instance<Log>,
          di::Instance<Flags>,
          di::Bind<IShared, Shared, di::Ctor<const Log&>>,
          di::Bind<IShared2, Shared2, di::Ctor<const Log&>>,
          di::Bind<
              IFeature,
              di::Select<
                  &gate,
                  di::Alt<UsesShared, di::Ctor<IShared&, IShared2&>>,
                  di::Alt<AlsoUsesShared, di::Ctor<IShared&>>>>,
          di::Bind<
              IOther,
              di::Select<
                  &otherGate,
                  di::Alt<OtherA, di::Ctor<IShared2&>>,
                  di::Alt<OtherB, di::Ctor<>>>>,
          di::SyncOnly> {};

// A Select inside an alternative of another: skipping the outer alternative
// skips the inner selector and everything only the inner alternatives need.
struct IInnerDep {
  virtual ~IInnerDep() = default;
};
struct InnerDep : IInnerDep, Logged {
  explicit InnerDep(const Log& log) : Logged(log, "InnerDep") {}
};
struct IInner {
  virtual ~IInner() = default;
};
struct InnerA : IInner {
  explicit InnerA(IInnerDep&) {}
};
struct InnerB : IInner {};
inline bool innerGate(const Log& log) {
  log.add("pick inner");
  return true;
}
struct OuterA : IFeature {
  explicit OuterA(IInner&) {}
  bool real() const override {
    return true;
  }
};
using InnerSelect = di::Select<
    &innerGate,
    di::Alt<InnerA, di::Ctor<IInnerDep&>>,
    di::Alt<InnerB, di::Ctor<>>>;
struct NestedApp : di::Module<
                       di::Instance<Log>,
                       di::Instance<Flags>,
                       di::Bind<IInnerDep, InnerDep, di::Ctor<const Log&>>,
                       di::Bind<IInner, InnerSelect>,
                       di::Bind<
                           IFeature,
                           di::Select<
                               &gate,
                               di::Alt<OuterA, di::Ctor<IInner&>>,
                               di::Alt<NullImpl, di::Ctor<>>>>,
                       di::MaySkip<IInner, di::SelectorOf<IInner>, IInnerDep>,
                       di::SyncOnly> {};

// A gated dependency on its own executor (needed only by it): both skipped.
struct Loop : folly::ScopedEventBaseThread {};
struct IOnDep {
  virtual ~IOnDep() = default;
};
struct OnDep : IOnDep, Logged {
  explicit OnDep(const Log& log) : Logged(log, "OnDep") {}
};
struct OnImpl : IFeature {
  explicit OnImpl(IOnDep&) {}
  bool real() const override {
    return true;
  }
};
struct OnGatedApp
    : di::Module<
          di::Instance<Log>,
          di::Instance<Flags>,
          di::Bind<Loop, Loop, di::Ctor<>>,
          di::Bind<IOnDep, OnDep, di::Ctor<const Log&>, di::On<Loop>>,
          di::Bind<
              IFeature,
              di::Select<
                  &gate,
                  di::Alt<OnImpl, di::Ctor<IOnDep&>>,
                  di::Alt<NullImpl, di::Ctor<>>>>,
          di::MaySkip<IOnDep, Loop>> {};
// A Select placed on an executor nothing else uses: the executor is live.
struct SelectLoop : folly::ScopedEventBaseThread {};
struct SelectOnApp : di::Module<
                         di::Instance<Log>,
                         di::Instance<Flags>,
                         di::Bind<IStore, Store, di::Ctor<const Log&>>,
                         di::Bind<SelectLoop, SelectLoop, di::Ctor<>>,
                         di::Bind<IFoo, FooSelect, di::On<SelectLoop>>,
                         di::MaySkip<IStore>> {};

// A gated di::Transient key: read with tryCreate.
struct IToken {
  virtual ~IToken() = default;
};
struct Token : IToken {};
struct TokenUser : IFeature {
  explicit TokenUser(std::unique_ptr<IToken>) {}
  bool real() const override {
    return true;
  }
};
struct TransientGatedApp
    : di::Module<
          di::Instance<Flags>,
          di::Bind<IToken, Token, di::Ctor<>, di::Transient>,
          di::Bind<
              IFeature,
              di::Select<
                  &gate,
                  di::Alt<TokenUser, di::Ctor<std::unique_ptr<IToken>>>,
                  di::Alt<NullImpl, di::Ctor<>>>>,
          di::MaySkip<IToken>,
          di::SyncOnly> {};

// A harness replacing the Select of a module that declares di::MaySkip.
struct FakeFeature : IFeature {
  bool real() const override {
    return false;
  }
};
struct GatedHarness
    : di::Module<GatedApp, di::Override<IFeature, FakeFeature, di::Ctor<>>> {};

// A di::Absent key read only by an alternative needs no declaration.
struct IMetrics {
  virtual ~IMetrics() = default;
};
struct Metered : IFeature {
  explicit Metered(di::Optional<IMetrics>) {}
  bool real() const override {
    return true;
  }
};
struct AbsentGatedApp
    : di::Module<
          di::Instance<Flags>,
          di::Absent<IMetrics>,
          di::Bind<
              IFeature,
              di::Select<
                  &gate,
                  di::Alt<Metered, di::Ctor<di::Optional<IMetrics>>>,
                  di::Alt<NullImpl, di::Ctor<>>>>,
          di::SyncOnly> {};

// A Select inside a scope.
struct Request {
  bool fast = false;
};
inline bool requestGate(Request& request) {
  return request.fast;
}
struct ScopedFeature
    : di::Module<
          di::Bind<IImplDep, ImplDep, di::Ctor<const Log&>>,
          di::Bind<
              IFeature,
              di::Select<
                  &requestGate,
                  di::Alt<Impl, di::Ctor<IImplDep&, const Log&>>,
                  di::Alt<NullImpl, di::Ctor<>>>>,
          di::Instance<Request>,
          di::MaySkip<IImplDep>> {};
struct ScopedApp
    : di::Module<di::Instance<Log>, di::Scope<ScopedFeature>, di::SyncOnly> {};
using FeatureScopeFactory = di::ScopeFactory<ScopedFeature(Request)>;

} // namespace di_select_test

extern template class facebook::di::Container<di_select_test::GatedApp>;
extern template class facebook::di::LazyContainer<di_select_test::GatedApp>;
extern template class facebook::di::Container<di_select_test::AsyncGatedApp>;
extern template class facebook::di::Container<di_select_test::SharedApp>;
extern template class facebook::di::Container<di_select_test::NestedApp>;
extern template class facebook::di::Container<di_select_test::ScopedApp>;
extern template class facebook::di::Container<di_select_test::OnGatedApp>;
extern template class facebook::di::Container<di_select_test::SelectOnApp>;
extern template class facebook::di::Container<
    di_select_test::TransientGatedApp>;
extern template class facebook::di::Container<di_select_test::GatedHarness>;
extern template class facebook::di::Container<di_select_test::AbsentGatedApp>;
extern template class facebook::di::LazyContainer<
    di_select_test::AsyncGatedApp>;
extern template class facebook::di::Container<di_select_test::App>;
extern template class facebook::di::Container<
    di_select_test::OutOfRangeHarness>;
extern template class facebook::di::Container<
    di_select_test::DropsSelectorHarness>;
extern template class facebook::di::Container<di_select_test::PetApp>;
extern template class facebook::di::Container<di_select_test::SelectHarness>;
extern template class facebook::di::Container<di_select_test::SelectorHarness>;
extern template class facebook::di::Container<di_select_test::ThrowingApp>;
extern template class facebook::di::Container<di_select_test::AsyncApp>;
