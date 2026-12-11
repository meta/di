/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/tests/OptionalModules.h>

#include <di/ContainerImpl.h> // IWYU pragma: keep
#include <di/LazyContainerImpl.h>

template class facebook::di::Container<di_optional_test::PresentModule>;
template class facebook::di::Container<di_optional_test::AbsentModule>;
template class facebook::di::Container<di_optional_test::HarnessModule>;
template class facebook::di::LazyContainer<di_optional_test::AbsentModule>;
