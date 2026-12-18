/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <memory>
#include <stdexcept>
#include <type_traits>

#include <di/Bind.h>
#include <di/detail/Recipe.h>
#include <folly/coro/BlockingWait.h>
#include <folly/coro/Task.h>
#include <folly/portability/GTest.h>

namespace di = facebook::di;
using di::detail::List;
using di::detail::RecipeError;
using di::detail::RecipeOf;

namespace {
struct IA {
  virtual ~IA() = default;
};
struct IB {
  virtual ~IB() = default;
};
struct IC {
  virtual ~IC() = default;
};
struct B : IB {};
struct C : IC {};

struct AggA {
  IB& b;
  std::shared_ptr<IC> c;
};

struct WithDepsDeps {
  IB& b;
};
class WithDeps : public IA {
 public:
  using Deps = WithDepsDeps;
  explicit WithDeps(WithDepsDeps d) : b_(d.b) {}
  IB& b_;
};

struct AggWithDeps {
  using Deps = WithDepsDeps;
  IB& b;
};

// The Deps struct is the constructor's parameter, without `using Deps`.
class TakesDeps : public IA {
 public:
  explicit TakesDeps(WithDepsDeps d) : b_(d.b) {}
  IB& b_;
};
class TakesConstRefDeps : public IA {
 public:
  explicit TakesConstRefDeps(const WithDepsDeps& d) : b_(d.b) {}
  IB& b_;
};
struct OtherDeps {
  IC& c;
};
class TwoDepsCtors : public IA {
 public:
  explicit TwoDepsCtors(WithDepsDeps) {}
  explicit TwoDepsCtors(OtherDeps) {}
};
struct PortConfig {
  int port;
};
class TakesConfig : public IA {
 public:
  explicit TakesConfig(PortConfig) {}
};
struct NeverDefined;

class NoDefault : public IA {
 public:
  explicit NoDefault(int) {}
};

class Plain : public IA {};

// Declares Deps but has no constructor taking it; default-constructible, so a
// `di::Ctor<>` suggestion would silently drop the dependency.
class DepsNoCtor : public IA {
 public:
  using Deps = WithDepsDeps;
  DepsNoCtor() = default;
};

struct AggInt {
  int x;
};

struct AggArr {
  IB* a[2];
};

std::shared_ptr<WithDeps> makeWithDeps(IB& b) {
  return std::make_shared<WithDeps>(WithDepsDeps{b});
}
std::unique_ptr<WithDeps> makeNull(IB&) {
  return nullptr;
}
int notAFactory(IB&) {
  return 0;
}
folly::coro::movable_task<std::shared_ptr<WithDeps>> makeAsyncWithDeps(IB& b) {
  co_return std::make_shared<WithDeps>(WithDepsDeps{b});
}
folly::coro::movable_task<std::unique_ptr<WithDeps>> makeAsyncNull(IB&) {
  co_return nullptr;
}
folly::coro::movable_task<int> makeAsyncInt(IB&) {
  co_return 0;
}
} // namespace

static_assert(RecipeOf<di::Bind<AggA, AggA>>::error == RecipeError::None);
static_assert(std::is_same_v<
              RecipeOf<di::Bind<AggA, AggA>>::requests,
              List<IB&, std::shared_ptr<IC>>>);

static_assert(RecipeOf<di::Bind<IA, WithDeps>>::error == RecipeError::None);
static_assert(
    std::is_same_v<RecipeOf<di::Bind<IA, WithDeps>>::requests, List<IB&>>);

static_assert(
    RecipeOf<di::Bind<AggWithDeps, AggWithDeps>>::error ==
    RecipeError::Ambiguous);
static_assert(
    RecipeOf<di::Bind<AggA, AggA, di::Ctor<IB&, std::shared_ptr<IC>>>>::error ==
    RecipeError::CtorOnAggregate);
static_assert(
    RecipeOf<di::Bind<IA, NoDefault>>::error == RecipeError::NoRecipe);
static_assert(
    RecipeOf<di::Bind<IA, Plain>>::error == RecipeError::Unconstructible);
static_assert(RecipeOf<di::Bind<IA, Plain>>::suggestCtor);
static_assert(
    RecipeOf<di::Bind<IA, Plain, di::Ctor<>>>::error == RecipeError::None);
static_assert(
    RecipeOf<di::Bind<IA, WithDeps, di::Ctor<IC&>>>::error ==
    RecipeError::CtorMismatch);
static_assert(!RecipeOf<di::Bind<IA, WithDeps, di::Ctor<IC&>>>::suggestCtor);
static_assert(
    RecipeOf<di::Bind<IA, DepsNoCtor>>::error == RecipeError::DepsNoCtor);
static_assert(!RecipeOf<di::Bind<IA, DepsNoCtor>>::suggestCtor);
static_assert(
    RecipeOf<di::Bind<AggInt, AggInt>>::error == RecipeError::NotARequest);
static_assert(
    RecipeOf<di::Bind<AggArr, AggArr>>::error == RecipeError::CArrayField);
static_assert(
    std::is_same_v<RecipeOf<di::Bind<AggInt, AggInt>>::requests, List<>>);

static_assert(
    RecipeOf<di::Bind<IA, WithDeps, di::Fn<&makeWithDeps>>>::error ==
    RecipeError::None);
static_assert(std::is_same_v<
              RecipeOf<di::Bind<IA, WithDeps, di::Fn<&makeWithDeps>>>::requests,
              List<IB&>>);
static_assert(
    RecipeOf<di::Bind<IA, WithDeps, di::Fn<&notAFactory>>>::error ==
    RecipeError::BadFnResult);

static_assert(RecipeOf<di::Bind<IA, TakesDeps>>::error == RecipeError::None);
static_assert(
    std::is_same_v<RecipeOf<di::Bind<IA, TakesDeps>>::requests, List<IB&>>);
static_assert(
    RecipeOf<di::Bind<IA, TakesConstRefDeps>>::error == RecipeError::None);
static_assert(std::is_same_v<
              RecipeOf<di::Bind<IA, TakesConstRefDeps>>::requests,
              List<IB&>>);
static_assert(
    RecipeOf<di::Bind<IA, TwoDepsCtors>>::error == RecipeError::NoRecipe);
static_assert(
    RecipeOf<di::Bind<IA, TakesConfig>>::error == RecipeError::NotARequest);
static_assert(
    RecipeOf<di::Bind<IA, NeverDefined>>::error == RecipeError::IncompleteImpl);

TEST(RecipeTest, ConstructorDepsMakeWiresFields) {
  B b;
  auto made = RecipeOf<di::Bind<IA, TakesDeps>>::make(b);
  EXPECT_EQ(&made->b_, &b);
}

TEST(RecipeTest, AggregateMakeWiresFields) {
  B b;
  auto c = std::make_shared<C>();
  auto made = RecipeOf<di::Bind<AggA, AggA>>::make(b, c);
  EXPECT_EQ(&made->b, &b);
  EXPECT_EQ(made->c.get(), c.get());
}

TEST(RecipeTest, DepsMakeWiresFields) {
  B b;
  auto made = RecipeOf<di::Bind<IA, WithDeps>>::make(b);
  EXPECT_EQ(&made->b_, &b);
}

TEST(RecipeTest, FnNullResultThrows) {
  B b;
  EXPECT_THROW(
      (RecipeOf<di::Bind<IA, WithDeps, di::Fn<&makeNull>>>::make(b)),
      std::invalid_argument);
}

using AsyncBind = di::Bind<IA, WithDeps, di::CoFn<&makeAsyncWithDeps>>;
static_assert(RecipeOf<AsyncBind>::isAsync);
static_assert(RecipeOf<AsyncBind>::error == RecipeError::None);
static_assert(std::is_same_v<RecipeOf<AsyncBind>::requests, List<IB&>>);
static_assert(!RecipeOf<di::Bind<IA, WithDeps>>::isAsync);
static_assert(
    RecipeOf<di::Bind<IA, WithDeps, di::CoFn<&makeAsyncInt>>>::error ==
    RecipeError::BadCoFnResult);
static_assert(
    RecipeOf<di::Bind<IA, WithDeps, di::CoFn<&makeAsyncWithDeps>, di::Inline>>::
        error == RecipeError::BadCoFnResult);

TEST(RecipeTest, AsyncMakeWiresFields) {
  B b;
  auto made = RecipeOf<AsyncBind>::adopt(
      folly::coro::blockingWait(RecipeOf<AsyncBind>::factory(b)));
  EXPECT_EQ(&made->b_, &b);
}

TEST(RecipeTest, AsyncNullResultThrows) {
  B b;
  using NullBind = di::Bind<IA, WithDeps, di::CoFn<&makeAsyncNull>>;
  EXPECT_THROW(
      RecipeOf<NullBind>::adopt(
          folly::coro::blockingWait(RecipeOf<NullBind>::factory(b))),
      std::invalid_argument);
}
