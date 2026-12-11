/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

#include <di/Bind.h>
#include <di/Container.h>
#include <di/Module.h>
#include <di/tests/twomodule/Messaging.h>
#include <di/tests/twomodule/Storage.h>

namespace di_two_module {

struct IApp {
  virtual ~IApp() = default;
  virtual int run() const = 0;
};

class App;

struct AppModule : di::Module<
                       StorageModule,
                       MessagingModule,
                       di::Bind<IApp, App, di::Ctor<IMessenger&, IClock&>>> {};

} // namespace di_two_module

extern template class facebook::di::Container<di_two_module::AppModule>;
