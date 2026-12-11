/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>

#include <di/Fwd.h>

namespace facebook::di {
class Observer;
} // namespace facebook::di

namespace facebook::di::detail {

using ErasedFn = void (*)();

// One per node. A shared node keeps its exact std::shared_ptr<Impl> in
// `owner`; an Inline node lives in the container's arena. Getters convert to
// the key type and are registered only for (key, shape) pairs something reads.
struct Slot {
  alignas(
      std::shared_ptr<void>) unsigned char owner[sizeof(std::shared_ptr<void>)];
  void* obj = nullptr;
  ErasedFn refGetter = nullptr;
  ErasedFn sharedGetter = nullptr;
  // A di::Transient node's product maker; its `obj` is the slot array and its
  // `owner` holds the dependency ids the maker reads.
  ErasedFn maker = nullptr;
  // The node's own scope, when it requests `di::Background&`.
  Background* background = nullptr;
};

// What a node's build step reads: the slot array its requests index, its
// request ids, its own index, and its inline storage.
struct BuildArgs {
  Slot* slots;
  const std::uint32_t* deps;
  std::uint32_t self;
  std::byte* at;
  // The graph's observer, which an async scope built here inherits; null
  // when the graph is built without one.
  Observer* observer = nullptr;
};
using BuildFn = void (*)(const BuildArgs&);
using DestroyFn = void (*)(Slot&);

template <class K>
using RefGetter = K& (*)(const Slot&);
template <class K>
using SharedGetter = std::shared_ptr<K> (*)(const Slot&);
template <class K>
using Maker = std::unique_ptr<K> (*)(const Slot&);

template <class K>
std::unique_ptr<K> makeFrom(const Slot& s) {
  return reinterpret_cast<Maker<K>>(s.maker)(s);
}

// __builtin_launder, not std::launder: the library function is one more
// template instantiation per node (measured at ~1 G instructions per 1000).
template <class Impl, class K>
K& refAs(const Slot& s) {
  return *static_cast<Impl*>(s.obj);
}
template <class Impl, class K>
std::shared_ptr<K> sharedAs(const Slot& s) {
  return *__builtin_launder(
      reinterpret_cast<const std::shared_ptr<Impl>*>(s.owner));
}

} // namespace facebook::di::detail
