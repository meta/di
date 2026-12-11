/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/ContainerImpl.h>
#include <di/Unit.h>

namespace di = facebook::di;

namespace di_diag_test {
struct IStore {
  virtual ~IStore() = default;
};
class Store;
struct StorageUnit : di::Module<
                         di::Bind<IStore, Store, di::Ctor<>>,
                         di::Export<IStore, Store>> {};
struct IRequest {
  virtual ~IRequest() = default;
};
struct Request : IRequest {};
struct RequestScope
    : di::Module<StorageUnit, di::Bind<IRequest, Request, di::Ctor<>>> {};
struct App : di::Module<di::Scope<RequestScope>> {};
} // namespace di_diag_test

template class facebook::di::Container<di_diag_test::App>;
