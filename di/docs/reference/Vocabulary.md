# Vocabulary

Every name the guides use, in one line, with where to see it in action.

## Wiring

| Name | Meaning | Used in |
|---|---|---|
| `di::Module` | a named list of bindings and submodules; the type a graph is keyed by | [first service](../guide/01-first-service.md#example-classes-ask-for-what-they-need) |
| `di::Bind` | binds a key to the implementation that serves it, with modifiers | [first service](../guide/01-first-service.md#example-classes-ask-for-what-they-need) |
| `di::Ctor` | builds the implementation from these constructor parameters (`di::Ctor<>` for none) | [first service](../guide/01-first-service.md#example-classes-ask-for-what-they-need) |
| `di::CoFn` | builds it with this coroutine factory; its parameters are injected | [async server](../guide/03-async-server.md#example-an-async-factory-and-an-async-cleanup) |
| `di::Fn` | builds it with this function; its parameters are injected | [migrating](../guide/18-migrating.md#from-boostdi) |
| `di::Instance` | a value `main()` passes to the container | [modules](../guide/02-modules.md#example-values-from-main-instance-and-provide) |
| `di::provide` | passes an Instance to the container's constructor | [modules](../guide/02-modules.md#example-values-from-main-instance-and-provide) |
| `di::Roots` | the keys a binary asks for; only what they reach is built | [modules](../guide/02-modules.md#example-a-tool-that-builds-only-what-it-uses) |
| `di::SyncOnly` | nothing starts or stops asynchronously; enables `build()` | [first service](../guide/01-first-service.md#example-classes-ask-for-what-they-need) |
| `di::Named` | a key qualified by a name, for two objects of one type | [modules](../guide/02-modules.md#example-two-objects-of-one-type-named) |
| `di::Alias` | serves one key from another key's object | [modules](../guide/02-modules.md#example-one-object-behind-two-interfaces-alias) |
| `di::Project` | serves a key from a member of another key's object | [cycles](../guide/13-cycles.md#example-build-both-together-project) |
| `di::Absent` | the module leaves this key out on purpose | [modules](../guide/02-modules.md#example-optional-dependencies) |
| `di::Optional` | requests a key that may be absent | [modules](../guide/02-modules.md#example-optional-dependencies) |
| `di::Override` | replaces a binding (or a policy's type) anywhere in the module tree | [harness](../guide/11-harness.md#example-a-harness-module) |
| `di::PerKey` | lets an override split an object that served several keys | [harness](../guide/11-harness.md#example-override-one-key-of-a-shared-object) |
| `di::Container` | builds, serves and tears down a module's objects | [first service](../guide/01-first-service.md#example-build-the-container-and-use-it) |
| `di::LazyContainer` | builds each object on first request instead of all at startup | [migrating](../guide/18-migrating.md#from-follysingleton) |

## Lifetimes and runtime objects

| Name | Meaning | Used in |
|---|---|---|
| `di::Scope` | a group of bindings built per request, account or any owner, from its seeds | [scopes](../guide/05-scopes.md#example-one-handler-per-request) |
| `di::ScopeFactory` | enters a scope: `enter(seeds...)` | [scopes](../guide/05-scopes.md#example-one-handler-per-request) |
| `di::Transient` | a new object for every requester | [runtime objects](../guide/06-runtime-objects.md#example-a-fresh-object-for-every-requester-transient) |
| `di::Factory` | a key whose object makes products from caller arguments | [runtime objects](../guide/06-runtime-objects.md#example-one-connection-per-endpoint-factory) |
| `di::Owned` | a factory product, counted until released | [runtime objects](../guide/06-runtime-objects.md#example-one-connection-per-endpoint-factory) |
| `di::Provider` | a handle to read a dependency later | [runtime objects](../guide/06-runtime-objects.md#example-read-it-later-provider) |
| `di::Inline` | stores the object in the container or scope itself, with no allocation and no shared getter | [scopes](../guide/05-scopes.md#example-one-handler-per-request) |

## Async start and stop

| Name | Meaning | Used in |
|---|---|---|
| `di::BuildOptions` | executor, deadlines, concurrency cap and observer of one build | [async server](../guide/03-async-server.md#example-serve-then-tear-down-on-every-path) |
| `di::co_withBuilt` | builds, runs a body, and awaits teardown on every path | [async server](../guide/03-async-server.md#example-serve-then-tear-down-on-every-path) |
| `di::Background` | a node's own scope for long-running work, joined before it is destroyed | [async server](../guide/03-async-server.md#example-a-background-loop-owned-by-its-node) |
| `di::On` | runs a node's whole lifecycle on an executor node | [placement](../guide/08-placement.md#example-a-listener-built-on-its-event-loop) |
| `di::Blocking` | runs a blocking constructor on a pool the container owns | [placement](../guide/08-placement.md#example-a-blocking-legacy-constructor) |
| `di::Parallel` | runs a thread-safe constructor off the strand | [placement](../guide/08-placement.md) |
| `di::StartupError` | thrown by `co_build()` after rollback | [startup failure](../guide/04-startup-failure.md#example-a-failing-dependency-rolls-everything-back) |
| `di::DeadlineExceeded` | the primary error of a `di::StartupError` when the build deadline passed | [startup failure](../guide/04-startup-failure.md#example-a-dependency-that-never-answers) |
| `di::HangDetector` | reports steps running longer than a threshold | [startup failure](../guide/04-startup-failure.md#example-find-the-slow-dependency) |
| `di::HangReport` | the overdue steps of one report | [startup failure](../guide/04-startup-failure.md#example-find-the-slow-dependency) |
| `di::HangStep` | one overdue step: key, phase, elapsed, executor, who waits on it | [startup failure](../guide/04-startup-failure.md#example-find-the-slow-dependency) |

## Feature gates and rules

| Name | Meaning | Used in |
|---|---|---|
| `di::Select` | picks one implementation at startup, from a function | [feature gates](../guide/07-feature-gates.md#example-a-ranker-behind-a-flag-with-a-null-object) |
| `di::Alt` | one alternative of a `di::Select`, with its recipe | [feature gates](../guide/07-feature-gates.md#example-a-ranker-behind-a-flag-with-a-null-object) |
| `di::SelectorOf` | the key of a `di::Select`'s selector node | [feature gates](../guide/07-feature-gates.md#example-a-ranker-behind-a-flag-with-a-null-object) |
| `di::MaySkip` | keys a `di::Select` may skip; read them with `tryGet` | [feature gates](../guide/07-feature-gates.md#example-a-ranker-behind-a-flag-with-a-null-object) |
| `di::Policies` | edge rules the compiler checks on the module tree | [policies](../guide/09-policies.md#example-handlers-reach-the-database-through-a-repository) |
| `di::PolicyEdge` | one edge as a policy sees it | [policies](../guide/09-policies.md#example-handlers-reach-the-database-through-a-repository) |
| `di::EdgeShape` | how an edge's request is written: reference, pointer, shared, value, and so on | [policies](../guide/09-policies.md#example-handlers-reach-the-database-through-a-repository) |

## Large apps and type adapters

| Name | Meaning | Used in |
|---|---|---|
| `di::Export` | a unit's summary entry: what it serves, what it needs, whether it is async | [build speed](../guide/14-build-speed.md#example-a-unit-and-the-root-that-composes-it) |
| `di::Needs` | the keys an export needs from the composing module | [build speed](../guide/14-build-speed.md#example-a-unit-and-the-root-that-composes-it) |
| `di::Unit` | a unit's owner TU instantiates `di::Unit<M>` | [build speed](../guide/14-build-speed.md#example-a-unit-and-the-root-that-composes-it) |
| `di::BindType` | binds a policy key to a type | [static policies](../guide/12-static-policies.md#example-a-rate-limiter-with-a-static-clock) |
| `di::Template` | an implementation instantiated from policy types | [static policies](../guide/12-static-policies.md#example-a-rate-limiter-with-a-static-clock) |
| `di::Probe` | recovers a constructor's parameters (experimental) | [probe](../guide/17-probe.md#example-probe-an-ordinary-constructor) |

## Testing

| Name | Meaning | Used in |
|---|---|---|
| `di::testing::TestBase` | a module's test base: every key with a `MockFor` starts as its mock | [unit tests](../guide/10-unit-tests.md#example-the-test-base) |
| `di::testing::Real` | keys of a test base that start real | [unit tests](../guide/10-unit-tests.md#example-the-test-base) |
| `di::testing::MockFor` | the mock type of an interface | [unit tests](../guide/10-unit-tests.md#example-the-test-base) |
| `di::testing::TestContainer` | a test's own container over a test base | [unit tests](../guide/10-unit-tests.md#example-the-test-base) |
| `di::testing::Parent` | the module that declares the scope a test base tests | [unit tests](../guide/10-unit-tests.md#example-test-a-request-scope-on-its-own) |
| `di::testing::MockUnbound` | every key a test base's module requests but does not bind starts as its mock | [unit tests](../guide/10-unit-tests.md#mock-what-no-module-binds) |
| `di::CycleError` | thrown when a test's override closes a cycle; names the path | [harness](../guide/11-harness.md#example-replace-one-key-in-one-test) |

## Observability

| Name | Meaning | Used in |
|---|---|---|
| `di::graphInfo` | a module's nodes, edges and build order | [observability](../guide/15-observability.md#example-print-the-dependency-graph) |
| `di::GraphInfo` | what `di::graphInfo` returns | [observability](../guide/15-observability.md#example-print-the-dependency-graph) |
| `di::NodeKind` | a graph node's kind: binding, alias, instance, or inert entry | [startup order](../guide/16-startup-order.md#example-the-build-order) |
| `di::toMermaid` | the graph as Mermaid | [observability](../guide/15-observability.md#example-print-the-dependency-graph) |
| `di::toDot` | the graph as Graphviz | [observability](../guide/15-observability.md#example-print-the-dependency-graph) |
| `di::toJson` | the graph as JSON | [observability](../guide/15-observability.md#example-print-the-dependency-graph) |
| `di::Observer` | the interface every observer implements | [observability](../guide/15-observability.md#example-attach-observers) |
| `di::Observers` | composes several observers into one | [observability](../guide/15-observability.md#example-attach-observers) |
| `di::StartupRecorder` | records the timeline and the critical path | [observability](../guide/15-observability.md#example-attach-observers) |
| `di::LogObserver` | logs every step | [observability](../guide/15-observability.md#example-attach-observers) |
| `di::TimelineEntry` | one recorded step | [startup order](../guide/16-startup-order.md#example-the-timeline-and-the-critical-path) |
| `di::CriticalPath` | the chain that decided when startup finished | [startup order](../guide/16-startup-order.md#example-the-timeline-and-the-critical-path) |
