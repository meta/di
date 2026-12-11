/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/tests/LazyModules.h>

#include <di/LazyContainerImpl.h> // IWYU pragma: keep

template class facebook::di::LazyContainer<di_lazy_test::LazyRootedForTesting>;
template class facebook::di::LazyContainer<di_lazy_test::LazySync>;
template class facebook::di::LazyContainer<di_lazy_test::LazyMixed>;
template class facebook::di::LazyContainer<di_lazy_test::LazyAsync>;
template class facebook::di::LazyContainer<di_lazy_test::LazyBackground>;
template class facebook::di::LazyContainer<di_lazy_test::LazyOn>;
template class facebook::di::LazyContainer<di_lazy_test::LazyStop>;
template class facebook::di::LazyContainer<di_lazy_test::LazyStubborn>;
