/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Needs Storage's keys, which it does not bind: its summary lists them.

#include <memory>

#include <di/Bind.h>
#include <di/Module.h>
#include <di/Unit.h>
#include <di/tests/units/Storage.h>

namespace di_unit_test {

struct IMessenger {
  virtual ~IMessenger() = default;
  virtual int send() const = 0;
};

class Messenger;

struct MessagingUnit : di::Module<
                           di::Bind<
                               IMessenger,
                               Messenger,
                               di::Ctor<
                                   const Config&,
                                   std::shared_ptr<IStore>,
                                   di::Named<IClock&, "wall">>>,
                           di::Export<
                               IMessenger,
                               Messenger,
                               di::Needs<Config, IStore, WallClock>>> {};

} // namespace di_unit_test

extern template class facebook::di::Unit<di_unit_test::MessagingUnit>;
