/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/ContainerImpl.h>

namespace di = facebook::di;

namespace di_diag_test {
struct Request {};
struct IRequestInfo {
  virtual ~IRequestInfo() = default;
};
struct RequestInfo : IRequestInfo {
  explicit RequestInfo(Request&) {}
};
struct RequestScope
    : di::Module<
          di::Bind<IRequestInfo, RequestInfo, di::Ctor<Request&>>,
          di::Instance<Request>> {};
struct AccountId {};
struct AccountState {
  explicit AccountState(IRequestInfo&) {}
};
struct AccountScope
    : di::Module<
          di::Bind<AccountState, AccountState, di::Ctor<IRequestInfo&>>,
          di::Instance<AccountId>,
          di::Scope<RequestScope>> {};
struct App : di::Module<di::Scope<AccountScope>> {};
} // namespace di_diag_test

template class facebook::di::Container<di_diag_test::App>;
