/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Owner-side and non-template: what a TestContainer runs. The owner TU
// describes its base once (TestModuleView); everything per test (which node
// is mocked or real, the runtime graph, the lazy core, teardown) is compiled
// here once for every base.

#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

#include <di/ContainerImpl.h>
#include <di/GraphInfo.h>
#include <di/detail/LazyCore.h>
#include <di/testing/TestContainer.h>
#include <folly/ExceptionWrapper.h>
#include <folly/coro/Task.h>
#include <folly/executors/ManualExecutor.h>

namespace facebook::di::testing::detail {

using di::detail::NodeId;
using di::detail::Slot;

// A node's precompiled auto-mock. `make` fills the slot with a fresh mock of
// the node's key and returns it as its MockFor type; null when the owner TU
// sees no MockFor for the key.
struct MockBuilder {
  void* (*make)(Slot& slot, MockStrictness strictness) = nullptr;
  void (*release)(Slot& slot) = nullptr;
  // di::detail::hash_v of the MockFor type, checked by mock<K>().
  std::uint64_t mockType = 0;
};

struct TestNode {
  MockBuilder mock;
  // The node owning the object this node serves (itself unless it is an
  // alias); the keys of one group are mocked or real together.
  std::uint32_t group = 0;
  bool keyed = false;
  bool realInBase = false;
  // A key a scope test base reads from the scope's enclosing modules: it has
  // no recipe, only its auto-mock or a test override. A parent di::Absent key
  // is not one: it starts absent, like any Absent key.
  bool parent = false;
  bool transient = false;
  // A node only some di::Select alternatives need: its selector node and the
  // Select node; kNone for a node that is always built.
  std::uint32_t guardSelector = di::detail::kNone;
  std::uint32_t guardSelect = di::detail::kNone;
};

// Everything a base's owner TU knows that the runtime needs.
struct TestModuleView {
  di::detail::NodeTable table;
  std::span<const di::detail::NodeSteps> steps;
  const di::detail::SyncBuild* sync = nullptr;
  std::span<const TestNode> nodes;
  std::string_view base;
  std::string_view module;
  // The scope a scope test base tests; empty for other bases.
  std::string_view scope;
  const GraphInfo* graph = nullptr;
  std::shared_ptr<di::detail::Execution> (*makeExecution)(
      di::detail::ExecutionOptions) = nullptr;
  void (*rejectOwnedExecutor)(
      const Slot*,
      std::span<const NodeId>,
      const folly::Executor*) = nullptr;
  // The first provided-Instance node.
  std::size_t bindings = 0;
  // Stores Instance `node`'s Defaults<> value into the container's storage;
  // false when the base has none.
  bool (*storeDefault)(void* storage, std::uint32_t node) = nullptr;
  void (*releaseInstance)(Slot* slots, std::uint32_t node) = nullptr;
};

enum class NodeChoice : std::uint8_t {
  Real,
  Mock,
  Preset,
  Fake,
  MissingInstance,
  MissingParent
};

struct TestRuntime;

// What a TestContainer hands its state: its base, its storage, its options.
struct TestStateParams {
  TestModuleView module;
  // The container's di::detail::Storage, for Defaults<> values.
  void* storage = nullptr;
  Slot* slots = nullptr;
  std::byte* arena = nullptr;
  TestOptions options;
  // The container, identifying it in observer events.
  const void* instance = nullptr;
};

class TestState {
 public:
  explicit TestState(TestStateParams params);
  TestState(const TestState&) = delete;
  TestState& operator=(const TestState&) = delete;
  TestState(TestState&&) = delete;
  TestState& operator=(TestState&&) = delete;
  ~TestState();

  void real(std::uint32_t node);
  // Throws when `node`'s slot is empty because a di::Select skipped it.
  void rejectSkipped(std::uint32_t node) const;
  void strict(std::uint32_t node);
  // Throws unless Instance `node` can be provided now; `provided` marks it
  // once the test stored its value.
  void requireProvidable(std::uint32_t node) const;
  void provided(std::uint32_t node);
  // The test fills `node`'s slot; `release` frees it after teardown.
  void preset(std::uint32_t node, void (*release)(Slot&));
  void fake(std::uint32_t node, FakeRecipe recipe);
  // The test-local auto-mock of a key the base does not bind, made on its
  // first request.
  Slot* extraMockSlot(
      std::uint64_t key,
      std::uint64_t mockType,
      void* (*make)(Slot&, MockStrictness),
      void (*release)(Slot&));
  void* extraMock(std::uint64_t key, std::uint64_t mockType);
  // Makes a fake's test-local auto-mock a StrictMock.
  void strictExtra(std::uint64_t key);
  void* mock(std::uint32_t node, std::uint64_t mockType);
  // Freezes on first use, then builds `node`'s closure.
  void ensure(std::uint32_t node);
  folly::coro::movable_task<void> co_ensure(std::uint32_t node);
  folly::coro::movable_task<void> co_teardown();
  // From ~TestContainer: tears down what a synchronous use built; reports
  // failures as test failures.
  void tearDownOnDestruction() noexcept;

  // The steps of mocked and faked nodes.
  void buildMock(std::uint32_t node);
  void releaseMock(std::uint32_t node);
  void buildFake(std::uint32_t node);
  folly::coro::movable_task<void> buildFakeAsync(std::uint32_t node);
  folly::coro::movable_task<void> cleanupFake(std::uint32_t node);
  void releaseFake(std::uint32_t node);

 private:
  // Failed: the first resolution threw; every later call throws.
  enum class Mode : std::uint8_t {
    Configuring,
    Driving,
    Awaiting,
    Given,
    Failed
  };

  std::string name(std::uint32_t node) const;
  std::string parentKey(std::uint32_t node) const;
  void requireConfiguring(std::string_view call, std::uint32_t node) const;
  // Throws StoppedError once the container was torn down.
  void requireLive(std::string_view call, std::uint32_t node) const;
  folly::coro::movable_task<void> teardown();
  void releasePresets() noexcept;
  // Per group owner: whether the group is mocked with the choices so far.
  std::vector<bool> mockedGroups() const;
  bool mockedGroup(std::uint32_t node) const;
  void freeze(Mode mode, folly::Executor::KeepAlive<> executor);
  // freeze, recording a failure so every later call reports it.
  void freezeOrFail(Mode mode, folly::Executor::KeepAlive<> executor);
  // Throws when `node`'s closure reaches an Instance without a value, or a
  // parent key that is neither mocked nor overridden.
  void requireInstances(std::uint32_t node) const;
  void releaseInstances() noexcept;
  void releaseExtras() noexcept;
  // Frees a slot filled before the freeze (a handed-out mock or an override).
  void releasePrefilled(std::uint32_t node) noexcept;
  // A real node that serves its object from an overridden owner would read
  // the override as the owner's impl type.
  void rejectRealSiblingsOfPresets() const;
  // Only fakes add edges; a cycle through one is a CycleError.
  void rejectCycles() const;
  bool replaced(std::uint32_t node) const;
  std::shared_ptr<Observer> observer();

  const TestModuleView module_;
  void* const storage_;
  Slot* const slots_;
  std::byte* const arena_;
  TestOptions options_;
  const void* const instance_;
  Mode mode_ = Mode::Configuring;
  std::vector<NodeChoice> choice_;
  std::vector<bool> realFlag_;
  std::vector<bool> strict_;
  // Mocks handed out by mock<K>(), as their MockFor type.
  std::vector<void*> mockPtr_;
  // Slots filled before the freeze; released after the built nodes.
  std::vector<bool> prefilled_;
  // The group of each handed-out mock: its keys can no longer turn real.
  std::vector<bool> groupHandedOut_;
  // Instances holding a value: provided, or filled from Defaults<>.
  std::vector<bool> provided_;
  // Overridden nodes, with what frees their slot.
  std::vector<void (*)(Slot&)> presetRelease_;
  // Faked nodes: a recipe compiled in the test TU.
  std::vector<FakeRecipe> fakes_;
  struct Extra {
    std::uint64_t key = 0;
    std::uint64_t mockType = 0;
    Slot slot;
    void* mock = nullptr;
    void* (*make)(Slot&, MockStrictness) = nullptr;
    void (*release)(Slot&) = nullptr;
    MockStrictness strictness = MockStrictness::Nice;
  };
  // Makes an extra's mock on first need: mock<K>() or the freeze.
  static void makeExtra(Extra& extra);
  std::vector<std::unique_ptr<Extra>> extras_;
  // Held while the first resolution freezes the configuration.
  std::mutex freezeMutex_;
  // Destroyed after runtime_, whose executors keep it alive.
  folly::ManualExecutor manual_;
  std::unique_ptr<TestRuntime> runtime_;
  bool tornDown_ = false;
  folly::exception_wrapper freezeError_;
};

static_assert(!std::is_move_constructible_v<TestState>);
static_assert(!std::is_move_assignable_v<TestState>);

} // namespace facebook::di::testing::detail
