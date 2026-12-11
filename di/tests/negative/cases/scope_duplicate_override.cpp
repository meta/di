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
struct IHandler {
  virtual ~IHandler() = default;
};
struct Handler : IHandler {
  explicit Handler(Request&) {}
};
struct FakeHandler : IHandler {};
struct OtherHandler : IHandler {};
struct RequestBindings : di::Module<
                             di::Bind<IHandler, Handler, di::Ctor<Request&>>,
                             di::Instance<Request>> {};
struct RequestScope : di::Module<
                          RequestBindings,
                          di::Override<IHandler, FakeHandler, di::Ctor<>>> {};
struct App : di::Module<di::Scope<RequestScope>> {};
struct Harness
    : di::Module<App, di::Override<IHandler, OtherHandler, di::Ctor<>>> {};
} // namespace di_diag_test

template class facebook::di::Container<di_diag_test::Harness>;
