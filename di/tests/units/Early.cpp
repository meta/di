/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/tests/units/Early.h>

#include <stdexcept>

#include <di/UnitImpl.h>

namespace di_unit_test {

class Late : public ILate {
 public:
  Late(IEarly& early, const Config& config) : early_(early), log_(config.log) {
    if (config.failLate) {
      throw std::runtime_error("late failed");
    }
    log_->add("+Late");
  }
  ~Late() override {
    log_->add("-Late");
  }
  std::string earlyName() const override {
    return early_.name();
  }

 private:
  IEarly& early_;
  std::shared_ptr<Log> log_;
};

class Widgets : public IWidgets {
 public:
  explicit Widgets(WidgetFactory& make)
      : total_(make()->size() + make()->size()) {}
  int total() const override {
    return total_;
  }

 private:
  int total_;
};

class ReadWrite : public IReader2, public IWriter2 {};

} // namespace di_unit_test

template class facebook::di::Unit<di_unit_test::EarlyUnit>;
template class facebook::di::Unit<di_unit_test::FactoryUnit>;
template class facebook::di::Unit<di_unit_test::ReadWriteUnit>;
