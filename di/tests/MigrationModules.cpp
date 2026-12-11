/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/tests/MigrationModules.h>

#include <di/testing/TestContainerImpl.h> // IWYU pragma: keep

template class facebook::di::testing::TestContainer<
    di_migration::SyncMigrationBase>;
template class facebook::di::testing::TestContainer<
    di_migration::AsyncMigrationBase>;
