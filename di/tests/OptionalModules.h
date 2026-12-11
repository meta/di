/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Modules for OptionalTest. OptionalModules.cpp is their owner TU.

#include <di/Bind.h>
#include <di/Container.h>
#include <di/Fwd.h>
#include <di/LazyContainer.h>
#include <di/Module.h>

namespace di_optional_test {

namespace di = facebook::di;

struct IClock {
  virtual ~IClock() = default;
  virtual int now() const = 0;
};
struct Clock : IClock {
  int now() const override {
    return 7;
  }
};
struct IUser {
  virtual ~IUser() = default;
  // The clock's time, or -1 without a clock.
  virtual int now() const = 0;
};
struct User : IUser {
  explicit User(di::Optional<IClock> clock) : clock_(clock) {}
  int now() const override {
    return clock_ ? clock_->now() : -1;
  }

 private:
  di::Optional<IClock> clock_;
};

using UserBind = di::Bind<IUser, User, di::Ctor<di::Optional<IClock>>>;

struct PresentModule
    : di::Module<di::Bind<IClock, Clock, di::Ctor<>>, UserBind, di::SyncOnly> {
};
struct AbsentModule : di::Module<di::Absent<IClock>, UserBind, di::SyncOnly> {};
// A harness supplying what production leaves absent.
struct HarnessModule
    : di::Module<AbsentModule, di::Override<IClock, Clock, di::Ctor<>>> {};

} // namespace di_optional_test

extern template class facebook::di::Container<di_optional_test::PresentModule>;
extern template class facebook::di::Container<di_optional_test::AbsentModule>;
extern template class facebook::di::Container<di_optional_test::HarnessModule>;
extern template class facebook::di::LazyContainer<
    di_optional_test::AbsentModule>;
