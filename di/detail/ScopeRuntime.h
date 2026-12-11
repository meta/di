/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// The non-template core of sync scopes: pooled arenas, the build loop with
// rollback, and teardown. The owner TU of the enclosing container describes
// each scope once (ScopeOps); everything per entry runs here.

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string_view>
#include <type_traits>

#include <di/detail/Slots.h>

namespace facebook::di::detail {

// One scope type's tables: its plan's topological order, per-node request
// ids, build and destroy steps, and inline layout.
struct ScopeOps {
  std::uint32_t nodes = 0;
  std::size_t arenaBytes = 0;
  const std::uint32_t* order = nullptr;
  const std::uint32_t* const* ids = nullptr;
  const std::size_t* offset = nullptr;
  const BuildFn* build = nullptr;
  const DestroyFn* destroy = nullptr;
  std::string_view scope;
};

// One entered scope's storage: its slots and inline objects. Opaque outside
// ScopeRuntime.cpp; reused through the factory's free list.
struct ScopeArena;

Slot* scopeSlots(ScopeArena* arena) noexcept;

// Where a scope reads its parent keys: the enclosing container's (or scope's)
// slots, and the request ids the enclosing plan resolved for the scope node.
struct ParentSlots {
  Slot* slots = nullptr;
  const std::uint32_t* ids = nullptr;
};

// What a factory supplies per entry, compiled in the enclosing owner TU.
struct ScopeHooks {
  // Places the seeds (a tuple of rvalue references) into their slots.
  void (*storeSeeds)(Slot* slots, std::byte* inline_, void* seeds) = nullptr;
  void (*destroySeeds)(Slot* slots) noexcept = nullptr;
  // Points a new arena's ParentRef slots at the enclosing scope's slots.
  void (*fillParents)(Slot* slots, ParentSlots parent) = nullptr;
};

// A scope factory node's state: the pool of arenas and the live count.
// The pool keeps every arena it ever made until the factory goes: after a
// spike of N concurrent scopes, N arenas stay allocated, and later enters
// allocate nothing. A factory is itself a node of its enclosing scope, so a
// scope nested in a sync scope gets a fresh factory, and an empty pool, per
// enclosing entry.
class ScopeState {
 public:
  ScopeState(
      const ScopeOps& ops,
      ScopeHooks hooks,
      ParentSlots parent) noexcept;
  ScopeState(const ScopeState&) = delete;
  ScopeState& operator=(const ScopeState&) = delete;
  ScopeState(ScopeState&&) = delete;
  ScopeState& operator=(ScopeState&&) = delete;
  // Frees the pooled arenas. Fatal while a scope is still live.
  ~ScopeState();

  // Builds a scope from `seeds`; on a throw, destroys what it built and
  // rethrows. Throws di::StoppedError once the factory's node is torn down.
  ScopeArena* enter(void* seeds);
  // Tears the scope down in reverse build order and pools its arena.
  static void leave(ScopeArena* arena) noexcept;
  // From the factory node's destroy step: fatal if a scope is still live;
  // later enters throw di::StoppedError.
  void stop() noexcept;

 private:
  ScopeArena* acquire();
  void release(ScopeArena* arena) noexcept;

  const ScopeOps& ops_;
  const ScopeHooks hooks_;
  const ParentSlots parent_;
  std::mutex mutex_;
  ScopeArena* free_ = nullptr;
  std::atomic<std::size_t> live_{0};
  std::atomic<bool> stopped_{false};
};

static_assert(!std::is_move_constructible_v<ScopeState>);
static_assert(!std::is_move_assignable_v<ScopeState>);

} // namespace facebook::di::detail
