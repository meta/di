/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// A module's resolved graph as plain data, for exporters, observers and
// tooling. Names-only: `di::graphInfo<M>()` (Graph.h) fills it from the owner
// TU's analysis.

#include <cstdint>
#include <span>
#include <string_view>

namespace facebook::di {

enum class NodeKind : std::uint8_t {
  // A module entry that is not a node (Roots, SyncOnly, a submodule marker).
  Inert,
  Binding,
  // Serves its key from another node's object: a merged binding, di::Alias
  // or di::Project.
  Alias,
  Instance,
};

enum class NodePlacement : std::uint8_t { Strand, On, Parallel, Blocking };

inline constexpr std::uint32_t kNoGuard = 0xffffffffu;

struct GraphNode {
  NodeKind kind = NodeKind::Inert;
  std::string_view key;
  std::string_view impl;
  bool asyncBuild = false;
  bool asyncTeardown = false;
  NodePlacement placement = NodePlacement::Strand;
  // The longest dependency chain below the node.
  std::uint32_t level = 0;
  // For an alias: the node that owns the object; otherwise the node itself.
  std::uint32_t owner = 0;
  // Built only when this selector node chose one of these alternatives (a
  // bitmask); kNoGuard when it is always built.
  std::uint32_t guardSelector = kNoGuard;
  std::uint64_t guardAlternatives = 0;
};

struct GraphEdge {
  std::uint32_t consumer = 0;
  std::uint32_t dependency = 0;
  // The implicit edge a guarded node gets on its selector: the choice exists
  // before the node decides whether to build.
  bool guard = false;
};

struct GraphInfo {
  std::string_view module;
  // Indexed like NodeEvent::node.
  std::span<const GraphNode> nodes;
  std::span<const GraphEdge> edges;
  // Topological: every dependency before its consumers.
  std::span<const std::uint32_t> order;
};

} // namespace facebook::di
