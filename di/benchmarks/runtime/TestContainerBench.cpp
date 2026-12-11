/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

// Per-test cost of a TestContainer: construct, resolve one real root over one
// auto-mock, tear down. Report-only: Phase 4 checks that it grows linearly
// with the base's size.

#include <memory>
#include <optional>
#include <utility>

#include <di/testing/TestContainerImpl.h>
#include <folly/Benchmark.h>
#include <folly/init/Init.h>
#include <folly/portability/GMock.h>

namespace di = facebook::di;

namespace di_bench {

template <int K>
struct I {
  virtual ~I() = default;
  virtual int f() = 0;
};
template <int K>
struct C final : I<K> {
  int f() override {
    return K;
  }
};
template <int K>
struct MockI : I<K> {
  MOCK_METHOD(int, f, (), (override));
};
struct IRoot {
  virtual ~IRoot() = default;
  virtual int value() = 0;
};
struct Root final : IRoot {
  explicit Root(I<0>& leaf) : leaf_(leaf) {}
  int value() override {
    return leaf_.f();
  }
  I<0>& leaf_;
};

template <class Seq>
struct LeafModule;
template <int... K>
struct LeafModule<std::integer_sequence<int, K...>>
    : di::Module<di::Bind<I<K>, C<K>, di::Ctor<>>...> {};
template <int N>
struct BenchModule : di::Module<
                         LeafModule<std::make_integer_sequence<int, N>>,
                         di::Bind<IRoot, Root, di::Ctor<I<0>&>>> {};
template <int N>
struct BenchBase
    : di::testing::TestBase<BenchModule<N>, di::testing::Real<IRoot>> {};

} // namespace di_bench

template <int K>
struct facebook::di::testing::MockFor<di_bench::I<K>> {
  using type = di_bench::MockI<K>;
};

template class facebook::di::testing::TestContainer<di_bench::BenchBase<100>>;
template class facebook::di::testing::TestContainer<di_bench::BenchBase<400>>;

namespace {

template <int N>
void createResolveDestroy(
    unsigned iterations,
    std::optional<std::chrono::milliseconds> hangThreshold) {
  for (unsigned i = 0; i < iterations; ++i) {
    di::testing::TestContainer<di_bench::BenchBase<N>> c{
        {.hangThreshold = hangThreshold}};
    folly::doNotOptimizeAway(c.template get<di_bench::IRoot>().value());
  }
}

} // namespace

BENCHMARK(Keys100, iterations) {
  createResolveDestroy<100>(iterations, std::nullopt);
}
BENCHMARK_RELATIVE(Keys400, iterations) {
  createResolveDestroy<400>(iterations, std::nullopt);
}
BENCHMARK(Keys100WithHangDetector, iterations) {
  createResolveDestroy<100>(iterations, std::chrono::seconds(10));
}

int main(int argc, char** argv) {
  const folly::Init init(&argc, &argv);
  folly::runBenchmarks();
  return 0;
}
