/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/Bind.h>
#include <di/testing/TestBase.h>

namespace di = facebook::di;

namespace di_diag_test {
struct Request {
  int id = 0;
};
struct AccountId {
  int id = 0;
};
struct RequestScope : di::Module<di::Instance<Request>> {};
struct FirstAccountScope
    : di::Module<di::Instance<AccountId>, di::Scope<RequestScope>> {};
struct SecondAccountScope
    : di::Module<di::Instance<AccountId>, di::Scope<RequestScope>> {};
struct App
    : di::Module<di::Scope<FirstAccountScope>, di::Scope<SecondAccountScope>> {
};
struct Base : di::testing::TestBase<RequestScope, di::testing::Parent<App>> {};
} // namespace di_diag_test

di_diag_test::Base base;
