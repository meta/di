/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

#include <cstdint>

namespace facebook::di::detail {

// A node of a module's graph, as the container, its owner TU's step functions
// and the scheduler core exchange it.
struct NodeId {
  std::uint32_t value = 0;
  friend constexpr bool operator==(NodeId, NodeId) = default;
};

} // namespace facebook::di::detail
