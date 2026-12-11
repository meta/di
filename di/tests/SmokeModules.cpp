/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/tests/SmokeModules.h>

#include <di/ContainerImpl.h>
#include <di/Graph.h>

template class facebook::di::Container<di_smoke::SmokeModule>;

namespace di_smoke {

const di::GraphInfo& smokeGraph() {
  return di::graphInfo<SmokeModule>();
}

} // namespace di_smoke
