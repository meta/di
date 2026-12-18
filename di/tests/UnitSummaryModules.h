/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Units checked against their summaries. UnitSummaryModules.cpp is their owner
// TU.

#include <memory>

#include <di/Bind.h>
#include <di/Module.h>
#include <di/Unit.h>
#include <folly/coro/Task.h>

namespace di_unit_summary {

namespace di = facebook::di;

struct IStore {
  virtual ~IStore() = default;
};
struct Store : IStore {};
struct IClock {
  virtual ~IClock() = default;
};
struct Clock : IClock {};

struct StoreUnit : di::Module<
                       di::Bind<IStore, Store, di::Ctor<>>,
                       di::Bind<IClock, Clock, di::Ctor<>>,
                       di::Export<IStore, Store>,
                       di::Export<IClock, Clock>> {};

struct IMessenger {
  virtual ~IMessenger() = default;
};
struct Messenger : IMessenger {
  Messenger(const IStore&, IClock&) {}
};
struct MessengerUnit
    : di::Module<
          di::Bind<IMessenger, Messenger, di::Ctor<const IStore&, IClock&>>,
          di::Export<IMessenger, Messenger, di::Needs<IStore, IClock>>> {};

struct ICache {
  virtual ~ICache() = default;
};
struct Cache : ICache {};
inline folly::coro::movable_task<std::unique_ptr<Cache>> makeCache(IStore&) {
  co_return std::make_unique<Cache>();
}
struct AsyncUnit
    : di::Module<
          di::Bind<ICache, Cache, di::CoFn<&makeCache>>,
          di::Export<ICache, Cache, di::Needs<IStore>, di::Async>> {};

// An unexported helper stays out of the summary.
struct IHelper {
  virtual ~IHelper() = default;
};
struct Helper : IHelper {};
struct IFront {
  virtual ~IFront() = default;
};
struct Front : IFront {
  explicit Front(IHelper&) {}
};
struct PrivateUnit : di::Module<
                         di::Bind<IHelper, Helper, di::Ctor<>>,
                         di::Bind<IFront, Front, di::Ctor<IHelper&>>,
                         di::Export<IFront, Front>> {};

struct PlainModule : di::Module<di::Bind<IStore, Store, di::Ctor<>>> {};

} // namespace di_unit_summary

extern template class facebook::di::Unit<di_unit_summary::StoreUnit>;
extern template class facebook::di::Unit<di_unit_summary::MessengerUnit>;
extern template class facebook::di::Unit<di_unit_summary::AsyncUnit>;
extern template class facebook::di::Unit<di_unit_summary::PrivateUnit>;
