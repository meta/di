/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Modules for ProviderTest. ProviderModules.cpp is their owner TU.

#include <di/Bind.h>
#include <di/Container.h>
#include <di/Fwd.h>
#include <di/Module.h>

namespace di_provider_test {

namespace di = facebook::di;

struct IStore {
  virtual ~IStore() = default;
  virtual int id() const = 0;
};
struct Store : IStore {
  int id() const override {
    return 3;
  }
};
// What a harness swaps in.
struct OtherStore : IStore {
  int id() const override {
    return 5;
  }
};
struct IUser {
  virtual ~IUser() = default;
  virtual di::Provider<IStore> store() const = 0;
  // The store's id, read while the user was being constructed.
  virtual int idSeenAtConstruction() const = 0;
};
struct User : IUser {
  explicit User(di::Provider<IStore> store)
      : store_(store), idSeen_(store.get().id()) {}
  di::Provider<IStore> store() const override {
    return store_;
  }
  int idSeenAtConstruction() const override {
    return idSeen_;
  }

 private:
  di::Provider<IStore> store_;
  int idSeen_;
};

struct IExec {
  virtual ~IExec() = default;
  virtual int lanes() const = 0;
};
struct Exec : IExec {
  int lanes() const override {
    return 4;
  }
};
using IoExec = di::Named<IExec, "io">;
struct IScheduler {
  virtual ~IScheduler() = default;
  virtual int lanes() const = 0;
};
struct Scheduler : IScheduler {
  explicit Scheduler(di::Provider<IoExec> exec) : exec_(exec) {}
  int lanes() const override {
    return exec_.get().lanes();
  }

 private:
  di::Provider<IoExec> exec_;
};

using UserBind = di::Bind<IUser, User, di::Ctor<di::Provider<IStore>>>;

struct SharedModule
    : di::Module<
          di::Bind<IStore, Store, di::Ctor<>>,
          UserBind,
          di::Bind<IoExec, Exec, di::Ctor<>>,
          di::Bind<IScheduler, Scheduler, di::Ctor<di::Provider<IoExec>>>,
          di::SyncOnly> {};
struct InlineModule : di::Module<
                          di::Bind<IStore, Store, di::Ctor<>, di::Inline>,
                          UserBind,
                          di::SyncOnly> {};

struct HarnessModule
    : di::Module<SharedModule, di::Override<IStore, OtherStore, di::Ctor<>>> {};

} // namespace di_provider_test

extern template class facebook::di::Container<di_provider_test::SharedModule>;
extern template class facebook::di::Container<di_provider_test::InlineModule>;
extern template class facebook::di::Container<di_provider_test::HarnessModule>;
