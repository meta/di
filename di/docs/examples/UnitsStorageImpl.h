/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

#include <string>
#include <string_view>

#include <di/docs/examples/Units.h>

namespace units {

// [doc:impl]
// Only the unit's owner TU includes this header.
class SqlStore : public IStore {
 public:
  explicit SqlStore(const StoreConfig& config) : table_(config.table) {}
  std::string read(std::string_view key) const override {
    return table_ + "/" + std::string(key);
  }

 private:
  std::string table_;
};
// [/doc:impl]

} // namespace units
