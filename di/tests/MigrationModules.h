/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Two test bases whose modules differ only in IMigStore's binding: a
// constructor, then a CoFn factory with an async teardown step. Test sources
// written against one must compile and pass unchanged against the other.
// MigrationModules.cpp is their owner TU.

#include <memory>

#include <di/Bind.h>
#include <di/Module.h>
#include <di/testing/TestContainer.h>
#include <folly/coro/Cleanup.h>
#include <folly/coro/CurrentExecutor.h>
#include <folly/coro/Task.h>
#include <folly/portability/GMock.h>

namespace di_migration {

namespace di = facebook::di;

struct IMigClock {
  virtual ~IMigClock() = default;
};
struct MigClock : IMigClock {};

struct IMigStore {
  virtual ~IMigStore() = default;
  virtual int get(int key) const = 0;
};
struct MockMigStore : IMigStore {
  MOCK_METHOD(int, get, (int), (const, override));
};
struct MigStore : IMigStore {
  explicit MigStore(IMigClock&) {}
  int get(int key) const override {
    return 2 * key;
  }
};
struct AsyncMigStore : IMigStore {
  int get(int key) const override {
    return 2 * key;
  }
  friend folly::coro::movable_task<void> tag_invoke(
      folly::coro::co_cleanup_fn,
      AsyncMigStore&&) {
    co_await folly::coro::co_reschedule_on_current_executor;
  }
};
inline folly::coro::movable_task<std::unique_ptr<AsyncMigStore>> makeMigStore(
    IMigClock&) {
  co_await folly::coro::co_reschedule_on_current_executor;
  co_return std::make_unique<AsyncMigStore>();
}

struct IMigService {
  virtual ~IMigService() = default;
  virtual int lookup(int key) const = 0;
};
struct MigService : IMigService {
  explicit MigService(IMigStore& store) : store_(store) {}
  int lookup(int key) const override {
    return store_.get(key);
  }

 private:
  IMigStore& store_;
};

using ServiceBind = di::Bind<IMigService, MigService, di::Ctor<IMigStore&>>;
using ClockBind = di::Bind<IMigClock, MigClock, di::Ctor<>>;

struct SyncMigrationModule
    : di::Module<
          ClockBind,
          di::Bind<IMigStore, MigStore, di::Ctor<IMigClock&>>,
          ServiceBind> {};
struct AsyncMigrationModule
    : di::Module<
          ClockBind,
          di::Bind<IMigStore, AsyncMigStore, di::CoFn<&makeMigStore>>,
          ServiceBind> {};

struct SyncMigrationBase
    : di::testing::
          TestBase<SyncMigrationModule, di::testing::Real<IMigService>> {};
struct AsyncMigrationBase
    : di::testing::
          TestBase<AsyncMigrationModule, di::testing::Real<IMigService>> {};

} // namespace di_migration

template <>
struct facebook::di::testing::MockFor<di_migration::IMigStore> {
  using type = di_migration::MockMigStore;
};

extern template class facebook::di::testing::TestContainer<
    di_migration::SyncMigrationBase>;
extern template class facebook::di::testing::TestContainer<
    di_migration::AsyncMigrationBase>;
