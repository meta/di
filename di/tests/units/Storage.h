/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Keys, summaries and forward-declared impls only; StorageImpl.h has the
// impls, Storage.cpp is the unit's owner TU.

#include <di/Bind.h>
#include <di/Module.h>
#include <di/Unit.h>
#include <di/tests/units/Common.h>
#include <folly/io/async/ScopedEventBaseThread.h>

namespace di_unit_test {

namespace di = facebook::di;

struct IStore {
  virtual ~IStore() = default;
  virtual int value() const = 0;
};
struct IClock {
  virtual ~IClock() = default;
  virtual int now() const = 0;
};

class Store;
class Clock;
// The executor key is complete wherever it is imported: a consumer placed
// `di::On<IoLoop>` converts it to a folly::Executor.
class IoLoop : public folly::ScopedEventBaseThread {
 public:
  explicit IoLoop(const Config& config) : log_(config.log) {
    log_->add("+IoLoop");
  }
  ~IoLoop() {
    log_->add("-IoLoop");
  }

 private:
  std::shared_ptr<Log> log_;
};

using WallClock = di::Named<IClock, "wall">;

struct StorageUnit : di::Module<
                         di::Bind<IStore, Store, di::Ctor<const Config&>>,
                         di::Bind<WallClock, Clock, di::Ctor<const Config&>>,
                         di::Bind<IoLoop, IoLoop, di::Ctor<const Config&>>,
                         di::Export<IStore, Store, di::Needs<Config>>,
                         di::Export<WallClock, Clock, di::Needs<Config>>,
                         di::Export<IoLoop, IoLoop, di::Needs<Config>>> {};

} // namespace di_unit_test

extern template class facebook::di::Unit<di_unit_test::StorageUnit>;
