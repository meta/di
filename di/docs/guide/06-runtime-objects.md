# Create objects at runtime

Most objects are built once, at startup. Some are made while the service runs:
a connection per endpoint, a trace per job, a handle read only when a job
fires. The library covers each without giving up compile-time checks.

### Example: One connection per endpoint: Factory

`di::Factory<di::Owned<I>(Args...)>` is a key whose object makes `I`s. The
container injects what every product shares (here the pool); the caller passes
the rest (the endpoint), positionally after the `Deps` struct:

<!-- example: Runtime.h#factory -->
```cpp
// One connection per endpoint, made when a request needs it. The container
// injects what every connection shares (the pool); the caller passes what
// differs (the endpoint).
struct IPool {
  virtual ~IPool() = default;
  virtual int id() const = 0;
};
struct Pool : IPool {
  int id() const override {
    return 9;
  }
};

struct Endpoint {
  std::string host;
};

struct IConnection {
  virtual ~IConnection() = default;
  virtual std::string describe() const = 0;
};

struct ConnectionDeps {
  IPool& pool;
};

class Connection : public IConnection {
 public:
  using Deps = ConnectionDeps;
  Connection(ConnectionDeps deps, Endpoint endpoint)
      : pool_(deps.pool), endpoint_(std::move(endpoint)) {}
  std::string describe() const override {
    return endpoint_.host + " via pool " + std::to_string(pool_.id());
  }

 private:
  IPool& pool_;
  Endpoint endpoint_;
};

using ConnectionFactory = di::Factory<di::Owned<IConnection>(Endpoint)>;

class Router {
 public:
  explicit Router(ConnectionFactory& connect) : connect_(connect) {}
  di::Owned<IConnection> open(const std::string& host) {
    return connect_(Endpoint{host});
  }

 private:
  ConnectionFactory& connect_;
};

struct RouterModule
    : di::Module<
          di::Bind<IPool, Pool, di::Ctor<>>,
          di::Bind<ConnectionFactory, Connection>,
          di::Bind<Router, Router, di::Ctor<ConnectionFactory&>>> {};
```

<!-- graph: runtime.RouterModule -->
```mermaid
graph BT
  n0["runtime::IPool<br/>runtime::Pool"]
  n1["di::Factory#lt;di::Owned#lt;runtime::IConnection#gt;(runtime::Endpoint)#gt;<br/>runtime::Connection"]
  n2["runtime::Router<br/>runtime::Router"]
  n1 --> n0
  n2 --> n1
```

<!-- example: RuntimeTest.cpp#open -->
```cpp
auto& router = c.get<runtime::Router>();
di::Owned<runtime::IConnection> a = router.open("db1");
di::Owned<runtime::IConnection> b = router.open("db2");
```

```mermaid
sequenceDiagram
  participant Router
  participant F as Factory (holds the pool)
  Router->>F: connect(Endpoint{"db1"})
  F-->>Router: Owned#lt;IConnection#gt;, counted
  Router->>F: connect(Endpoint{"db2"})
  F-->>Router: Owned#lt;IConnection#gt;, counted
  Note over F: teardown waits until every Owned is released
```

**What you get:** two distinct connections over the same pool
(`Runtime.FactoryMakesOnePerCall`). A `di::Owned` product is counted, and the
factory's teardown waits until every product is gone, so a product can never
outlive the pool it uses. That wait makes teardown asynchronous:

<!-- golden: sync_only_counted_factory -->
```text
di: `di_diag_test::Mod` declares `di::SyncOnly` but `di::Factory<di::Owned<di_diag_test::IConn>(di_diag_test::Endpoint)>` counts its products, and its teardown waits for them
  fix:  remove `di::SyncOnly`, then `co_await c.co_build()` and await teardown with `di::co_withBuilt` or `folly::coro::co_cleanup(std::move(c))`; or declare it as `di::Factory<std::unique_ptr<di_diag_test::IConn>(di_diag_test::Endpoint)>`
```

### Example: A fresh object for every requester: Transient

A `di::Transient` binding builds a new object for each requester, which owns it
as a `std::unique_ptr`:

<!-- example: Runtime.h#transient -->
```cpp
// A fresh object for every requester: each job gets its own trace.
struct ITrace {
  virtual ~ITrace() = default;
  virtual int number() const = 0;
};

// One counter per container, shared by every trace it makes.
class TraceCounter {
 public:
  int next() {
    return ++last_;
  }

 private:
  int last_ = 0;
};

class Trace : public ITrace {
 public:
  explicit Trace(TraceCounter& counter) : number_(counter.next()) {}
  int number() const override {
    return number_;
  }

 private:
  int number_;
};

class Job {
 public:
  explicit Job(std::unique_ptr<ITrace> trace) : trace_(std::move(trace)) {}
  int trace() const {
    return trace_->number();
  }

 private:
  std::unique_ptr<ITrace> trace_;
};

struct IngestJob : Job {
  using Job::Job;
};
struct ExportJob : Job {
  using Job::Job;
};

struct JobModule
    : di::Module<
          di::Bind<TraceCounter, TraceCounter, di::Ctor<>>,
          di::Bind<ITrace, Trace, di::Ctor<TraceCounter&>, di::Transient>,
          di::Bind<IngestJob, IngestJob, di::Ctor<std::unique_ptr<ITrace>>>,
          di::Bind<ExportJob, ExportJob, di::Ctor<std::unique_ptr<ITrace>>>,
          di::SyncOnly> {};
```

<!-- graph: runtime.JobModule -->
```mermaid
graph BT
  n0["runtime::TraceCounter<br/>runtime::TraceCounter"]
  n1["runtime::ITrace<br/>runtime::Trace"]
  n2["runtime::IngestJob<br/>runtime::IngestJob"]
  n3["runtime::ExportJob<br/>runtime::ExportJob"]
  n1 --> n0
  n2 --> n1
  n3 --> n1
```

**What you get:** each job holds its own trace
(`Runtime.TransientGivesEveryRequesterItsOwn`). Asking the container for a
transient key with `get<T>()` would hide that every call makes a new object,
so it does not compile:

<!-- golden: get_of_transient -->
```text
di: `di_diag_test::IToken` is `di::Transient` in `di_diag_test::Mod`: every request makes a new object
  fix:  use `create<di_diag_test::IToken>()`
```

### Example: Read it later: Provider

A `di::Provider<T>` is a handle to a dependency that the requester reads when
it needs it, for example when a scheduled job runs. The dependency is still
built first: a Provider defers the read, not the construction, and its edge
counts in cycle checks.

<!-- example: Runtime.h#provider -->
```cpp
// A deferred accessor: the scheduler keeps a handle to the store and reads it
// when a job runs, not when it is built.
struct IStore {
  virtual ~IStore() = default;
  virtual std::string read() const = 0;
};
struct Store : IStore {
  std::string read() const override {
    return "rows";
  }
};

class Scheduler {
 public:
  explicit Scheduler(di::Provider<IStore> store) : store_(store) {}
  std::string runJob() const {
    return "job read " + store_.get().read();
  }

 private:
  di::Provider<IStore> store_;
};

struct SchedulerModule
    : di::Module<
          di::Bind<IStore, Store, di::Ctor<>>,
          di::Bind<Scheduler, Scheduler, di::Ctor<di::Provider<IStore>>>,
          di::SyncOnly> {};
```

<!-- graph: runtime.SchedulerModule -->
```mermaid
graph BT
  n0["runtime::IStore<br/>runtime::Store"]
  n1["runtime::Scheduler<br/>runtime::Scheduler"]
  n1 --> n0
```

**What you get:** the job reads `rows` from the container's store
(`Runtime.ProviderReadsTheContainersObject`).

## Next

- [Ship a feature behind a gate](07-feature-gates.md)
- [Back to the overview](../README.md)
