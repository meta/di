/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/tests/AsyncTestModules.h>

#include <di/ContainerImpl.h> // IWYU pragma: keep

template class facebook::di::Container<di_async_test::MixedModule>;
template class facebook::di::Container<di_async_test::CleanupDiamond>;
template class facebook::di::Container<di_async_test::AsyncBuildOnly>;
template class facebook::di::Container<di_async_test::CancellableModule>;
template class facebook::di::Container<di_async_test::BackgroundModule>;
template class facebook::di::Container<di_async_test::KeepsBackgroundModule>;
template class facebook::di::Container<di_async_test::NamedBackgroundModule>;
template class facebook::di::Container<di_async_test::SleepyModule>;
template class facebook::di::Container<di_async_test::HungBuildModule>;
template class facebook::di::Container<di_async_test::StubbornBackgroundModule>;
template class facebook::di::Container<di_async_test::StubbornRollbackModule>;
template class facebook::di::Container<di_async_test::FailingBackgroundModule>;
template class facebook::di::Container<di_async_test::InnerModule>;
template class facebook::di::Container<di_async_test::OuterModule>;
