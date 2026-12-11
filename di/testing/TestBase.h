/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Type-level description of a test base: the module under test, the keys that
// stay real, and defaults for its Instances. Every bound key with a visible
// MockFor starts as its auto-mock. Names only: nothing here builds anything.
//   struct MessagingTestBase : di::testing::TestBase<
//       MessagingModule,
//       di::testing::Real<IClockSource>,
//       di::testing::Defaults<&makeTestConfig>> {};
// A scope is tested as a base of its own, against the module that declares it:
//   struct RequestTestBase : di::testing::TestBase<
//       RequestScope, di::testing::Parent<AppModule>> {};
// Its seeds are Instances, and every key it reads from its enclosing scopes is
// a keyed node that starts as its auto-mock.

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <type_traits>

#include <di/Bind.h>
#include <di/Module.h>
#include <di/detail/Analyze.h>
#include <di/detail/Checks.h>
#include <di/detail/Keys.h>
#include <di/detail/List.h>
#include <di/testing/MockFor.h>
#include <folly/Portability.h>

namespace facebook::di::testing {

// K's gmock class: a visible MockFor<K> whose type implements K.
template <class K>
concept Mockable = requires { typename MockFor<K>::type; } &&
    std::derived_from<typename MockFor<K>::type, di::detail::KeyObject<K>>;

// Keys that start real instead of mocked.
template <class... Ks>
struct Real {};
// Instance defaults: each Fn takes nothing and returns an Instance type of the
// module (a di::Named one included).
template <auto... Fns>
struct Defaults {};
// The keys expected to start mocked; checked against the computed set.
template <class... Ks>
struct AutoMocks {};
// Tests the base's module as a scope of P: P (or a scope nested in it)
// declares `di::Scope<S>` or `di::AsyncScope<S>`.
template <class P>
struct Parent {};
// Every key the module's bindings request but none binds becomes a key of the
// base that starts as its auto-mock, or as a test's override. Holder TUs find
// those keys from the bindings' recipes, so the base's header must make every
// impl complete.
struct MockUnbound {};

template <class M>
struct TestModuleOf : Module<M, di::detail::ForTesting> {};

namespace detail {

// A scope's test module: S's nodes (every ancestor's override applied), one
// ParentRef per key S reads from Ancestors, then S's seeds as Instances.
template <class S, class Ancestors, di::detail::ScopeKind Kind>
struct ScopeTestModule {};

// TestModuleOf<M> plus one parent key per key its bindings request and none
// binds (MockUnbound).
template <class M>
struct UnboundMockModule {};

template <class M>
struct IsScopeTestModule : std::false_type {};
template <class S, class Ancestors, di::detail::ScopeKind Kind>
struct IsScopeTestModule<ScopeTestModule<S, Ancestors, Kind>> : std::true_type {
  using scope = S;
  using ancestors = Ancestors;
};

} // namespace detail
} // namespace facebook::di::testing

namespace facebook::di::detail {

template <class S, class Ancestors, di::detail::ScopeKind Kind>
struct Flatten<testing::detail::ScopeTestModule<S, Ancestors, Kind>>
    : ScopeAdapter<S, Ancestors> {
  using parents = typename ParentRefs<
      typename ParentReadsOf<ScopeOwn<S, Ancestors, Kind>>::keys,
      Ancestors>::type;
  using nodes =
      typename Concat<typename ScopeNodes<S, Ancestors>::type, parents>::type;
  using bases =
      typename Concat<typename ScopeNodes<S, Ancestors>::bases, parents>::type;
  using overrides = typename Flatten<S>::overrides;
  using instances = typename Flatten<S>::instances;
  using maySkip = typename Flatten<S>::maySkip;
  using policies = typename Concat<
      typename PoliciesOf<Ancestors>::type,
      typename Flatten<S>::policies>::type;
  using roots = List<>;
  static constexpr bool forTesting = true;
  static constexpr bool syncOnly = (Kind == di::detail::ScopeKind::Sync);
  static constexpr bool hasScopes = Flatten<S>::hasScopes;
  static constexpr bool hasSelects = Flatten<S>::hasSelects;
  using badEntry = typename Flatten<S>::badEntry;
  using badEntryModule = typename Flatten<S>::badEntryModule;
  using units = typename Flatten<S>::units;
  static constexpr bool hasUnits = Flatten<S>::hasUnits;
};

template <class K>
struct UnboundMockRefs;
template <class... K>
struct UnboundMockRefs<List<K...>> {
  using type = List<ParentRef<K, void>...>;
};

template <class M>
struct Flatten<testing::detail::UnboundMockModule<M>>
    : Flatten<testing::TestModuleOf<M>> {
  using Tested = Flatten<testing::TestModuleOf<M>>;
  using unbound = typename UnboundMockRefs<
      typename ParentReadsOf<testing::TestModuleOf<M>>::keys>::type;
  using nodes = typename Concat<typename Tested::nodes, unbound>::type;
  using bases = typename Concat<typename Tested::bases, unbound>::type;
};

} // namespace facebook::di::detail

namespace facebook::di::testing {
namespace detail {

using di::detail::List;

template <class O>
struct Option {
  static constexpr bool valid = false;
  using real = List<>;
  using defaults = List<>;
  using autoMocks = List<>;
  static constexpr bool hasAutoMocks = false;
  using parents = List<>;
  static constexpr bool mockUnbound = false;
};
template <class... Ks>
struct Option<Real<Ks...>> : Option<void> {
  static constexpr bool valid = true;
  using real = List<Ks...>;
};
template <auto... Fns>
struct Option<Defaults<Fns...>> : Option<void> {
  static constexpr bool valid = true;
  using defaults = List<std::integral_constant<decltype(Fns), Fns>...>;
};
template <class... Ks>
struct Option<AutoMocks<Ks...>> : Option<void> {
  static constexpr bool valid = true;
  using autoMocks = List<Ks...>;
  static constexpr bool hasAutoMocks = true;
};

template <class P>
struct Option<Parent<P>> : Option<void> {
  static constexpr bool valid = true;
  using parents = List<P>;
};
template <>
struct Option<MockUnbound> : Option<void> {
  static constexpr bool valid = true;
  static constexpr bool mockUnbound = true;
};

template <class O>
consteval di::detail::Message badOptionMessage() {
  di::detail::Message m;
  m << "di: ";
  m.quoted(di::detail::displayName<O>())
      << " is not a `di::testing::TestBase` option\n";
  m << "  fix:  use `di::testing::Real<...>`, `di::testing::Defaults<...>`, "
       "`di::testing::AutoMocks<...>`, `di::testing::Parent<...>` or "
       "`di::testing::MockUnbound`\n";
  return m;
}

template <class... Options>
consteval bool checkOptions() {
  constexpr std::size_t bad =
      di::detail::firstTrue<std::bool_constant<!Option<Options>::valid>...>();
  if constexpr (bad < sizeof...(Options)) {
    using O = __type_pack_element<bad, Options...>;
    FOLLY_PUSH_WARNING
    FOLLY_CLANG_DISABLE_WARNING("-Wc++26-extensions")
    static_assert(false, badOptionMessage<O>().view());
    FOLLY_POP_WARNING
  }
  return true;
}

// Where S is declared in P: the chain of modules enclosing it, outermost first.
struct NoScopeFound {
  static constexpr bool found = false;
  static constexpr std::size_t count = 0;
};
template <class Ancestors, di::detail::ScopeKind Kind>
struct ScopeFound {
  static constexpr bool found = true;
  static constexpr std::size_t count = 1;
  using ancestors = Ancestors;
  static constexpr di::detail::ScopeKind kind = Kind;
};
template <class S, class Nodes>
struct FindScopeIn;
template <class S, class Node>
struct ScopeAt {
  using type = NoScopeFound;
};
template <class S, di::detail::ScopeKind Kind, class Ancestors>
struct ScopeAt<S, di::detail::ScopeEntry<S, Kind, Ancestors>> {
  using type = ScopeFound<Ancestors, Kind>;
};
template <class Found, std::size_t Count>
struct CountedScope : Found {
  static constexpr std::size_t count = Count;
};
template <class S, class Inner, di::detail::ScopeKind Kind, class Ancestors>
struct ScopeAt<S, di::detail::ScopeEntry<Inner, Kind, Ancestors>> {
  using in =
      FindScopeIn<S, typename di::detail::ScopeNodes<Inner, Ancestors>::type>;
  using type = CountedScope<typename in::type, in::count>;
};
template <class S, class... Node>
struct FindScopeIn<S, List<Node...>> {
  static constexpr std::size_t at = di::detail::firstTrue<
      std::bool_constant<ScopeAt<S, Node>::type::found>...>();
  // Declarations of S, nested ones included; more than one is ambiguous.
  static constexpr std::size_t count =
      (std::size_t{0} + ... + ScopeAt<S, Node>::type::count);
  using type =
      __type_pack_element<at, typename ScopeAt<S, Node>::type..., NoScopeFound>;
};
template <class S, class P>
using FindScopeInModule =
    FindScopeIn<S, typename di::detail::Flatten<P>::nodes>;
template <class S, class P>
using FindScope = typename FindScopeInModule<S, P>::type;

template <class S>
consteval void appendParentFix(di::detail::Message& m, std::string_view only) {
  m << "  fix:  name " << only << "the module whose `di::Scope<"
    << di::detail::typeName<S>() << ">` declares the scope\n";
}

template <class S, class P>
consteval di::detail::Message parentNotAModuleMessage() {
  di::detail::Message m;
  m << "di: `di::testing::Parent<" << di::detail::displayName<P>()
    << ">` names ";
  m.quoted(di::detail::displayName<P>()) << ", which is not a module\n";
  detail::appendParentFix<S>(m, "");
  return m;
}

template <class S, class P>
consteval di::detail::Message parentLacksScopeMessage() {
  di::detail::Message m;
  m << "di: ";
  m.quoted(di::detail::typeName<P>())
      << " declares no `di::Scope<" << di::detail::typeName<S>()
      << ">` or `di::AsyncScope<" << di::detail::typeName<S>()
      << ">`, directly or in a nested scope\n";
  detail::appendParentFix<S>(m, "");
  return m;
}

template <class S, class P>
consteval di::detail::Message parentAmbiguousMessage() {
  di::detail::Message m;
  m << "di: ";
  m.quoted(di::detail::typeName<P>()) << " declares ";
  m.quoted(di::detail::typeName<S>())
      << " more than once, so `di::testing::Parent<"
      << di::detail::displayName<P>() << ">` is ambiguous\n";
  detail::appendParentFix<S>(m, "");
  return m;
}

template <class S>
consteval di::detail::Message twoParentsMessage() {
  di::detail::Message m;
  m << "di: a `di::testing::TestBase` takes at most one "
       "`di::testing::Parent<...>`\n";
  detail::appendParentFix<S>(m, "only ");
  return m;
}

template <class S, class... P>
consteval bool checkParents(List<P...>) {
  FOLLY_PUSH_WARNING
  FOLLY_CLANG_DISABLE_WARNING("-Wc++26-extensions")
  if constexpr (sizeof...(P) > 1) {
    static_assert(false, twoParentsMessage<S>().view());
  } else if constexpr (sizeof...(P) == 1) {
    using Pm = __type_pack_element<0, P...>;
    if constexpr (!di::detail::IsModule<Pm>) {
      static_assert(false, parentNotAModuleMessage<S, Pm>().view());
    } else if constexpr (!FindScope<S, Pm>::found) {
      static_assert(false, parentLacksScopeMessage<S, Pm>().view());
    } else if constexpr (FindScopeInModule<S, Pm>::count > 1) {
      static_assert(false, parentAmbiguousMessage<S, Pm>().view());
    }
  }
  FOLLY_POP_WARNING
  return true;
}

template <class M, class Parents, bool MockUnbound>
struct TestModuleFor {
  using type = TestModuleOf<M>;
};
template <class M>
struct TestModuleFor<M, List<>, true> {
  using type = UnboundMockModule<M>;
};
// A scope test base already mocks every key its scope reads from outside.
template <class S, class P, bool MockUnbound>
  requires di::detail::IsModule<P> && (FindScopeInModule<S, P>::count == 1)
struct TestModuleFor<S, List<P>, MockUnbound> {
  using found = FindScope<S, P>;
  using type = ScopeTestModule<S, typename found::ancestors, found::kind>;
};

template <class M, class K>
consteval di::detail::Message realUnboundMessage() {
  di::detail::Message m;
  m << "di: ";
  m.quoted(di::detail::displayName<K>())
      << " in `di::testing::Real` is not bound in ";
  m.quoted(di::detail::typeName<M>()) << "\n";
  m << "  fix:  bind it, or remove it from `di::testing::Real<...>`\n";
  return m;
}

template <class M, class TM, class... Ks>
consteval bool checkReal(List<Ks...>) {
  constexpr std::size_t bad = di::detail::firstTrue<std::bool_constant<
      di::detail::findKey<di::detail::Keys<TM>::N, Ks>(
          di::detail::Keys<TM>::table.e) == di::detail::kNone>...>();
  if constexpr (bad < sizeof...(Ks)) {
    FOLLY_PUSH_WARNING
    FOLLY_CLANG_DISABLE_WARNING("-Wc++26-extensions")
    static_assert(
        false, realUnboundMessage<M, __type_pack_element<bad, Ks...>>().view());
    FOLLY_POP_WARNING
  }
  return true;
}

// Node indices of keys sharing one object, the key itself included.
template <std::size_t C>
struct KeyNodes {
  std::uint32_t node[C + 1];
  std::size_t count = C;

  constexpr bool contains(std::uint32_t n) const {
    for (std::size_t i = 0; i < C; ++i) {
      if (node[i] == n) {
        return true;
      }
    }
    return false;
  }
};

template <class M, class K>
consteval std::uint32_t keyNode() {
  return di::detail::findKey<di::detail::Keys<M>::N, K>(
      di::detail::Keys<M>::table.e);
}

template <class M, std::uint32_t Node>
consteval std::size_t siblingCount() {
  const auto& owner = di::detail::IdentitiesFor<M>::table.owner;
  const auto& unresolved = di::detail::IdentitiesFor<M>::table.unresolved;
  constexpr std::size_t N =
      di::detail::size(typename di::detail::IdentitiesFor<M>::nodes{});
  std::size_t count = 0;
  for (std::size_t n = 0; n < N; ++n) {
    count += !unresolved[n] && owner[n] == owner[Node];
  }
  return count;
}

template <class M, std::uint32_t Node>
consteval auto siblings() {
  const auto& owner = di::detail::IdentitiesFor<M>::table.owner;
  const auto& unresolved = di::detail::IdentitiesFor<M>::table.unresolved;
  constexpr std::size_t N =
      di::detail::size(typename di::detail::IdentitiesFor<M>::nodes{});
  KeyNodes<siblingCount<M, Node>()> s{};
  std::size_t i = 0;
  for (std::size_t n = 0; n < N; ++n) {
    if (!unresolved[n] && owner[n] == owner[Node]) {
      s.node[i++] = static_cast<std::uint32_t>(n);
    }
  }
  return s;
}

} // namespace detail

template <class M, class... Options>
struct TestBase {
  static_assert(detail::checkOptions<Options...>());
  using parents = typename di::detail::Concat<
      di::detail::List<>,
      typename detail::Option<Options>::parents...>::type;
  static_assert(detail::checkParents<M>(parents{}));
  static constexpr bool mockUnbound =
      (false || ... || detail::Option<Options>::mockUnbound);
  using module = typename detail::TestModuleFor<M, parents, mockUnbound>::type;
  // The module under test, as the user wrote it.
  using tested = M;
  using real = typename di::detail::Concat<
      di::detail::List<>,
      typename detail::Option<Options>::real...>::type;
  static_assert(detail::checkReal<M, module>(real{}));
  using defaults = typename di::detail::Concat<
      di::detail::List<>,
      typename detail::Option<Options>::defaults...>::type;
  using autoMocks = typename di::detail::Concat<
      di::detail::List<>,
      typename detail::Option<Options>::autoMocks...>::type;
  static constexpr bool hasAutoMocks =
      (false || ... || detail::Option<Options>::hasAutoMocks);
};

// The node serving K in Base's test module.
template <class Base, class K>
inline constexpr std::uint32_t keyNode_v =
    detail::keyNode<typename Base::module, K>();

template <class Base, class K>
inline constexpr bool realInBase_v =
    di::detail::Contains<K, typename Base::real>::value;

// The keys whose node shares K's object (merged bindings, di::Alias,
// di::Project), K included.
template <class Base, class K>
inline constexpr auto siblingsOf_v =
    detail::siblings<typename Base::module, keyNode_v<Base, K>>();

} // namespace facebook::di::testing
