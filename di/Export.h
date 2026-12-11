/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Renders a GraphInfo (di::graphInfo<M>(), Graph.h) for humans and tools.
// Inert module entries are left out; every name is escaped for its format.

#include <string>

#include <di/GraphInfo.h>

namespace facebook::di {

// Graphviz: one node per binding, labelled key and impl; dashed when built
// asynchronously, boxed when torn down asynchronously; edges point from a
// consumer to its dependency.
std::string toDot(const GraphInfo& graph);
// A Mermaid flowchart, dependencies at the bottom.
std::string toMermaid(const GraphInfo& graph);
// Pretty JSON with sorted keys: module, nodes, edges, order.
std::string toJson(const GraphInfo& graph);

} // namespace facebook::di
