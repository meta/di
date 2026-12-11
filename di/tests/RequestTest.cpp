/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <memory>
#include <type_traits>

#include <di/detail/Request.h>
#include <folly/executors/SequencedExecutor.h>
#include <folly/memory/not_null.h>
#include <folly/portability/GTest.h>

namespace di = facebook::di;
using di::detail::IsRequest;
using di::detail::RequestTraits;
using di::detail::Shape;

namespace {
struct IFoo {};
struct IExec {};

template <class R, class Key, Shape S>
constexpr bool decomposesTo() {
  return std::is_same_v<typename RequestTraits<R>::key, Key> &&
      RequestTraits<R>::shape == S;
}
} // namespace

static_assert(decomposesTo<IFoo&, IFoo, Shape::Ref>());
static_assert(decomposesTo<const IFoo&, IFoo, Shape::ConstRef>());
static_assert(decomposesTo<IFoo*, IFoo, Shape::Ptr>());
static_assert(decomposesTo<
              folly::Executor::KeepAlive<>,
              folly::Executor,
              Shape::KeepAlive>());
static_assert(decomposesTo<
              const folly::Executor::KeepAlive<folly::SequencedExecutor>&,
              folly::SequencedExecutor,
              Shape::KeepAlive>());
static_assert(decomposesTo<std::shared_ptr<IFoo>, IFoo, Shape::Shared>());
static_assert(decomposesTo<std::weak_ptr<IFoo>, IFoo, Shape::Weak>());
static_assert(decomposesTo<
              folly::not_null_shared_ptr<IFoo>,
              IFoo,
              Shape::NotNullShared>());
static_assert(decomposesTo<
              di::Named<IExec&, "io">,
              di::Named<IExec, "io">,
              Shape::Ref>());
static_assert(decomposesTo<
              di::Named<std::shared_ptr<IExec>, "io">,
              di::Named<IExec, "io">,
              Shape::Shared>());

// Common parameter spellings resolve to the plain key.
static_assert(
    decomposesTo<const std::shared_ptr<IFoo>&, IFoo, Shape::Shared>());
static_assert(decomposesTo<std::shared_ptr<const IFoo>, IFoo, Shape::Shared>());
static_assert(decomposesTo<const std::weak_ptr<IFoo>&, IFoo, Shape::Weak>());
static_assert(decomposesTo<
              const folly::not_null_shared_ptr<IFoo>&,
              IFoo,
              Shape::NotNullShared>());
static_assert(decomposesTo<const IFoo*, IFoo, Shape::Ptr>());
static_assert(decomposesTo<
              di::Named<const IExec*, "io">,
              di::Named<IExec, "io">,
              Shape::Ptr>());

static_assert(IsRequest<IFoo&>);
static_assert(!IsRequest<int>);
static_assert(decomposesTo<std::unique_ptr<IFoo>, IFoo, Shape::Unique>());
static_assert(
    decomposesTo<folly::not_null_unique_ptr<IFoo>, IFoo, Shape::Unique>());
static_assert(!IsRequest<IFoo[2]>);

TEST(RequestTest, CompileTimeChecksAbove) {
  SUCCEED();
}
