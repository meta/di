/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

#include <di/tests/twomodule/Messaging.h>

namespace di_two_module {

class Messenger : public IMessenger {
 public:
  Messenger(const IStore& store, IClock& clock)
      : store_(store), clock_(clock) {}
  int send() const override {
    return store_.value() + clock_.now();
  }

 private:
  const IStore& store_;
  IClock& clock_;
};

} // namespace di_two_module
