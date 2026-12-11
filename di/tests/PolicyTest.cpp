/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <string_view>

#include <di/Bind.h>
#include <di/ContainerImpl.h>
#include <di/Policy.h>
#include <folly/executors/ManualExecutor.h>
#include <folly/portability/GTest.h>

namespace di = facebook::di;
namespace d = facebook::di::detail;

namespace di_policy_test {

struct NoRawPointers {
  static consteval bool allows(const di::PolicyEdge& e) {
    return e.shape != di::EdgeShape::Ptr;
  }
  static constexpr std::string_view rule = "inject references or shared_ptr";
};
// UI code never reaches storage directly.
struct UiDoesNotTouchStorage {
  static consteval bool allows(const di::PolicyEdge& e) {
    return !(
        e.consumerImpl.starts_with("di_policy_test::ui::") &&
        e.dependencyImpl.starts_with("di_policy_test::storage::"));
  }
  static constexpr std::string_view rule = "UI goes through repositories";
};

namespace storage {
struct IDb {
  virtual ~IDb() = default;
};
struct Db : IDb {};
} // namespace storage
struct IRepo {
  virtual ~IRepo() = default;
};
struct Repo : IRepo {
  explicit Repo(storage::IDb&) {}
};
namespace ui {
struct Page {
  explicit Page(IRepo&) {}
};
} // namespace ui

struct Storage : di::Module<
                     di::Bind<storage::IDb, storage::Db, di::Ctor<>>,
                     di::Policies<NoRawPointers>> {};
struct App : di::Module<
                 Storage,
                 di::Bind<IRepo, Repo, di::Ctor<storage::IDb&>>,
                 di::Bind<ui::Page, ui::Page, di::Ctor<IRepo&>>,
                 di::Policies<UiDoesNotTouchStorage>,
                 di::SyncOnly> {};

// A di::Select key's own requests past its alternatives' belong to the key.
struct IFoo {
  virtual ~IFoo() = default;
};
struct Loud : IFoo {};
struct Quiet : IFoo {};
inline bool loud() {
  return true;
}
struct QuietRunsNowhere {
  static consteval bool allows(const di::PolicyEdge& e) {
    return !(
        e.consumerImpl == "di_policy_test::Quiet" &&
        e.dependencyKey == "folly::ManualExecutor");
  }
  static constexpr std::string_view rule = "Quiet needs no executor";
};
struct SelectOnExecutor
    : di::Module<
          di::Bind<folly::ManualExecutor, folly::ManualExecutor, di::Ctor<>>,
          di::Bind<
              IFoo,
              di::Select<
                  &loud,
                  di::Alt<Loud, di::Ctor<>>,
                  di::Alt<Quiet, di::Ctor<>>>,
              di::On<folly::ManualExecutor>>,
          di::Policies<QuietRunsNowhere>> {};

// Policies see user spellings: the selector's key, `IDb&`.
struct Flags {
  bool fast = false;
};
inline bool fast(const Flags& f) {
  return f.fast;
}
struct NoLibrarySpellings {
  static consteval bool allows(const di::PolicyEdge& e) {
    constexpr auto npos = std::string_view::npos;
    return e.consumerImpl.find("ChoiceOf") == npos &&
        e.request.find(" &") == npos && e.request.find(" *") == npos;
  }
  static constexpr std::string_view rule = "names as written";
};
struct SpelledApp : di::Module<
                        di::Instance<Flags>,
                        di::Bind<storage::IDb, storage::Db, di::Ctor<>>,
                        di::Bind<IRepo, Repo, di::Ctor<storage::IDb&>>,
                        di::Bind<
                            IFoo,
                            di::Select<
                                &fast,
                                di::Alt<Loud, di::Ctor<>>,
                                di::Alt<Quiet, di::Ctor<>>>>,
                        di::Policies<NoLibrarySpellings>> {};
static_assert(
    d::RequestSpelling<const storage::IDb&>::text.view() ==
    "const di_policy_test::storage::IDb&");

// Indexes the names it is given: a policy, though `allows` is not constant
// on empty names.
struct FirstLetters {
  static consteval bool allows(const di::PolicyEdge& e) {
    return e.consumerImpl[0] == 'd' && e.dependencyImpl[0] == 'd';
  }
  static constexpr std::string_view rule = "everything is in di_policy_test";
};
struct LetteredApp : di::Module<
                         di::Bind<storage::IDb, storage::Db, di::Ctor<>>,
                         di::Bind<IRepo, Repo, di::Ctor<storage::IDb&>>,
                         di::Policies<FirstLetters>> {};

// A projection is served by its member's type.
struct IStore {
  virtual ~IStore() = default;
};
namespace storage {
struct Store : IStore {};
} // namespace storage
struct Pair {
  Pair() = default;
  storage::Store store;
};
namespace ui {
struct Panel {
  explicit Panel(IStore&) {}
};
} // namespace ui
struct UiReachesProjectedStorage
    : di::Module<
          di::Bind<Pair, Pair, di::Ctor<>>,
          di::Project<IStore, &Pair::store>,
          di::Bind<ui::Panel, ui::Panel, di::Ctor<IStore&>>,
          di::Policies<UiDoesNotTouchStorage>> {};

struct NoKeepAlives {
  static consteval bool allows(const di::PolicyEdge& e) {
    return e.shape != di::EdgeShape::KeepAlive;
  }
  static constexpr std::string_view rule = "executors are passed per call";
};
struct UsesExecutor {
  explicit UsesExecutor(folly::Executor::KeepAlive<>) {}
};
struct KeepAliveApp
    : di::Module<
          di::Bind<folly::Executor, folly::ManualExecutor, di::Ctor<>>,
          di::Bind<
              UsesExecutor,
              UsesExecutor,
              di::Ctor<folly::Executor::KeepAlive<>>>,
          di::Policies<NoKeepAlives>> {};
// A unit's export is served by its impl: a composing module's policies see
// it.
namespace storage {
class UnitStore;
} // namespace storage
struct StoreUnit : di::Module<
                       di::Bind<IStore, storage::UnitStore, di::Ctor<>>,
                       di::Export<IStore, storage::UnitStore>> {};
struct UiOverStorage : di::Module<
                           StoreUnit,
                           di::Bind<ui::Panel, ui::Panel, di::Ctor<IStore&>>,
                           di::Policies<UiDoesNotTouchStorage>> {};

} // namespace di_policy_test

namespace t = di_policy_test;

template class facebook::di::Container<t::App>;

TEST(PolicyTest, PassingPoliciesCompileAndBuild) {
  di::Container<t::App> c;
  c.build();
  EXPECT_NE(&c.get<t::ui::Page>(), nullptr);
}

TEST(PolicyTest, NestedModulesUnionPolicies) {
  static_assert(di::EdgePolicy<t::NoRawPointers>);
  EXPECT_TRUE(d::ok_v<t::App>);
}

TEST(PolicyTest, SelectExecutorEdgeBelongsToTheKey) {
  EXPECT_TRUE(d::ok_v<t::SelectOnExecutor>);
}

TEST(PolicyTest, PoliciesSeeUserSpellings) {
  EXPECT_TRUE(d::ok_v<t::SpelledApp>);
}

TEST(PolicyTest, PolicyMayIndexNames) {
  static_assert(di::EdgePolicy<t::FirstLetters>);
  EXPECT_TRUE(d::ok_v<t::LetteredApp>);
}

TEST(PolicyTest, KeepAliveEdgesHaveTheirOwnShape) {
  EXPECT_EQ(
      d::PlanFor<t::KeepAliveApp>::firstError, d::ErrorKind::PolicyViolation);
}

TEST(PolicyTest, ProjectionIsServedByItsMemberType) {
  EXPECT_EQ(
      d::PlanFor<t::UiReachesProjectedStorage>::firstError,
      d::ErrorKind::PolicyViolation);
}

TEST(PolicyTest, PoliciesSeeExportEdges) {
  EXPECT_EQ(
      d::PlanFor<t::UiOverStorage>::firstError, d::ErrorKind::PolicyViolation);
}
