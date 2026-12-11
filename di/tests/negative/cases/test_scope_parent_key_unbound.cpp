/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/Bind.h>
#include <di/testing/TestContainerImpl.h>

namespace di = facebook::di;

namespace di_diag_test {
struct IStore {
  virtual ~IStore() = default;
};
struct Request {
  int id = 0;
};
struct Handler {
  Handler(Request&, IStore&) {}
};
struct RequestScope
    : di::Module<
          di::Bind<Handler, Handler, di::Ctor<Request&, IStore&>>,
          di::Instance<Request>> {};
struct App : di::Module<di::Scope<RequestScope>> {};
struct Base : di::testing::TestBase<RequestScope, di::testing::Parent<App>> {};
} // namespace di_diag_test

template class facebook::di::testing::TestContainer<di_diag_test::Base>;
