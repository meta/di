/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/tests/units/Jobs.h>

#include <di/UnitImpl.h>
#include <folly/coro/Cleanup.h>

namespace di_unit_test {

class Jobs : public IJobs {
 public:
  Jobs(const Config& config, IMessenger& messenger)
      : log_(config.log), messenger_(messenger) {
    log_->add("+Jobs");
  }
  ~Jobs() override {
    log_->add("-Jobs");
  }
  int run() const override {
    return messenger_.send();
  }

  // Records what its teardown sees: IApp (its consumer) already destroyed,
  // IMessenger (its dependency, in another unit) still alive.
  friend folly::coro::movable_task<void> tag_invoke(
      folly::coro::co_cleanup_fn,
      Jobs&& self) {
    self.log_->add(
        std::string("~Jobs app=") +
        (self.log_->count("-App") == 1 ? "gone" : "alive") + " messenger=" +
        (self.log_->count("-Messenger") == 0 ? "alive" : "gone"));
    co_return;
  }

 private:
  std::shared_ptr<Log> log_;
  IMessenger& messenger_;
};

folly::coro::movable_task<std::unique_ptr<Jobs>> makeJobs(
    const Config& config,
    IMessenger& messenger) {
  co_return std::make_unique<Jobs>(config, messenger);
}

} // namespace di_unit_test

template class facebook::di::Unit<di_unit_test::JobsUnit>;
