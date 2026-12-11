/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/tests/TestModules.h>

#include <di/ContainerImpl.h>

namespace di_container_test {

std::unique_ptr<Node<0>> makeNullNode(const Log&) {
  return nullptr;
}

} // namespace di_container_test

template class facebook::di::Container<di_container_test::ChainModule>;
template class facebook::di::Container<di_container_test::ConfigModule>;
template class facebook::di::Container<di_container_test::PartialModule>;
template class facebook::di::Container<di_container_test::Deps57Module>;
template class facebook::di::Container<di_container_test::InlineModule>;
template class facebook::di::Container<di_container_test::NullFnModule>;
template class facebook::di::Container<di_container_test::SpellingsModule>;
template class facebook::di::Container<di_container_test::NamedInstanceModule>;
template class facebook::di::Container<di_container_test::KeepAliveModule>;
