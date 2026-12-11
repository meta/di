/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <string_view>

#include <di/ContainerImpl.h>
#include <di/Policy.h>

namespace di = facebook::di;

namespace di_diag_test {
struct HandlersDoNotTouchStorage {
  static consteval bool allows(const di::PolicyEdge& e) {
    return !(
        e.consumerImpl == "di_diag_test::Handler" &&
        e.dependencyKey == "di_diag_test::IDb");
  }
  static constexpr std::string_view rule =
      "handlers reach storage through repositories";
};
struct IDb {
  virtual ~IDb() = default;
};
struct Db : IDb {};
struct IFoo {
  virtual ~IFoo() = default;
};
struct Handler : IFoo {
  explicit Handler(IDb&) {}
};
struct Quiet : IFoo {};
inline bool flag() {
  return true;
}
struct App : di::Module<
                 di::Bind<IDb, Db, di::Ctor<>>,
                 di::Bind<
                     IFoo,
                     di::Select<
                         &flag,
                         di::Alt<Handler, di::Ctor<IDb&>>,
                         di::Alt<Quiet, di::Ctor<>>>>,
                 di::Policies<HandlersDoNotTouchStorage>> {};
} // namespace di_diag_test

template class facebook::di::Container<di_diag_test::App>;
