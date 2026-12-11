/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/tests/TestBaseModules.h>

#include <di/testing/TestContainerImpl.h> // IWYU pragma: keep

template class facebook::di::testing::TestContainer<di_testc::DedupBase>;
template class facebook::di::testing::TestContainer<
    di_testc::DedupAllMockedBase>;
template class facebook::di::testing::TestContainer<di_testc::ConfigBase>;
template class facebook::di::testing::TestContainer<di_testc::NoDefaultBase>;
template class facebook::di::testing::TestContainer<di_testc::GroupBase>;
template class facebook::di::testing::TestContainer<
    di_testc::GroupRealReadableBase>;
template class facebook::di::testing::TestContainer<di_testc::AsyncBase>;
