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
struct IClock {
  virtual ~IClock() = default;
};
struct Clock : IClock {};
struct RequestScope
    : di::Module<di::Bind<IClock, Clock, di::Ctor<>>, di::Instance<Request>> {};
struct App
    : di::Module<di::Bind<IClock, Clock, di::Ctor<>>, di::Scope<RequestScope>> {
};
} // namespace di_diag_test

template class facebook::di::Container<di_diag_test::App>;
