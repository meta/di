/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Keys and forward-declared impls only (rule R7); StorageImpl.h has the
// definitions, Storage.cpp is the owner TU of Container<StorageModule>.

#include <di/Bind.h>
#include <di/Container.h>
#include <di/Module.h>

namespace di_two_module {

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

struct StorageModule : di::Module<
                           di::Bind<IStore, Store, di::Ctor<>>,
                           di::Bind<IClock, Clock, di::Ctor<>>,
                           di::SyncOnly> {};

} // namespace di_two_module

extern template class facebook::di::Container<di_two_module::StorageModule>;
