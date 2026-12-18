/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/detail/Splice.h>

#include <algorithm>
#include <numeric>
#include <stdexcept>

namespace facebook::di::detail {

SplicedGraph::SplicedGraph(const SpliceInput& in)
    : parts_(in.parts.begin(), in.parts.end()) {
  numberNodes();
  buildEdges(in);
  order(in.module);
  markReachable();
  computeLevels();
  buildSteps();
  buildGraph(in);
  table_ = NodeTable{
      .nodes = origin_.size(),
      .depBegin = depBegin_.data(),
      .deps = deps_.data(),
      .consumerBegin = consumerBegin_.data(),
      .consumers = consumers_.data(),
      .reachable = reachable_.get(),
      .height = height_.data(),
      .depth = depth_.data(),
      .names = names_.data(),
  };
  graph_ = GraphInfo{in.module, graphNodes_, graphEdges_, order_};
}

void SplicedGraph::numberNodes() {
  std::uint32_t total = 0;
  for (const SplicePart& p : parts_) {
    offsets_.push_back(total);
    total += static_cast<std::uint32_t>(p.table->nodes);
  }
  offsets_.push_back(total);
  origin_.resize(total);
  for (std::uint32_t part = 0; part < parts_.size(); ++part) {
    for (std::uint32_t n = 0; n < parts_[part].table->nodes; ++n) {
      origin_[offsets_[part] + n] = {part, n};
    }
  }
}

// Dependencies: each part's own (renumbered), then the links; a replaced
// node keeps only its links. Consumers are the reverse, counted per edge
// like the parts' own tables.
void SplicedGraph::buildEdges(const SpliceInput& in) {
  const std::size_t total = origin_.size();
  replaced_.assign(total, false);
  for (const std::uint32_t n : in.replaced) {
    replaced_[n] = true;
  }
  linkBegin_.assign(total + 1, 0);
  for (const SpliceLink& l : in.links) {
    ++linkBegin_[l.from + 1];
  }
  std::partial_sum(linkBegin_.begin(), linkBegin_.end(), linkBegin_.begin());
  links_.resize(in.links.size());
  std::vector<std::uint32_t> cursor(linkBegin_.begin(), linkBegin_.end() - 1);
  for (const SpliceLink& l : in.links) {
    links_[cursor[l.from]++] = l.to;
  }

  depBegin_.reserve(total + 1);
  for (std::uint32_t g = 0; g < total; ++g) {
    depBegin_.push_back(static_cast<std::uint32_t>(deps_.size()));
    const auto [part, local] = origin_[g];
    const NodeTable& t = *parts_[part].table;
    if (!replaced_[g]) {
      for (auto e = t.depBegin[local]; e < t.depBegin[local + 1]; ++e) {
        deps_.push_back(offsets_[part] + t.deps[e]);
      }
    }
    deps_.insert(
        deps_.end(),
        links_.begin() + linkBegin_[g],
        links_.begin() + linkBegin_[g + 1]);
  }
  depBegin_.push_back(static_cast<std::uint32_t>(deps_.size()));

  consumerBegin_.assign(total + 1, 0);
  for (const std::uint32_t d : deps_) {
    ++consumerBegin_[d + 1];
  }
  std::partial_sum(
      consumerBegin_.begin(), consumerBegin_.end(), consumerBegin_.begin());
  consumers_.resize(deps_.size());
  cursor.assign(consumerBegin_.begin(), consumerBegin_.end() - 1);
  for (std::uint32_t g = 0; g < total; ++g) {
    for (auto e = depBegin_[g]; e < depBegin_[g + 1]; ++e) {
      consumers_[cursor[deps_[e]]++] = g;
    }
  }
}

// Kahn. The composing plan checked the units' summaries for cycles, so every
// node is ordered.
void SplicedGraph::order(std::string_view module) {
  const std::size_t total = origin_.size();
  std::vector<std::uint32_t> pending(total);
  for (std::uint32_t g = 0; g < total; ++g) {
    pending[g] = depBegin_[g + 1] - depBegin_[g];
    if (pending[g] == 0) {
      order_.push_back(g);
    }
  }
  for (std::size_t head = 0; head < order_.size(); ++head) {
    const std::uint32_t g = order_[head];
    for (auto e = consumerBegin_[g]; e < consumerBegin_[g + 1]; ++e) {
      if (--pending[consumers_[e]] == 0) {
        order_.push_back(consumers_[e]);
      }
    }
  }
  if (order_.size() != total) {
    throw std::logic_error(
        "di: internal error: the spliced graph of `" + std::string(module) +
        "` has a cycle its units' summaries do not show");
  }
}

// What the composing container builds, and everything that reaches.
void SplicedGraph::markReachable() {
  reachable_ = std::make_unique<bool[]>(origin_.size());
  std::vector<std::uint32_t> queue;
  const NodeTable& root = *parts_[0].table;
  for (std::uint32_t n = 0; n < root.nodes; ++n) {
    if (root.reachable == nullptr || root.reachable[n]) {
      reachable_[n] = true;
      queue.push_back(n);
    }
  }
  for (std::size_t head = 0; head < queue.size(); ++head) {
    const std::uint32_t g = queue[head];
    for (auto e = depBegin_[g]; e < depBegin_[g + 1]; ++e) {
      if (!reachable_[deps_[e]]) {
        reachable_[deps_[e]] = true;
        queue.push_back(deps_[e]);
      }
    }
  }
}

void SplicedGraph::computeLevels() {
  height_.assign(origin_.size(), 0);
  depth_.assign(origin_.size(), 0);
  for (const std::uint32_t g : order_) {
    for (auto e = depBegin_[g]; e < depBegin_[g + 1]; ++e) {
      height_[g] = std::max(height_[g], height_[deps_[e]] + 1);
    }
  }
  for (auto it = order_.rbegin(); it != order_.rend(); ++it) {
    for (auto e = depBegin_[*it]; e < depBegin_[*it + 1]; ++e) {
      depth_[deps_[e]] = std::max(depth_[deps_[e]], depth_[*it] + 1);
    }
  }
}

// A trampoline exactly where the original step exists: the scheduler reads a
// null step as "none" (a sync node has no async build, and so on).
void SplicedGraph::buildSteps() {
  names_.resize(origin_.size());
  steps_.resize(origin_.size());
  for (std::uint32_t g = 0; g < origin_.size(); ++g) {
    const auto [part, local] = origin_[g];
    const SplicePart& p = parts_[part];
    if (p.table->names != nullptr) {
      names_[g] = p.table->names[local];
    }
    const NodeSteps& s = p.steps[local];
    NodeSteps& out = steps_[g];
    out.build = s.build != nullptr ? &build : nullptr;
    out.buildAsync = s.buildAsync != nullptr ? &buildAsync : nullptr;
    out.cleanupAsync = s.cleanupAsync != nullptr ? &cleanupAsync : nullptr;
    out.destroy = s.destroy != nullptr ? &destroy : nullptr;
    out.executor = s.executor != nullptr ? &executor : nullptr;
    out.drain = s.drain != nullptr ? &drain : nullptr;
    out.skipped = s.skipped != nullptr ? &skipped : nullptr;
  }
}

// The graph observers see: each part's nodes, renumbered. A forwarding node
// is an alias whose owner is the node that owns the object, at the end of
// its chain of forwards (dependencies come first in `order_`).
void SplicedGraph::buildGraph(const SpliceInput& in) {
  graphNodes_.resize(origin_.size());
  for (std::uint32_t g = 0; g < origin_.size(); ++g) {
    const auto [part, local] = origin_[g];
    const GraphInfo* info = parts_[part].graph;
    if (info == nullptr || local >= info->nodes.size()) {
      continue;
    }
    GraphNode node = info->nodes[local];
    node.owner = offsets_[part] + node.owner;
    if (node.guardSelector != kNoGuard) {
      node.guardSelector = offsets_[part] + node.guardSelector;
    }
    node.level = height_[g];
    graphNodes_[g] = node;
  }
  for (const std::uint32_t g : order_) {
    if (linkBegin_[g] == linkBegin_[g + 1]) {
      continue;
    }
    graphNodes_[g].kind = NodeKind::Alias;
    graphNodes_[g].owner = graphNodes_[links_[linkBegin_[g]]].owner;
  }
  for (std::uint32_t part = 0; part < parts_.size(); ++part) {
    const GraphInfo* info = parts_[part].graph;
    if (info == nullptr) {
      continue;
    }
    for (const GraphEdge& e : info->edges) {
      const std::uint32_t consumer = offsets_[part] + e.consumer;
      if (!replaced_[consumer]) {
        graphEdges_.push_back(
            {consumer, offsets_[part] + e.dependency, e.guard});
      }
    }
  }
  for (const SpliceLink& l : in.links) {
    graphEdges_.push_back({l.from, l.to, false});
  }
}

const NodeSteps& SplicedGraph::original(
    void* graph,
    NodeId node,
    void*& context,
    NodeId& local) {
  const auto& self = *static_cast<const SplicedGraph*>(graph);
  const Origin o = self.origin_[node.value];
  const SplicePart& p = self.parts_[o.part];
  context = p.context;
  local = NodeId{o.local};
  return p.steps[o.local];
}

void SplicedGraph::build(void* graph, NodeId node) {
  void* context = nullptr;
  NodeId local;
  const NodeSteps& s = original(graph, node, context, local);
  s.build(context, local);
}
folly::coro::movable_task<void> SplicedGraph::buildAsync(
    void* graph,
    NodeId node) {
  void* context = nullptr;
  NodeId local;
  const NodeSteps& s = original(graph, node, context, local);
  return s.buildAsync(context, local);
}
folly::coro::movable_task<void> SplicedGraph::cleanupAsync(
    void* graph,
    NodeId node) {
  void* context = nullptr;
  NodeId local;
  const NodeSteps& s = original(graph, node, context, local);
  return s.cleanupAsync(context, local);
}
void SplicedGraph::destroy(void* graph, NodeId node) {
  void* context = nullptr;
  NodeId local;
  const NodeSteps& s = original(graph, node, context, local);
  s.destroy(context, local);
}
folly::Executor::KeepAlive<> SplicedGraph::executor(void* graph, NodeId node) {
  void* context = nullptr;
  NodeId local;
  const NodeSteps& s = original(graph, node, context, local);
  return s.executor(context, local);
}
folly::coro::movable_task<void> SplicedGraph::drain(void* graph, NodeId node) {
  void* context = nullptr;
  NodeId local;
  const NodeSteps& s = original(graph, node, context, local);
  return s.drain(context, local);
}
bool SplicedGraph::skipped(void* graph, NodeId node) {
  void* context = nullptr;
  NodeId local;
  const NodeSteps& s = original(graph, node, context, local);
  return s.skipped(context, local);
}

} // namespace facebook::di::detail
