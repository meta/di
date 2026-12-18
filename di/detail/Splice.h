/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// One runtime graph out of a container's own nodes and the nodes of the
// separately compiled modules (units) it composes. Compiled once, here: the
// scheduler then runs build and teardown over the spliced graph node by node,
// across modules.

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <di/GraphInfo.h>
#include <di/detail/NodeId.h>
#include <di/detail/Scheduler.h>

namespace facebook::di::detail {

// One graph's nodes and steps, and the context its steps take.
struct SplicePart {
  const NodeTable* table = nullptr;
  std::span<const NodeSteps> steps;
  void* context = nullptr;
  const GraphInfo* graph = nullptr;
};

// An edge the parts do not know: `from` (a forwarding node) is built from
// `to`'s object. Ids are global (see SplicedGraph).
struct SpliceLink {
  std::uint32_t from = 0;
  std::uint32_t to = 0;
};

struct SpliceInput {
  // parts[0] is the composing container; its reachable nodes decide what the
  // spliced graph builds.
  std::span<const SplicePart> parts;
  // Forwarding nodes whose own edges are replaced by their links (a
  // composing container's view of a unit's export: its needs are edges only
  // for analysis).
  std::span<const std::uint32_t> replaced;
  std::span<const SpliceLink> links;
  std::string_view module;
};

// Global ids: part 0's nodes, then part 1's, and so on.
class SplicedGraph {
 public:
  explicit SplicedGraph(const SpliceInput& in);
  SplicedGraph(const SplicedGraph&) = delete;
  SplicedGraph& operator=(const SplicedGraph&) = delete;
  SplicedGraph(SplicedGraph&&) = delete;
  SplicedGraph& operator=(SplicedGraph&&) = delete;
  ~SplicedGraph() = default;

  const NodeTable& table() const {
    return table_;
  }
  std::span<const NodeSteps> steps() const {
    return steps_;
  }
  // Topological: every dependency before its consumers.
  std::span<const std::uint32_t> order() const {
    return order_;
  }
  const GraphInfo& graph() const {
    return graph_;
  }
  // What the scheduler passes to the steps.
  void* context() {
    return this;
  }

 private:
  struct Origin {
    std::uint32_t part = 0;
    std::uint32_t local = 0;
  };
  static const NodeSteps&
  original(void* graph, NodeId node, void*& context, NodeId& local);
  static void build(void* graph, NodeId node);
  static folly::coro::movable_task<void> buildAsync(void* graph, NodeId node);
  static folly::coro::movable_task<void> cleanupAsync(void* graph, NodeId node);
  static void destroy(void* graph, NodeId node);
  static folly::Executor::KeepAlive<> executor(void* graph, NodeId node);
  static folly::coro::movable_task<void> drain(void* graph, NodeId node);
  static bool skipped(void* graph, NodeId node);

  void numberNodes();
  void buildEdges(const SpliceInput& in);
  void order(std::string_view module);
  void markReachable();
  void computeLevels();
  void buildSteps();
  void buildGraph(const SpliceInput& in);

  std::vector<SplicePart> parts_;
  std::vector<std::uint32_t> offsets_;
  std::vector<Origin> origin_;
  std::vector<bool> replaced_;
  // links_[linkBegin_[g]..linkBegin_[g + 1]): the nodes g forwards to.
  std::vector<std::uint32_t> linkBegin_;
  std::vector<std::uint32_t> links_;
  std::vector<std::uint32_t> depBegin_;
  std::vector<std::uint32_t> deps_;
  std::vector<std::uint32_t> consumerBegin_;
  std::vector<std::uint32_t> consumers_;
  std::unique_ptr<bool[]> reachable_;
  std::vector<std::uint32_t> height_;
  std::vector<std::uint32_t> depth_;
  std::vector<std::string_view> names_;
  std::vector<NodeSteps> steps_;
  std::vector<std::uint32_t> order_;
  std::vector<GraphNode> graphNodes_;
  std::vector<GraphEdge> graphEdges_;
  NodeTable table_;
  GraphInfo graph_;
};

} // namespace facebook::di::detail
