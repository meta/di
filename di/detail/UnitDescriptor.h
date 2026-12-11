/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// What a unit's owner TU emits for the containers that compose it.
// Non-template: composing TUs never instantiate a unit's analysis.

#include <cstdint>
#include <memory>
#include <span>
#include <string_view>

#include <di/GraphInfo.h>
#include <di/detail/Scheduler.h>
#include <di/detail/Slots.h>

namespace facebook::di::detail {

struct Execution;

// A key a unit exports or imports, and the unit's node for it.
struct UnitPort {
  std::uint64_t key = 0;
  std::uint32_t node = 0;
  std::string_view name;
};

// One unit's runtime state inside one composing container: its slots, arena
// and execution view.
struct UnitState {
  // The unit's steps' context.
  void* context = nullptr;
  Slot* slots = nullptr;
  std::shared_ptr<void> keep;
};

struct UnitDescriptor {
  std::string_view module;
  // The unit's own nodes; ids are local to the unit.
  NodeTable table;
  std::span<const NodeSteps> steps;
  std::span<const UnitPort> exports;
  std::span<const UnitPort> imports;
  const GraphInfo* graph = nullptr;
  // Whether the unit has di::Blocking nodes (they run on the composing
  // container's blocking pool).
  bool needsBlocking = false;
  // `root` is the composing container's execution, null for a sync build;
  // the state keeps it alive.
  UnitState (*create)(const std::shared_ptr<Execution>& root) = nullptr;
};

} // namespace facebook::di::detail
