/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/tests/SyncScopeModules.h>

#include <di/ContainerImpl.h> // IWYU pragma: keep

template class facebook::di::Container<di_sync_scope_test::App>;
template class facebook::di::Container<di_sync_scope_test::Harness>;
