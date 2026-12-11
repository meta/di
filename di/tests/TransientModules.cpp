/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/tests/TransientModules.h>

#include <di/ContainerImpl.h> // IWYU pragma: keep
#include <di/LazyContainerImpl.h> // IWYU pragma: keep

template class facebook::di::Container<di_transient_test::TokenModule>;
template class facebook::di::Container<di_transient_test::HarnessModule>;
template class facebook::di::LazyContainer<di_transient_test::TokenModule>;
