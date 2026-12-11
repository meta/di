/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

// docs/guide/01-first-service.md: the first service with its store binding
// forgotten.

#include <di/ContainerImpl.h>

namespace di = facebook::di;

namespace di_diag_test {
struct IClock {
  virtual ~IClock() = default;
};
struct IStore {
  virtual ~IStore() = default;
};
struct HandlerDeps {
  IStore& store;
  IClock& clock;
};
struct Handler {
  using Deps = HandlerDeps;
  explicit Handler(HandlerDeps) {}
};
struct SystemClock : IClock {};
struct App : di::Module<
                 di::Bind<IClock, SystemClock, di::Ctor<>>,
                 di::Bind<Handler, Handler>> {};
} // namespace di_diag_test

template class facebook::di::Container<di_diag_test::App>;
