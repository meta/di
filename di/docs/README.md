# facebook::di

**Your service's object graph, checked by the compiler, started concurrently,
torn down safely.** `facebook::di` builds the objects a service is made of in
the right order, starts independent asynchronous pieces at the same time, and
tears everything down in reverse dependency order. A wiring mistake that a
service locator reports at 3am, from one host, is a compile error here.

It needs clang >= 21 with `-std=gnu++20`, and folly. Nothing else: no code
generator, no registration, no globals.

## Dependency injection in two minutes

Most C++ services wire themselves up with globals: a class reaches for a
process-wide singleton when it needs something.

<!-- example: Pitch.h#globals -->
```cpp
struct Store {
  std::string get(std::string_view) const {
    return "hello";
  }
};

// Built on first touch, destroyed in static destruction order.
inline Store& globalStore() {
  static Store store;
  return store;
}

class GlobalHandler {
 public:
  // Nothing in the constructor says this needs a store.
  std::string handle() const {
    return globalStore().get("greeting");
  }
};
```

With dependency injection, a class asks for what it needs in its constructor
instead, and one place, the *composition root*, decides what gets built and
with what:

<!-- example: Pitch.h#injected -->
```cpp
struct IStore {
  virtual ~IStore() = default;
  virtual std::string get(std::string_view key) const = 0;
};

struct HandlerDeps {
  IStore& store;
};

class Handler {
 public:
  using Deps = HandlerDeps;
  explicit Handler(HandlerDeps deps) : store_(deps.store) {}
  std::string handle() const {
    return store_.get("greeting");
  }

 private:
  IStore& store_;
};

struct MemoryStore : IStore {
  std::string get(std::string_view) const override {
    return "hello";
  }
};

struct Injected : di::Module<
                      di::Bind<IStore, MemoryStore, di::Ctor<>>,
                      di::Bind<Handler, Handler>,
                      di::SyncOnly> {};
```

From that module the library derives the dependency graph, checks it, and
computes the order to build it in:

<!-- graph: pitch.Injected -->
```mermaid
graph BT
  n0["pitch::IStore<br/>pitch::MemoryStore"]
  n1["pitch::Handler<br/>pitch::Handler"]
  n1 --> n0
```

The handler now says what it needs, a test can hand it a fake store, and the
store's lifetime is the container's. The guides start with
[wiring up a first service](guide/01-first-service.md).

## Why not singletons

A singleton is an object with an undefined lifetime that every user is forced
to share.

| With singletons | With `facebook::di` |
|---|---|
| Built on first touch, destroyed in static destruction order: shutdown crashes and hangs nobody can attribute | Built before you serve, torn down in reverse dependency order, every step attributable to a node |
| Dependencies are hidden: nothing in a constructor says a class needs the database | Every dependency is a constructor parameter or a `Deps` field, and the graph is printable |
| Tests share one instance: no parallel in-process tests, order-dependent flakes | Every test builds its own container; nothing is global |
| One per process: no per-request, per-account or per-test instance | A container per scope: process, request, account, test, anything with an owner and an end |
| Startup order is maintained by hand in `init()` functions and shutdown managers | The order is computed from the graph, at compile time |

## How this prevents outages

One production outage shows the shape of bug a service locator cannot catch. A
cleanup change made a media provider always use an API client that needed its
own service-locator registration. Every media service registered it; a
messaging binary linked the same provider but never registered the client.
Nothing failed to build, and the unit tests injected a mock client, so they
passed. In production every upload from that binary threw
`Cannot find implementation for interface ...`, and the outage took hours to
detect and fix.

Here is the same wiring with `facebook::di`. The provider asks for the client in
its constructor, and the media binary's module binds it:

<!-- example: Pitch.h#outage_wiring -->
```cpp
// The provider now needs a client binding wherever it is linked.
struct MediaUploaderDeps {
  IBlobClient& client;
};
class MediaUploader {
 public:
  using Deps = MediaUploaderDeps;
  explicit MediaUploader(MediaUploaderDeps deps) : client_(deps.client) {}
  bool upload(std::string_view blob) {
    return client_.upload(blob);
  }

 private:
  IBlobClient& client_;
};

// Shared by every binary that uploads media.
struct MediaModule : di::Module<di::Bind<MediaUploader, MediaUploader>> {};

// The media binary binds the client.
struct MediaBinary : di::Module<
                         MediaModule,
                         di::Bind<IBlobClient, BlobApiClient, di::Ctor<>>,
                         di::SyncOnly> {};
```

<!-- graph: pitch.MediaBinary -->
```mermaid
graph BT
  n0["pitch::MediaUploader<br/>pitch::MediaUploader"]
  n2["pitch::IBlobClient<br/>pitch::BlobApiClient"]
  n0 --> n2
```

The messaging binary includes the same `MediaModule` and forgets the client.
Its owner TU does not compile, and the error names the binary, the missing
key, the path that needs it and the fix:

<!-- golden: docs_outage_missing_client -->
```text
di: no binding for `di_diag_test::IBlobClient` (required by `di_diag_test::MediaUploader`)
  path: `di_diag_test::ChatBackup` -> `di_diag_test::MediaUploader` -> `di_diag_test::IBlobClient`
  fix:  add `di::Bind<di_diag_test::IBlobClient, Impl>` to a module of `di_diag_test::MessagingBinary`, or `di::Instance<di_diag_test::IBlobClient>`
```

```mermaid
flowchart LR
  ChatBackup --> MediaUploader --> IBlobClient["IBlobClient<br/>(no binding in MessagingBinary)"]
  style IBlobClient stroke-dasharray: 5 5
```

The bug never reaches a host. The same check rejects the other classic DI
failures before they ship: a class with two possible recipes, a long-lived
object holding a per-request one, and a cycle (see [every error](reference/Errors.md)).

It also closes the two silent failures the boost.di migration measured:

- **Trailing fields left null.** boost.di value-initializes every field of a
  `Deps` aggregate past the tenth without a diagnostic. Here every field is
  injected, whatever the count (`ContainerTest.Deps57FieldsReceiveBoundObjects`
  wires 57), and a struct that cannot be brace-initialized from exactly its
  fields is a compile error.
- **A silent second instance.** boost.di default-constructs any concrete class
  nobody bound, so a consumer can get its own empty copy of what should be one
  shared object. Here a class with no recipe is a compile error that names the
  fix:

<!-- golden: unconstructible -->
```text
di: no recipe for `di_diag_test::Plain`: it is not an aggregate and declares no `using Deps`
  fix:  use `di::Bind<di_diag_test::I<1>, di_diag_test::Plain, di::Ctor<>>`
```

## Startup order, computed by the compiler

Every DI container has to solve one problem: build each object after its
dependencies, tear each one down before them, and know which ones can run at
the same time. That is a topological ordering of the dependency graph.

### How runtime containers do it

A runtime container (or a service locator) registers factories
at static initialization, then resolves keys on demand: look the key up, find
its dependencies, recurse, construct, cache, all under a lock, on the first
request that needs it.

```mermaid
sequenceDiagram
  participant Request
  participant Locator
  Request->>Locator: get#lt;Handler#gt;()
  Locator->>Locator: map lookup Handler, lock
  Locator->>Locator: get#lt;Store#gt;(): lookup, miss, construct
  Locator->>Locator: get#lt;Clock#gt;(): lookup, miss, construct
  Locator->>Locator: construct Handler, cache it
  Locator-->>Request: Handler (or "Cannot find implementation")
```

So the order is discovered lazily, cycles and missing bindings are found by
whichever request reaches them first, the first request pays for startup, and
the teardown order is whatever static destruction does.

### How facebook::di does it

The module's owner TU runs the whole analysis as constant evaluation, in plain
loops over arrays:

```mermaid
flowchart TD
  M["Modules<br/>(types)"] --> K["Key table<br/>every key hashed, sorted;<br/>duplicate = compile error"]
  K --> E["Edges<br/>each dependency found by binary search;<br/>missing key = compile error with its path"]
  E --> T["Kahn's algorithm<br/>topological order;<br/>leftover nodes = cycle, compile error"]
  T --> S["Schedule<br/>dependent counts, consumer lists,<br/>heights, reachable set"]
  T --> D["Teardown<br/>reverse edges and counts"]
  S --> R["constexpr arrays in the binary's<br/>read-only data"]
  D --> R
```

### What is left at runtime

No graph work. A sync `build()` is a loop over a constant array, calling one
precompiled function per node: no map, no lookup, no recursion, no lock, no
cycle check.

<!-- sketch -->
```cpp
for (std::size_t i = 0; i < N; ++i) {
  const auto n = Plan::order[i];        // constexpr table
  if (reachable[n]) build[n](args);     // constexpr function table
}
```

An async build runs one small, non-template scheduler that only decrements
precomputed counters and starts ready nodes. `get<T>()` reads one slot whose
index was fixed at compile time (2.8 ns, measured).

The loop is not as cheap as wiring by hand: building and tearing down a
100-node container costs about 55 ns per node, against about 10 ns for the same
graph hand-wired, spent in the per-node build and destroy functions and the
container's allocations. An async build adds about 25 µs per container, for
setting up its execution and handing each phase to the strand and back, and
about 140 ns per node (the library's `benchmarks/BASELINE.md`). Both are paid
once per container, not per request.

The levels below are the
ones the compiler computed for the server in the next section: everything on a
level can run at once.

```mermaid
flowchart BT
  subgraph L0["level 0"]
    Config
  end
  subgraph L1["level 1"]
    Discovery
    Database
  end
  subgraph L2["level 2"]
    AuthToken
    Cache
  end
  subgraph L3["level 3"]
    ThriftClients
  end
  subgraph L4["level 4"]
    Server
  end
  Discovery --> Config
  Database --> Config
  AuthToken --> Discovery
  Cache --> Database
  ThriftClients --> Discovery
  ThriftClients --> AuthToken
  Server --> ThriftClients
  Server --> Cache
```

### Why that is convenient

- **Errors are compile errors.** Missing bindings, cycles and ambiguous recipes
  never reach a binary.
- **The build order is deterministic.** It is fixed when the owner TU compiles:
  the same on every run and every host, and printable with `di::graphInfo` and
  `di::toMermaid`.
- **No first-request spike, no static-initialization order fiasco.** Everything
  is built and verified before you serve.
- **Teardown order is known and enforced.** Every object's cleanup runs with its
  dependents gone and its dependencies alive.
- **Concurrency for free.** The compiler already knows what is independent.
- **Nothing to register, nothing global.** Any number of containers per process,
  which is what makes parallel tests possible.

## Async startup at maximum concurrency

### How the scheduler works

Each node starts with a counter of unfinished dependencies; its consumers are
listed in a constant table. When a node is ready, its consumers' counters drop,
and every node that reaches zero is started at once. Nothing waits on anything
it does not need.

- **Async work first, longest chains first.** Among ready nodes, async factories
  start before constructors, and ties go to the node with the longest chain
  still behind it, so the critical path starts as early as possible.
- **Overlap without new thread-safety obligations.** Constructors and coroutine
  resumptions run one at a time on a strand over the global CPU executor. While
  an async factory awaits I/O, the strand runs whatever else is ready: I/O
  overlaps and constructors stay single-threaded. A constructor that blocks
  holds the strand, one thread and never the pool, until it returns; mark it
  `di::Blocking` to run it on a pool the container owns instead.
- **Off the strand on request.** `di::On<E>` runs a node's whole lifecycle on
  executor `E`; `di::Parallel` and `di::Blocking` run thread-safe or blocking
  constructors elsewhere. `maxConcurrentAsync` caps async work in flight.
- **Teardown runs the same scheduler in reverse**, with the same concurrency.
- **Proven, not claimed.** The library's tests assert that the in-flight set
  always equals the set of nodes whose dependencies are all ready, up to
  `maxConcurrentAsync` (default 64).

### Example: A server's startup

Six remote calls a typical server makes at startup, each an async factory
(`di::CoFn`):

<!-- example: Pitch.h#server_startup -->
```cpp
inline folly::coro::movable_task<std::unique_ptr<Config>> loadConfig() {
  co_await remoteCall(kConfigMs);
  co_return std::make_unique<Config>();
}
inline folly::coro::movable_task<std::unique_ptr<Discovery>> discover(
    const Config&) {
  co_await remoteCall(kDiscoveryMs);
  co_return std::make_unique<Discovery>();
}
inline folly::coro::movable_task<std::unique_ptr<AuthToken>> fetchToken(
    Discovery&) {
  co_await remoteCall(kAuthMs);
  co_return std::make_unique<AuthToken>();
}
inline folly::coro::movable_task<std::unique_ptr<ThriftClients>> connectClients(
    Discovery&,
    AuthToken&) {
  co_await remoteCall(kClientsMs);
  co_return std::make_unique<ThriftClients>();
}
inline folly::coro::movable_task<std::unique_ptr<Database>> connectDatabase(
    const Config&) {
  co_await remoteCall(kDatabaseMs);
  co_return std::make_unique<Database>();
}
inline folly::coro::movable_task<std::unique_ptr<Cache>> warmCache(Database&) {
  co_await remoteCall(kCacheMs);
  co_return std::make_unique<Cache>();
}

struct Server {
  Server(ThriftClients&, Cache&) {}
};

struct ServerModule
    : di::Module<
          di::Bind<Config, Config, di::CoFn<&loadConfig>>,
          di::Bind<Discovery, Discovery, di::CoFn<&discover>>,
          di::Bind<AuthToken, AuthToken, di::CoFn<&fetchToken>>,
          di::Bind<ThriftClients, ThriftClients, di::CoFn<&connectClients>>,
          di::Bind<Database, Database, di::CoFn<&connectDatabase>>,
          di::Bind<Cache, Cache, di::CoFn<&warmCache>>,
          di::Bind<Server, Server, di::Ctor<ThriftClients&, Cache&>>> {};
```

<!-- graph: pitch.Server -->
```mermaid
graph BT
  n0["pitch::Config<br/>pitch::Config"]
  n1["pitch::Discovery<br/>pitch::Discovery"]
  n2["pitch::AuthToken<br/>pitch::AuthToken"]
  n3["pitch::ThriftClients<br/>pitch::ThriftClients"]
  n4["pitch::Database<br/>pitch::Database"]
  n5["pitch::Cache<br/>pitch::Cache"]
  n6["pitch::Server<br/>pitch::Server"]
  n1 --> n0
  n2 --> n1
  n3 --> n1
  n3 --> n2
  n4 --> n0
  n5 --> n4
  n6 --> n3
  n6 --> n5
```

The compiler annotates every node with its level (the longest chain of
dependencies below it). With the example's fake latencies, each node can start
the moment its last dependency is ready:

| Node | Level | Can start at |
|---|---|---|
| Config | 0 | 0 ms |
| Discovery | 1 | 60 ms |
| Database | 1 | 60 ms |
| AuthToken | 2 | 100 ms |
| ThriftClients | 3 | 130 ms |
| Cache | 2 | 140 ms |
| Server | 4 | 210 ms |

The critical path is Config → Database → Cache → Server: 60 + 80 + 70 ms of
remote calls. Discovery → AuthToken → ThriftClients (90 ms) hangs off Config
too, and runs alongside it. The levels are the graph's
(`Pitch.LevelsAreComputedAtCompileTime`).

Hand-ordered in an `init()` function, the calls run one after another. The
timelines below are what the example's fake latencies predict:

```mermaid
gantt
  title Hand-ordered startup (expected): 300 ms, the sum
  dateFormat x
  axisFormat %L ms
  section Startup
  Config        :a1, 0, 60ms
  Discovery     :a2, after a1, 40ms
  AuthToken     :a3, after a2, 30ms
  ThriftClients :a4, after a3, 20ms
  Database      :a5, after a4, 80ms
  Cache         :a6, after a5, 70ms
```

With `facebook::di`, every call starts the moment its dependencies are ready:

```mermaid
gantt
  title facebook::di startup (expected): 210 ms, the critical path
  dateFormat x
  axisFormat %L ms
  section Critical path
  Config        :c1, 0, 60ms
  Database      :c2, after c1, 80ms
  Cache         :c3, after c2, 70ms
  section Overlapped
  Discovery     :o1, after c1, 40ms
  AuthToken     :o2, after o1, 30ms
  ThriftClients :o3, after o2, 20ms
```

**What you get:** `di::StartupRecorder` reports the critical path Config →
Database → Cache → Server, and the build takes at least those 210 ms but less
than the 300 ms sum (`Pitch.StartupTakesTheCriticalPath`, with real sleeps).
Its recorded timeline matches the chart: Discovery and Database start after
Config ends, and the two branches overlap (`Pitch.BranchesOverlap`).

## Fast command-line tools

*This section is the direction, not a shipped feature.*

A typical command-line tool initializes everything at startup, eagerly and one
step after another, even to print `--help` or run one subcommand. With
`facebook::di` a tool can build only the closure of the subcommand it runs, and
pay for the critical path of that closure instead of the sum:

### Example: A subcommand builds only what it needs

<!-- example: Pitch.h#cli_closure -->
```cpp
struct UploadCommand {
  explicit UploadCommand(BlobStore&) {}
};
struct ReportCommand {
  explicit ReportCommand(MetricsDb&) {}
};

struct Cli : di::Module<
                 di::Instance<Built>,
                 di::Bind<BlobStore, BlobStore, di::Ctor<const Built&>>,
                 di::Bind<MetricsDb, MetricsDb, di::Ctor<const Built&>>,
                 di::Bind<UploadCommand, UploadCommand, di::Ctor<BlobStore&>>,
                 di::Bind<ReportCommand, ReportCommand, di::Ctor<MetricsDb&>>,
                 di::Roots<UploadCommand, ReportCommand>,
                 di::SyncOnly> {};
```

<!-- graph: pitch.Cli -->
```mermaid
graph BT
  n1["pitch::BlobStore<br/>pitch::BlobStore"]
  n2["pitch::MetricsDb<br/>pitch::MetricsDb"]
  n3["pitch::UploadCommand<br/>pitch::UploadCommand"]
  n4["pitch::ReportCommand<br/>pitch::ReportCommand"]
  n7["pitch::Built<br/>pitch::Built"]
  n1 --> n7
  n2 --> n7
  n3 --> n1
  n4 --> n2
```

**What you get:** asking a `di::LazyContainer<Cli>` for `UploadCommand` builds
`UploadCommand` and the `BlobStore` it needs; `MetricsDb`, and so
`ReportCommand`, is never constructed (`Pitch.SubcommandBuildsOnlyItsClosure`).

For a tool whose subcommand needs config and a blob store, but whose `main()`
today also connects to a metrics database and a feature-flag service, the
difference looks like this (hypothetical latencies):

```mermaid
gantt
  title Hypothetical tool startup
  dateFormat x
  axisFormat %L ms
  section Today, everything serially
  Config        :t1, 0, 50ms
  MetricsDb     :t2, after t1, 120ms
  FeatureFlags  :t3, after t2, 90ms
  BlobStore     :t4, after t3, 60ms
  section Subcommand closure only
  Config        :s1, 0, 50ms
  BlobStore     :s2, after s1, 60ms
```

What already works: `di::Roots` per subcommand or `di::LazyContainer` with
`co_get<T>()`, concurrent async initialization, `di::StartupRecorder` to find the
critical path, and fast, ordered teardown at exit. What comes next: one plan per
subcommand generated from a single module, migrating tools' eager
`folly::Singleton` initialization, and startup dashboards from the recorder.

## What it costs

**At runtime**, measured in an optimized clang build
(the library's `benchmarks/BASELINE.md`):

- `get<T>()`: 2.8 ns.
- Building and tearing down a 100-node container: 5.5 µs (39 µs with
  `co_build`), once per container.
- A test container: about 5 µs plus 13 ns per key.
- Entering and leaving a scope of 20 bindings: 330-380 ns, with no allocation.

**At compile time**, the cost grows linearly with the number of bindings, and
only the module's one owner TU pays it:

- Owner TU, per binding, over hand-written wiring of the same graph (fan-in 4):
  about 99M instructions at 250 bindings, falling to about 68M at 1,000.
- Every other TU that holds the container and calls `get<T>()`: about 2.6M
  instructions per key, the cost of parsing the keys.
- A root composing 20,000 bindings from separately compiled units: 46 s.

Generating the per-node build functions is most of the owner TU's work; the
graph analysis itself is a small share. [Design](reference/Design.md) explains
the rules that keep it linear.

## Where to go next

### Guides

- [Wire up your first service](guide/01-first-service.md)
- [Grow it into modules owned by different teams](guide/02-modules.md)
- [Start a server with async initialization](guide/03-async-server.md)
- [When startup fails](guide/04-startup-failure.md)
- [Per-request and per-account state](guide/05-scopes.md)
- [Create objects at runtime](guide/06-runtime-objects.md)
- [Ship a feature behind a gate](guide/07-feature-gates.md)
- [Run work off the strand](guide/08-placement.md)
- [Enforce architecture rules](guide/09-policies.md)
- [Unit-test a class with everything else mocked](guide/10-unit-tests.md)
- [Run production wiring with fakes](guide/11-harness.md)
- [Swap a static policy such as a clock](guide/12-static-policies.md)
- [Untangle a dependency cycle](guide/13-cycles.md)
- [Keep a large app's build fast](guide/14-build-speed.md)
- [See your graph and your startup](guide/15-observability.md)
- [Get your startup order and timeline](guide/16-startup-order.md)
- [Less boilerplate with di::Probe](guide/17-probe.md)
- [Migrate from boost.di and from folly::Singleton](guide/18-migrating.md)

### Reference

- [Errors](reference/Errors.md): every compile error, where it is checked, and
  the guide that explains it.
- [Vocabulary](reference/Vocabulary.md): every name, in one line.
- [Design](reference/Design.md): the rules behind the compile-time engine, with
  their evidence.

Multibindings (`di::Add`, `di::All`) are deferred; `di::Probe` is experimental.
