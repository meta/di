/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

// The owner TU of Container<AppModule> needs every submodule's impls: the
// analysis runs over the whole flattened graph.

#include <di/tests/twomodule/App.h>
#include <di/tests/twomodule/MessagingImpl.h>
#include <di/tests/twomodule/StorageImpl.h>

#include <di/ContainerImpl.h>

namespace di_two_module {

class App : public IApp {
 public:
  App(IMessenger& messenger, IClock& clock)
      : messenger_(messenger), clock_(clock) {}
  int run() const override {
    return messenger_.send() * clock_.now();
  }

 private:
  IMessenger& messenger_;
  IClock& clock_;
};

} // namespace di_two_module

template class facebook::di::Container<di_two_module::AppModule>;
