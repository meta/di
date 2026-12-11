/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

// Cost of build() plus teardown of a 100-node sync container, next to the
// same graph hand-wired with std::make_shared and to co_build() plus
// co_cleanup of the graph without di::SyncOnly; and of get<T>() on a built
// container, reported alone because a held pointer's dereference folds away
// in an optimized build. Nodes 0 and 1 are leaves; node K >= 2 needs nodes K-1
// and K/2, which are the same node for K = 2, so every node from 3 up has two.

#include <memory>
#include <tuple>
#include <utility>

#include <di/ContainerImpl.h>
#include <folly/Benchmark.h>
#include <folly/coro/BlockingWait.h>
#include <folly/coro/Cleanup.h>
#include <folly/init/Init.h>

namespace di = facebook::di;

namespace di_build_bench {

template <int K>
struct Node {
  Node(Node<K - 1>& a, Node<K / 2>& b) : value(a.value + b.value) {}
  int value;
};
template <>
struct Node<0> {
  Node() : value(1) {}
  int value;
};
template <>
struct Node<1> {
  Node() : value(1) {}
  int value;
};

template <int K>
struct NodeBind {
  using type = di::Bind<Node<K>, Node<K>, di::Ctor<Node<K - 1>&, Node<K / 2>&>>;
};
template <>
struct NodeBind<0> {
  using type = di::Bind<Node<0>, Node<0>, di::Ctor<>>;
};
template <>
struct NodeBind<1> {
  using type = di::Bind<Node<1>, Node<1>, di::Ctor<>>;
};

constexpr int kNodes = 100;
constexpr int kLast = kNodes - 1;

template <class Seq>
struct Graph;
template <int... K>
struct Graph<std::integer_sequence<int, K...>>
    : di::Module<typename NodeBind<K>::type..., di::SyncOnly> {};
struct App : Graph<std::make_integer_sequence<int, kNodes>> {};

// The same graph without di::SyncOnly, for co_build() and co_cleanup.
template <class Seq>
struct AsyncGraph;
template <int... K>
struct AsyncGraph<std::integer_sequence<int, K...>>
    : di::Module<typename NodeBind<K>::type...> {};
struct AsyncApp : AsyncGraph<std::make_integer_sequence<int, kNodes>> {};
// Its first ten nodes, to separate the per-container cost from the per-node.
constexpr int kSmallNodes = 10;
struct SmallAsyncApp
    : AsyncGraph<std::make_integer_sequence<int, kSmallNodes>> {};

// The same objects, built in the same order, by hand.
template <int... K>
int handWired(std::integer_sequence<int, K...>) {
  std::tuple<std::shared_ptr<Node<K>>...> nodes;
  std::get<0>(nodes) = std::make_shared<Node<0>>();
  std::get<1>(nodes) = std::make_shared<Node<1>>();
  auto make = [&]<int J>(std::integral_constant<int, J>) {
    if constexpr (J > 1) {
      std::get<J>(nodes) = std::make_shared<Node<J>>(
          *std::get<J - 1>(nodes), *std::get<J / 2>(nodes));
    }
  };
  (make(std::integral_constant<int, K>{}), ...);
  return std::get<kLast>(nodes)->value;
}

} // namespace di_build_bench

template class facebook::di::Container<di_build_bench::App>;
template class facebook::di::Container<di_build_bench::AsyncApp>;
template class facebook::di::Container<di_build_bench::SmallAsyncApp>;

using di_build_bench::kLast;
using di_build_bench::kNodes;
using di_build_bench::Node;

BENCHMARK(HandWired100Nodes, iterations) {
  for (unsigned i = 0; i < iterations; ++i) {
    folly::doNotOptimizeAway(
        di_build_bench::handWired(std::make_integer_sequence<int, kNodes>{}));
  }
}

BENCHMARK_RELATIVE(ContainerBuildAndTeardown100Nodes, iterations) {
  for (unsigned i = 0; i < iterations; ++i) {
    di::Container<di_build_bench::App> c;
    c.build();
    folly::doNotOptimizeAway(c.get<Node<kLast>>().value);
  }
}

BENCHMARK_RELATIVE(ContainerCoBuildAndTeardown100Nodes, iterations) {
  for (unsigned i = 0; i < iterations; ++i) {
    di::Container<di_build_bench::AsyncApp> c;
    folly::coro::blockingWait(c.co_build());
    folly::doNotOptimizeAway(c.get<Node<kLast>>().value);
    folly::coro::blockingWait(folly::coro::co_cleanup(std::move(c)));
  }
}

BENCHMARK_RELATIVE(ContainerCoBuildAndTeardown10Nodes, iterations) {
  for (unsigned i = 0; i < iterations; ++i) {
    di::Container<di_build_bench::SmallAsyncApp> c;
    folly::coro::blockingWait(c.co_build());
    folly::doNotOptimizeAway(
        c.get<Node<di_build_bench::kSmallNodes - 1>>().value);
    folly::coro::blockingWait(folly::coro::co_cleanup(std::move(c)));
  }
}

BENCHMARK_DRAW_LINE();

BENCHMARK(GetFromBuiltContainer, iterations) {
  folly::BenchmarkSuspender setup;
  di::Container<di_build_bench::App> c;
  c.build();
  setup.dismiss();
  for (unsigned i = 0; i < iterations; ++i) {
    folly::doNotOptimizeAway(c.get<Node<kLast>>().value);
  }
}

int main(int argc, char** argv) {
  folly::Init init(&argc, &argv);
  folly::runBenchmarks();
  return 0;
}
