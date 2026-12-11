# facebook::di compile-time harness

Phase 0 of the facebook::di library: generate DI graphs, compile them with the
compiler command of an optimized build, and check that the engine compiles
cheaper than hand-wiring the same graph. The harness runs under Buck2 in Meta's
monorepo; the CMake build does not build it.

## Pieces

| Path | Role |
|---|---|
| `gen/shapes.py` | Deterministic graph shapes (`chain`, `fanin4`, `fanin16`, `fanout`, `deps57`, `longnames`, `holder`, `analysis`, ...) |
| `gen/emit.py` | Renders a graph as a TU: `hand` (hand-wired), `boostdi` (boost.di with `shared_config`), `engine` (the library in `fbcode/common/di`: owner TUs include `ContainerImpl.h`, holder TUs only `Container.h`) |
| `runner/compile_cmd.py` | Takes the real compile command from `:probe[compilation-database]` |
| `runner/measure.py` | Compiles under `perf stat -e instructions:u`; kills a compile above 24 GB RSS, after 600 s, or when the runner is interrupted |
| `runner/gates.py`, `gates.json` | Gates and thresholds |
| `canary_*` targets | Diff-time canaries, built by CI |

## Running

The default sweep (N = 250, 500, 1000, `--jobs 16`) takes about 3 minutes:

```
buck2 run fbcode//common/di/benchmarks:run -- \
  --shapes chain,fanin4,fanin16,fanout,deps57,longnames,holder,analysis \
  --variants hand,engine --storage shared,inline --out /tmp/di-bench
```

Three sizes are enough to see whether growth is linear. A full run adds
`--sizes 250,500,1000,2000,4000 --jobs 3`: shared TUs at N=4000 take minutes and
peak at 10-15 GB each, so keep it for deliberate baselines.

The runner refuses to start on a host where `perf stat` cannot count
`instructions:u`. Each run writes `results.json`, then `report.md`, under `--out`
with the generated TUs, and exits 1 when a gate fails. Objects go to
`--out`/obj and are deleted after each measurement. One TU by hand:

```
buck2 run fbcode//common/di/benchmarks:gen -- --shape fanin4 --n 200 --variant engine
```

`--mode` defaults to `opt`, the only build the gates target. `--mode dev`
(ASan + UBSan and `-g2` on dev servers) still runs but is not a target.

## Reading the gates

The gates check scaling, not absolute overhead: extra cost that grows linearly
with the number of bindings is accepted, superlinear growth is not.

- **`engine_linear`**: for each shape and storage, the engine TU's extra
  instructions per binding over the hand-wired TU, at the largest measured N,
  must be at most `linear_growth_max` (1.25) times their value at the smallest
  N. Hand-wired `shared` builds each node in its own `noinline` function, like
  the engine; one huge `main()` grows superlinearly under the optimizer and
  would hide a superlinear engine.
- **`holder_linear`**: the same check for a TU that holds a `Container<M>&` and
  calls `get<T>()`, over a TU with the same includes. Each holder and baseline
  TU is compiled 5 times and counted by its minimum, because one compile varies
  by about 1.4% run to run.
- **`analysis_ratio_10k_over_5k`** stays at or below 2.2, and **`must_compile`**
  requires chain4000 and analysis10k to compile when they are measured.
- Only the engine is gated. boost.di results are reported for comparison; its
  failures are data: every chain, every fan-in-16 (more than 10 constructor
  parameters), and every shape at N >= 1000 (its injector inherits from all
  bindings and hits the template depth limit).
- Instructions (`instructions:u`) are the metric; perf also counts the Python
  compiler wrapper (about 0.4 G per compile), which cancels in every comparison.
  Peak RSS is the largest single process (the compiler) and is reported, not gated.

## Canaries

| Target | Guards |
|---|---|
| `canary_chain4000` | no recursion along chains: 4000 links at the default template depth (512), inline storage to keep it cheap |
| `canary_analysis10k` | 10k-binding analysis fits the default `-fconstexpr-steps` |
| `canary_steps_fanin4_2000` | `-fconstexpr-steps=210000`, ~1.5x the measured 137.7k (~69 steps per binding, linear): a superlinear step regression trips it |
| `canary_holder_cycle` | a holder TU over a module with a cycle still compiles: consumers never instantiate analysis |

## Engine support by phase

Shapes `multibind` and `named` exist in the generator but raise until the
engine feature they exercise lands; their hand and boost.di baselines arrive
with it.

Shape `select` (Phase 5c) binds every fifth node through a `di::Select` with
a null-object alternative; its hand twin builds the real impl or the null
object behind the same condition, and the `select_linear` gate checks the
engine's overhead over it.

Shape `scoped` (Phase 5b) binds half its bindings in the container and half in
one `di::Scope` that reads them; its hand twin builds the scope in one function
per enter, and the `scope_linear` gate checks the engine's overhead over it.
`scope_bench` reports the time per enter+leave of a 20-binding `di::Inline`
scope.

## Not yet automated

The sweep is run by hand. A scheduled job needs a host with perf counters and an
owner decision outside this change; until then, run the full baseline before any
engine change that could affect compile time and compare with `BASELINE.md`.
