/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <vector>

#include <di/Fwd.h>
#include <di/detail/TypeName.h>
#include <folly/portability/GTest.h>

namespace di = facebook::di;

namespace {
struct IFoo {};
struct IBar {};
} // namespace

static_assert(di::detail::typeName<int>() == "int");
static_assert(
    di::detail::typeName<std::vector<int>>().starts_with("std::vector<int"));
static_assert(di::detail::hash_v<IFoo> != di::detail::hash_v<IBar>);
static_assert(
    di::detail::hash_v<di::Named<IFoo, "a">> !=
    di::detail::hash_v<di::Named<IFoo, "b">>);
static_assert(di::detail::hash_v<IFoo> == di::detail::hash_v<IFoo>);

TEST(TypeNameTest, Fnv1aMatchesReference) {
  EXPECT_EQ(di::detail::fnv1a("a"), 0xaf63dc4c8601ec8cULL);
}

TEST(TypeNameTest, NamedWrapsAndConverts) {
  int x = 7;
  di::Named<int&, "x"> named{x};
  int& ref = named;
  EXPECT_EQ(&ref, &x);
  EXPECT_EQ(&named.get(), &x);
}
