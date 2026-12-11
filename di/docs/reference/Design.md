# Design

This page is for people evaluating or extending the library: why it is built
the way it is, the rules that keep its compile time linear, and what was
measured. Figures are from the library's `benchmarks/BASELINE.md`, in an
optimized clang build unless stated otherwise.

## Principles

1. **Consumers include nothing.** Classes take plain constructor parameters or
   `Deps` aggregates; only composition roots include the library.
2. **Every container is a value with a well-defined scope.** A process, a
   request, an account, a test: anything with an owner and an end. Consumers
   never learn or influence a dependency's lifetime, and nothing is global.
3. **The graph is data.** Keys, edges and orders are computed by constant
   evaluation in plain loops, never by recursion.
4. **Safe by default.** Everything requested must be bound, ambiguity needs an
   explicit decision, and every error names its path and a fix.
5. **Heavy compilation happens once,** in the module's owner TU.
6. **Async is a property of nodes built at startup.** Transient, scoped and
   factory recipes are synchronous over ready parents, so call sites never
   change when a startup node becomes async.
7. **Runtime does no graph work.** A sync build is a loop; `get<T>()` is a slot
   read; the scheduler is one non-template core.

## The compile-time engine

```mermaid
flowchart LR
  F["Flatten modules<br/>visit each once, apply overrides,<br/>lower di::Template"] --> R["Per binding<br/>recipe -> requests, shapes,<br/>modifier checks"]
  R --> K["Key table<br/>FNV-1a-64 per key, sorted;<br/>duplicates and collisions rejected"]
  K --> E["Edges<br/>binary search per request"]
  E --> W["Whole-graph pass<br/>Kahn order, cycle extraction,<br/>teardown graph, levels, guards"]
  W --> D["Diagnostics<br/>first error, rendered only when failing"]
  W --> C["Codegen<br/>build, destroy and getters per node"]
```

## The rules that keep compile time linear

Each rule was found by measurement; together they keep the cost per binding
flat as a graph grows.

| Rule | What it says | Why |
|---|---|---|
| R1 Depth | no recursion along dependency chains, neither template nor constexpr | recursive engines hit the depth limit of 512 on chains of 40-60 links (measured with boost.di) |
| R2 Names | a graph is keyed by one named module type; only flat evaluations see the full pack | symbols stay short and have linkage; per-binding templates take one binding |
| R3 Packs | only flat `{expr...}` expansions over the N bindings; no binary folds, no per-element templates in N-wide expansions, no shared friend names | folds nest N deep; 16k hidden friends named `get` took 50 s against 1 s for distinct names |
| R4 Keys | a key is the hash of its type name in its own evaluation; one sorted table; each binding's lookups in their own evaluation | base-class deduction of keys costs O(N·E): 267 s for a 10k chain |
| R5 Steps | the single whole-graph evaluation does only the order, cycles and tables | fits the default constexpr step limit up to about 25k bindings |
| R6 shared_ptr budget | per node exactly what hand-wiring does: one `make_shared`, one conversion per consumed shape | every distinct `shared_ptr<T>` makes later `shared_ptr` operations walk more friend declarations |
| R7 Isolation | `Container<M>`'s class body depends only on names; analysis lives in out-of-line members of the owner TU | a holder TU costs what parsing the module costs |
| R8 Codegen | coroutine wrappers only for async nodes | sync nodes in a mixed graph stay plain function calls |
| R9 Measurement | instructions, not wall time; gates on growth, not absolute cost | deterministic, comparable across machines |

## Who compiles what

```mermaid
flowchart TB
  H["Module header<br/>keys, forward-declared impls, module,<br/>extern template Container#lt;M#gt;"]
  O["Owner TU<br/>ContainerImpl.h + impl headers<br/>analysis + codegen, once"]
  U["Holder TU<br/>get#lt;T#gt;() only: about 2.6M instructions per key"]
  T["Test TU<br/>a test base's keys; overrides checked locally"]
  UO["Unit owner TU<br/>checks a unit against its summary"]
  H --> O
  H --> U
  H --> T
  H --> UO
```

## Runtime representation

- **Slots.** Each node's object lives in typed storage: the exact
  `std::shared_ptr<Impl>`, or the object itself for `di::Inline`. Each consumed
  shape has one getter function, registered by the node that produces it.
- **Construction.** Constructor parameters are fed through small proxies, one
  user-defined conversion per edge. A sync build is a loop over the
  compile-time order calling one precompiled function per node.
- **Teardown.** Reverse dependency order; independent subtrees tear down
  concurrently, with async cleanup awaited.

## The scheduler

One non-template core runs build and teardown over mirrored constant tables:
dependency counts and consumer lists for build, dependent counts and
dependency lists for teardown. It only decrements counters and starts ready
nodes, async work first and longest chains first, on a strand over the global
CPU executor by default. Deadlines are enforced from an off-thread timer.

## Measured costs

| What | Figure |
|---|---|
| owner TU over hand-wiring, per binding, fan-in-4 | ~99M instructions at 250 bindings, ~68M at 1,000 (Phase 5c) |
| holder TU, per key | ~2.6M instructions |
| a root composing 20,000 bindings from units | 46 s |
| probing a class with `di::Probe` | ~65M instructions, ~21 ms |
| `get<T>()` | 2.8 ns |
| build and teardown of a 100-node container | 5.5 µs sync, 38.6 µs with `co_build` (about 25 µs per container plus 140 ns per node), against 0.93 µs hand-wired |
| a test container | ~5 µs plus 13 ns per key |
| entering and leaving a 20-binding inline scope | 330-380 ns, no allocation |

Problems found by the benchmarks and fixed along the way: node resolution
re-formed the whole node list per node (O(N²)) until it named the list once;
alias chains and large identity groups exceeded the step limit until the walk
was memoized; one shared friend name made probing quadratic until it was split
64 ways.

## Alternatives measured

| Library | Finding |
|---|---|
| boost.di | fails to compile at 1,000 bindings on every measured shape, chain and fan-in-16 already at 250; singletons are function-local statics keyed on the injector type, so tests share them; aggregates past 10 fields are value-initialized silently; chains of 40-60 links hit the recursion limit (measured in the boost.di migration) |
| qlibs/di | an overload set over all bindings grows superlinearly; a 200-binding graph was killed at 97 GB |
| dingo | 39 s for 200 bindings against 9.4 s for boost.di; chains fail at 36 links; cycles through deduced constructors only throw at runtime |

## Known limits

- clang >= 21 only, for C++26 structured-binding packs, the structured-binding
  size builtin and computed `static_assert` messages.
- Build and teardown of a container cost about 55 ns per node, spent in the
  per-node build and destroy functions and the container's allocations,
  against about 10 ns for the same graph hand-wired. An async build adds about
  25 µs per container and 140 ns per node.
- Separately compiled units are not yet supported by `di::LazyContainer`,
  scopes, or test bases.
- Multibindings (`di::Add`, `di::All`) are deferred.
- `di::Probe` cannot detect some constructors' shapes; see its
  [limits](../guide/17-probe.md#limits).
