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
        e.dependencyImpl.starts_with("di_diag_test::storage::"));
  }
  static constexpr std::string_view rule =
      "handlers reach storage through repositories";
};
struct IDb {
  virtual ~IDb() = default;
};
struct NullDb : IDb {};
namespace storage {
struct Db : IDb {};
} // namespace storage
struct Handler {
  explicit Handler(IDb&) {}
};
inline bool real() {
  return false;
}
// Each alternative serving IDb is checked, chosen or not.
struct App : di::Module<
                 di::Bind<
                     IDb,
                     di::Select<
                         &real,
                         di::Alt<NullDb, di::Ctor<>>,
                         di::Alt<storage::Db, di::Ctor<>>>>,
                 di::Bind<Handler, Handler, di::Ctor<IDb&>>,
                 di::Policies<HandlersDoNotTouchStorage>> {};
} // namespace di_diag_test

template class facebook::di::Container<di_diag_test::App>;
