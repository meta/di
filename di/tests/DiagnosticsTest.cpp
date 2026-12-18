/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <memory>
#include <string_view>
#include <utility>

#include <di/Bind.h>
#include <di/Module.h>
#include <di/detail/Diagnostics.h>
#include <folly/coro/Cleanup.h>
#include <folly/coro/Task.h>
#include <folly/portability/GTest.h>

namespace di = facebook::di;
using di::detail::instancesMessage_v;
using di::detail::instancesOk_v;
using di::detail::message_v;
using di::detail::ok_v;

namespace di_diag_test {

template <int K>
struct I {
  virtual ~I() = default;
};
template <int K>
struct Leaf : I<K> {};
template <int K, int D>
struct Dep : I<K> {
  explicit Dep(I<D>&) {}
};
template <int K>
using LeafBind = di::Bind<I<K>, Leaf<K>, di::Ctor<>>;
template <int K, int D>
using DepBind = di::Bind<I<K>, Dep<K, D>, di::Ctor<I<D>&>>;

// 2 -> 1 -> 0, and 0 is unbound.
struct Unbound : di::Module<DepBind<2, 1>, DepBind<1, 0>> {};

struct Cycle3 : di::Module<DepBind<0, 1>, DepBind<1, 2>, DepBind<2, 0>> {};

template <class Seq>
struct CycleOf;
template <int... K>
struct CycleOf<std::integer_sequence<int, K...>> {
  using type = di::Module<DepBind<K, (K + 1) % sizeof...(K)>...>;
};
struct Cycle7 : CycleOf<std::make_integer_sequence<int, 7>>::type {};

struct Duplicate
    : di::Module<LeafBind<0>, di::Bind<I<0>, Dep<0, 0>, di::Ctor<I<0>&>>> {};

struct Deps0 {
  I<0>& zero;
};
struct Ambiguous {
  using Deps = Deps0;
  I<0>& zero;
};
struct AmbiguousModule
    : di::Module<LeafBind<0>, di::Bind<Ambiguous, Ambiguous>> {};

struct Agg {
  I<0>& zero;
};
struct CtorOnAggregate
    : di::Module<LeafBind<0>, di::Bind<Agg, Agg, di::Ctor<I<0>&>>> {};

struct Plain : I<1> {};
struct Unconstructible : di::Module<di::Bind<I<1>, Plain>> {};

struct NeedsArg {
  explicit NeedsArg(int) {}
};
struct Bits : NeedsArg {
  I<0>& zero;
};
struct CountMismatch : di::Module<di::Bind<Bits, Bits>> {};

struct WithArray {
  I<0>* zeros[2];
};
struct CArrayField : di::Module<di::Bind<WithArray, WithArray>> {};

struct Config {
  int value = 0;
};
struct Unrelated {};
struct WithInstance : di::Module<di::Instance<Config>> {};

// Every problem at once: I<0> is unbound for two requesters, I<3> for one,
// and Plain has no recipe.
struct ManyErrors : di::Module<
                        DepBind<1, 0>,
                        DepBind<2, 0>,
                        DepBind<4, 3>,
                        di::Bind<I<5>, Plain>> {};
struct NeedsZero : I<1> {
  explicit NeedsZero(I<0>&) {}
  explicit NeedsZero(int) {}
};
struct CtorMismatch
    : di::Module<LeafBind<0>, di::Bind<I<1>, NeedsZero, di::Ctor<I<2>&>>> {};

struct DepsNoCtorImpl : I<1> {
  using Deps = Deps0;
  DepsNoCtorImpl() = default;
};
struct DepsNoCtor : di::Module<LeafBind<0>, di::Bind<I<1>, DepsNoCtorImpl>> {};

inline std::unique_ptr<Leaf<3>> makeLeafPtr() {
  return std::make_unique<Leaf<3>>();
}
inline int makeInt() {
  return 0;
}
struct FnInlinePtr
    : di::Module<di::Bind<I<3>, Leaf<3>, di::Fn<&makeLeafPtr>, di::Inline>> {};
struct FnBadResult : di::Module<di::Bind<I<3>, Leaf<3>, di::Fn<&makeInt>>> {};

struct InlineGetModule
    : di::Module<di::Bind<I<0>, Leaf<0>, di::Ctor<>, di::Inline>> {};

struct BadEntryModule : di::Module<LeafBind<0>, int> {};

struct SharedUser : I<1> {
  explicit SharedUser(std::shared_ptr<I<0>>) {}
};
struct InlineSharedModule
    : di::Module<
          di::Bind<I<0>, Leaf<0>, di::Ctor<>, di::Inline>,
          di::Bind<I<1>, SharedUser, di::Ctor<std::shared_ptr<I<0>>>>> {};
struct Missing;
struct WithMissing : di::Module<LeafBind<0>, Missing> {};
struct NotIncluded;
struct IncompleteImpl : di::Module<di::Bind<I<0>, NotIncluded>> {};

struct Conn : I<0> {
  friend folly::coro::movable_task<void> tag_invoke(
      folly::coro::co_cleanup_fn,
      Conn&&) {
    co_return;
  }
};
inline folly::coro::movable_task<std::unique_ptr<Dep<1, 0>>> makeCache(
    I<0>& conn) {
  co_return std::make_unique<Dep<1, 0>>(conn);
}
inline folly::coro::movable_task<int> makeAsyncInt(I<0>&) {
  co_return 0;
}
struct SyncOnlyAsync : di::Module<
                           LeafBind<0>,
                           di::Bind<I<1>, Dep<1, 0>, di::CoFn<&makeCache>>,
                           di::SyncOnly> {};
struct SyncOnlyCleanup
    : di::Module<di::Bind<I<0>, Conn, di::Ctor<>>, di::SyncOnly> {};
struct CoFnBadResult : di::Module<
                           LeafBind<0>,
                           di::Bind<I<1>, Dep<1, 0>, di::CoFn<&makeAsyncInt>>> {
};
struct CoFnInline
    : di::Module<
          LeafBind<0>,
          di::Bind<I<1>, Dep<1, 0>, di::CoFn<&makeCache>, di::Inline>> {};
struct CleanupInline
    : di::Module<di::Bind<I<0>, Conn, di::Ctor<>, di::Inline>> {};
// An async module without the claim is fine.
struct AsyncOk : di::Module<
                     di::Bind<I<0>, Conn, di::Ctor<>>,
                     di::Bind<I<1>, Dep<1, 0>, di::CoFn<&makeCache>>> {};

inline std::unique_ptr<NeedsZero> makeNeedsZero(I<0>& zero) {
  return std::make_unique<NeedsZero>(zero);
}
// The Ctor also mismatches; the second recipe is reported first.
struct TwoRecipesMismatch
    : di::Module<
          LeafBind<0>,
          di::Bind<I<1>, NeedsZero, di::Ctor<I<2>&>, di::Fn<&makeNeedsZero>>> {
};
struct AggWithInt {
  I<0>& zero;
  int count;
};
struct FieldNotARequest
    : di::Module<LeafBind<0>, di::Bind<AggWithInt, AggWithInt>> {};
struct ParamNotARequest
    : di::Module<LeafBind<0>, di::Bind<I<1>, NeedsZero, di::Ctor<int>>> {};
struct TakesAggWithInt : I<1> {
  explicit TakesAggWithInt(AggWithInt) {}
};
struct CtorDepsNotARequest
    : di::Module<LeafBind<0>, di::Bind<I<1>, TakesAggWithInt>> {};
struct UsesPort : I<1> {
  explicit UsesPort(di::Named<const Config&, "port">) {}
};
struct UnboundNamed : di::Module<di::Bind<
                          I<1>,
                          UsesPort,
                          di::Ctor<di::Named<const Config&, "port">>>> {};

} // namespace di_diag_test

namespace t = di_diag_test;

static_assert(!ok_v<t::Unbound>);
static_assert(instancesOk_v<t::WithInstance, t::Config>);

TEST(DiagnosticsTest, Unbound) {
  EXPECT_EQ(
      message_v<t::Unbound>.view(),
      "di: no binding for `di_diag_test::I<0>` (required by `di_diag_test::Dep<1, 0>`)\n"
      "  path: `di_diag_test::Dep<2, 1>` -> `di_diag_test::Dep<1, 0>` -> `di_diag_test::I<0>`\n"
      "  fix:  add `di::Bind<di_diag_test::I<0>, Impl>` to a module of `di_diag_test::Unbound`, or `di::Instance<di_diag_test::I<0>>`\n");
}

TEST(DiagnosticsTest, OneBuildListsEveryUnboundKeyAndRecipe) {
  EXPECT_EQ(
      message_v<t::ManyErrors>.view(),
      "di: no binding for `di_diag_test::I<0>` (required by `di_diag_test::Dep<1, 0>`)\n"
      "  path: `di_diag_test::Dep<1, 0>` -> `di_diag_test::I<0>`\n"
      "  fix:  add `di::Bind<di_diag_test::I<0>, Impl>` to a module of `di_diag_test::ManyErrors`, or `di::Instance<di_diag_test::I<0>>`\n"
      "  also: no binding for `di_diag_test::I<3>` (required by `di_diag_test::Dep<4, 3>`)\n"
      "  also: `di_diag_test::Plain`: no recipe: not an aggregate, no `using Deps`, no constructor taking a Deps aggregate\n");
}

TEST(DiagnosticsTest, Cycle3) {
  EXPECT_EQ(
      message_v<t::Cycle3>.view(),
      "di: dependency cycle through `di_diag_test::Dep<0, 1>`\n"
      "  path: `di_diag_test::Dep<0, 1>` -> `di_diag_test::Dep<1, 2>` -> `di_diag_test::Dep<2, 0>` -> `di_diag_test::Dep<0, 1>`\n"
      "  fix:  remove one dependency on this path; a graph built at startup cannot contain a cycle\n");
}

TEST(DiagnosticsTest, Cycle7Elided) {
  EXPECT_EQ(
      message_v<t::Cycle7>.view(),
      "di: dependency cycle through `di_diag_test::Dep<0, 1>`\n"
      "  path: `di_diag_test::Dep<0, 1>` -> `di_diag_test::Dep<1, 2>` -> `di_diag_test::Dep<2, 3>` -> ... -> `di_diag_test::Dep<6, 0>` -> `di_diag_test::Dep<0, 1>` (7 nodes)\n"
      "  fix:  remove one dependency on this path; a graph built at startup cannot contain a cycle\n");
}

TEST(DiagnosticsTest, Duplicate) {
  EXPECT_EQ(
      message_v<t::Duplicate>.view(),
      "di: `di_diag_test::I<0>` is bound twice in `di_diag_test::Duplicate` (to `di_diag_test::Leaf<0>` and to `di_diag_test::Dep<0, 0>`)\n"
      "  fix:  remove one binding, or qualify one key as `di::Named<di_diag_test::I<0>, \"name\">`\n");
}

TEST(DiagnosticsTest, Ambiguous) {
  EXPECT_EQ(
      message_v<t::AmbiguousModule>.view(),
      "di: `di_diag_test::Ambiguous` has two recipes: it is an aggregate and declares `using Deps`\n"
      "  fix:  remove `using Deps`, or make `di_diag_test::Ambiguous` a non-aggregate constructed from its Deps\n");
}

TEST(DiagnosticsTest, CtorOnAggregate) {
  EXPECT_EQ(
      message_v<t::CtorOnAggregate>.view(),
      "di: `di::Ctor` on aggregate `di_diag_test::Agg` would value-initialize the fields it does not list\n"
      "  fix:  drop the `di::Ctor`; an aggregate is built from all of its fields\n");
}

TEST(DiagnosticsTest, IncompleteImpl) {
  EXPECT_EQ(
      message_v<t::IncompleteImpl>.view(),
      "di: `di_diag_test::NotIncluded` (bound to `di_diag_test::I<0>`) is an incomplete type in this TU\n"
      "  fix:  include the header that defines `di_diag_test::NotIncluded` in this TU; the owner TU of a module needs every impl's definition\n");
}

TEST(DiagnosticsTest, Unconstructible) {
  EXPECT_EQ(
      message_v<t::Unconstructible>.view(),
      "di: no recipe for `di_diag_test::Plain`: it is not an aggregate and declares no `using Deps`\n"
      "  fix:  use `di::Bind<di_diag_test::I<1>, di_diag_test::Plain, di::Ctor<>>`\n");
}

TEST(DiagnosticsTest, CountMismatch) {
  EXPECT_EQ(
      message_v<t::CountMismatch>.view(),
      "di: `di_diag_test::Bits` cannot be brace-initialized from exactly its fields\n"
      "  fix:  declare every field public and in one class, with no base class that needs its own initializer\n");
}

TEST(DiagnosticsTest, CArrayField) {
  EXPECT_EQ(
      message_v<t::CArrayField>.view(),
      "di: `di_diag_test::WithArray` has a C-array field, which cannot be injected\n"
      "  fix:  use `std::array`, or move the values into an injected object\n");
}

TEST(DiagnosticsTest, MissingInstance) {
  EXPECT_EQ(
      (instancesMessage_v<t::WithInstance>.view()),
      "di: `di_diag_test::Config` is declared with `di::Instance` in `di_diag_test::WithInstance` but not provided\n"
      "  fix:  pass `di::provide(di_diag_test::Config{...})` to the Container constructor\n");
}

TEST(DiagnosticsTest, ExtraInstance) {
  EXPECT_EQ(
      (instancesMessage_v<t::WithInstance, t::Config, t::Unrelated>.view()),
      "di: `di_diag_test::Unrelated` is provided but `di_diag_test::WithInstance` declares no `di::Instance<di_diag_test::Unrelated>`\n"
      "  fix:  remove that `di::provide`, or add `di::Instance<di_diag_test::Unrelated>` to a module\n");
}

TEST(DiagnosticsTest, CtorMismatch) {
  EXPECT_EQ(
      message_v<t::CtorMismatch>.view(),
      "di: `di_diag_test::NeedsZero` has no constructor taking (`di_diag_test::I<2> &`)\n"
      "  fix:  make `di::Ctor<...>` list the parameters of a constructor of `di_diag_test::NeedsZero`\n");
}

TEST(DiagnosticsTest, DepsNoCtor) {
  EXPECT_EQ(
      message_v<t::DepsNoCtor>.view(),
      "di: `di_diag_test::DepsNoCtorImpl` declares `using Deps = di_diag_test::Deps0` but no constructor taking it\n"
      "  fix:  add a constructor `di_diag_test::DepsNoCtorImpl(di_diag_test::Deps0)`\n");
}

TEST(DiagnosticsTest, FnPointerResultUnderInline) {
  EXPECT_EQ(
      message_v<t::FnInlinePtr>.view(),
      "di: under `di::Inline` the `di::Fn` factory for `di_diag_test::Leaf<3>` must return it by value\n"
      "  fix:  return `di_diag_test::Leaf<3>` by value, or remove `di::Inline`\n");
}

TEST(DiagnosticsTest, FnBadResult) {
  EXPECT_EQ(
      message_v<t::FnBadResult>.view(),
      "di: the `di::Fn` factory for `di_diag_test::Leaf<3>` must return it by value, or as `std::unique_ptr` or `std::shared_ptr`\n"
      "  fix:  return `di_diag_test::Leaf<3>`, `std::unique_ptr<di_diag_test::Leaf<3>>` or `std::shared_ptr<di_diag_test::Leaf<3>>`\n");
}

TEST(DiagnosticsTest, DuplicateInstance) {
  static_assert(!instancesOk_v<t::WithInstance, t::Config, t::Config>);
  EXPECT_EQ(
      (instancesMessage_v<t::WithInstance, t::Config, t::Config>.view()),
      "di: `di_diag_test::Config` is provided twice\n"
      "  fix:  pass one `di::provide(di_diag_test::Config{...})`\n");
}

TEST(DiagnosticsTest, SharedGetOnInlineKey) {
  static_assert(di::detail::inlineKey_v<t::InlineGetModule, t::I<0>>);
  EXPECT_EQ(
      (di::detail::inlineSharedGetMessage_v<t::InlineGetModule, t::I<0>>.view()),
      "di: `di_diag_test::I<0>` is `di::Inline` in `di_diag_test::InlineGetModule`: it has no shared getter\n"
      "  fix:  use `get<di_diag_test::I<0>>()`\n");
}

TEST(DiagnosticsTest, NotAModuleEntry) {
  EXPECT_EQ(
      message_v<t::BadEntryModule>.view(),
      "di: `int` is not a module entry in `di_diag_test::BadEntryModule`\n"
      "  fix:  list `di::Bind`, `di::Instance`, `di::Roots`, `di::SyncOnly` or a module\n");
}

TEST(DiagnosticsTest, IncompleteModuleEntry) {
  EXPECT_EQ(
      message_v<t::WithMissing>.view(),
      "di: `di_diag_test::Missing` is incomplete in `di_diag_test::WithMissing`\n"
      "  fix:  include the header that defines `di_diag_test::Missing`\n");
}

TEST(DiagnosticsTest, InlineInjectedByShared) {
  EXPECT_EQ(
      message_v<t::InlineSharedModule>.view(),
      "di: `di_diag_test::SharedUser` asks for `std::shared_ptr<di_diag_test::I<0>>` but `di_diag_test::I<0>` is `di::Inline` (reference only)\n"
      "  fix:  inject `di_diag_test::I<0>&`, or remove `di::Inline` from its binding\n");
}

TEST(DiagnosticsTest, SyncOnlyWithAsyncBuild) {
  EXPECT_EQ(
      message_v<t::SyncOnlyAsync>.view(),
      "di: `di_diag_test::SyncOnlyAsync` declares `di::SyncOnly` but `di_diag_test::I<1>` is built asynchronously (by `di::CoFn<&di_diag_test::makeCache>`)\n"
      "  fix:  remove `di::SyncOnly` and use `co_await c.co_build()`, or give `di_diag_test::Dep<1, 0>` a synchronous recipe\n");
}

TEST(DiagnosticsTest, SyncOnlyWithCoCleanup) {
  EXPECT_EQ(
      message_v<t::SyncOnlyCleanup>.view(),
      "di: `di_diag_test::SyncOnlyCleanup` declares `di::SyncOnly` but `di_diag_test::I<0>` has an async teardown step (folly::coro::co_cleanup)\n"
      "  fix:  remove `di::SyncOnly`, then `co_await c.co_build()` and await teardown with `di::co_withBuilt` or `folly::coro::co_cleanup(std::move(c))`; or drop the `co_cleanup` customization of `di_diag_test::Conn`\n");
}

TEST(DiagnosticsTest, CoFnBadResult) {
  EXPECT_EQ(
      message_v<t::CoFnBadResult>.view(),
      "di: the `di::CoFn` factory for `di_diag_test::Dep<1, 0>` must return a `folly::coro::Task` of it, of `std::unique_ptr` or of `std::shared_ptr`\n"
      "  fix:  return `folly::coro::Task<di_diag_test::Dep<1, 0>>`, `folly::coro::Task<std::unique_ptr<di_diag_test::Dep<1, 0>>>` or `folly::coro::Task<std::shared_ptr<di_diag_test::Dep<1, 0>>>`\n");
}

TEST(DiagnosticsTest, CoFnUnderInline) {
  EXPECT_EQ(
      message_v<t::CoFnInline>.view(),
      "di: `di::CoFn` cannot build `di_diag_test::Dep<1, 0>` under `di::Inline`\n"
      "  fix:  remove `di::Inline`, or give `di_diag_test::Dep<1, 0>` a synchronous recipe\n");
}

TEST(DiagnosticsTest, CoCleanupOnInline) {
  EXPECT_EQ(
      message_v<t::CleanupInline>.view(),
      "di: `di_diag_test::Conn` has an async teardown step (folly::coro::co_cleanup) but is `di::Inline`\n"
      "  fix:  remove `di::Inline` from the binding for `di_diag_test::I<0>`\n");
}

TEST(DiagnosticsTest, AsyncWithoutSyncOnlyIsFine) {
  EXPECT_TRUE(ok_v<t::AsyncOk>);
}

TEST(DiagnosticsTest, ModifierErrorPrecedesRecipeError) {
  EXPECT_EQ(
      message_v<t::TwoRecipesMismatch>.view(),
      "di: the binding for `di_diag_test::I<1>` has more than one recipe modifier\n"
      "  fix:  keep one of `di::Ctor`, `di::Fn` and `di::CoFn`\n");
}

TEST(DiagnosticsTest, NotARequestNamesTheField) {
  EXPECT_EQ(
      message_v<t::FieldNotARequest>.view(),
      "di: `di_diag_test::AggWithInt` asks for `int` (field 1), which is not injectable\n"
      "  fix:  inject `T&`, `const T&`, `T*`, `std::shared_ptr<T>`, `std::weak_ptr<T>` or `folly::not_null_shared_ptr<T>`; put plain values in an injected config object\n");
}

TEST(DiagnosticsTest, NotARequestNamesTheConstructorDepsField) {
  EXPECT_EQ(
      message_v<t::CtorDepsNotARequest>.view(),
      "di: `di_diag_test::AggWithInt` asks for `int` (field 1), which is not injectable\n"
      "  fix:  inject `T&`, `const T&`, `T*`, `std::shared_ptr<T>`, `std::weak_ptr<T>` or `folly::not_null_shared_ptr<T>`; put plain values in an injected config object\n");
}

TEST(DiagnosticsTest, NotARequestNamesTheParameter) {
  EXPECT_EQ(
      message_v<t::ParamNotARequest>.view(),
      "di: `di_diag_test::NeedsZero` asks for `int` (parameter 0), which is not injectable\n"
      "  fix:  inject `T&`, `const T&`, `T*`, `std::shared_ptr<T>`, `std::weak_ptr<T>` or `folly::not_null_shared_ptr<T>`; put plain values in an injected config object\n");
}

TEST(DiagnosticsTest, NamedKeysRenderReadably) {
  EXPECT_EQ(
      message_v<t::UnboundNamed>.view(),
      "di: no binding for `di::Named<di_diag_test::Config, \"port\">` (required by `di_diag_test::UsesPort`)\n"
      "  path: `di_diag_test::UsesPort` -> `di::Named<di_diag_test::Config, \"port\">`\n"
      "  fix:  add `di::Bind<di::Named<di_diag_test::Config, \"port\">, Impl>` to a module of `di_diag_test::UnboundNamed`, or `di::Instance<di::Named<di_diag_test::Config, \"port\">>`\n");
}
