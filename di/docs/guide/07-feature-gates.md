# Ship a feature behind a gate

A gated feature has two implementations of one interface: the new one and what
happens when it is off. `di::Select` picks between them once, at startup, from a
function you write, and skips whatever only the unchosen implementation needed.

### Example: A ranker behind a flag, with a null object

<!-- example: Gate.h#select -->
```cpp
// The new ranker needs a model store; the old behavior needs nothing. One
// flag, read once at startup, picks the implementation.
struct Flags {
  bool mlRanking = false;
};

struct IModelStore {
  virtual ~IModelStore() = default;
};
struct ModelStore : IModelStore {
  explicit ModelStore(const Built& built) {
    built.names->emplace_back("ModelStore");
  }
};

struct IRanker {
  virtual ~IRanker() = default;
  virtual std::string rank() const = 0;
};
struct MlRanker : IRanker {
  explicit MlRanker(IModelStore&) {}
  std::string rank() const override {
    return "ml";
  }
};
// The null object: what the feature does when it is off.
struct ChronologicalRanker : IRanker {
  std::string rank() const override {
    return "chronological";
  }
};

inline bool useMlRanking(const Flags& flags) {
  return flags.mlRanking;
}

struct Feed : di::Module<
                  di::Instance<Flags>,
                  di::Instance<Built>,
                  di::Bind<IModelStore, ModelStore, di::Ctor<const Built&>>,
                  di::Bind<
                      IRanker,
                      di::Select<
                          &useMlRanking,
                          di::Alt<MlRanker, di::Ctor<IModelStore&>>,
                          di::Alt<ChronologicalRanker, di::Ctor<>>>>,
                  di::MaySkip<IModelStore>,
                  di::SyncOnly> {};
```

The selector is a node of its own (`di::SelectorOf<IRanker>`): it runs
`useMlRanking` on the flags before anything that depends on the choice is
built.

<!-- graph: gate.Feed -->
```mermaid
graph BT
  n0["gate::IRanker<br/>gate::IRanker"]
  n1["di::SelectorOf#lt;gate::IRanker#gt;<br/>di::SelectorOf#lt;gate::IRanker#gt;"]
  n4["gate::IModelStore<br/>gate::ModelStore"]
  n8["gate::Flags<br/>gate::Flags"]
  n9["gate::Built<br/>gate::Built"]
  n0 --> n1
  n0 --> n4
  n1 --> n8
  n4 --> n9
  n4 --> n1
```

```mermaid
flowchart LR
  Flags --> Pick{"useMlRanking(flags)"}
  Pick -- true --> Ml["MlRanker<br/>builds ModelStore"]
  Pick -- false --> Chrono["ChronologicalRanker<br/>ModelStore skipped"]
```

**What you get:** with the flag on, the feed ranks with `MlRanker`
(`Gate.OnUsesTheNewImplementation`). With it off, it ranks chronologically and
the model store is never built (`Gate.OffSkipsWhatOnlyTheNewImplementationNeeds`).

### Example: Reading a key that may have been skipped

A key that only some alternatives need may not exist. The module says so with
`di::MaySkip`, and code reads it with `tryGet`, which returns nullptr when it
was skipped:

<!-- example: GateTest.cpp#try_get -->
```cpp
// The model store may have been skipped, so it is read with tryGet.
gate::IModelStore* models = feed.tryGet<gate::IModelStore>();
```

```mermaid
flowchart LR
  Q["tryGet#lt;IModelStore#gt;()"] --> B{"was it built?"}
  B -- yes --> P["IModelStore*"]
  B -- no --> N["nullptr"]
```

**What you get:** with the flag off, `models` is nullptr. Forgetting to declare
a skippable key does not compile:

<!-- golden: may_skip_undeclared -->
```text
di: `di_diag_test::ICache` may be skipped (only alternative `di_diag_test::FastPath` of `di::Select` for `di_diag_test::IPath` needs it) but is not declared
  fix:  add `di::MaySkip<di_diag_test::ICache>` to `di_diag_test::App` and read it with `tryGet`
```

## Next

- [Run work off the strand](08-placement.md)
- [Back to the overview](../README.md)
