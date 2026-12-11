/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

// Node resolution stays O(N log N) on its worst inputs: a long di::Alias chain
// and one impl bound under many keys. Either used to be quadratic in the
// constant evaluation and exceeded the default -fconstexpr-steps.

#include <cstddef>
#include <utility>

#include <di/Bind.h>
#include <di/ContainerImpl.h>
#include <di/Module.h>
#include <folly/portability/GTest.h>

namespace di = facebook::di;

namespace di_resolution_scale_test {

inline constexpr int kAliases = 2000;
inline constexpr int kKeys = 2000;

struct IFoo {
  virtual ~IFoo() = default;
};
struct Foo : IFoo {};

// "a0000" .. "a1999": one name per link.
template <int K>
consteval di::detail::FixedString<6> linkName() {
  const char name[6] = {
      'a',
      static_cast<char>('0' + K / 1000),
      static_cast<char>('0' + K / 100 % 10),
      static_cast<char>('0' + K / 10 % 10),
      static_cast<char>('0' + K % 10),
      '\0'};
  return di::detail::FixedString<6>(name);
}
template <int K>
using Link = di::Named<IFoo, linkName<K>()>;

template <class Seq>
struct AliasChainOf;
template <int... K>
struct AliasChainOf<std::integer_sequence<int, K...>> {
  using type = di::Module<
      di::Bind<Link<0>, Foo, di::Ctor<>>,
      di::Alias<Link<K + 1>, Link<K>>...,
      di::SyncOnly>;
};
struct AliasChain
    : AliasChainOf<std::make_integer_sequence<int, kAliases - 1>>::type {};

// One impl bound under kKeys unqualified keys: one object.
template <int K>
struct Tag {};
template <class Seq>
struct TagsOf;
template <int... K>
struct TagsOf<std::integer_sequence<int, K...>> : Tag<K>... {};
// A short name, as real impls have: identity grouping compares impl names.
struct Shared : TagsOf<std::make_integer_sequence<int, kKeys>> {};
template <class Seq>
struct ManyKeysOf;
template <int... K>
struct ManyKeysOf<std::integer_sequence<int, K...>> {
  using type =
      di::Module<di::Bind<Tag<K>, Shared, di::Ctor<>>..., di::SyncOnly>;
};
struct ManyKeys : ManyKeysOf<std::make_integer_sequence<int, kKeys>>::type {};

} // namespace di_resolution_scale_test

namespace t = di_resolution_scale_test;

template class facebook::di::Container<t::AliasChain>;
template class facebook::di::Container<t::ManyKeys>;

TEST(ResolutionScaleTest, LongAliasChainServesOneObject) {
  di::Container<t::AliasChain> c;
  c.build();
  EXPECT_EQ(&c.get<t::Link<t::kAliases - 1>>(), &c.get<t::Link<0>>());
}

TEST(ResolutionScaleTest, ManyKeysOfOneImplShareOneObject) {
  di::Container<t::ManyKeys> c;
  c.build();
  EXPECT_EQ(
      static_cast<const void*>(&c.get<t::Tag<0>>()),
      static_cast<const void*>(&c.get<t::Tag<t::kKeys - 1>>()));
}
