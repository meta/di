/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Names-only (rule R7): the slots, provided Instances and arena a container
// of M owns. Container and LazyContainer hold one each. allocateArena and
// destroyInstances are defined in ContainerImpl.h, for owner TUs only.

#include <cstddef>
#include <cstdint>
#include <memory>
#include <new>
#include <tuple>
#include <type_traits>
#include <utility>

#include <di/Fwd.h>
#include <di/Module.h>
#include <di/detail/Checks.h>
#include <di/detail/Keys.h>
#include <di/detail/List.h>
#include <di/detail/Slots.h>
#include <folly/Portability.h>

namespace facebook::di::detail {

template <class M>
class Storage {
  using Flat = Flatten<M>;

 public:
  // Every flattened entry has a slot; provided Instances follow them.
  static constexpr std::size_t kBindings = detail::size(typename Flat::nodes{});
  static constexpr std::size_t kNodes =
      kBindings + detail::size(typename Flat::instances{});

  Storage() = default;
  Storage(const Storage&) = delete;
  Storage& operator=(const Storage&) = delete;
  Storage(Storage&&) = delete;
  Storage& operator=(Storage&&) = delete;
  ~Storage() = default;

  // Provided values live in their Instance node's slot from construction on.
  // All or nothing: every value is moved into its own shared_ptr before any
  // slot is published, so a throwing move or allocation leaks nothing.
  // A di::Named<K, "x"> Instance stores the K it wraps: getters and consumers
  // read the slot as K.
  template <class... V>
  void storeInstances(V&&... values) {
    storeAll(std::index_sequence_for<V...>{}, std::forward<V>(values)...);
  }

  // One Instance value, for containers whose Instances arrive one by one
  // (di::testing). The slot must be empty.
  template <class V>
  void storeInstance(V&& value) {
    using T = std::remove_cvref_t<V>;
    publishInstance<T>(
        std::make_shared<KeyObject<T>>(unwrapNamed(std::forward<V>(value))));
  }

  // The node serving key T; a compile error when T is unbound or not
  // exported.
  template <class T>
  static constexpr std::uint32_t nodeOf() {
    constexpr std::uint32_t i = findKey<Keys<M>::N, T>(Keys<M>::table.e);
    FOLLY_PUSH_WARNING
    FOLLY_CLANG_DISABLE_WARNING("-Wc++26-extensions")
    if constexpr (i == kNone) {
      static_assert(false, unboundGetMessage_v<M, T>.view());
    } else if constexpr (!exported_v<M, T>) {
      static_assert(false, unexportedGetMessage_v<M, T>.view());
    }
    FOLLY_POP_WARNING
    return i;
  }

  Slot* slots() {
    return slots_;
  }
  const Slot* slots() const {
    return slots_;
  }
  std::byte* arena() const {
    return reinterpret_cast<std::byte*>(arena_.get());
  }

  // Owner TU only (ContainerImpl.h).
  void allocateArena();
  void destroyInstances() noexcept;

 private:
  template <std::size_t... I, class... V>
  void storeAll(std::index_sequence<I...>, V&&... values) {
    std::tuple<std::shared_ptr<KeyObject<V>>...> made{
        std::make_shared<KeyObject<V>>(unwrapNamed(std::move(values)))...};
    (publishInstance<V>(std::move(std::get<I>(made))), ...);
  }

  template <class V>
  void publishInstance(std::shared_ptr<KeyObject<V>>&& made) noexcept {
    using K = KeyObject<V>;
    constexpr std::size_t i =
        kBindings + indexIn<V>(typename Flat::instances{});
    Slot& s = slots_[i];
    auto* p =
        ::new (static_cast<void*>(s.owner)) std::shared_ptr<K>(std::move(made));
    s.obj = p->get();
    s.refGetter = reinterpret_cast<ErasedFn>(&refAs<K, K>);
    s.sharedGetter = reinterpret_cast<ErasedFn>(&sharedAs<K, K>);
  }

  template <class V>
  static V&& unwrapNamed(V&& value) {
    return std::move(value);
  }
  template <class K, FixedString Name>
  static K&& unwrapNamed(Named<K, Name>&& named) {
    return std::move(named.value);
  }

  Slot slots_[kNodes + 1];
  std::unique_ptr<std::max_align_t[]> arena_;
};

} // namespace facebook::di::detail
