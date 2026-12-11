/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

// Cost of entering and leaving a sync scope of 20 di::Inline bindings over a
// container key. Report-only: a hand-built twin of trivial objects folds to
// nothing in an optimized build, so the time is reported per enter+leave.

#include <utility>

#include <di/ContainerImpl.h>
#include <di/Scope.h>
#include <folly/Benchmark.h>
#include <folly/init/Init.h>

namespace di = facebook::di;

namespace di_bench {

struct Config {
  int base = 1;
};
struct Seed {
  int id = 0;
};

// Link K reads the previous link (the seed and the container's config for
// the first), so the scope's plan is a 20-node chain.
template <int K>
struct Link {
  explicit Link(Link<K - 1>& prev) : value(prev.value + 1) {}
  int value;
};
template <>
struct Link<0> {
  Link(Seed& seed, const Config& config) : value(seed.id + config.base) {}
  int value;
};

template <int K>
struct LinkBind
    : di::Module<
          di::Bind<Link<K>, Link<K>, di::Ctor<Link<K - 1>&>, di::Inline>> {};
template <>
struct LinkBind<0> : di::Module<di::Bind<
                         Link<0>,
                         Link<0>,
                         di::Ctor<Seed&, const Config&>,
                         di::Inline>> {};

constexpr int kLinks = 20;

template <class Seq>
struct ChainScope;
template <int... K>
struct ChainScope<std::integer_sequence<int, K...>>
    : di::Module<LinkBind<K>..., di::Instance<Seed>> {};
using BenchScope = ChainScope<std::make_integer_sequence<int, kLinks>>;
using BenchFactory = di::ScopeFactory<BenchScope(Seed)>;

struct BenchModule
    : di::Module<di::Instance<Config>, di::Scope<BenchScope>, di::SyncOnly> {};

} // namespace di_bench

template class facebook::di::Container<di_bench::BenchModule>;

using di_bench::kLinks;
using di_bench::Link;

BENCHMARK(EnterLeave20InlineBindings, iterations) {
  di::Container<di_bench::BenchModule> c{di::provide(di_bench::Config{})};
  c.build();
  const auto& factory = c.get<di_bench::BenchFactory>();
  for (unsigned i = 0; i < iterations; ++i) {
    auto scope = factory.enter(di_bench::Seed{static_cast<int>(i)});
    folly::doNotOptimizeAway(scope.get<Link<kLinks - 1>>().value);
  }
}

int main(int argc, char** argv) {
  const folly::Init init(&argc, &argv);
  folly::runBenchmarks();
  return 0;
}
