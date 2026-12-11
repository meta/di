/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/tests/DynamicTestBases.h>

#include <di/testing/TestContainerImpl.h> // IWYU pragma: keep

template class facebook::di::testing::TestContainer<di_dyn_test::DynamicBase>;
