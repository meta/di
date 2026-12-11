/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/tests/SelectModules.h>

#include <di/ContainerImpl.h>
#include <di/LazyContainerImpl.h>

template class facebook::di::Container<di_select_test::App>;
template class facebook::di::Container<di_select_test::ThrowingApp>;
template class facebook::di::Container<di_select_test::AsyncApp>;
template class facebook::di::Container<di_select_test::OutOfRangeHarness>;
template class facebook::di::Container<di_select_test::DropsSelectorHarness>;
template class facebook::di::Container<di_select_test::PetApp>;
template class facebook::di::Container<di_select_test::GatedApp>;
template class facebook::di::LazyContainer<di_select_test::GatedApp>;
template class facebook::di::Container<di_select_test::AsyncGatedApp>;
template class facebook::di::Container<di_select_test::SharedApp>;
template class facebook::di::Container<di_select_test::NestedApp>;
template class facebook::di::Container<di_select_test::ScopedApp>;
template class facebook::di::Container<di_select_test::OnGatedApp>;
template class facebook::di::Container<di_select_test::SelectOnApp>;
template class facebook::di::Container<di_select_test::TransientGatedApp>;
template class facebook::di::Container<di_select_test::GatedHarness>;
template class facebook::di::Container<di_select_test::AbsentGatedApp>;
template class facebook::di::LazyContainer<di_select_test::AsyncGatedApp>;
template class facebook::di::Container<di_select_test::SelectHarness>;
template class facebook::di::Container<di_select_test::SelectorHarness>;
