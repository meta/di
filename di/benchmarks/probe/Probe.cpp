/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

// Its compilation-database entry supplies the real toolchain flags that the
// compile-time harness reuses for generated translation units.

#include <boost/di.hpp>
#include <boost/di/extension/scopes/shared.hpp>
#include <di/ContainerImpl.h>
#include <di/testing/TestContainerImpl.h>
#include <folly/memory/not_null.h>

namespace facebook::di::benchmarks {

int probe() {
  return 0;
}

} // namespace facebook::di::benchmarks
