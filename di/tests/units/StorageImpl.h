/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

#include <di/tests/units/Storage.h>

namespace di_unit_test {

class Store : public IStore {
 public:
  explicit Store(const Config& config) : log_(config.log) {
    log_->add("+Store");
  }
  ~Store() override {
    log_->add("-Store");
  }
  int value() const override {
    return 40;
  }

 private:
  std::shared_ptr<Log> log_;
};

class Clock : public IClock {
 public:
  explicit Clock(const Config& config) : log_(config.log) {
    log_->add("+Clock");
  }
  ~Clock() override {
    log_->add("-Clock");
  }
  int now() const override {
    return 2;
  }

 private:
  std::shared_ptr<Log> log_;
};

} // namespace di_unit_test
