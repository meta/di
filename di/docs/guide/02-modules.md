# Grow it into modules owned by different teams

As a service grows, its wiring is owned by several teams. Each team publishes a
module for what it owns; the service's binary composes them in one root
module. Modules are plain types: including one in another is all it takes.

### Example: Compose modules from different teams

The storage team owns the store and its configuration:

<!-- example: Teams.h#storage -->
```cpp
// Owned by the storage team: an interface and its implementation.
struct IStore {
  virtual ~IStore() = default;
  virtual std::string read(const std::string& key) const = 0;
};

struct StoreConfig {
  std::string prefix;
};

class SqlStore : public IStore {
 public:
  SqlStore(const StoreConfig& config, const Built& built)
      : prefix_(config.prefix) {
    built.names->emplace_back("SqlStore");
  }
  std::string read(const std::string& key) const override {
    return prefix_ + key;
  }

 private:
  std::string prefix_;
};

struct StorageModule : di::Module<
                           di::Instance<StoreConfig>,
                           di::Bind<
                               IStore,
                               SqlStore,
                               di::Ctor<const StoreConfig&, const Built&>>> {};
```

The messaging team needs a store, and does not name an implementation:

<!-- example: Teams.h#messaging -->
```cpp
// Owned by the messaging team: it needs a store, and does not care whose.
struct IMessenger {
  virtual ~IMessenger() = default;
  virtual std::string send(const std::string& to) = 0;
};

class Messenger : public IMessenger {
 public:
  Messenger(IStore& store, const Built& built) : store_(store) {
    built.names->emplace_back("Messenger");
  }
  std::string send(const std::string& to) override {
    return "sent to " + store_.read(to);
  }

 private:
  IStore& store_;
};

struct MessagingModule
    : di::Module<
          di::Bind<IMessenger, Messenger, di::Ctor<IStore&, const Built&>>> {};
```

A reporting team's job reads the same store:

<!-- example: Teams.h#reports -->
```cpp
// A third team's report job reads the same store.
class ReportJob {
 public:
  ReportJob(IStore& store, const Built& built) : store_(store) {
    built.names->emplace_back("ReportJob");
  }
  std::string run() const {
    return "report of " + store_.read("daily");
  }

 private:
  IStore& store_;
};
```

The service binary's module includes the teams' modules. This is the only
place that knows all of them:

<!-- example: Teams.h#app -->
```cpp
// The composition root: the service binary's module includes the teams'.
struct App
    : di::Module<
          StorageModule,
          MessagingModule,
          di::Instance<Built>,
          di::Bind<ReportJob, ReportJob, di::Ctor<IStore&, const Built&>>,
          di::SyncOnly> {};
```

<!-- graph: teams.App -->
```mermaid
graph BT
  n1["teams::IStore<br/>teams::SqlStore"]
  n2["teams::IMessenger<br/>teams::Messenger"]
  n6["teams::ReportJob<br/>teams::ReportJob"]
  n8["teams::StoreConfig<br/>teams::StoreConfig"]
  n9["teams::Built<br/>teams::Built"]
  n1 --> n8
  n1 --> n9
  n2 --> n1
  n2 --> n9
  n6 --> n1
  n6 --> n9
```

**What you get:** the messenger and the report job share the storage team's
store (`Teams.MessengerUsesTheStorageTeamsStore`). A key bound by two modules is
a compile error, not a silent winner:

<!-- golden: docs_teams_duplicate -->
```text
di: `di_diag_test::IStore` is bound twice in `di_diag_test::App` (to `di_diag_test::SqlStore` and to `di_diag_test::MemoryStore`)
  fix:  remove one binding, or qualify one key as `di::Named<di_diag_test::IStore, "name">`
```

### Example: Values from main: Instance and provide

Configuration comes from flags or files, not from a recipe. A module declares
it with `di::Instance<T>`, and `main()` passes it to the container's
constructor:

<!-- example: TeamsTest.cpp#provide -->
```cpp
di::Container<teams::App> app{
    di::provide(teams::StoreConfig{.prefix = "users/"}), di::provide(built)};
app.build();
```

```mermaid
flowchart LR
  main["main()"] -- "di::provide(StoreConfig)" --> C["Container#lt;App#gt;"]
  C --> SqlStore["SqlStore(const StoreConfig#amp;)"]
```

**What you get:** the messenger sends to `users/ana` for `ana`
(`Teams.MessengerUsesTheStorageTeamsStore`). Forgetting to provide
an Instance does not compile:

<!-- golden: missing_instance -->
```text
di: `di_diag_test::Config` is declared with `di::Instance` in `di_diag_test::WithInstance` but not provided
  fix:  pass `di::provide(di_diag_test::Config{...})` to the Container constructor
```

### Example: A tool that builds only what it uses

A command-line tool can reuse the service's modules and build only what one
job needs. `di::Roots` names what the tool asks for; the container builds those
keys and their dependencies, and nothing else:

<!-- example: Teams.h#cli -->
```cpp
// A command-line tool reuses the same modules but only runs the report:
// di::Roots builds what ReportJob reaches and nothing else.
struct ReportCli : di::Module<App, di::Roots<ReportJob>> {};
```

```mermaid
flowchart BT
  ReportJob --> IStore["IStore: SqlStore"]
  IStore --> StoreConfig
  IStore --> Built
  ReportJob --> Built
  Messenger["IMessenger: Messenger<br/>(not reached, not built)"] --> IStore
  style Messenger stroke-dasharray: 5 5
```

**What you get:** building `ReportCli` constructs `SqlStore` and `ReportJob`
only (`Teams.RootsBuildOnlyWhatTheyReach`).

### Example: Two objects of one type: Named

When two objects share a type, a name tells them apart. `di::Named<T, "name">`
is a key like any other:

<!-- example: Teams.h#named -->
```cpp
// Two objects of one type, told apart by name.
struct Endpoint {
  std::string host;
};

class Replicator {
 public:
  Replicator(
      di::Named<const Endpoint&, "primary"> primary,
      di::Named<const Endpoint&, "replica"> replica)
      : route_(primary.get().host + " -> " + replica.get().host) {}
  const std::string& route() const {
    return route_;
  }

 private:
  std::string route_;
};

struct ReplicationModule : di::Module<
                               di::Instance<di::Named<Endpoint, "primary">>,
                               di::Instance<di::Named<Endpoint, "replica">>,
                               di::Bind<
                                   Replicator,
                                   Replicator,
                                   di::Ctor<
                                       di::Named<const Endpoint&, "primary">,
                                       di::Named<const Endpoint&, "replica">>>,
                               di::SyncOnly> {};
```

<!-- graph: teams.ReplicationModule -->
```mermaid
graph BT
  n2["teams::Replicator<br/>teams::Replicator"]
  n4["di::Named#lt;teams::Endpoint, #quot;primary#quot;#gt;<br/>di::Named#lt;teams::Endpoint, #quot;primary#quot;#gt;"]
  n5["di::Named#lt;teams::Endpoint, #quot;replica#quot;#gt;<br/>di::Named#lt;teams::Endpoint, #quot;replica#quot;#gt;"]
  n2 --> n4
  n2 --> n5
```

**What you get:** the replicator routes `db1 -> db2`
(`Teams.NamedKeysAreDistinct`).

### Example: One object behind two interfaces: Alias

`di::Alias<IWriter, IReader>` serves `IWriter` from the object that serves
`IReader`: one cache, two interfaces.

<!-- example: Teams.h#alias -->
```cpp
// One object, two interfaces: readers and writers share the same cache.
struct IReader {
  virtual ~IReader() = default;
  virtual int size() const = 0;
};
struct IWriter {
  virtual ~IWriter() = default;
  virtual void put(int value) = 0;
};

class Cache : public IReader, public IWriter {
 public:
  int size() const override {
    return static_cast<int>(values_.size());
  }
  void put(int value) override {
    values_.push_back(value);
  }

 private:
  std::vector<int> values_;
};

struct CacheModule : di::Module<
                         di::Bind<IReader, Cache, di::Ctor<>>,
                         di::Alias<IWriter, IReader>,
                         di::SyncOnly> {};
```

<!-- graph: teams.CacheModule -->
```mermaid
graph BT
  n0["teams::IReader<br/>teams::Cache"]
  n1["teams::IWriter<br/>facebook::di::Alias#lt;teams::IWriter, teams::IReader#gt;"]
  n1 --> n0
```

**What you get:** a value written through `IWriter` is read through `IReader`,
and both point at the same `Cache` (`Teams.AliasSharesOneObject`).

### Example: Optional dependencies

A dependency that a binary may leave out is declared `di::Absent<T>` and
requested as `di::Optional<T>`. Nothing is silently default-constructed: a key
is either bound or explicitly absent.

<!-- example: Teams.h#optional -->
```cpp
// Metrics are optional: a module may leave them out on purpose.
struct IMetrics {
  virtual ~IMetrics() = default;
  virtual void count(const std::string& name) = 0;
};

class Uploader {
 public:
  explicit Uploader(di::Optional<IMetrics> metrics)
      : metrics_(std::move(metrics)) {}
  bool upload() {
    if (metrics_) {
      metrics_->count("upload");
    }
    return true;
  }
  bool hasMetrics() const {
    return static_cast<bool>(metrics_);
  }

 private:
  di::Optional<IMetrics> metrics_;
};

struct UploadModule
    : di::Module<
          di::Absent<IMetrics>,
          di::Bind<Uploader, Uploader, di::Ctor<di::Optional<IMetrics>>>,
          di::SyncOnly> {};
```

<!-- graph: teams.UploadModule -->
```mermaid
graph BT
  n0["teams::IMetrics<br/>teams::IMetrics"]
  n1["teams::Uploader<br/>teams::Uploader"]
  n1 --> n0
```

**What you get:** the uploader works with an empty `Optional`
(`Teams.AbsentKeyIsAnEmptyOptional`). Requesting an absent key by reference
does not compile:

<!-- golden: absent_required_by_reference -->
```text
di: `di_diag_test::User` requests `di_diag_test::IClock &`, but `di_diag_test::IClock` is `di::Absent` in `di_diag_test::Mod`
  fix:  request `di::Optional<di_diag_test::IClock>`
```

## Next

- [Start a server with async initialization](03-async-server.md)
- [Back to the overview](../README.md)
