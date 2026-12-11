/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/tests/ScopeTestBases.h>

#include <di/testing/TestContainerImpl.h> // IWYU pragma: keep

template class facebook::di::testing::TestContainer<
    di_scope_testc::RequestBase>;
template class facebook::di::testing::TestContainer<di_scope_testc::AppBase>;
template class facebook::di::testing::TestContainer<
    di_scope_testc::DynamicBase>;
template class facebook::di::testing::TestContainer<
    di_scope_testc::UnboundBase>;
