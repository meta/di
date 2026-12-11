/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

#include <di/tests/twomodule/Storage.h>

namespace di_two_module {

class Store : public IStore {
 public:
  int value() const override {
    return 40;
  }
};

class Clock : public IClock {
 public:
  int now() const override {
    return 2;
  }
};

} // namespace di_two_module
