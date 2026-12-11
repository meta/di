/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

// The three boost.di failures this library is designed against, and the tests
// that pin each:
// 1. Singletons are function-local statics keyed on the injector type, so two
//    injectors of one module share objects:
//    ContainerTest.ContainersAreIndependent and
//    ContainerTest.ParallelContainers.
// 2. Aggregates with more than 10 fields leave the rest value-initialized
//    (null) without a diagnostic:
//    ContainerTest.Deps57FieldsReceiveBoundObjects.
// 3. Recursive instantiation exceeds depth 512 for chains of 40-60 bindings:
//    BoostDiRegressionTest.ChainOf600Builds here, and the harness's chain4000
//    canary.

#include <numeric>
#include <vector>

#include <di/tests/ChainModules.h>
#include <folly/portability/GTest.h>

namespace t = di_chain_test;
namespace di = facebook::di;

TEST(BoostDiRegressionTest, ChainOf600Builds) {
  t::Log log;
  di::Container<t::Chain600> c{di::provide(log)};
  c.build();
  std::vector<int> expected(t::kLinks);
  std::iota(expected.begin(), expected.end(), 0);
  EXPECT_EQ(*log.built, expected);
}
