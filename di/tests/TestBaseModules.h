/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Test bases for TestContainerTest. TestBaseModules.cpp is their owner TU.

#include <chrono>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>

#include <di/Bind.h>
#include <di/Module.h>
#include <di/testing/TestContainer.h>
#include <folly/coro/Baton.h>
#include <folly/coro/Cleanup.h>
#include <folly/coro/Sleep.h>
#include <folly/coro/Task.h>
#include <folly/portability/GMock.h>

namespace di_testc {

namespace di = facebook::di;

struct IStore {
  virtual ~IStore() = default;
  virtual bool has(int key) const = 0;
};
// The real store holds every even key, and flushes asynchronously.
struct Store : IStore {
  bool has(int key) const override {
    return key % 2 == 0;
  }
  friend folly::coro::movable_task<void> tag_invoke(
      folly::coro::co_cleanup_fn,
      Store&&) {
    co_return;
  }
};
struct MockStore : IStore {
  MOCK_METHOD(bool, has, (int), (const, override));
};

struct IAudit {
  virtual ~IAudit() = default;
  virtual std::string name() const = 0;
};
struct Audit : IAudit {
  std::string name() const override {
    return "real";
  }
};
// Counts the auto-mocks made, so tests can check that none were.
inline std::atomic<int> mockAuditsMade{0};
struct MockAudit : IAudit {
  MockAudit() {
    ++mockAuditsMade;
  }
  MOCK_METHOD(std::string, name, (), (const, override));
};

// No MockFor: always real.
struct IClock {
  virtual ~IClock() = default;
  virtual int now() const = 0;
};
struct Clock : IClock {
  int now() const override {
    return 42;
  }
};

struct IThrows {
  virtual ~IThrows() = default;
};
struct Throws : IThrows {
  Throws() {
    throw std::runtime_error("boom");
  }
};

struct IFailingCleanup {
  virtual ~IFailingCleanup() = default;
};
struct FailingCleanup : IFailingCleanup {
  friend folly::coro::movable_task<void> tag_invoke(
      folly::coro::co_cleanup_fn,
      FailingCleanup&&) {
    throw std::runtime_error("flush failed");
    co_return;
  }
};

struct IDeduper {
  virtual ~IDeduper() = default;
  virtual bool isDuplicate(int key) const = 0;
  virtual const IStore* storeByRef() const = 0;
  virtual const IStore* storeByShared() const = 0;
  virtual std::string auditName() const = 0;
};
struct MockDeduper : IDeduper {
  MOCK_METHOD(bool, isDuplicate, (int), (const, override));
  MOCK_METHOD(const IStore*, storeByRef, (), (const, override));
  MOCK_METHOD(const IStore*, storeByShared, (), (const, override));
  MOCK_METHOD(std::string, auditName, (), (const, override));
};
struct Deduper : IDeduper {
  Deduper(
      IStore& store,
      std::shared_ptr<IStore> shared,
      IAudit& audit,
      IClock& clock)
      : store_(store), shared_(std::move(shared)), audit_(audit) {
    clock.now();
  }
  bool isDuplicate(int key) const override {
    return store_.has(key);
  }
  const IStore* storeByRef() const override {
    return &store_;
  }
  const IStore* storeByShared() const override {
    return shared_.get();
  }
  std::string auditName() const override {
    return audit_.name();
  }

 private:
  IStore& store_;
  std::shared_ptr<IStore> shared_;
  IAudit& audit_;
};

struct DedupModule
    : di::Module<
          di::Bind<IStore, Store, di::Ctor<>>,
          di::Bind<IAudit, Audit, di::Ctor<>>,
          di::Bind<IClock, Clock, di::Ctor<>>,
          di::Bind<IThrows, Throws, di::Ctor<>>,
          di::Bind<IFailingCleanup, FailingCleanup, di::Ctor<>>,
          di::Bind<
              IDeduper,
              Deduper,
              di::Ctor<IStore&, std::shared_ptr<IStore>, IAudit&, IClock&>>> {};

struct DedupBase
    : di::testing::TestBase<DedupModule, di::testing::Real<IDeduper>> {};
// IDeduper, which has dependencies, is mocked too.
struct DedupAllMockedBase : di::testing::TestBase<DedupModule> {};

struct Config {
  std::string name;
};
inline Config makeTestConfig() {
  return Config{"test"};
}
struct IConfigured {
  virtual ~IConfigured() = default;
  virtual std::string name() const = 0;
};
struct Configured : IConfigured {
  explicit Configured(const Config& config) : name_(config.name) {}
  std::string name() const override {
    return name_;
  }

 private:
  std::string name_;
};
struct IUser {
  virtual ~IUser() = default;
  virtual std::string configName() const = 0;
};
struct User : IUser {
  explicit User(IConfigured& configured) : configured_(configured) {}
  std::string configName() const override {
    return configured_.name();
  }

 private:
  IConfigured& configured_;
};

struct ConfigModule
    : di::Module<
          di::Instance<Config>,
          di::Bind<IConfigured, Configured, di::Ctor<const Config&>>,
          di::Bind<IUser, User, di::Ctor<IConfigured&>>> {};
struct ConfigBase
    : di::testing::
          TestBase<ConfigModule, di::testing::Defaults<&makeTestConfig>> {};
struct NoDefaultBase : di::testing::TestBase<ConfigModule> {};

// One object serves two keys: IGroupReadable is an alias of IGroupStore.
struct IGroupStore {
  virtual ~IGroupStore() = default;
  virtual int value() const = 0;
};
struct IGroupReadable {
  virtual ~IGroupReadable() = default;
  virtual int read() const = 0;
};
struct GroupStore : IGroupStore, IGroupReadable {
  int value() const override {
    return 1;
  }
  int read() const override {
    return 1;
  }
};
struct FakeGroupStore : IGroupStore, IGroupReadable {
  int value() const override {
    return 2;
  }
  int read() const override {
    return 2;
  }
};
struct FakeReadable : IGroupReadable {
  int read() const override {
    return 5;
  }
};
struct MockGroupStore : IGroupStore {
  MOCK_METHOD(int, value, (), (const, override));
};
struct MockGroupReadable : IGroupReadable {
  MOCK_METHOD(int, read, (), (const, override));
};
struct IReader {
  virtual ~IReader() = default;
  virtual int sum() const = 0;
  virtual const IGroupStore* store() const = 0;
  virtual const IGroupReadable* readable() const = 0;
};
struct Reader : IReader {
  Reader(IGroupStore& store, IGroupReadable& readable)
      : store_(store), readable_(readable) {}
  int sum() const override {
    return store_.value() + readable_.read();
  }
  const IGroupStore* store() const override {
    return &store_;
  }
  const IGroupReadable* readable() const override {
    return &readable_;
  }

 private:
  IGroupStore& store_;
  IGroupReadable& readable_;
};
struct ITop {
  virtual ~ITop() = default;
  virtual int total() const = 0;
};
struct Top : ITop {
  explicit Top(IReader& reader) : reader_(reader) {}
  int total() const override {
    return reader_.sum();
  }

 private:
  IReader& reader_;
};

struct GroupModule
    : di::Module<
          di::Bind<IGroupStore, GroupStore, di::Ctor<>>,
          di::Alias<IGroupReadable, IGroupStore>,
          di::Bind<IReader, Reader, di::Ctor<IGroupStore&, IGroupReadable&>>,
          di::Bind<ITop, Top, di::Ctor<IReader&>>> {};
struct GroupBase
    : di::testing::TestBase<GroupModule, di::testing::Real<IReader, ITop>> {};
// IGroupReadable stays real, so its object is IGroupStore's.
struct GroupRealReadableBase
    : di::testing::TestBase<
          GroupModule,
          di::testing::Real<IReader, ITop, IGroupReadable>> {};

// Owned by each test and provided as an Instance.
struct AsyncProbe {
  struct State {
    std::mutex mutex;
    std::thread::id fetcherThread;
    folly::coro::Baton* gate = nullptr;
  };
  std::shared_ptr<State> state = std::make_shared<State>();
};
struct ICache {
  virtual ~ICache() = default;
};
struct Cache : ICache {
  friend folly::coro::movable_task<void> tag_invoke(
      folly::coro::co_cleanup_fn,
      Cache&&) {
    co_return;
  }
};
struct IFetcher {
  virtual ~IFetcher() = default;
  virtual int fetch() const = 0;
};
struct Fetcher : IFetcher {
  int fetch() const override {
    return 7;
  }
};
// Records the thread it resumes on, then waits on the probe's gate if set.
inline folly::coro::movable_task<std::unique_ptr<Fetcher>> makeFetcher(
    const AsyncProbe& probe,
    ICache&) {
  co_await folly::coro::sleep(std::chrono::milliseconds(1));
  {
    const std::lock_guard lock(probe.state->mutex);
    probe.state->fetcherThread = std::this_thread::get_id();
  }
  if (probe.state->gate != nullptr) {
    co_await *probe.state->gate;
  }
  co_return std::make_unique<Fetcher>();
}
struct AsyncModule : di::Module<
                         di::Instance<AsyncProbe>,
                         di::Bind<ICache, Cache, di::Ctor<>>,
                         di::Bind<IFetcher, Fetcher, di::CoFn<&makeFetcher>>,
                         di::Bind<IStore, Store, di::Ctor<>>> {};
struct AsyncBase : di::testing::TestBase<AsyncModule> {};

} // namespace di_testc

template <>
struct facebook::di::testing::MockFor<di_testc::IGroupStore> {
  using type = di_testc::MockGroupStore;
};
template <>
struct facebook::di::testing::MockFor<di_testc::IGroupReadable> {
  using type = di_testc::MockGroupReadable;
};
template <>
struct facebook::di::testing::MockFor<di_testc::IStore> {
  using type = di_testc::MockStore;
};
template <>
struct facebook::di::testing::MockFor<di_testc::IAudit> {
  using type = di_testc::MockAudit;
};
template <>
struct facebook::di::testing::MockFor<di_testc::IDeduper> {
  using type = di_testc::MockDeduper;
};

extern template class facebook::di::testing::TestContainer<di_testc::DedupBase>;
extern template class facebook::di::testing::TestContainer<
    di_testc::DedupAllMockedBase>;
extern template class facebook::di::testing::TestContainer<
    di_testc::ConfigBase>;
extern template class facebook::di::testing::TestContainer<
    di_testc::NoDefaultBase>;
extern template class facebook::di::testing::TestContainer<di_testc::GroupBase>;
extern template class facebook::di::testing::TestContainer<
    di_testc::GroupRealReadableBase>;
extern template class facebook::di::testing::TestContainer<di_testc::AsyncBase>;
