/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/tests/LazyEdgeModules.h>

#include <di/ContainerImpl.h>

template class facebook::di::Container<di_lazy_edge_test::RecursiveModule>;
template class facebook::di::Container<di_lazy_edge_test::EagerModule>;
