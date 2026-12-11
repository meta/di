/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

// Graph resolution only runs in the compiler: the sort is consteval, so asking
// it to order a graph built at runtime is a compile error. (Calls whose inputs
// are constants, like a module's plan, are evaluated during compilation.)

#include <di/ContainerImpl.h>

namespace di = facebook::di;

unsigned sortAtRuntime(unsigned edges) {
  di::detail::Plan<2, 1> plan{};
  plan.depBegin[1] = 0;
  plan.depBegin[2] = edges;
  return di::detail::topologicalOrder(plan);
}
