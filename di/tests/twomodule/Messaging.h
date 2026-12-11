/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Needs StorageModule's keys, which it does not bind: it is only complete
// inside AppModule, so it has no owner TU of its own.

#include <di/Bind.h>
#include <di/Module.h>
#include <di/tests/twomodule/Storage.h>

namespace di_two_module {

struct IMessenger {
  virtual ~IMessenger() = default;
  virtual int send() const = 0;
};

class Messenger;

struct MessagingModule
    : di::Module<
          di::Bind<IMessenger, Messenger, di::Ctor<const IStore&, IClock&>>> {};

} // namespace di_two_module
