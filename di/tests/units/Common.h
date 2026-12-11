/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// What every unit of these tests shares: the root's Instance and a log.

#include <algorithm>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace di_unit_test {

class Log {
 public:
  void add(std::string line) {
    const std::lock_guard<std::mutex> lock(mutex_);
    lines_.push_back(std::move(line));
  }
  std::vector<std::string> lines() const {
    const std::lock_guard<std::mutex> lock(mutex_);
    return lines_;
  }
  std::size_t count(const std::string& line) const {
    const std::lock_guard<std::mutex> lock(mutex_);
    return std::count(lines_.begin(), lines_.end(), line);
  }

 private:
  mutable std::mutex mutex_;
  std::vector<std::string> lines_;
};

struct Config {
  std::shared_ptr<Log> log = std::make_shared<Log>();
  bool failMessenger = false;
  bool failLate = false;
};

} // namespace di_unit_test
