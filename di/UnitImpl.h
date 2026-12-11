/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// For a unit's owner TU only (see Unit.h).

#include <memory>
#include <span>

#include <di/ContainerImpl.h>
#include <di/Unit.h>
#include <di/detail/Diagnostics.h>
#include <di/detail/TypeName.h>
#include <di/detail/UnitDescriptor.h>
#include <folly/Portability.h>

namespace facebook::di::detail {

template <class M, class... E>
consteval auto makeExportPorts(List<E...>) {
  using U = UnitModule<M>;
  struct {
    UnitPort v[sizeof...(E) + 1];
  } r{
      {UnitPort{
           requestTypeHash<typename E::key>(),
           detail::findKey<Keys<U>::N, typename E::key>(Keys<U>::table.e),
           displayName<typename E::key>()}...,
       UnitPort{}}};
  return r;
}
template <class M, class... K>
consteval auto makeImportPorts(List<ImportNode<K>...>) {
  using U = UnitModule<M>;
  struct {
    UnitPort v[sizeof...(K) + 1];
  } r{
      {UnitPort{
           requestTypeHash<K>(),
           detail::findKey<Keys<U>::N, K>(Keys<U>::table.e),
           displayName<K>()}...,
       UnitPort{}}};
  return r;
}
template <class M>
struct UnitPortsFor {
  using Exports = typename Own<M>::exports;
  using Imports = typename UnitImports<M>::type;
  static constexpr auto exports = detail::makeExportPorts<M>(Exports{});
  static constexpr auto imports = detail::makeImportPorts<M>(Imports{});
  static constexpr std::size_t exportCount = detail::size(Exports{});
  static constexpr std::size_t importCount = detail::size(Imports{});
};

// A unit's nodes run on the composing container's strand and executors
// (its blocking pool included), with the unit's own Background table.
template <class U>
std::shared_ptr<Execution> unitExecution(const Execution& root) {
  auto execution = std::make_shared<Execution>(Execution{
      .strand = root.strand,
      .parent = root.parent,
      .control = root.control,
      .serialize = root.serialize,
      .teardownDeadline = root.teardownDeadline,
      .observer = root.observer,
      .shuffleSeed = root.shuffleSeed});
  if constexpr (PlacementsFor<U>::table.anyBlocking) {
    execution->blocking = root.blocking;
  }
  if constexpr (BackgroundsFor<U>::table.any) {
    execution->backgrounds =
        std::make_unique<std::unique_ptr<Background>[]>(PlanFor<U>::N);
  }
  return execution;
}

template <class M>
UnitState createUnit(const std::shared_ptr<Execution>& root) {
  using U = UnitModule<M>;
  struct Block {
    // Released after the unit's execution, which borrows the container's
    // executors.
    std::shared_ptr<Execution> root;
    Storage<U> storage;
    std::shared_ptr<Execution> execution;
    RuntimeView view{};
  };
  auto block = std::make_shared<Block>();
  block->root = root;
  block->storage.allocateArena();
  if (root) {
    block->execution = detail::unitExecution<U>(*root);
  }
  block->view = RuntimeView{
      block->storage.slots(), block->storage.arena(), block->execution.get()};
  void* context = &block->view;
  Slot* slots = block->storage.slots();
  return {context, slots, std::move(block)};
}

template <class M>
const UnitDescriptor& unitDescriptor() {
  using U = UnitModule<M>;
  using S = SchedulerTablesFor<U>;
  using Ports = UnitPortsFor<M>;
  static const UnitDescriptor descriptor{
      .module = typeName<M>(),
      .table = S::table,
      .steps = std::span<const NodeSteps>(S::steps.steps, PlanFor<U>::N),
      .exports =
          std::span<const UnitPort>(Ports::exports.v, Ports::exportCount),
      .imports =
          std::span<const UnitPort>(Ports::imports.v, Ports::importCount),
      .graph = &GraphInfoFor<U>::info,
      .needsBlocking = PlacementsFor<U>::table.anyBlocking,
      .create = &detail::createUnit<M>,
  };
  return descriptor;
}

} // namespace facebook::di::detail

namespace facebook::di {

template <class M>
const detail::UnitDescriptor& Unit<M>::descriptor() {
  FOLLY_PUSH_WARNING
  FOLLY_CLANG_DISABLE_WARNING("-Wc++26-extensions")
  if constexpr (!IsUnit<M>) {
    static_assert(false, detail::notAUnitMessage_v<M>.view());
  } else if constexpr (!detail::unitOk_v<M>) {
    static_assert(false, detail::unitMessage_v<M>.view());
  } else {
    return detail::unitDescriptor<M>();
  }
  FOLLY_POP_WARNING
}

} // namespace facebook::di
