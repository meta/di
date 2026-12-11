/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/Export.h>

#include <cstdint>
#include <string_view>

#include <folly/json/dynamic.h>
#include <folly/json/json.h>

namespace facebook::di {
namespace {

bool shown(const GraphNode& node) {
  return node.kind != NodeKind::Inert;
}

std::string id(std::uint32_t n) {
  return "n" + std::to_string(n);
}

// DOT quoted strings: backslash escapes.
std::string escapeQuoted(std::string_view s) {
  std::string out;
  for (const char c : s) {
    if (c == '"' || c == '\\') {
      out += '\\';
    }
    out += c;
  }
  return out;
}

bool isControl(char c) {
  return static_cast<unsigned char>(c) < 0x20;
}

// Mermaid labels are HTML, and `#...;` is its entity syntax.
std::string escapeMermaid(std::string_view s) {
  std::string out;
  for (const char c : s) {
    switch (c) {
      case '"':
        out += "#quot;";
        break;
      case '<':
        out += "#lt;";
        break;
      case '>':
        out += "#gt;";
        break;
      case '&':
        out += "#amp;";
        break;
      case '#':
        out += "#35;";
        break;
      default:
        if (isControl(c)) {
          out += "#" + std::to_string(c) + ";";
        } else {
          out += c;
        }
    }
  }
  return out;
}

std::string_view kindName(NodeKind kind) {
  switch (kind) {
    case NodeKind::Binding:
      return "binding";
    case NodeKind::Alias:
      return "alias";
    case NodeKind::Instance:
      return "instance";
    case NodeKind::Inert:
      break;
  }
  return "inert";
}

std::string_view placementName(NodePlacement placement) {
  switch (placement) {
    case NodePlacement::On:
      return "on";
    case NodePlacement::Parallel:
      return "parallel";
    case NodePlacement::Blocking:
      return "blocking";
    case NodePlacement::Strand:
      break;
  }
  return "strand";
}

} // namespace

std::string toDot(const GraphInfo& graph) {
  std::string out = "digraph \"" + escapeQuoted(graph.module) + "\" {\n";
  for (std::uint32_t n = 0; n < graph.nodes.size(); ++n) {
    const GraphNode& node = graph.nodes[n];
    if (!shown(node)) {
      continue;
    }
    out += "  " + id(n) + " [label=\"" + escapeQuoted(node.key) + "\\n" +
        escapeQuoted(node.impl) + "\"";
    if (node.asyncBuild) {
      out += ", style=dashed";
    }
    if (node.asyncTeardown) {
      out += ", shape=box";
    }
    out += "];\n";
  }
  for (const GraphEdge& edge : graph.edges) {
    out += "  " + id(edge.consumer) + " -> " + id(edge.dependency) + ";\n";
  }
  return out + "}\n";
}

std::string toMermaid(const GraphInfo& graph) {
  std::string out = "graph BT\n";
  for (std::uint32_t n = 0; n < graph.nodes.size(); ++n) {
    const GraphNode& node = graph.nodes[n];
    if (shown(node)) {
      out += "  " + id(n) + "[\"" + escapeMermaid(node.key) + "<br/>" +
          escapeMermaid(node.impl) + "\"]\n";
    }
  }
  for (const GraphEdge& edge : graph.edges) {
    out += "  " + id(edge.consumer) + " --> " + id(edge.dependency) + "\n";
  }
  return out;
}

std::string toJson(const GraphInfo& graph) {
  folly::dynamic nodes = folly::dynamic::array;
  for (std::uint32_t n = 0; n < graph.nodes.size(); ++n) {
    const GraphNode& node = graph.nodes[n];
    if (!shown(node)) {
      continue;
    }
    nodes.push_back(
        folly::dynamic::object("id", n)("key", node.key)("impl", node.impl)(
            "kind", kindName(node.kind))("asyncBuild", node.asyncBuild)(
            "asyncTeardown", node.asyncTeardown)(
            "placement", placementName(node.placement))("level", node.level)(
            "owner", node.owner));
  }
  folly::dynamic edges = folly::dynamic::array;
  for (const GraphEdge& edge : graph.edges) {
    edges.push_back(folly::dynamic::array(edge.consumer, edge.dependency));
  }
  folly::dynamic order = folly::dynamic::array;
  for (const std::uint32_t n : graph.order) {
    if (shown(graph.nodes[n])) {
      order.push_back(n);
    }
  }
  folly::json::serialization_opts opts;
  opts.pretty_formatting = true;
  opts.sort_keys = true;
  return folly::json::serialize(
      folly::dynamic::object("module", graph.module)("nodes", nodes)(
          "edges", edges)("order", order),
      opts);
}

} // namespace facebook::di
