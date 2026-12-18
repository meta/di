/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// An async unit: its node is a di::CoFn on Storage's IoLoop, with a
// co_cleanup.

#include <memory>

#include <di/Bind.h>
#include <di/Module.h>
#include <di/Unit.h>
#include <di/tests/units/Messaging.h>
#include <di/tests/units/Storage.h>
#include <folly/coro/Task.h>

namespace di_unit_test {

struct IJobs {
  virtual ~IJobs() = default;
  virtual int run() const = 0;
};

class Jobs;
folly::coro::movable_task<std::unique_ptr<Jobs>> makeJobs(
    const Config& config,
    IMessenger& messenger);

struct JobsUnit
    : di::Module<
          di::Bind<IJobs, Jobs, di::CoFn<&makeJobs>, di::On<IoLoop>>,
          di::Export<
              IJobs,
              Jobs,
              di::Needs<Config, IMessenger, IoLoop>,
              di::Async>> {};

} // namespace di_unit_test

extern template class facebook::di::Unit<di_unit_test::JobsUnit>;
