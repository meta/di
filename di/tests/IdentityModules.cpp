/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/tests/IdentityModules.h>

#include <di/ContainerImpl.h> // IWYU pragma: keep

template class facebook::di::Container<di_identity_test::SharedImpl>;
template class facebook::di::Container<di_identity_test::QualifiedImpl>;
template class facebook::di::Container<di_identity_test::SharedAsyncImpl>;
template class facebook::di::Container<di_identity_test::AliasModule>;
template class facebook::di::Container<di_identity_test::ProjectModule>;
template class facebook::di::Container<di_identity_test::AliasChainModule>;
template class facebook::di::Container<di_identity_test::ProjectChainModule>;
template class facebook::di::Container<di_identity_test::Harness>;
template class facebook::di::Container<di_identity_test::OverrideBoth>;
template class facebook::di::Container<di_identity_test::SplitBoth>;
template class facebook::di::Container<di_identity_test::OverrideAliased>;
