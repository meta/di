/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <memory>
#include <string>
#include <type_traits>

#include <di/detail/Aggregate.h>
#include <folly/memory/not_null.h>
#include <folly/portability/GTest.h>

namespace di = facebook::di;
using di::detail::fieldCount;
using di::detail::FieldTypes;
using di::detail::hasCArrayField;
using di::detail::isDecomposableAggregate;
using di::detail::List;

namespace {
struct IFoo {};
struct IBar {};
struct IBaz {};

struct Aggregate57 {
  IFoo& f0;
  const IBar& f1;
  folly::not_null_shared_ptr<IBaz> f2;
  std::unique_ptr<int> f3;
  IFoo& f4;
  const IBar& f5;
  folly::not_null_shared_ptr<IBaz> f6;
  std::unique_ptr<int> f7;
  IFoo& f8;
  const IBar& f9;
  folly::not_null_shared_ptr<IBaz> f10;
  std::unique_ptr<int> f11;
  IFoo& f12;
  const IBar& f13;
  folly::not_null_shared_ptr<IBaz> f14;
  std::unique_ptr<int> f15;
  IFoo& f16;
  const IBar& f17;
  folly::not_null_shared_ptr<IBaz> f18;
  std::unique_ptr<int> f19;
  IFoo& f20;
  const IBar& f21;
  folly::not_null_shared_ptr<IBaz> f22;
  std::unique_ptr<int> f23;
  IFoo& f24;
  const IBar& f25;
  folly::not_null_shared_ptr<IBaz> f26;
  std::unique_ptr<int> f27;
  IFoo& f28;
  const IBar& f29;
  folly::not_null_shared_ptr<IBaz> f30;
  std::unique_ptr<int> f31;
  IFoo& f32;
  const IBar& f33;
  folly::not_null_shared_ptr<IBaz> f34;
  std::unique_ptr<int> f35;
  IFoo& f36;
  const IBar& f37;
  folly::not_null_shared_ptr<IBaz> f38;
  std::unique_ptr<int> f39;
  IFoo& f40;
  const IBar& f41;
  folly::not_null_shared_ptr<IBaz> f42;
  std::unique_ptr<int> f43;
  IFoo& f44;
  const IBar& f45;
  folly::not_null_shared_ptr<IBaz> f46;
  std::unique_ptr<int> f47;
  IFoo& f48;
  const IBar& f49;
  folly::not_null_shared_ptr<IBaz> f50;
  std::unique_ptr<int> f51;
  IFoo& f52;
  const IBar& f53;
  folly::not_null_shared_ptr<IBaz> f54;
  std::unique_ptr<int> f55;
  IFoo& f56;
};

template <class L>
struct Head2;
template <class A, class B, class... Rest>
struct Head2<List<A, B, Rest...>> {
  using first = A;
  using second = B;
};

struct BaseFields {
  IFoo& foo;
  std::shared_ptr<IBar> bar;
};
struct DerivedEmpty : BaseFields {};

struct WithCArray {
  IFoo* a[2];
};
} // namespace

static_assert(isDecomposableAggregate<Aggregate57>);
static_assert(fieldCount<Aggregate57> == 57);
static_assert(std::is_same_v<Head2<FieldTypes<Aggregate57>>::first, IFoo&>);
static_assert(
    std::is_same_v<Head2<FieldTypes<Aggregate57>>::second, const IBar&>);

static_assert(isDecomposableAggregate<DerivedEmpty>);
static_assert(std::is_same_v<
              FieldTypes<DerivedEmpty>,
              List<IFoo&, std::shared_ptr<IBar>>>);

static_assert(hasCArrayField<WithCArray>);
static_assert(!hasCArrayField<DerivedEmpty>);

static_assert(!isDecomposableAggregate<std::string>);
static_assert(!isDecomposableAggregate<int>);

TEST(AggregateTest, CompileTimeChecksAbove) {
  SUCCEED();
}
