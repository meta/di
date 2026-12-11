/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

#include <stdexcept>

#include <di/tests/units/Messaging.h>

namespace di_unit_test {

class Messenger : public IMessenger {
 public:
  Messenger(const Config& config, std::shared_ptr<IStore> store, IClock& clock)
      : log_(config.log), store_(std::move(store)), clock_(clock) {
    if (config.failMessenger) {
      throw std::runtime_error("messenger failed");
    }
    log_->add("+Messenger");
  }
  ~Messenger() override {
    log_->add("-Messenger");
  }
  int send() const override {
    return store_->value() + clock_.now();
  }

 private:
  std::shared_ptr<Log> log_;
  std::shared_ptr<IStore> store_;
  IClock& clock_;
};

} // namespace di_unit_test
