/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/testing/detail/TestState.h>

#include <algorithm>
#include <stdexcept>
#include <type_traits>
#include <utility>

#include <di/Errors.h>
#include <di/HangDetector.h>
#include <di/detail/Report.h>
#include <di/detail/Scheduler.h>
#include <folly/coro/BlockingWait.h>
#include <folly/coro/CurrentExecutor.h>
#include <folly/executors/GlobalExecutor.h>
#include <folly/portability/GTest.h>

namespace facebook::di::testing {

folly::Executor::KeepAlive<> productionExecutor() {
  return folly::getGlobalCPUExecutor();
}

} // namespace facebook::di::testing

namespace facebook::di::testing::detail {

using di::detail::NodeSteps;
using di::detail::NodeTable;
using di::detail::RuntimeView;
using di::detail::SyncBuild;

namespace {

// What every step of a TestContainer receives as its container: the base's
// steps read `runtime`, the first member, so a pointer to it is a pointer to
// the whole view.
struct TestView {
  RuntimeView runtime;
  TestState* state = nullptr;
};
static_assert(std::is_standard_layout_v<TestView>);

TestState& stateOf(void* view) {
  return *reinterpret_cast<TestView*>(static_cast<RuntimeView*>(view))->state;
}

void mockBuildStep(void* view, NodeId n) {
  stateOf(view).buildMock(n.value);
}
void mockDestroyStep(void* view, NodeId n) {
  stateOf(view).releaseMock(n.value);
}
void fakeBuildStep(void* view, NodeId n) {
  stateOf(view).buildFake(n.value);
}
folly::coro::movable_task<void> fakeBuildAsyncStep(void* view, NodeId n) {
  return stateOf(view).buildFakeAsync(n.value);
}
folly::coro::movable_task<void> fakeCleanupAsyncStep(void* view, NodeId n) {
  return stateOf(view).cleanupFake(n.value);
}
void fakeDestroyStep(void* view, NodeId n) {
  stateOf(view).releaseFake(n.value);
}
void missingInstanceStep(void*, NodeId) {
  throw std::logic_error(
      "di: a provided di::Instance or a scope's parent key has no value");
}
void noStep(void*, NodeId) {}

std::string hangMessage(const HangReport& report) {
  std::string message = "di: steps in flight too long:";
  for (const HangStep& step : report.steps) {
    message +=
        " `" + step.key + "` (" + std::to_string(step.elapsed.count()) + "ms)";
  }
  return message;
}

std::string failureMessage(std::string_view base, const std::exception& e) {
  std::string message = "di: tearing down TestContainer<" + std::string(base) +
      "> failed: " + e.what();
  if (const auto* shutdown = dynamic_cast<const ShutdownError*>(&e)) {
    message += ": " + shutdown->primary.what().toStdString();
  }
  return message;
}

} // namespace

// The base's graph with each node's choice applied: a mocked node has no
// dependencies and builds its auto-mock.
struct RuntimeGraph {
  RuntimeGraph(
      const TestModuleView& module,
      std::span<const NodeChoice> choice,
      std::span<const FakeRecipe> fakes)
      : steps(module.steps.begin(), module.steps.end()),
        sync(module.sync, module.sync + module.table.nodes + 1) {
    const std::size_t n = module.table.nodes;
    const NodeTable& base = module.table;
    depBegin.assign(n + 1, 0);
    std::vector<std::uint32_t> consumerCount(n + 1, 0);
    for (std::size_t k = 0; k < n; ++k) {
      if (choice[k] == NodeChoice::Real) {
        for (auto e = base.depBegin[k]; e < base.depBegin[k + 1]; ++e) {
          deps.push_back(base.deps[e]);
          ++consumerCount[base.deps[e]];
        }
      } else if (choice[k] == NodeChoice::Fake) {
        for (const std::uint32_t d : fakes[k].deps) {
          deps.push_back(d);
          ++consumerCount[d];
        }
      }
      depBegin[k + 1] = static_cast<std::uint32_t>(deps.size());
    }
    consumerBegin.assign(n + 1, 0);
    for (std::size_t k = 0; k < n; ++k) {
      consumerBegin[k + 1] = consumerBegin[k] + consumerCount[k];
    }
    consumers.assign(deps.size(), 0);
    std::vector<std::uint32_t> fill(consumerBegin.begin(), consumerBegin.end());
    for (std::size_t k = 0; k < n; ++k) {
      for (auto e = depBegin[k]; e < depBegin[k + 1]; ++e) {
        consumers[fill[deps[e]]++] = static_cast<std::uint32_t>(k);
      }
    }
    for (std::size_t k = 0; k < n; ++k) {
      switch (choice[k]) {
        case NodeChoice::Mock:
          steps[k] =
              NodeSteps{.build = &mockBuildStep, .destroy = &mockDestroyStep};
          sync[k] = SyncBuild::Ok;
          break;
        case NodeChoice::MissingInstance:
        case NodeChoice::MissingParent:
          steps[k] =
              NodeSteps{.build = &missingInstanceStep, .destroy = &noStep};
          sync[k] = SyncBuild::Ok;
          break;
        case NodeChoice::Preset:
          steps[k] = NodeSteps{.build = &noStep, .destroy = &noStep};
          sync[k] = SyncBuild::Ok;
          break;
        case NodeChoice::Fake:
          if (fakes[k].buildAsync != nullptr) {
            steps[k] = NodeSteps{
                .buildAsync = &fakeBuildAsyncStep, .destroy = &fakeDestroyStep};
            sync[k] = SyncBuild::CoFn;
          } else {
            steps[k] =
                NodeSteps{.build = &fakeBuildStep, .destroy = &fakeDestroyStep};
            sync[k] = SyncBuild::Ok;
          }
          if (fakes[k].cleanupAsync != nullptr) {
            steps[k].cleanupAsync = &fakeCleanupAsyncStep;
          }
          break;
        case NodeChoice::Real:
          break;
      }
    }
    for (std::size_t k = 0; k < n; ++k) {
      for (auto e = depBegin[k]; e < depBegin[k + 1]; ++e) {
        edges.push_back(
            {.consumer = static_cast<std::uint32_t>(k), .dependency = deps[e]});
      }
    }
    // Kahn over this graph: dependencies before their consumers.
    std::vector<std::uint32_t> waiting(n);
    for (std::size_t k = 0; k < n; ++k) {
      waiting[k] = depBegin[k + 1] - depBegin[k];
      if (waiting[k] == 0) {
        order.push_back(static_cast<std::uint32_t>(k));
      }
    }
    for (std::size_t head = 0; head < order.size(); ++head) {
      const std::uint32_t k = order[head];
      for (auto e = consumerBegin[k]; e < consumerBegin[k + 1]; ++e) {
        if (--waiting[consumers[e]] == 0) {
          order.push_back(consumers[e]);
        }
      }
    }
    if (module.graph != nullptr) {
      info = GraphInfo{
          .module = module.graph->module,
          .nodes = module.graph->nodes,
          .edges = edges,
          .order = order};
    }
    table = NodeTable{
        .nodes = n,
        .depBegin = depBegin.data(),
        .deps = deps.data(),
        .consumerBegin = consumerBegin.data(),
        .consumers = consumers.data(),
        .reachable = base.reachable,
        .height = base.height,
        .depth = base.depth,
        .names = base.names,
    };
  }

  std::vector<std::uint32_t> depBegin;
  std::vector<std::uint32_t> deps;
  std::vector<std::uint32_t> consumerBegin;
  std::vector<std::uint32_t> consumers;
  std::vector<NodeSteps> steps;
  std::vector<SyncBuild> sync;
  NodeTable table;
  // This graph as observers see it: the base's nodes with this test's edges.
  std::vector<GraphEdge> edges;
  std::vector<std::uint32_t> order;
  GraphInfo info;
};

struct TestRuntimeParams {
  std::shared_ptr<di::detail::Execution> execution;
  TestState& state;
  Slot* slots = nullptr;
  std::byte* arena = nullptr;
  const TestModuleView& module;
  std::span<const NodeChoice> choice;
  std::span<const FakeRecipe> fakes;
  const void* instance = nullptr;
};

struct TestRuntime {
  explicit TestRuntime(TestRuntimeParams params)
      : execution(std::move(params.execution)),
        view{{params.slots, params.arena, execution.get()}, &params.state},
        graph(params.module, params.choice, params.fakes),
        core(
            graph.table,
            graph.steps,
            graph.sync.data(),
            &view.runtime,
            {.control = execution->control,
             .module = params.module.module,
             .observer = execution->observer.get(),
             .instance = params.instance}) {}

  std::shared_ptr<di::detail::Execution> execution;
  TestView view;
  RuntimeGraph graph;
  di::detail::LazyCore core;
  // Nodes filled before the freeze, released after the built nodes.
  std::vector<std::uint32_t> presets;
};

TestState::TestState(TestStateParams params)
    : module_(params.module),
      storage_(params.storage),
      slots_(params.slots),
      arena_(params.arena),
      options_(std::move(params.options)),
      instance_(params.instance),
      choice_(module_.table.nodes, NodeChoice::Real),
      realFlag_(module_.table.nodes, false),
      strict_(module_.table.nodes, false),
      mockPtr_(module_.table.nodes, nullptr),
      prefilled_(module_.table.nodes, false),
      groupHandedOut_(module_.table.nodes, false),
      provided_(module_.table.nodes, false),
      presetRelease_(module_.table.nodes, nullptr),
      fakes_(module_.table.nodes) {}

TestState::~TestState() = default;

void TestState::rejectSkipped(std::uint32_t node) const {
  const TestNode& n = module_.nodes[node];
  if (n.guardSelect == di::detail::kNone) {
    return;
  }
  const Slot& selector = slots_[n.guardSelector];
  const std::string why = selector.obj == nullptr
      ? "the `di::Select` for `" + name(n.guardSelect) + "` was itself skipped"
      : "alternative " +
          std::to_string(di::detail::refFrom<Choice>(selector).index) +
          " of `di::Select` for `" + name(n.guardSelect) + "` was chosen";
  const std::string_view read = n.transient ? "tryCreate" : "tryGet";
  throw std::logic_error(
      "di: `" + name(node) + "` was skipped: " + why + "\n  fix:  `c." +
      std::string(read) + "<" + name(node) + ">()`, or override `" +
      name(n.guardSelector) + "`");
}

std::string TestState::name(std::uint32_t node) const {
  return module_.table.names != nullptr ? std::string(module_.table.names[node])
                                        : std::to_string(node);
}

// A key with no recipe in this test: read by a scope from outside it, or
// requested by the module and bound by none of it (MockUnbound).
std::string TestState::parentKey(std::uint32_t node) const {
  if (module_.scope.empty()) {
    return "unbound key `" + name(node) + "` of test base `" +
        std::string(module_.base) + "`";
  }
  return "parent key `" + name(node) + "` of scope `" +
      std::string(module_.scope) + "`";
}

void TestState::requireConfiguring(std::string_view call, std::uint32_t node)
    const {
  if (mode_ == Mode::Failed) {
    throw std::logic_error(
        "di: " + std::string(call) + "<" + name(node) +
        ">() after the first resolution failed: " +
        freezeError_.what().toStdString());
  }
  if (mode_ != Mode::Configuring) {
    throw std::logic_error(
        "di: " + std::string(call) + "<" + name(node) +
        ">() after the first resolution (get, shared or co_get); configure a "
        "TestContainer before it resolves any key");
  }
}

std::vector<bool> TestState::mockedGroups() const {
  std::vector<bool> mocked(module_.nodes.size(), true);
  for (std::size_t k = 0; k < module_.nodes.size(); ++k) {
    const TestNode& n = module_.nodes[k];
    if (n.keyed && (n.mock.make == nullptr || n.realInBase || realFlag_[k])) {
      mocked[n.group] = false;
    }
  }
  return mocked;
}

bool TestState::mockedGroup(std::uint32_t node) const {
  return module_.nodes[node].keyed && node < module_.bindings &&
      !replaced(node) && mockedGroups()[module_.nodes[node].group];
}

void TestState::real(std::uint32_t node) {
  requireConfiguring("real", node);
  if (replaced(node)) {
    throw std::logic_error(
        "di: real<" + name(node) + ">() on a key this test overrides");
  }
  if (groupHandedOut_[module_.nodes[node].group]) {
    throw std::logic_error(
        "di: real<" + name(node) +
        ">() after mock<>() handed out the auto-mock of its object");
  }
  if (module_.nodes[node].parent) {
    throw std::logic_error(
        "di: real<" + name(node) + ">() on " +
        (module_.scope.empty()
             ? parentKey(node)
             : "a parent key of scope `" + std::string(module_.scope) + "`") +
        ", which has no recipe in this test\n"
        "  fix:  keep its auto-mock, or `c.override<" +
        name(node) + ">(instance)`");
  }
  realFlag_[node] = true;
}

void TestState::strict(std::uint32_t node) {
  requireConfiguring("strict", node);
  if (!mockedGroup(node)) {
    throw std::logic_error(
        "di: strict<" + name(node) + ">(): `" + name(node) +
        "` is not an auto-mock in this test");
  }
  if (mockPtr_[node] != nullptr) {
    throw std::logic_error(
        "di: strict<" + name(node) + ">() after mock<" + name(node) +
        ">() made its NiceMock");
  }
  strict_[node] = true;
}

void TestState::requireProvidable(std::uint32_t node) const {
  requireConfiguring("provide", node);
  if (provided_[node]) {
    throw std::logic_error("di: `" + name(node) + "` is provided twice");
  }
}

void TestState::provided(std::uint32_t node) {
  provided_[node] = true;
}

bool TestState::replaced(std::uint32_t node) const {
  return presetRelease_[node] != nullptr || fakes_[node].release != nullptr;
}

void TestState::fake(std::uint32_t node, FakeRecipe recipe) {
  requireConfiguring("overrideType", node);
  if (realFlag_[node] || strict_[node]) {
    throw std::logic_error(
        "di: overrideType<" + name(node) + ">() after " +
        (realFlag_[node] ? "real<" : "strict<") + name(node) + ">()");
  }
  if (replaced(node)) {
    throw std::logic_error("di: `" + name(node) + "` is overridden twice");
  }
  if (prefilled_[node]) {
    throw std::logic_error(
        "di: overrideType<" + name(node) + ">() after mock<" + name(node) +
        ">() handed out its auto-mock");
  }
  fakes_[node] = std::move(recipe);
}

Slot* TestState::extraMockSlot(
    std::uint64_t key,
    std::uint64_t mockType,
    void* (*make)(Slot&, MockStrictness),
    void (*release)(Slot&)) {
  for (const auto& extra : extras_) {
    if (extra->key == key) {
      return &extra->slot;
    }
  }
  auto extra = std::make_unique<Extra>();
  extra->key = key;
  extra->mockType = mockType;
  extra->make = make;
  extra->release = release;
  extras_.push_back(std::move(extra));
  return &extras_.back()->slot;
}

void TestState::makeExtra(Extra& extra) {
  if (extra.mock == nullptr) {
    extra.mock = extra.make(extra.slot, extra.strictness);
  }
}

void TestState::strictExtra(std::uint64_t key) {
  if (mode_ != Mode::Configuring) {
    throw std::logic_error(
        "di: strict<>() of a test-local auto-mock after the first resolution");
  }
  for (const auto& extra : extras_) {
    if (extra->key != key) {
      continue;
    }
    if (extra->mock != nullptr) {
      throw std::logic_error(
          "di: strict<>() of a test-local auto-mock after mock<>() made its "
          "NiceMock");
    }
    extra->strictness = MockStrictness::Strict;
    return;
  }
  throw std::logic_error(
      "di: strict<>() of a key that `" + std::string(module_.base) +
      "` does not bind and no overrideType<>() fake requests");
}

void* TestState::extraMock(std::uint64_t key, std::uint64_t mockType) {
  for (const auto& extra : extras_) {
    if (extra->key == key && extra->mockType == mockType) {
      makeExtra(*extra);
      return extra->mock;
    }
  }
  throw std::logic_error(
      "di: mock<>() of a key that `" + std::string(module_.base) +
      "` does not bind and no overrideType<>() fake requests");
}

void TestState::buildFake(std::uint32_t node) {
  fakes_[node].build(slots_[node], fakes_[node].requests);
}

folly::coro::movable_task<void> TestState::buildFakeAsync(std::uint32_t node) {
  return fakes_[node].buildAsync(slots_[node], fakes_[node].requests);
}

folly::coro::movable_task<void> TestState::cleanupFake(std::uint32_t node) {
  return fakes_[node].cleanupAsync(slots_[node]);
}

void TestState::releaseFake(std::uint32_t node) {
  fakes_[node].release(slots_[node]);
}

void TestState::releaseExtras() noexcept {
  for (const auto& extra : extras_) {
    if (extra->mock != nullptr) {
      extra->release(extra->slot);
    }
  }
  extras_.clear();
}

void TestState::preset(std::uint32_t node, void (*release)(Slot&)) {
  requireConfiguring("override", node);
  if (realFlag_[node] || strict_[node]) {
    throw std::logic_error(
        "di: override<" + name(node) + ">() after " +
        (realFlag_[node] ? "real<" : "strict<") + name(node) + ">()");
  }
  if (replaced(node)) {
    throw std::logic_error("di: `" + name(node) + "` is overridden twice");
  }
  if (prefilled_[node]) {
    throw std::logic_error(
        "di: override<" + name(node) + ">() after mock<" + name(node) +
        ">() handed out its auto-mock");
  }
  presetRelease_[node] = release;
  prefilled_[node] = true;
}

void* TestState::mock(std::uint32_t node, std::uint64_t mockType) {
  requireLive("mock", node);
  if (mode_ == Mode::Failed) {
    freezeError_.throw_exception();
  }
  const MockBuilder& builder = module_.nodes[node].mock;
  if (builder.make == nullptr || builder.mockType != mockType) {
    throw std::logic_error(
        "di: mock<" + name(node) + ">(): the owner TU of `" +
        std::string(module_.base) + "` does not see this test's MockFor<" +
        name(node) + ">; include its header there");
  }
  const bool isMock = mode_ == Mode::Configuring
      ? mockedGroup(node)
      : choice_[node] == NodeChoice::Mock;
  if (!isMock) {
    throw std::logic_error(
        "di: mock<" + name(node) + ">(): `" + name(node) + "` is " +
        (replaced(node)
             ? "overridden in this test (override or overrideType)"
             : "not an auto-mock in this test (it is real, or shares its "
               "object with a real key)"));
  }
  if (mode_ != Mode::Configuring) {
    if (!runtime_->core.isReady(NodeId{node})) {
      runtime_->core.ensureSync(NodeId{node});
    }
    return mockPtr_[node];
  }
  if (mockPtr_[node] == nullptr) {
    buildMock(node);
    prefilled_[node] = true;
    groupHandedOut_[module_.nodes[node].group] = true;
  }
  return mockPtr_[node];
}

void TestState::buildMock(std::uint32_t node) {
  mockPtr_[node] = module_.nodes[node].mock.make(
      slots_[node],
      strict_[node] ? MockStrictness::Strict : MockStrictness::Nice);
}

void TestState::releaseMock(std::uint32_t node) {
  module_.nodes[node].mock.release(slots_[node]);
}

std::shared_ptr<Observer> TestState::observer() {
  std::vector<std::shared_ptr<Observer>> all;
  if (options_.hangThreshold) {
    all.push_back(
        std::make_shared<HangDetector>(
            *options_.hangThreshold, [](const HangReport& report) {
              ADD_FAILURE() << hangMessage(report);
            }));
  }
  if (options_.observer) {
    all.push_back(options_.observer);
  }
  if (all.size() <= 1) {
    return all.empty() ? nullptr : all.front();
  }
  return std::make_shared<Observers>(std::move(all));
}

void TestState::freeze(Mode mode, folly::Executor::KeepAlive<> executor) {
  const std::size_t n = module_.table.nodes;
  const std::vector<bool> mocked = mockedGroups();
  for (std::uint32_t k = 0; k < n; ++k) {
    if (k >= module_.bindings) {
      if (!provided_[k] && module_.storeDefault(storage_, k)) {
        provided_[k] = true;
      }
      if (!provided_[k]) {
        choice_[k] = NodeChoice::MissingInstance;
      }
    } else if (presetRelease_[k] != nullptr) {
      choice_[k] = NodeChoice::Preset;
    } else if (fakes_[k].release != nullptr) {
      choice_[k] = NodeChoice::Fake;
    } else if (module_.nodes[k].keyed && mocked[module_.nodes[k].group]) {
      choice_[k] = NodeChoice::Mock;
    } else if (module_.nodes[k].parent) {
      choice_[k] = NodeChoice::MissingParent;
    }
  }
  rejectRealSiblingsOfPresets();
  for (const auto& extra : extras_) {
    makeExtra(*extra);
  }
  runtime_ = std::make_unique<TestRuntime>(TestRuntimeParams{
      .execution = module_.makeExecution(
          {.executor = std::move(executor), .observer = observer()}),
      .state = *this,
      .slots = slots_,
      .arena = arena_,
      .module = module_,
      .choice = choice_,
      .fakes = fakes_,
      .instance = instance_});
  try {
    rejectCycles();
  } catch (...) {
    runtime_.reset();
    throw;
  }
  for (std::uint32_t k = 0; k < n; ++k) {
    if (prefilled_[k]) {
      runtime_->core.markReady(NodeId{k});
      runtime_->presets.push_back(k);
    }
  }
  mode_ = mode;
}

void TestState::rejectRealSiblingsOfPresets() const {
  for (std::uint32_t k = 0; k < module_.bindings; ++k) {
    const std::uint32_t owner = module_.nodes[k].group;
    if (choice_[k] == NodeChoice::Real && module_.nodes[k].keyed &&
        owner != k &&
        (choice_[owner] == NodeChoice::Preset ||
         choice_[owner] == NodeChoice::Fake)) {
      throw std::logic_error(
          "di: `" + name(k) + "` is real and serves the object of `" +
          name(owner) +
          "`, which this test overrides alone (di::PerKey); override `" +
          name(k) + "` too, or keep it mocked");
    }
  }
}

void TestState::rejectCycles() const {
  const RuntimeGraph& graph = runtime_->graph;
  const std::size_t n = choice_.size();
  enum class Color : std::uint8_t { White, Gray, Black };
  std::vector<Color> color(n, Color::White);
  std::vector<std::uint32_t> stack;
  std::vector<std::uint32_t> next;
  for (std::uint32_t root = 0; root < n; ++root) {
    if (choice_[root] != NodeChoice::Fake || color[root] != Color::White) {
      continue;
    }
    stack.assign(1, root);
    next.assign(1, graph.depBegin[root]);
    color[root] = Color::Gray;
    while (!stack.empty()) {
      const std::uint32_t v = stack.back();
      if (next.back() == graph.depBegin[v + 1]) {
        color[v] = Color::Black;
        stack.pop_back();
        next.pop_back();
        continue;
      }
      const std::uint32_t d = graph.deps[next.back()++];
      if (color[d] == Color::Gray) {
        std::vector<std::string> path;
        auto it = std::find(stack.begin(), stack.end(), d);
        for (; it != stack.end(); ++it) {
          path.push_back(name(*it));
        }
        path.push_back(name(d));
        std::string message = "di: cycle through test overrides: ";
        for (std::size_t i = 0; i < path.size(); ++i) {
          message += (i == 0 ? "`" : " -> `") + path[i] + "`";
        }
        throw CycleError(message, std::move(path));
      }
      if (color[d] == Color::White) {
        color[d] = Color::Gray;
        stack.push_back(d);
        next.push_back(graph.depBegin[d]);
      }
    }
  }
}

void TestState::releasePrefilled(std::uint32_t node) noexcept {
  if (presetRelease_[node] != nullptr) {
    presetRelease_[node](slots_[node]);
  } else {
    releaseMock(node);
  }
}

void TestState::requireInstances(std::uint32_t node) const {
  if (runtime_->core.isReady(NodeId{node})) {
    return;
  }
  const RuntimeGraph& graph = runtime_->graph;
  constexpr std::uint32_t kNoVia = ~std::uint32_t{0};
  std::vector<std::uint32_t> via(choice_.size(), kNoVia);
  std::vector<bool> seen(choice_.size(), false);
  std::vector<std::uint32_t> queue{node};
  seen[node] = true;
  for (std::size_t head = 0; head < queue.size(); ++head) {
    const std::uint32_t k = queue[head];
    if (choice_[k] == NodeChoice::MissingParent && module_.nodes[k].transient) {
      throw std::logic_error(
          "di: " + parentKey(k) +
          " is `di::Transient` and this test does not override it\n"
          "  fix:  `c.overrideType<" +
          name(k) + ", Fake, di::Transient>()`");
    }
    if (choice_[k] == NodeChoice::MissingParent) {
      throw std::logic_error(
          "di: " + parentKey(k) +
          " has no MockFor and this test does not override it\n"
          "  fix:  `c.override<" +
          name(k) +
          ">(instance)`, or include the header that specializes "
          "`di::testing::MockFor<" +
          name(k) + ">`");
    }
    if (choice_[k] == NodeChoice::MissingInstance) {
      std::vector<std::uint32_t> path{k};
      while (via[path.back()] != kNoVia) {
        path.push_back(via[path.back()]);
      }
      std::string message =
          "di: no value for Instance `" + name(k) + "`\n  path: ";
      for (auto it = path.rbegin(); it != path.rend(); ++it) {
        message += (it == path.rbegin() ? "`" : " -> `") + name(*it) + "`";
      }
      message += "\n  fix:  `c.provide(" + name(k) +
          "{...})`, or add a `di::testing::Defaults<&f>` to the base";
      throw std::logic_error(message);
    }
    for (auto e = graph.depBegin[k]; e < graph.depBegin[k + 1]; ++e) {
      const std::uint32_t d = graph.deps[e];
      if (!seen[d]) {
        seen[d] = true;
        via[d] = k;
        queue.push_back(d);
      }
    }
  }
}

void TestState::releaseInstances() noexcept {
  for (std::uint32_t k = static_cast<std::uint32_t>(module_.bindings);
       k < provided_.size();
       ++k) {
    if (provided_[k]) {
      module_.releaseInstance(slots_, k);
      provided_[k] = false;
    }
  }
}

void TestState::freezeOrFail(Mode mode, folly::Executor::KeepAlive<> executor) {
  try {
    freeze(mode, std::move(executor));
  } catch (...) {
    freezeError_ = folly::exception_wrapper(std::current_exception());
    mode_ = Mode::Failed;
    throw;
  }
}

void TestState::requireLive(std::string_view call, std::uint32_t node) const {
  if (tornDown_) {
    throw StoppedError(
        "di: " + std::string(call) + "<" + name(node) +
        ">() after the TestContainer was torn down");
  }
}

void TestState::ensure(std::uint32_t node) {
  requireLive("get", node);
  {
    const std::lock_guard lock(freezeMutex_);
    if (mode_ == Mode::Failed) {
      freezeError_.throw_exception();
    }
    if (mode_ == Mode::Configuring) {
      if (options_.executor) {
        freezeOrFail(Mode::Given, options_.executor);
      } else {
        freezeOrFail(Mode::Driving, folly::getKeepAliveToken(manual_));
      }
    }
  }
  if (mode_ == Mode::Awaiting) {
    throw std::logic_error(
        "di: get<" + name(node) +
        ">() on a TestContainer whose first resolution was a co_get; use "
        "co_get");
  }
  requireInstances(node);
  if (mode_ == Mode::Driving) {
    folly::coro::blockingWait(runtime_->core.co_ensure(NodeId{node}), &manual_);
  } else {
    folly::coro::blockingWait(runtime_->core.co_ensure(NodeId{node}));
  }
}

folly::coro::movable_task<void> TestState::co_ensure(std::uint32_t node) {
  requireLive("co_get", node);
  folly::Executor* const current = co_await folly::coro::co_current_executor;
  {
    const std::lock_guard lock(freezeMutex_);
    if (mode_ == Mode::Failed) {
      freezeError_.throw_exception();
    }
    if (mode_ == Mode::Configuring) {
      if (options_.executor) {
        freezeOrFail(Mode::Given, options_.executor);
      } else {
        freezeOrFail(Mode::Awaiting, folly::getKeepAliveToken(current));
      }
    }
  }
  if (mode_ == Mode::Driving) {
    throw std::logic_error(
        "di: co_get<" + name(node) +
        ">() on a TestContainer whose first resolution was synchronous; use "
        "get");
  }
  requireInstances(node);
  co_await runtime_->core.co_ensure(NodeId{node});
}

// A container a synchronous get resolved runs on its own ManualExecutor,
// which nothing drives from a coroutine: tear it down synchronously.
folly::coro::movable_task<void> TestState::co_teardown() {
  if (mode_ == Mode::Driving) {
    folly::coro::blockingWait(teardown(), &manual_);
    co_return;
  }
  co_await teardown();
}

// Releases the runtime at the end, and with it the executor it keeps alive:
// a CO_TEST driver waits for that before it returns.
folly::coro::movable_task<void> TestState::teardown() {
  if (mode_ == Mode::Configuring || mode_ == Mode::Failed || tornDown_) {
    co_return;
  }
  auto& runtime = *runtime_;
  module_.rejectOwnedExecutor(
      slots_, runtime.core.built(), co_await folly::coro::co_current_executor);
  tornDown_ = true;
  co_await runtime.core.co_stop(std::nullopt);
  auto result = co_await folly::coro::co_awaitTry(
      di::detail::runTeardown(
          runtime.graph.table,
          runtime.graph.steps,
          &runtime.view.runtime,
          {.control = runtime.execution->control,
           .module = module_.module,
           .observer = runtime.execution->observer.get(),
           .graph = &runtime.graph.info,
           .instance = instance_},
          runtime.core.takeBuilt()));
  releasePresets();
  runtime_.reset();
  if (result.hasException()) {
    co_yield folly::coro::co_error(std::move(result.exception()));
  }
}

void TestState::releasePresets() noexcept {
  for (const std::uint32_t k : runtime_->presets) {
    releasePrefilled(k);
  }
  runtime_->presets.clear();
}

void TestState::tearDownOnDestruction() noexcept {
  if (mode_ == Mode::Configuring || mode_ == Mode::Failed) {
    for (std::uint32_t k = 0; k < prefilled_.size(); ++k) {
      if (prefilled_[k]) {
        releasePrefilled(k);
      }
    }
    releaseInstances();
    releaseExtras();
    return;
  }
  if (tornDown_) {
    releaseInstances();
    releaseExtras();
    return;
  }
  if (mode_ == Mode::Awaiting) {
    if (runtime_->core.needsJoin() || !runtime_->core.built().empty()) {
      ADD_FAILURE() << "di: a TestContainer<" << module_.base
                    << "> that co_get resolved must be torn down with "
                       "`co_await folly::coro::co_cleanup(std::move(c))`";
      di::detail::fatalLazyNotTornDown(module_.module);
    }
    releasePresets();
    runtime_.reset();
    releaseInstances();
    releaseExtras();
    return;
  }
  try {
    if (mode_ == Mode::Driving) {
      folly::coro::blockingWait(teardown(), &manual_);
    } else {
      folly::coro::blockingWait(teardown());
    }
  } catch (const std::exception& e) {
    ADD_FAILURE() << failureMessage(module_.base, e);
  }
  releaseInstances();
  releaseExtras();
}

} // namespace facebook::di::testing::detail
