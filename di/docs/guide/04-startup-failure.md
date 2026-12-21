# When startup fails

Startup fails in three ways: a dependency throws, a dependency never answers,
or a dependency is slower than it should be. `facebook::di` handles each one
without leaking what was already built.

### Example: A failing dependency rolls everything back

The cache comes up; then the database connection is refused:

<!-- example: StartupFailure.h#rollback -->
```cpp
// The cache comes up; then the database connection fails.
class Cache {
 public:
  explicit Cache(const Events& events) : events_(events) {
    events_.add("Cache built");
  }
  ~Cache() {
    events_.add("~Cache");
  }

 private:
  Events events_;
};

struct Database {};

inline folly::coro::movable_task<std::unique_ptr<Database>> connectDatabase(
    const Events&,
    Cache&) {
  co_await folly::coro::sleep(std::chrono::milliseconds(1));
  throw std::runtime_error("connection refused");
}

struct Server {
  Server(Database&, const Events& events) {
    events.add("Server built");
  }
};

struct Failing
    : di::Module<
          di::Instance<Events>,
          di::Bind<Cache, Cache, di::Ctor<const Events&>>,
          di::Bind<Database, Database, di::CoFn<&connectDatabase>>,
          di::Bind<Server, Server, di::Ctor<Database&, const Events&>>> {};
```

<!-- graph: failing.Failing -->
```mermaid
graph BT
  n1["failing::Cache<br/>failing::Cache"]
  n2["failing::Database<br/>failing::Database"]
  n3["failing::Server<br/>failing::Server"]
  n4["failing::Events<br/>failing::Events"]
  n1 --> n4
  n2 --> n4
  n2 --> n1
  n3 --> n2
  n3 --> n4
```

`co_build` stops starting new nodes, cancels the ones in flight, tears down
everything already built with the same ordered teardown as a normal shutdown,
and only then throws `di::StartupError`:

<!-- example: StartupFailureTest.cpp#catch -->
```cpp
try {
  co_await app.co_build();
} catch (const di::StartupError& e) {
  // e.failingKey names the node; e.primary is its exception. Everything
  // the build had made is already torn down.
  events.add("failed: " + e.failingKey);
}
```

```mermaid
sequenceDiagram
  participant B as co_build
  participant Cache
  participant Database
  B->>Cache: construct
  B->>Database: connectDatabase(cache)
  Database--xB: throws "connection refused"
  B->>Cache: rollback: destroy
  B-->>B: throw di::StartupError(failingKey = Database)
```

**What you get:** the recorded events are `Cache built`, `~Cache`, then the
caught error naming `failing::Database`; `Server` is never constructed
(`StartupFailure.FailedBuildRollsBack`).

### Example: A dependency that never answers

A build deadline turns a hang into a failure. Its timer runs off the build's
own thread, so a dependency suspended on a call that never answers is cancelled
on time. A step that blocks the strand instead delays the rollback until it
returns; set `rollbackDeadline` as well, and the two deadlines together bound
startup:

<!-- example: StartupFailure.h#deadline -->
```cpp
// A dependency that never answers: discovery waits until it is cancelled.
struct Discovery {};

inline folly::coro::movable_task<std::unique_ptr<Discovery>> discover() {
  co_await folly::coro::sleep(std::chrono::hours(1));
  co_return std::make_unique<Discovery>();
}

struct Stuck : di::Module<di::Bind<Discovery, Discovery, di::CoFn<&discover>>> {
};
```

<!-- example: StartupFailureTest.cpp#build_deadline -->
```cpp
auto result = co_await folly::coro::co_awaitTry(
    app.co_build({.buildDeadline = std::chrono::milliseconds(50)}));
```

```mermaid
gantt
  title Build deadline of 50 ms
  dateFormat x
  axisFormat %L ms
  section Discovery
  waiting (cancelled at the deadline) :d1, 0, 50ms
  rollback (duration illustrative)    :d2, after d1, 5ms
```

**What you get:** `co_build` throws `di::StartupError` whose primary error is
`di::DeadlineExceeded` (`StartupFailure.DeadlineFailsTheBuild`). With
`rollbackDeadline` or `teardownDeadline` set, a rollback or teardown that runs
past it aborts the process and names the steps still running: destructors
cannot be cancelled, and a hung shutdown is worse than a crash. Without them, a
rollback or teardown waits as long as its steps take.

### Example: Find the slow dependency

`di::HangDetector` reports any node step running longer than a threshold, from
its own timer thread, without stopping anything:

<!-- example: StartupFailure.h#slow -->
```cpp
// Slow but not stuck: a warm-up that takes longer than it should.
struct WarmCache {};

inline folly::coro::movable_task<std::unique_ptr<WarmCache>> warmUp() {
  co_await folly::coro::sleep(std::chrono::milliseconds(200));
  co_return std::make_unique<WarmCache>();
}

struct Feed {
  explicit Feed(WarmCache&) {}
};

struct Slow : di::Module<
                  di::Bind<WarmCache, WarmCache, di::CoFn<&warmUp>>,
                  di::Bind<Feed, Feed, di::Ctor<WarmCache&>>> {};
```

<!-- example: StartupFailureTest.cpp#hang_detector -->
```cpp
auto detector = std::make_shared<di::HangDetector>(
    milliseconds(50), [reports, mutex](const di::HangReport& report) {
      std::lock_guard lock(*mutex);
      for (const di::HangStep& step : report.steps) {
        reports->push_back(step);
      }
    });
di::Container<failing::Slow> app;
co_await app.co_build({.observer = detector});
```

```mermaid
gantt
  title Hang report after 50 ms
  dateFormat x
  axisFormat %L ms
  section WarmCache
  warmUp           :w1, 0, 200ms
  section Feed
  waiting          :f1, 0, 200ms
  section HangDetector
  report WarmCache :milestone, h1, 50, 0ms
```

**What you get:** one report naming `failing::WarmCache`
that lists `failing::Feed` as waiting on it
(`StartupFailure.HangDetectorNamesTheSlowNode`).

## Next

- [Per-request and per-account state](05-scopes.md)
- [Back to the overview](../README.md)
