# Keep a large app's build fast

Three file roles keep compile time where it belongs. A module's *owner TU*
compiles its recipes and checks its graph, once. Every other file is a *holder
TU* that includes the module's header and pays only to parse the keys. A large
app splits into *units*: separately compiled modules whose owner TUs run in
parallel, composed by a root that sees only their summaries.

```mermaid
flowchart TB
  subgraph Unit["StorageUnit"]
    UH["Units.h: keys + di::Export summary"]
    UI["UnitsStorageImpl.h: impls"]
    UO["UnitsStorage.cpp: unit owner TU<br/>checks the unit, generates its build"]
    UH --> UO
    UI --> UO
  end
  subgraph Root["App"]
    RO["UnitsTest.cpp: root owner TU<br/>checks the whole graph from summaries"]
    HO["holder TUs<br/>parse keys only"]
  end
  UH --> RO
  UH --> HO
```

### Example: A unit and the root that composes it

The unit's header has its keys and its summary, `di::Export`, which says what it
serves and what it needs from its composer. Its implementation is only
forward-declared:

<!-- example: Units.h#unit -->
```cpp
struct StoreConfig {
  std::string table;
};

struct IStore {
  virtual ~IStore() = default;
  virtual std::string read(std::string_view key) const = 0;
};

// Defined only in the unit's own files.
class SqlStore;

// A unit: its di::Export entries are its summary. The root sees the summary;
// the unit's owner TU checks it against the unit's real graph.
struct StorageUnit
    : di::Module<
          di::Bind<IStore, SqlStore, di::Ctor<const StoreConfig&>>,
          di::Export<IStore, SqlStore, di::Needs<StoreConfig>>> {};
```

Only the unit's own owner TU includes the implementation:

<!-- example: UnitsStorageImpl.h#impl -->
```cpp
// Only the unit's owner TU includes this header.
class SqlStore : public IStore {
 public:
  explicit SqlStore(const StoreConfig& config) : table_(config.table) {}
  std::string read(std::string_view key) const override {
    return table_ + "/" + std::string(key);
  }

 private:
  std::string table_;
};
```

<!-- example: UnitsStorage.cpp#unit_owner -->
```cpp
#include <di/docs/examples/UnitsStorageImpl.h>

#include <di/UnitImpl.h>

template class facebook::di::Unit<units::StorageUnit>;
```

The root composes the unit like any module:

<!-- example: Units.h#root -->
```cpp
class Feed {
 public:
  explicit Feed(IStore& store) : store_(store) {}
  std::string render() const {
    return "feed: " + store_.read("posts");
  }

 private:
  IStore& store_;
};

// The root composes the unit without its impls: it checks the whole graph,
// cycles and duplicates included, from the unit's summary.
struct App : di::Module<
                 StorageUnit,
                 di::Instance<StoreConfig>,
                 di::Bind<Feed, Feed, di::Ctor<IStore&>>,
                 di::SyncOnly> {};
```

<!-- example: UnitsTest.cpp#root_owner -->
```cpp
// The root's owner TU: the units' headers only, never their impls.
#include <di/docs/examples/Units.h>

#include <di/ContainerImpl.h>

template class facebook::di::Container<units::App>;
```

<!-- graph: units.App -->
```mermaid
graph BT
  n0["units::IStore<br/>units::SqlStore"]
  n3["units::Feed<br/>units::Feed"]
  n5["units::StoreConfig<br/>units::StoreConfig"]
  n0 --> n5
  n3 --> n0
```

**What you get:** the root serves the unit's store to its feed
(`Units.RootServesTheUnitsExport`). The root never compiles the unit's recipes
or includes `SqlStore`; a root composing 20,000 bindings from units compiles in
46 s (see the library's `benchmarks/BASELINE.md`). The unit's owner TU checks
the summary against the real graph, so a summary that lies does not compile:

<!-- golden: export_needs_missing -->
```text
di: export `di_diag_test::IFoo` of `di_diag_test::Unit` needs `di_diag_test::IClock`, which its `di::Needs` does not list
  path: `di_diag_test::Foo` -> `di_diag_test::IClock`
  fix:  `di::Export<di_diag_test::IFoo, di_diag_test::Foo, di::Needs<di_diag_test::IClock>>`
```

## Next

- [See your graph and your startup](15-observability.md)
- [Back to the overview](../README.md)
