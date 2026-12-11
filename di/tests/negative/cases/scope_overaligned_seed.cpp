/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/ContainerImpl.h>

namespace di = facebook::di;

namespace di_diag_test {
struct alignas(64) Request {};
struct Handler {
  explicit Handler(Request&) {}
};
struct RequestScope : di::Module<
                          di::Bind<Handler, Handler, di::Ctor<Request&>>,
                          di::Instance<Request>> {};
struct App : di::Module<di::Scope<RequestScope>, di::SyncOnly> {};
} // namespace di_diag_test

template class facebook::di::Container<di_diag_test::App>;
