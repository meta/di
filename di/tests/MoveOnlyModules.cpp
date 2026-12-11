/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/tests/MoveOnlyModules.h>

#include <di/ContainerImpl.h> // IWYU pragma: keep

template class facebook::di::Container<di_move_test::SharedModule>;
template class facebook::di::Container<di_move_test::InlineModule>;
template class facebook::di::Container<di_move_test::InlineAsyncModule>;
template class facebook::di::Container<di_move_test::NamedSharedModule>;
template class facebook::di::Container<di_move_test::SecretModule>;
template class facebook::di::Container<di_move_test::TwoInstancesModule>;
