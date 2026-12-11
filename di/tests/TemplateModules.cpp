/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/tests/TemplateModules.h>

#include <di/ContainerImpl.h>
#include <di/testing/TestContainerImpl.h>

template class facebook::di::Container<di_template_test::LimiterModule>;
template class facebook::di::Container<di_template_test::FakeClockHarness>;
template class facebook::di::Container<di_template_test::TwoLimiters>;
template class facebook::di::Container<di_template_test::TwoLimitersHarness>;
template class facebook::di::Container<di_template_test::ScopedLimiters>;
template class facebook::di::Container<di_template_test::ScopedHarness>;
template class facebook::di::Container<di_template_test::ScopedLimitersHarness>;
template class facebook::di::Container<di_template_test::BareRootHarness>;
template class facebook::di::Container<di_template_test::BarePlainHarness>;
template class facebook::di::Container<di_template_test::InheritedLimiters>;
template class facebook::di::Container<di_template_test::InheritedHarness>;
template class facebook::di::testing::TestContainer<
    di_template_test::LimiterTestBase>;
