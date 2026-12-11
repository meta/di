/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/detail/ScopeRuntime.h>

#include <new>
#include <string>

#include <di/Errors.h>
#include <folly/logging/xlog.h>

namespace facebook::di::detail {

struct ScopeArena {
  ScopeArena* next = nullptr;
  ScopeState* state = nullptr;
  const ScopeOps* ops = nullptr;
  // Steps of `ops->order` built so far.
  std::uint32_t built = 0;
};

namespace {

constexpr std::size_t kAlign = alignof(std::max_align_t);

constexpr std::size_t roundUp(std::size_t n) {
  return (n + kAlign - 1) / kAlign * kAlign;
}
constexpr std::size_t slotsOffset() {
  return roundUp(sizeof(ScopeArena));
}
std::size_t inlineOffset(const ScopeOps& ops) {
  return slotsOffset() + roundUp(sizeof(Slot) * (ops.nodes + 1));
}
std::byte* inlineOf(ScopeArena* arena) {
  return reinterpret_cast<std::byte*>(arena) + inlineOffset(*arena->ops);
}

void destroyBuilt(ScopeArena* arena) noexcept {
  const ScopeOps& ops = *arena->ops;
  Slot* slots = scopeSlots(arena);
  while (arena->built > 0) {
    const std::uint32_t n = ops.order[--arena->built];
    ops.destroy[n](slots[n]);
  }
}

} // namespace

Slot* scopeSlots(ScopeArena* arena) noexcept {
  return reinterpret_cast<Slot*>(
      reinterpret_cast<std::byte*>(arena) + slotsOffset());
}

ScopeState::ScopeState(
    const ScopeOps& ops,
    ScopeHooks hooks,
    ParentSlots parent) noexcept
    : ops_(ops), hooks_(hooks), parent_(parent) {}

ScopeState::~ScopeState() {
  while (free_ != nullptr) {
    ScopeArena* arena = free_;
    free_ = arena->next;
    arena->~ScopeArena();
    ::operator delete(arena, std::align_val_t{kAlign});
  }
}

ScopeArena* ScopeState::acquire() {
  {
    const std::lock_guard<std::mutex> lock(mutex_);
    if (free_ != nullptr) {
      ScopeArena* arena = free_;
      free_ = arena->next;
      return arena;
    }
  }
  const std::size_t bytes = inlineOffset(ops_) + roundUp(ops_.arenaBytes);
  void* memory = ::operator new(bytes, std::align_val_t{kAlign});
  auto* arena = ::new (memory) ScopeArena{nullptr, this, &ops_, 0};
  Slot* slots = scopeSlots(arena);
  for (std::uint32_t n = 0; n <= ops_.nodes; ++n) {
    ::new (static_cast<void*>(slots + n)) Slot{};
  }
  hooks_.fillParents(slots, parent_);
  return arena;
}

void ScopeState::release(ScopeArena* arena) noexcept {
  const std::lock_guard<std::mutex> lock(mutex_);
  arena->next = free_;
  free_ = arena;
}

ScopeArena* ScopeState::enter(void* seeds) {
  // Counted before the stop check: stop() then sees every enter that got past
  // it, and fails loudly instead of freeing the parent objects under it.
  live_.fetch_add(1);
  if (stopped_.load()) {
    live_.fetch_sub(1);
    throw StoppedError(
        "di: scope `" + std::string(ops_.scope) +
        "` entered after its factory was torn down");
  }
  ScopeArena* arena = nullptr;
  try {
    arena = acquire();
  } catch (...) {
    live_.fetch_sub(1);
    throw;
  }
  Slot* slots = scopeSlots(arena);
  try {
    hooks_.storeSeeds(slots, inlineOf(arena), seeds);
  } catch (...) {
    release(arena);
    live_.fetch_sub(1);
    throw;
  }
  try {
    for (; arena->built < ops_.nodes; ++arena->built) {
      const std::uint32_t n = ops_.order[arena->built];
      ops_.build[n](
          BuildArgs{slots, ops_.ids[n], n, inlineOf(arena) + ops_.offset[n]});
    }
  } catch (...) {
    destroyBuilt(arena);
    hooks_.destroySeeds(slots);
    release(arena);
    live_.fetch_sub(1);
    throw;
  }
  return arena;
}

void ScopeState::leave(ScopeArena* arena) noexcept {
  ScopeState& state = *arena->state;
  destroyBuilt(arena);
  state.hooks_.destroySeeds(scopeSlots(arena));
  state.release(arena);
  state.live_.fetch_sub(1);
}

void ScopeState::stop() noexcept {
  stopped_.store(true);
  if (const std::size_t live = live_.load(); live != 0) {
    XLOG(FATAL) << "di: " << live << " live scope" << (live == 1 ? "" : "s")
                << " of `" << ops_.scope << "` outlive"
                << (live == 1 ? "s" : "")
                << " its factory; a scope's owner must be torn down before "
                   "the container (or enclosing scope) that made it";
  }
}

} // namespace facebook::di::detail
