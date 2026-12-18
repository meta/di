/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <cstdint>
#include <initializer_list>
#include <memory>
#include <type_traits>
#include <utility>

#include <di/Bind.h>
#include <di/Module.h>
#include <di/detail/Analyze.h>
#include <folly/coro/Cleanup.h>
#include <folly/coro/Task.h>
#include <folly/portability/GTest.h>

namespace di = facebook::di;
using di::detail::ErrorKind;
using di::detail::PlanFor;

namespace {

template <int K>
struct I {
  virtual ~I() = default;
};
template <int K>
struct Leaf : I<K> {};
// Depends on I<D>.
template <int K, int D>
struct Dep : I<K> {
  explicit Dep(I<D>&) {}
};
// Depends on I<D1> and I<D2>.
template <int K, int D1, int D2>
struct Dep2 : I<K> {
  Dep2(I<D1>&, I<D2>&) {}
};

template <int K>
using LeafBind = di::Bind<I<K>, Leaf<K>, di::Ctor<>>;
template <int K, int D>
using DepBind = di::Bind<I<K>, Dep<K, D>, di::Ctor<I<D>&>>;

// Diamond: 0 <- {1, 2} <- 3.
struct Diamond : di::Module<
                     LeafBind<0>,
                     DepBind<1, 0>,
                     DepBind<2, 0>,
                     di::Bind<I<3>, Dep2<3, 1, 2>, di::Ctor<I<1>&, I<2>&>>> {};

template <int K>
struct CleanupLeaf : I<K> {
  friend folly::coro::movable_task<void> tag_invoke(
      folly::coro::co_cleanup_fn,
      CleanupLeaf&&) {
    co_return;
  }
};
folly::coro::movable_task<std::unique_ptr<Dep<1, 0>>> makeDep1(I<0>& zero) {
  co_return std::make_unique<Dep<1, 0>>(zero);
}
// Diamond with an async teardown at 0 and an async build at 1.
struct MixedDiamond
    : di::Module<
          di::Bind<I<0>, CleanupLeaf<0>, di::Ctor<>>,
          di::Bind<I<1>, Dep<1, 0>, di::CoFn<&makeDep1>>,
          DepBind<2, 0>,
          di::Bind<I<3>, Dep2<3, 1, 2>, di::Ctor<I<1>&, I<2>&>>> {};

struct Unbound : di::Module<DepBind<1, 0>> {};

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

struct WithRoots : di::Module<LeafBind<0>, LeafBind<1>, di::Roots<I<0>>> {};

template <int K>
using ChainBind = std::conditional_t<K == 0, LeafBind<0>, DepBind<K, K - 1>>;
template <class Seq>
struct ChainOf;
template <int... K>
struct ChainOf<std::integer_sequence<int, K...>> {
  using type = di::Module<ChainBind<K>...>;
};
struct Chain10k : ChainOf<std::make_integer_sequence<int, 10000>>::type {};

template <int K>
struct Dep4 : I<K> {
  Dep4(I<K - 1>&, I<K - 2>&, I<K - 3>&, I<K - 4>&) {}
};
template <int K>
using Fanin4Bind = std::conditional_t<
    (K < 4),
    LeafBind<K>,
    di::Bind<
        I<K>,
        Dep4<K>,
        di::Ctor<I<K - 1>&, I<K - 2>&, I<K - 3>&, I<K - 4>&>>>;
template <class Seq>
struct Fanin4Of;
template <int... K>
struct Fanin4Of<std::integer_sequence<int, K...>> {
  using type = di::Module<Fanin4Bind<K>...>;
};
// The whole-graph evaluation must stay within the default -fconstexpr-steps
// at the Phase 0 prototype's measured ceiling (~16k fan-in-4 bindings).
struct Fanin4x14k : Fanin4Of<std::make_integer_sequence<int, 14000>>::type {};

template <class Plan>
constexpr bool isTopological(const Plan& p, std::size_t n) {
  std::uint32_t pos[10001]{};
  for (std::size_t i = 0; i < n; ++i) {
    pos[p.order[i]] = static_cast<std::uint32_t>(i);
  }
  for (std::size_t node = 0; node < n; ++node) {
    for (auto e = p.depBegin[node]; e < p.depBegin[node + 1]; ++e) {
      if (pos[p.deps[e]] >= pos[node]) {
        return false;
      }
    }
  }
  return true;
}

template <class Plan>
constexpr bool hasEdge(const Plan& p, std::uint32_t from, std::uint32_t to) {
  for (auto e = p.depBegin[from]; e < p.depBegin[from + 1]; ++e) {
    if (p.deps[e] == to) {
      return true;
    }
  }
  return false;
}

template <class Schedule>
constexpr bool consumersAre(
    const Schedule& s,
    std::uint32_t node,
    std::initializer_list<std::uint32_t> expected) {
  const auto begin = s.consumerBegin[node];
  if (s.consumerBegin[node + 1] - begin != expected.size()) {
    return false;
  }
  for (const std::uint32_t c : expected) {
    bool found = false;
    for (auto e = begin; e < s.consumerBegin[node + 1]; ++e) {
      found = found || s.consumers[e] == c;
    }
    if (!found) {
      return false;
    }
  }
  return true;
}

template <class Plan>
constexpr bool isClosedCycle(const Plan& p) {
  for (std::uint32_t i = 0; i < p.cycleLen; ++i) {
    if (!hasEdge(p, p.cycle[i], p.cycle[(i + 1) % p.cycleLen])) {
      return false;
    }
  }
  return p.cycleLen > 0;
}

} // namespace

static_assert(PlanFor<Chain10k>::value.firstError == ErrorKind::None);
static_assert(PlanFor<Fanin4x14k>::value.firstError == ErrorKind::None);
static_assert(isTopological(PlanFor<Chain10k>::value, 10000));
static_assert(!PlanFor<Fanin4x14k>::schedule.anyAsync);
static_assert(PlanFor<Fanin4x14k>::schedule.height[13999] == 13996);

namespace mixed {
constexpr auto& s = PlanFor<MixedDiamond>::schedule;
static_assert(s.dependents[0] == 2);
static_assert(s.dependents[1] == 1 && s.dependents[2] == 1);
static_assert(s.dependents[3] == 0);
static_assert(consumersAre(s, 0, {1, 2}));
static_assert(consumersAre(s, 1, {3}));
static_assert(consumersAre(s, 2, {3}));
static_assert(consumersAre(s, 3, {}));
static_assert(s.height[0] == 0 && s.height[1] == 1 && s.height[3] == 2);
static_assert(s.depth[3] == 0 && s.depth[0] == 2);
static_assert(s.asyncTeardown[0] && !s.asyncBuild[0]);
static_assert(s.asyncBuild[1] && !s.asyncTeardown[1]);
static_assert(!s.asyncBuild[2] && !s.asyncTeardown[2]);
static_assert(s.anyAsync);
static_assert(!PlanFor<Diamond>::schedule.anyAsync);
} // namespace mixed

TEST(AnalyzeTest, TopologicalOrder) {
  constexpr auto& p = PlanFor<Diamond>::value;
  EXPECT_EQ(p.firstError, ErrorKind::None);
  EXPECT_TRUE(isTopological(p, 4));
}

TEST(AnalyzeTest, UnboundRecorded) {
  constexpr auto& p = PlanFor<Unbound>::value;
  EXPECT_EQ(p.firstError, ErrorKind::Unbound);
  EXPECT_EQ(p.errorNode, 0u);
  EXPECT_EQ(p.errorRequest, 0u);
}

TEST(AnalyzeTest, CycleOfThree) {
  constexpr auto& p = PlanFor<Cycle3>::value;
  EXPECT_EQ(p.firstError, ErrorKind::Cycle);
  EXPECT_EQ(p.cycleLen, 3u);
  EXPECT_TRUE(isClosedCycle(p));
}

TEST(AnalyzeTest, LongCyclePathElided) {
  constexpr auto& p = PlanFor<Cycle7>::value;
  EXPECT_EQ(p.firstError, ErrorKind::Cycle);
  EXPECT_EQ(p.cycleLen, 7u);
  EXPECT_TRUE(isClosedCycle(p));
}

TEST(AnalyzeTest, DuplicateKey) {
  EXPECT_EQ(PlanFor<Duplicate>::value.firstError, ErrorKind::Duplicate);
}

TEST(AnalyzeTest, RootsReachability) {
  EXPECT_EQ(PlanFor<WithRoots>::firstError, ErrorKind::None);
  constexpr auto& x = PlanFor<WithRoots>::exposure;
  EXPECT_TRUE(x.reachable[0]);
  EXPECT_FALSE(x.reachable[1]);
}

// A lookup that lands on another key with the same hash is not a hit.
static_assert([] {
  constexpr std::uint64_t h = di::detail::fnv1a("Probe");
  const di::detail::KeyEntry table[] = {{h, 0, "Other"}, {}};
  return di::detail::find<1>(table, h, "Probe") == di::detail::kNone &&
      di::detail::find<1>(table, h, "Other") == 0;
}());
