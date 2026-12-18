/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/ContainerImpl.h>
#include <folly/coro/Task.h>

namespace di = facebook::di;

namespace di_diag_test {
struct Request {};
struct IRequestInfo {
  virtual ~IRequestInfo() = default;
};
struct RequestInfo : IRequestInfo {
  explicit RequestInfo(Request&) {}
};
struct Loaded {};
inline folly::coro::movable_task<Loaded> load() {
  co_return Loaded{};
}
struct RequestScope : di::Module<
                          di::Bind<Loaded, Loaded, di::CoFn<&load>>,
                          di::Instance<Request>> {};
struct App : di::Module<di::Scope<RequestScope>> {};
} // namespace di_diag_test

template class facebook::di::Container<di_diag_test::App>;
