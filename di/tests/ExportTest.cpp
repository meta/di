/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <memory>
#include <string>

#include <di/Bind.h>
#include <di/Export.h>
#include <di/Graph.h>
#include <di/Module.h>
#include <folly/coro/Cleanup.h>
#include <folly/coro/Task.h>
#include <folly/portability/GTest.h>

namespace di = facebook::di;

namespace di_export_test {

struct Config {};
struct IStore {
  virtual ~IStore() = default;
};
struct IReadable {
  virtual ~IReadable() = default;
};
// Torn down asynchronously.
struct Store : IStore, IReadable {
  friend folly::coro::movable_task<void> tag_invoke(
      folly::coro::co_cleanup_fn,
      Store&&) {
    co_return;
  }
};
struct IClock {
  virtual ~IClock() = default;
};
struct Clock : IClock {};
inline folly::coro::movable_task<std::unique_ptr<Clock>> makeClock() {
  co_return std::make_unique<Clock>();
}
struct ICache {
  virtual ~ICache() = default;
};
template <class T>
struct Cache : ICache {
  explicit Cache(IReadable&) {}
};
struct App {
  App(di::Named<const Config&, "primary">, ICache&, IClock&) {}
};

struct ExportModule : di::Module<
                          di::Instance<di::Named<Config, "primary">>,
                          di::Bind<IStore, Store, di::Ctor<>>,
                          di::Alias<IReadable, IStore>,
                          di::Bind<IClock, Clock, di::CoFn<&makeClock>>,
                          di::Bind<ICache, Cache<int>, di::Ctor<IReadable&>>,
                          di::Bind<
                              App,
                              App,
                              di::Ctor<
                                  di::Named<const Config&, "primary">,
                                  ICache&,
                                  IClock&>>> {};

} // namespace di_export_test

namespace {

const di::GraphInfo& info() {
  return di::graphInfo<di_export_test::ExportModule>();
}

} // namespace

TEST(ExportTest, DotMatchesGolden) {
  EXPECT_EQ(di::toDot(info()), R"(digraph "di_export_test::ExportModule" {
  n1 [label="di_export_test::IStore\ndi_export_test::Store", shape=box];
  n2 [label="di_export_test::IReadable\nfacebook::di::Alias<di_export_test::IReadable, di_export_test::IStore>"];
  n3 [label="di_export_test::IClock\ndi_export_test::Clock", style=dashed];
  n4 [label="di_export_test::ICache\ndi_export_test::Cache<int>"];
  n5 [label="di_export_test::App\ndi_export_test::App"];
  n6 [label="di::Named<di_export_test::Config, \"primary\">\ndi::Named<di_export_test::Config, \"primary\">"];
  n2 -> n1;
  n4 -> n2;
  n5 -> n6;
  n5 -> n4;
  n5 -> n3;
}
)");
}

TEST(ExportTest, MermaidMatchesGolden) {
  EXPECT_EQ(di::toMermaid(info()), R"(graph BT
  n1["di_export_test::IStore<br/>di_export_test::Store"]
  n2["di_export_test::IReadable<br/>facebook::di::Alias#lt;di_export_test::IReadable, di_export_test::IStore#gt;"]
  n3["di_export_test::IClock<br/>di_export_test::Clock"]
  n4["di_export_test::ICache<br/>di_export_test::Cache#lt;int#gt;"]
  n5["di_export_test::App<br/>di_export_test::App"]
  n6["di::Named#lt;di_export_test::Config, #quot;primary#quot;#gt;<br/>di::Named#lt;di_export_test::Config, #quot;primary#quot;#gt;"]
  n2 --> n1
  n4 --> n2
  n5 --> n6
  n5 --> n4
  n5 --> n3
)");
}

namespace {

// Names that Mermaid would otherwise read as entities or HTML.
const di::GraphNode kMarkupNodes[] = {
    {di::NodeKind::Binding, "H<&f>", "F<int **>"},
    {di::NodeKind::Binding, "N<\"a#1;\\b\">", "~x\ny"},
};
const di::GraphEdge kMarkupEdges[] = {{1, 0}};
const std::uint32_t kMarkupOrder[] = {0, 1};
const di::GraphInfo kMarkup{"M", kMarkupNodes, kMarkupEdges, kMarkupOrder};

} // namespace

TEST(ExportTest, MermaidEscapesMarkup) {
  EXPECT_EQ(di::toMermaid(kMarkup), R"(graph BT
  n0["H#lt;#amp;f#gt;<br/>F#lt;int **#gt;"]
  n1["N#lt;#quot;a#35;1;\b#quot;#gt;<br/>~x#10;y"]
  n1 --> n0
)");
}

TEST(ExportTest, JsonMatchesGolden) {
  EXPECT_EQ(di::toJson(info()), R"({
  "edges": [
    [
      2,
      1
    ],
    [
      4,
      2
    ],
    [
      5,
      6
    ],
    [
      5,
      4
    ],
    [
      5,
      3
    ]
  ],
  "module": "di_export_test::ExportModule",
  "nodes": [
    {
      "asyncBuild": false,
      "asyncTeardown": true,
      "id": 1,
      "impl": "di_export_test::Store",
      "key": "di_export_test::IStore",
      "kind": "binding",
      "level": 0,
      "owner": 1,
      "placement": "strand"
    },
    {
      "asyncBuild": false,
      "asyncTeardown": false,
      "id": 2,
      "impl": "facebook::di::Alias<di_export_test::IReadable, di_export_test::IStore>",
      "key": "di_export_test::IReadable",
      "kind": "alias",
      "level": 1,
      "owner": 1,
      "placement": "strand"
    },
    {
      "asyncBuild": true,
      "asyncTeardown": false,
      "id": 3,
      "impl": "di_export_test::Clock",
      "key": "di_export_test::IClock",
      "kind": "binding",
      "level": 0,
      "owner": 3,
      "placement": "strand"
    },
    {
      "asyncBuild": false,
      "asyncTeardown": false,
      "id": 4,
      "impl": "di_export_test::Cache<int>",
      "key": "di_export_test::ICache",
      "kind": "binding",
      "level": 2,
      "owner": 4,
      "placement": "strand"
    },
    {
      "asyncBuild": false,
      "asyncTeardown": false,
      "id": 5,
      "impl": "di_export_test::App",
      "key": "di_export_test::App",
      "kind": "binding",
      "level": 3,
      "owner": 5,
      "placement": "strand"
    },
    {
      "asyncBuild": false,
      "asyncTeardown": false,
      "id": 6,
      "impl": "di::Named<di_export_test::Config, \"primary\">",
      "key": "di::Named<di_export_test::Config, \"primary\">",
      "kind": "instance",
      "level": 0,
      "owner": 6,
      "placement": "strand"
    }
  ],
  "order": [
    1,
    3,
    6,
    2,
    4,
    5
  ]
})");
}
