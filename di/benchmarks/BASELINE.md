# Baseline (optimized clang builds)

The default sweep of the compile-time harness against the `facebook::di` library
(Phase 1 sync container), run 2026-10-20 on a Linux dev server (clang 21.1, libstdc++ 11):
N = 250, 500, 1000, plus 5k and 10k for analysis; 152 compiles in 2.5 minutes
with `--jobs 16`. The prototype column comes from the Phase 0 prototype's opt
sweep; boost.di from an earlier same-day opt sweep of identical boost.di TUs.

## Verdict

All 18 gate checks pass. The gates check scaling, not absolute overhead.

| | result |
|---|---|
| engine over hand-wired, per binding | flat or falling with N on every shape and storage (`engine_linear`) |
| holder TU over a same-include TU, per key | 3.2M -> 2.6M instructions from N=250 to 1000 (`holder_linear`) |
| analysis, 10k over 5k | 2.16-2.17 (limit 2.2) |

Engine over hand-wired at N=1000:

| shape | shared | inline |
|---|---|---|
| chain | 1.06x | 5.4x |
| fanin4 | 1.14x | 6.2x |
| fanin16 | 1.19x | 9.0x |
| fanout | 0.99x | 4.5x |
| deps57 | 0.98x | 4.4x |
| longnames | 1.20x | 7.0x |

The library does more work per node than the Phase 0 prototype (0.83-0.97x on
shared storage). Hand-wired inline code has no `shared_ptr` instantiations and
is nearly free, so inline ratios are large while the absolute overhead per
binding matches shared storage.

## Async shape (Phase 2)

`async`: fan-in-4 graphs where a share of the nodes are `di::CoFn` factories
returning `folly::coro::movable_task<std::unique_ptr<C>>`; hand-wired code awaits the
same factories, one coroutine per node. Run 2026-10-20 with `--async-fraction`
0.1, 0.5 and 1.0. `engine_linear` passes for
each: per-binding overhead over hand-wired is flat in N.

| async share | engine / hand at N=1000 | engine over hand, per binding (N=250 -> 1000) |
|---|---|---|
| 10% | 1.13x (224 G / 198 G) | 30M -> 26M |
| 50% | 1.04x (405 G / 390 G) | 24M -> 15M |
| 100% | 1.00x (648 G / 648 G) | 15M -> 0M |

An async node costs the per-node thunk coroutine and its factory, the same two
coroutines hand-wired code instantiates. (A first version also wrapped the
factory in a `Recipe::makeAsync` coroutine: 1.33x-1.60x.)

Holder TUs: `Container.h` now declares `co_build` and the folly async-RAII
protocols, so it includes folly coro's `Task`, `Cleanup` and `ValueOrFatal`.
Per key, a holder TU pays 3.5M -> 3.1M instructions from N=250 to 1000 over a
same-include TU (`holder_linear` passes; Phase 1: 3.2M -> 2.6M).

## Phase 2b (execution modifiers, Background, deadlines, observers)

Run 2026-10-21, shared storage. All 9 gate checks pass: per-binding
overhead over hand-wired falls with N on every shape, and analysis 10k over 5k
is 2.13.

| shape | engine / hand at N=1000 | Phase 1 | engine over hand, per binding (N=250 -> 1000) |
|---|---|---|---|
| chain | 1.25x | 1.06x | 60M -> 30M |
| fanin4 | 1.37x | 1.14x | 80M -> 51M |
| fanout | 1.19x | 0.99x | 51M -> 21M |
| deps57 | 1.20x | 0.98x | 51M -> 18M |
| longnames | 1.73x | 1.20x | 136M -> 106M |
| async 50% | 1.08x | 1.04x (Phase 2a) | 42M -> 33M |
| holder (per key, over a same-include TU) | | | 3.6M -> 3.1M |

The overhead grew in absolute terms, and none of it is attributed yet. Part of
it is fixed per owner TU, since the owner now includes the strand, thread-pool
and Background headers. The rest grows with name length (longnames); the likely
source is the per-node tables instantiated over each node type (placements,
Backgrounds, executor nodes, request ids). The gates check scaling only, so
this is recorded rather than gated.

Inline storage and fan-in 16: all 10 checks pass. Engine over hand-wired per
binding, N=250 -> 1000:

| shape | inline | shared |
|---|---|---|
| chain | 72M -> 42M | |
| fanin4 | 85M -> 55M | |
| fanin16 | 142M -> 114M | 153M -> 126M |
| fanout | 67M -> 36M | |
| deps57 | 65M -> 33M | |
| longnames | 141M -> 111M | |
| holder (per key) | 3.5M -> 3.1M | |

Analysis 10k over 5k with inline storage: 2.14.

## Phase 2c (LazyContainer)

Run 2026-10-21, shared storage, with a `lazy` variant whose owner TU
instantiates `LazyContainer<Mod>`. All 8 gate checks pass. A lazy owner TU
costs the same as an eager one.

| shape | engine over hand, per binding (N=250 -> 1000) | lazy over hand |
|---|---|---|
| chain | 61M -> 30M | 59M -> 30M |
| fanin4 | 82M -> 52M | 81M -> 52M |
| longnames | 137M -> 107M | 136M -> 107M |
| async 50% | | 45M -> 35M |
| holder (per key) | 3.2M -> 2.6M | |

## Phase 1 exit workload (Phase 1b)

`messaging` is a seeded 225-binding graph. Each node has a fan-in of 1 to 4 over earlier nodes, and the root takes a 57-field `Deps` aggregate of `folly::not_null_shared_ptr` fields over 57 distinct nodes. It was run 2026-10-21 in opt.

| variant | instructions | peak MB |
|---|---|---|
| hand-wired | 33.3 G | 599 |
| engine | 50.0 G | 887 |

Engine over hand-wired is 1.50x, or +16.7 G (about 74 M per binding at this size, mostly the library headers' fixed cost). The spec's exit criterion was ≤ 1.10x. Under the user's linear-growth-only rule (2026-10-20), the shape is report-only, and no gate reads it.

## Merged bindings (Phase 1b)

`merged` binds every odd key to the previous key's impl with the same recipe, so half the nodes are alias nodes. It was run 2026-10-21 in opt. `engine_linear` passes: engine over hand-wired falls from 75M to 47M instructions per binding, N=250 -> 2000.

| N | engine | hand |
|---|---|---|
| 250 | 40.8 G | 22.0 G |
| 500 | 70.5 G | 42.6 G |
| 1000 | 132.1 G | 84.2 G |
| 2000 | 263.6 G | 170.3 G |

The marginal engine cost is 123M per binding from 500 to 1000 and 131M from 1000 to 2000. Resolving an alias's owner by indexing the entry pack does not show up as superlinear at these sizes.

## Two-module spike (Phase 1b)

`tests/twomodule/` (run 2026-10-21, opt):
- `StorageModule` (2 bindings) has its own owner TU.
- `MessagingModule` binds a key that needs Storage's keys. It is complete only inside `AppModule`, so it cannot have an owner TU.
- `AppModule = Module<Storage, Messaging, Bind<IApp, App>>` has the third owner TU.

| TU | instructions |
|---|---|
| `Storage.cpp` (owner of `Container<StorageModule>`) | 11.93 G |
| `App.cpp` (owner of `Container<AppModule>`) | 12.34 G |
| `TwoModuleTest.cpp` (holder of both, plus gtest) | 10.12 G |

At this size the fixed cost of the library headers dominates. Two structural findings matter for Phase 6:
- **App reuses nothing.** App's owner TU re-runs analysis and codegen for every submodule binding, and needs every submodule's impl headers. Nothing from Storage's owner TU is reused, because `Container<AppModule>` and `Container<StorageModule>` are unrelated instantiations.
- **Dependent submodules need summaries.** A submodule that depends on another module's keys has no standalone owner TU, so its errors surface only in the composing module.

Both are what Phase 6's per-export summaries (`di::Export<..., di::Needs<...>>`) are for.

## Phase 3 (instrumentation)

Run 2026-10-21, shared storage. All 4 gate checks pass. Each owner TU now also emits its `GraphInfo` tables (`ContainerImpl.h` includes `Graph.h`). The same shapes at the Phase 3 base (the top of Phase 1b) attribute the change:

| shape | engine over hand, per binding (N=250 -> 1000) | Phase 3 base | Phase 2c |
|---|---|---|---|
| chain | 70M -> 40M | 66M -> 37M | 61M -> 30M |
| fanin4 | 92M -> 62M | 87M -> 58M | 82M -> 52M |
| longnames | 162M -> 133M | 151M -> 122M | 137M -> 107M |
| holder (per key) | 3.2M -> 2.6M | | 3.2M -> 2.6M |

Phase 3 adds about 4M instructions per binding, and 11M with long names, because the tables hold every key and impl name. The rest of the rise since Phase 2c came with Phase 1b. Holder TUs are unchanged.

## Phase 4 (test bases)

Run 2026-10-21, shared storage. All 3 gate checks pass.

**The shape:** `testbase` has fan-in-4 interfaces, each with 3 `MOCK_METHOD`s. Odd keys and the root are `Real<>`, and node 1 shares node 0's object. Its two compared TUs:
- **Engine owner TU:** instantiates `TestContainer<Base>`, compiling a real recipe and a Nice/Strict auto-mock per key.
- **Hand-built twin:** builds a real object and a NiceMock per key.

| TU | N=250 | N=1000 | over its reference, per binding (N=250 -> 1000) | gate |
|---|---|---|---|---|
| test-base owner (engine) | 139.7 G / 2149 MB | 547.0 G / 7364 MB | 221M -> 215M over the hand twin | `testbase_linear` |
| hand twin | 84.6 G / 1325 MB | 331.7 G / 4584 MB | | |
| test TU, 5 overrides (one `di::PerKey` on the shared key) | 19.8 G | 47.2 G | 9.5M -> 7.9M over the same-include baseline | `testtu_linear` |
| holder (per key) | | | 3.2M -> 2.6M | `holder_linear` |

**Test TU:** its cost over the baseline grows with the base, because it evaluates the base's identity table and each override's coverage over every node. The growth is linear. The owner TU is 1.65x its twin at N=1000, also linear.

**Per test** (`test_container_bench`, opt): constructing a `TestContainer`, resolving one real root over one auto-mock and tearing it down takes:
- 6.2 µs over a 100-key base;
- 10.2 µs over a 400-key base, so about 5 µs fixed plus 13 ns per key.

The default `HangDetector` adds about 38 µs per container, the cost of its timer thread.

## Runtime: build and get (docs phase)

Run 2026-10-23 (`build_bench`, optimized build). The graph has 100 nodes: nodes 0 and 1 are leaves, and node K >= 2 needs nodes K-1 and K/2 (fan-in 2):

| benchmark | time |
|---|---|
| hand-wired, 100 `std::make_shared` calls, then release | 0.93 µs |
| `Container` construct + `build()` + teardown | 5.5 µs (about 55 ns per node) |
| the same graph without `di::SyncOnly`: construct + `co_build()` + `co_cleanup` | 38.6 µs |
| its first 10 nodes, the same way | 26.3 µs |
| `get<T>()` on a built container | 2.8 ns |

Build and teardown run once per container. A sync build spends its time in the per-node build and destroy functions and the container's allocations (profiled), about 5x the hand-wired twin. The two async rows split into about 25 µs per container, for setting up the execution and handing each phase from the caller's thread to the strand and back, and about 140 ns per node for scheduling each step.

Before the in-flight registry was made to pay only for what is read, the 100-node rows measured 11.2 µs and 72.9 µs: sync teardown wrote the registry (a string, a clock read and a map insert) for every node, and each async step also demangled its executor's type, with nothing attached to read either. The registry is now written only when a deadline or an observer can read it.

The spec's runtime target (within 10% of hand-wired construction) is not met and not gated. A held pointer's dereference folds away under opt, so `get<T>()` is reported alone.

## Phase 7 (type adapter, di::Probe)

Run 2026-10-23 after the final review fixes, shared storage (12 compiles): the `probe` shape and its `fanin4` reference only. No other shape was re-measured:
- `di::BindType`/`di::Template` lower to plain bindings during flattening, and only in module trees that have a `di::Template`.
- `di::Probe` runs only on bindings that name it.

`probe` is `fanin4`'s graph with every engine binding recovering its constructor through `di::Probe` instead of naming `di::Ctor<...>`:

| N | probe engine owner TU | fanin4 engine owner TU | probing, per class |
|---|---|---|---|
| 250 | 75.7 G, 22.0 s, 1.47 GB | 60.0 G, 17.6 s, 0.97 GB | 63.2M instructions |
| 500 | 140.5 G, 40.0 s, 2.53 GB | 108.3 G, 31.1 s, 1.56 GB | 64.3M instructions |
| 1000 | 273.7 G, 79.1 s, 4.64 GB | 206.5 G, 58.2 s, 2.68 GB | 67.2M instructions |

`probe_linear` passes (163M -> 134M engine-over-hand per binding). Probing costs ~65M instructions per class, about 21 ms and 2 MB of compiler memory in an optimized build. That is several times the spec's ~2.8 ms prototype figure, which was measured on a standalone probe at `-O0`. Per class, the work is:
- the greedy check;
- 9 arity checks;
- the recording constructor call, with a conflict check on each recorded type;
- one prvalue check per reference or pointer parameter, and a second one per `shared_ptr` or `unique_ptr` parameter (is it a `folly::not_null`?).

The 64-way split of the recording friend keeps the cost per class near constant as N grows.

## Phase 5a (dynamic recipes)

Run 2026-10-22, shared storage. All 6 gate checks pass. Phase 5a adds `di::Optional`/`di::Absent`, `di::Provider`, `di::Transient` and `di::Factory`; every node now carries the transient and factory flags, and every request goes through the new shape checks. The Phase 3 and Phase 4 columns come from their recorded runs (separate batches):

| shape | engine over reference, per binding (N=250 -> 1000) | Phase 4 | Phase 3 |
|---|---|---|---|
| chain | 73M -> 43M | | 70M -> 40M |
| fanin4 | 95M -> 65M | | 92M -> 62M |
| longnames | 166M -> 136M | | 162M -> 133M |
| holder (per key) | 3.2M -> 2.7M | 3.2M -> 2.6M | 3.2M -> 2.6M |
| test-base owner (over the hand twin) | 226M -> 217M | 221M -> 215M | |
| test TU, 5 overrides (over the same-include baseline) | 9.0M -> 6.2M | 9.5M -> 7.9M | |

The dynamic kinds add about 3M instructions per binding to owner TUs and leave holder and test TUs unchanged within noise. Growth stays linear on every shape.

## Phase 6 (separately compiled modules)

Run 2026-10-22 after the final review fixes, shared storage (53 s): the `units` shape only. Modules without units are unchanged by Phase 6 (every new path is gated on `Flatten<M>::hasUnits`), so the other shapes were not re-measured.

A root composing K units of 500 fan-in-4 bindings each, every unit exporting 10 keys; the root also binds 500 fan-in-4 bindings of its own, one consumer per unit and a root node:

| K (bindings, exports) | root owner TU | root over its same-include baseline | one unit's owner TU |
|---|---|---|---|
| 10 (5k, 100) | 123 G, 35 s, 1.8 GB | 22.07M per composed binding | 106 G, 31 s |
| 20 (10k, 200) | 137 G, 39 s, 2.1 GB | 12.22M per composed binding | 107 G, 31 s |
| 40 (20k, 400) | 163 G, 46 s, 2.6 GB | 7.28M per composed binding | 106 G, 31 s |

`units_root_linear` passes: each extra unit adds about 1.3 G to the root (its 10 export nodes and their checks), and each unit costs the same at any K. The root never compiles a unit's recipes or includes its impl headers. This resolves the Phase 1b finding below: App reuses each unit's owner TU instead of re-running its analysis and codegen.

One fan-in-4 module, for comparison (`--scale`, before the fix below): the engine owner TU at 5k takes 1154 G, 465 s, 13.9 GB (hand-wired 814 G, 363 s), and codegen is 89% of it. At 10k both the engine and the hand-wired twin exceed the harness's 10-minute compile limit. Splitting a large module into units is therefore the sharding mechanism; thunks are not sharded inside one module.

**Analysis fix.** The analysis-only cost of that module grew 2.68x from 5k to 10k bindings. Measuring each constant evaluation on its own put the superlinear term in node resolution (`ResolvedNodesOf`): it re-formed the whole N-long node list once per node, O(N^2). Naming the list once fixes it:

| step, per binding | N = 2.5k | 5k | 10k |
|---|---|---|---|
| node resolution, before | 5.73M | 9.47M | 16.76M |
| node resolution, after | 2.20M | 2.42M | 2.75M |
| whole analysis, growth per doubling | | | 1.34x before, 1.07x after |

The quadratic dates from Phase 1b, so every module with many bindings compiles faster now. Node resolution is now O(N log N) on its worst inputs too: a 2,000-link `di::Alias` chain and one impl bound under 2,000 keys (`tests/ResolutionScaleTest.cpp`) used to exceed the default constexpr step limit; the alias walk is memoized, identity groups are scanned in one pass, and each alias's key lookup is its own constant evaluation (rule R4).

## Phase 5c (Select, MaySkip, Policies)

Run 2026-10-22 after the final review fixes, shared storage. All 8 gate checks pass. Phase 5c adds `di::Select` (with its guards and implicit selector edges), `di::MaySkip` with `tryGet`, and `di::Policies`. The Phase 5b column comes from its post-review run (a separate batch):

| shape | engine over reference, per binding (N=250 -> 1000) | Phase 5b |
|---|---|---|
| chain | 77M -> 46M | 75M -> 45M |
| fanin4 | 99M -> 68M | 97M -> 67M |
| longnames | 170M -> 140M | 168M -> 139M |
| holder (per key) | 3.2M -> 2.7M | 3.3M -> 2.7M |
| test-base owner (over the hand twin) | 227M -> 220M | 225M -> 218M |
| test TU, 5 overrides (over the same-include baseline) | 9.1M -> 6.1M | 8.4M -> 5.9M |
| scoped (over the hand twin) | 133M -> 104M | 131M -> 102M |
| select (over the hand twin) | 162M -> 137M | |

Modules without a Select or policies pay only the type-level flags (about 1-2M instructions per binding, within cross-batch noise). The select shape costs about 68M per binding more than fanin4: each Select binding is a module of two bindings, its alternatives' recipes are analyzed, and the guard pass and the second ordering run. Each gated node has an exclusive dependency, so a fifth of the nodes are guarded and get guarded thunks. Growth stays linear.

## Phase 5b (scopes)

Run 2026-10-22 after the final review fixes, shared storage. All 7 gate checks pass. Phase 5b adds `di::Scope`/`di::AsyncScope`, by-value transient requests, scope test bases and the scope diagnostics. The Phase 5a column comes from its recorded run (a separate batch):

| shape | engine over reference, per binding (N=250 -> 1000) | Phase 5a |
|---|---|---|
| chain | 75M -> 45M | 73M -> 43M |
| fanin4 | 97M -> 67M | 95M -> 65M |
| longnames | 168M -> 138M | 166M -> 136M |
| holder (per key) | 3.2M -> 2.7M | 3.2M -> 2.7M |
| test-base owner (over the hand twin) | 225M -> 218M | 226M -> 217M |
| test TU, 5 overrides (over the same-include baseline) | 8.4M -> 5.9M | 9.0M -> 6.2M |
| scoped (over the hand twin) | 131M -> 102M | |

Owner TUs of modules without scopes measure about 2M instructions per binding above the Phase 5a run (a separate batch, so partly noise); holder and test TUs are unchanged within noise. The scoped shape costs more per binding than fanin4 because each of its N/2 scope bindings is analyzed in the scope's own plan, and its parent reads are resolved by the container's plan as well. Its growth stays linear.

Runtime (`scope_bench`, optimized build): entering and leaving a sync scope of 20 `di::Inline` bindings over a container key takes 330-380 ns, about 17-19 ns per binding, with no allocation in steady state (`scope_allocation_test`).

## Scaling problems found and fixed in Phase 1

- Module flattening picked bindings out of the entry pack with
  `__type_pack_element` once per binding, copying the N-entry pack each time:
  analysis grew 2.58x from 5k to 10k bindings. Entries are now nodes in place
  (non-binding entries are inert), and only the few submodules, Roots and
  Instance entries are picked out.
- Unqualified internal calls taking `List<Bind<...>...>` triggered argument-dependent
  lookup, which completed `std::shared_ptr<I>` for every key, in holder TUs too.
  Internal calls are now qualified (rule R4): holder TUs at N=4000 dropped from
  60 G to 16 G instructions.
- The whole-graph constant evaluation had grown to ~107 steps per binding; work
  that is per node or reads the finished graph moved to separate evaluations
  (rule R5). It is back to ~69 steps per binding, linear, a default
  `-fconstexpr-steps` ceiling of ~15k fan-in-4 bindings.

Holder TUs still pay ~2.6M instructions per key for `get<T>()`'s key table
(type names and hashes); dropping the names from the table is a follow-up.

### Owner TUs (instructions / peak RSS of the compiler)

#### chain, shared

| N | hand | library | library / hand | prototype / hand | boost.di |
|---|---|---|---|---|---|
| 250 | 30.2 G / 568 MB | 33.1 G / 632 MB | 1.09x | 0.95x | failed |
| 500 | 59.9 G / 1043 MB | 64.1 G / 1122 MB | 1.07x | 0.95x | failed |
| 1000 | 122.0 G / 1991 MB | 128.9 G / 2109 MB | 1.06x | 0.95x | failed |

#### chain, inline

| N | hand | library | library / hand | prototype / hand | boost.di |
|---|---|---|---|---|---|
| 250 | 2.4 G / 133 MB | 9.5 G / 254 MB | 3.88x | 2.54x | n/a |
| 500 | 3.4 G / 159 MB | 15.9 G / 347 MB | 4.72x | 3.20x | n/a |
| 1000 | 5.3 G / 207 MB | 28.7 G / 531 MB | 5.41x | 3.78x | n/a |

#### fanin4, shared

| N | hand | library | library / hand | prototype / hand | boost.di |
|---|---|---|---|---|---|
| 250 | 35.0 G / 588 MB | 41.2 G / 643 MB | 1.18x | 0.95x | 31.8 G / 584 MB |
| 500 | 69.4 G / 1066 MB | 80.1 G / 1142 MB | 1.15x | 0.94x | 82.8 G / 1071 MB |
| 1000 | 139.8 G / 2022 MB | 159.5 G / 2132 MB | 1.14x | 0.94x | failed |

#### fanin4, inline

| N | hand | library | library / hand | prototype / hand | boost.di |
|---|---|---|---|---|---|
| 250 | 2.5 G / 135 MB | 10.9 G / 266 MB | 4.36x | 2.93x | n/a |
| 500 | 3.5 G / 161 MB | 18.8 G / 369 MB | 5.34x | 3.75x | n/a |
| 1000 | 5.6 G / 209 MB | 34.5 G / 587 MB | 6.19x | 4.44x | n/a |

#### fanin16, shared

| N | hand | library | library / hand | prototype / hand | boost.di |
|---|---|---|---|---|---|
| 250 | 74.0 G / 771 MB | 89.0 G / 829 MB | 1.20x | 0.83x | failed |
| 500 | 149.1 G / 1450 MB | 177.8 G / 1539 MB | 1.19x | 0.83x | failed |
| 1000 | 301.8 G / 2772 MB | 358.7 G / 2793 MB | 1.19x | 0.83x | failed |

#### fanin16, inline

| N | hand | library | library / hand | prototype / hand | boost.di |
|---|---|---|---|---|---|
| 250 | 2.8 G / 140 MB | 17.4 G / 318 MB | 6.20x | 4.28x | n/a |
| 500 | 4.1 G / 171 MB | 32.2 G / 488 MB | 7.77x | 5.52x | n/a |
| 1000 | 6.9 G / 240 MB | 62.2 G / 819 MB | 9.01x | 6.46x | n/a |

#### fanout, shared

| N | hand | library | library / hand | prototype / hand | boost.di |
|---|---|---|---|---|---|
| 250 | 27.3 G / 482 MB | 28.2 G / 530 MB | 1.03x | 0.92x | 7.6 G / 322 MB |
| 500 | 53.8 G / 868 MB | 54.0 G / 901 MB | 1.00x | 0.91x | 13.9 G / 548 MB |
| 1000 | 108.7 G / 1642 MB | 107.6 G / 1616 MB | 0.99x | 0.91x | failed |

#### fanout, inline

| N | hand | library | library / hand | prototype / hand | boost.di |
|---|---|---|---|---|---|
| 250 | 2.4 G / 134 MB | 8.4 G / 237 MB | 3.44x | 2.41x | n/a |
| 500 | 3.4 G / 158 MB | 13.8 G / 315 MB | 4.03x | 2.98x | n/a |
| 1000 | 5.5 G / 204 MB | 24.5 G / 467 MB | 4.47x | 3.44x | n/a |

#### deps57, shared

| N | hand | library | library / hand | prototype / hand | boost.di |
|---|---|---|---|---|---|
| 250 | 24.2 G / 471 MB | 25.4 G / 516 MB | 1.05x | 0.93x | 10.8 G / 407 MB |
| 500 | 45.8 G / 817 MB | 45.8 G / 852 MB | 1.00x | 0.92x | 18.0 G / 586 MB |
| 1000 | 90.3 G / 1501 MB | 88.2 G / 1550 MB | 0.98x | 0.92x | failed |

#### deps57, inline

| N | hand | library | library / hand | prototype / hand | boost.di |
|---|---|---|---|---|---|
| 250 | 2.4 G / 134 MB | 8.3 G / 239 MB | 3.44x | 2.32x | n/a |
| 500 | 3.3 G / 156 MB | 13.1 G / 311 MB | 3.93x | 2.82x | n/a |
| 1000 | 5.2 G / 201 MB | 22.8 G / 456 MB | 4.41x | 3.30x | n/a |

#### longnames, shared

| N | hand | library | library / hand | prototype / hand | boost.di |
|---|---|---|---|---|---|
| 250 | 36.5 G / 631 MB | 45.1 G / 694 MB | 1.24x | 0.97x | 43.2 G / 714 MB |
| 500 | 72.2 G / 1148 MB | 87.9 G / 1240 MB | 1.22x | 0.97x | 128.8 G / 1608 MB |
| 1000 | 145.7 G / 2205 MB | 175.5 G / 2341 MB | 1.20x | 0.97x | failed |

#### longnames, inline

| N | hand | library | library / hand | prototype / hand | boost.di |
|---|---|---|---|---|---|
| 250 | 2.8 G / 144 MB | 13.7 G / 288 MB | 4.98x | 3.12x | n/a |
| 500 | 4.0 G / 179 MB | 24.4 G / 422 MB | 6.08x | 3.92x | n/a |
| 1000 | 6.6 G / 246 MB | 45.9 G / 680 MB | 6.98x | 4.55x | n/a |

### Consumer isolation and analysis

Holder and its baseline: minimum of 5 compiles each.

#### holder

| storage | N | baseline | holder | marginal |
|---|---|---|---|---|
| shared | 250 | 1.7 G / 117 MB | 2.5 G / 132 MB | 0.8 G (46.55%) |
| shared | 500 | 1.9 G / 120 MB | 3.3 G / 135 MB | 1.4 G (75.99%) |
| shared | 1000 | 2.2 G / 126 MB | 4.8 G / 153 MB | 2.6 G (121.25%) |
| inline | 250 | 1.7 G / 117 MB | 2.5 G / 131 MB | 0.8 G (46.75%) |
| inline | 500 | 1.8 G / 120 MB | 3.2 G / 138 MB | 1.4 G (76.85%) |
| inline | 1000 | 2.1 G / 126 MB | 4.7 G / 152 MB | 2.6 G (124.03%) |

#### analysis

| storage | N | baseline | analysis | marginal |
|---|---|---|---|---|
| shared | 250 | 3.7 G / 191 MB | 5.6 G / 227 MB | 2.0 G (53.24%) |
| shared | 500 | 4.5 G / 229 MB | 8.6 G / 303 MB | 4.0 G (88.54%) |
| shared | 1000 | 6.3 G / 314 MB | 14.5 G / 462 MB | 8.3 G (131.24%) |
| shared | 5000 | 26.4 G / 999 MB | 72.0 G / 1675 MB | 45.7 G (173.34%) |
| shared | 10000 | 65.1 G / 1818 MB | 164.2 G / 3211 MB | 99.1 G (152.10%) |
| inline | 250 | 3.0 G / 153 MB | 4.9 G / 188 MB | 1.9 G (64.94%) |
| inline | 500 | 3.1 G / 156 MB | 7.1 G / 225 MB | 4.0 G (127.89%) |
| inline | 1000 | 3.4 G / 165 MB | 11.5 G / 302 MB | 8.1 G (238.80%) |
| inline | 5000 | 5.9 G / 234 MB | 50.8 G / 930 MB | 44.9 G (756.27%) |
| inline | 10000 | 10.0 G / 315 MB | 107.0 G / 1678 MB | 97.0 G (971.38%) |

### Gates

| gate | shape | storage | mode | result | detail |
|---|---|---|---|---|---|
| engine_linear | chain | shared | opt | PASS | 11.43M per binding at N=250 -> 6.93M at N=1000 (limit 1.25x) |
| engine_linear | chain | inline | opt | PASS | 28.10M per binding at N=250 -> 23.43M at N=1000 (limit 1.25x) |
| engine_linear | fanin4 | shared | opt | PASS | 24.88M per binding at N=250 -> 19.71M at N=1000 (limit 1.25x) |
| engine_linear | fanin4 | inline | opt | PASS | 33.67M per binding at N=250 -> 28.96M at N=1000 (limit 1.25x) |
| engine_linear | fanin16 | shared | opt | PASS | 60.03M per binding at N=250 -> 56.88M at N=1000 (limit 1.25x) |
| engine_linear | fanin16 | inline | opt | PASS | 58.47M per binding at N=250 -> 55.31M at N=1000 (limit 1.25x) |
| engine_linear | fanout | shared | opt | PASS | 3.81M per binding at N=250 -> -1.01M at N=1000 (limit 1.25x) |
| engine_linear | fanout | inline | opt | PASS | 23.94M per binding at N=250 -> 19.01M at N=1000 (limit 1.25x) |
| engine_linear | deps57 | shared | opt | PASS | 4.75M per binding at N=250 -> -2.10M at N=1000 (limit 1.25x) |
| engine_linear | deps57 | inline | opt | PASS | 23.55M per binding at N=250 -> 17.59M at N=1000 (limit 1.25x) |
| engine_linear | longnames | shared | opt | PASS | 34.49M per binding at N=250 -> 29.81M at N=1000 (limit 1.25x) |
| engine_linear | longnames | inline | opt | PASS | 43.93M per binding at N=250 -> 39.28M at N=1000 (limit 1.25x) |
| holder_linear | holder | shared | opt | PASS | 3.21M per binding at N=250 -> 2.64M at N=1000 (limit 1.25x) |
| holder_linear | holder | inline | opt | PASS | 3.20M per binding at N=250 -> 2.62M at N=1000 (limit 1.25x) |
| analysis_ratio_10k_over_5k | analysis | shared | opt | PASS | 2.17 (limit 2.2) |
| analysis_ratio_10k_over_5k | analysis | inline | opt | PASS | 2.16 (limit 2.2) |
| must_compile | analysis | shared | opt | PASS | analysis N=10000: ok |
| must_compile | analysis | inline | opt | PASS | analysis N=10000: ok |
