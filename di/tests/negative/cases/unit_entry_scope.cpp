/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/UnitImpl.h>

namespace di = facebook::di;

namespace di_diag_test {
struct IFoo {
  virtual ~IFoo() = default;
};
struct Foo : IFoo {};
struct IRequest {
  virtual ~IRequest() = default;
};
struct Request : IRequest {};
struct RequestScope : di::Module<di::Bind<IRequest, Request, di::Ctor<>>> {};
struct Unit : di::Module<
                  di::Bind<IFoo, Foo, di::Ctor<>>,
                  di::Scope<RequestScope>,
                  di::Export<IFoo, Foo>> {};
} // namespace di_diag_test

template class facebook::di::Unit<di_diag_test::Unit>;
