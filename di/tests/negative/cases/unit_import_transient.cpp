/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/ContainerImpl.h>
#include <di/Unit.h>

namespace di = facebook::di;

namespace di_diag_test {
struct IStore {
  virtual ~IStore() = default;
};
struct Store : IStore {};
struct IMessenger {
  virtual ~IMessenger() = default;
};
class Messenger;
struct MessagingUnit
    : di::Module<
          di::Bind<IMessenger, Messenger, di::Ctor<IStore&>>,
          di::Export<IMessenger, Messenger, di::Needs<IStore>>> {};
struct App : di::Module<
                 di::Bind<IStore, Store, di::Ctor<>, di::Transient>,
                 MessagingUnit> {};
} // namespace di_diag_test

template class facebook::di::Container<di_diag_test::App>;
