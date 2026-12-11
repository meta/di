/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// USDT probes under provider `facebook_di`, fired beside the observer events
// whether or not an observer is attached. The core's names are not
// NUL-terminated, so strings go as pointer and length.

#include <cstdint>
#include <string_view>

#include <di/Observer.h>
#include <folly/tracing/StaticTracepoint.h>

namespace facebook::di::detail {

inline void traceBuildBegin(std::string_view module) {
  FOLLY_SDT(facebook_di, build_begin, module.data(), module.size());
}

inline void traceBuildEnd(std::string_view module, bool failed) {
  FOLLY_SDT(
      facebook_di,
      build_end,
      module.data(),
      module.size(),
      static_cast<int>(failed));
}

inline void traceTeardownBegin(std::string_view module) {
  FOLLY_SDT(facebook_di, teardown_begin, module.data(), module.size());
}

inline void traceTeardownEnd(std::string_view module, bool failed) {
  FOLLY_SDT(
      facebook_di,
      teardown_end,
      module.data(),
      module.size(),
      static_cast<int>(failed));
}

inline void
traceNodeStart(std::string_view module, std::uint32_t node, StepPhase phase) {
  FOLLY_SDT(
      facebook_di,
      node_start,
      module.data(),
      module.size(),
      node,
      static_cast<int>(phase));
}

inline void traceNodeEnd(
    std::string_view module,
    std::uint32_t node,
    StepPhase phase,
    bool failed) {
  FOLLY_SDT(
      facebook_di,
      node_end,
      module.data(),
      module.size(),
      node,
      static_cast<int>(phase),
      static_cast<int>(failed));
}

} // namespace facebook::di::detail
