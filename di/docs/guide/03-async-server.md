# Start a server with async initialization

A server's startup is mostly waiting: connecting, fetching, warming. With
`facebook::di` each of those is an async factory (`di::CoFn`) that the container
starts as soon as its dependencies are ready, and teardown awaits whatever
cleanup a node needs, in reverse dependency order. Every node goes through the
same states:

```mermaid
stateDiagram-v2
  [*] --> Waiting
  Waiting --> Building: every dependency Ready
  Waiting --> NotStarted: the build failed or was cancelled first
  Building --> Ready: constructor or factory returned
  Building --> Failed: it threw, or startup was cancelled
  Ready --> Draining: every dependent destroyed (shutdown or rollback)
  Draining --> CleaningUp: its di#58;#58;Background joined
  CleaningUp --> Destroyed: co_cleanup finished, destructor ran
  NotStarted --> [*]
  Failed --> [*]
  Destroyed --> [*]
```

### Example: An async factory and an async cleanup

The database connects with a coroutine, and flushes with folly's `co_cleanup`
customization point before it is destroyed:

<!-- example: AsyncServer.h#database -->
```cpp
// Connecting is a remote call, so the database comes from an async factory.
// Its teardown flushes asynchronously too: folly's co_cleanup customization,
// which the container awaits before running the destructor.
class Database {
 public:
  explicit Database(Events events) : events_(std::move(events)) {}
  ~Database() {
    events_.add("~Database");
  }

  friend folly::coro::now_task<void> tag_invoke(
      folly::coro::co_cleanup_fn,
      Database&& self) {
    co_await folly::coro::sleep(std::chrono::milliseconds(1));
    self.events_.add("Database flushed");
  }

 private:
  Events events_;
};

inline folly::coro::movable_task<std::unique_ptr<Database>> connectDatabase(
    const Events& events) {
  co_await folly::coro::sleep(std::chrono::milliseconds(5));
  events.add("Database connected");
  co_return std::make_unique<Database>(events);
}
```

`di::CoFn<&connectDatabase>` binds it; the factory's parameters are injected
exactly like a constructor's.

<!-- graph: server.ServerModule -->
```mermaid
graph BT
  n1["server::Database<br/>server::Database"]
  n2["server::CacheRefresher<br/>server::CacheRefresher"]
  n3["server::Server<br/>server::Server"]
  n4["server::Events<br/>server::Events"]
  n1 --> n4
  n2 --> n1
  n2 --> n4
  n3 --> n1
  n3 --> n2
  n3 --> n4
```

**What you get:** the server is built only after the database connected, and
torn down before the database flushes (`AsyncServer.ServeThenTearDown`).

### Example: A background loop owned by its node

A long-running loop belongs to the node that starts it. A node that asks for
`di::Background&` gets its own scope for such work; the container cancels and
joins it before destroying the node, so a loop can never outlive the object it
uses.

<!-- example: AsyncServer.h#refresher -->
```cpp
// A background loop owned by its node: started in the constructor, cancelled
// and joined by the container before the node is destroyed.
class CacheRefresher {
 public:
  CacheRefresher(Database&, const Events& events, di::Background& background)
      : events_(events) {
    background.add(loop(events));
  }
  ~CacheRefresher() {
    events_.add("~CacheRefresher");
  }

 private:
  static folly::coro::movable_task<void> loop(Events events) {
    while (true) {
      ++events.state->refreshes;
      co_await folly::coro::sleep(std::chrono::milliseconds(1));
    }
  }
  Events events_;
};
```

```mermaid
sequenceDiagram
  participant C as Container
  participant R as CacheRefresher
  participant B as its Background
  C->>R: construct(database, events, background)
  R->>B: add(loop)
  Note over B: loop runs while the server serves
  C->>B: teardown: cancel and join
  B-->>C: loop exited
  C->>R: destroy
```

**What you get:** the loop runs while the server is up and never again after
teardown (`AsyncServer.BackgroundLoopStopsAtTeardown`).

### Example: Serve, then tear down on every path

The module puts it together:

<!-- example: AsyncServer.h#module -->
```cpp
class Server {
 public:
  Server(Database&, CacheRefresher&, const Events& events) : events_(events) {
    events_.add("Server ready");
  }
  ~Server() {
    events_.add("~Server");
  }
  std::string serve() const {
    return "serving";
  }

 private:
  Events events_;
};

struct ServerModule
    : di::Module<
          di::Instance<Events>,
          di::Bind<Database, Database, di::CoFn<&connectDatabase>>,
          di::Bind<
              CacheRefresher,
              CacheRefresher,
              di::Ctor<Database&, const Events&, di::Background&>>,
          di::Bind<
              Server,
              Server,
              di::Ctor<Database&, CacheRefresher&, const Events&>>> {};
```

`di::co_withBuilt` builds the container, runs your body, and awaits teardown on
every exit path, including an exception from the body:

<!-- example: AsyncServerTest.cpp#serve -->
```cpp
di::Container<server::ServerModule> app{di::provide(events)};
std::string reply = co_await di::co_withBuilt(
    app, di::BuildOptions{}, [&]() -> folly::coro::movable_task<std::string> {
      co_return app.get<server::Server>().serve();
    });
```

Teardown runs dependents first: each node's cleanup sees every dependent
already destroyed and every dependency still alive.

```mermaid
sequenceDiagram
  participant C as Container
  C->>C: destroy Server
  C->>C: join CacheRefresher's loop, destroy CacheRefresher
  C->>C: await co_cleanup(Database): flush
  C->>C: destroy Database
```

**What you get:** `reply` is `"serving"`, and the recorded teardown is exactly
that order (`AsyncServer.ServeThenTearDown`). A body that throws still tears
everything down before the exception reaches you
(`AsyncServer.FailingBodyStillTearsDown`).

### Example: Stop while starting

A shutdown can arrive while the server is still starting. `co_build` follows
the caller's cancellation token: wire your SIGTERM handler to a
`folly::CancellationSource`, and cancelling it stops the build:

<!-- example: AsyncServerTest.cpp#cancel -->
```cpp
folly::CancellationSource shutdown;
auto [built, cancelled] = co_await folly::coro::collectAll(
    folly::coro::co_awaitTry(
        folly::coro::co_withCancellation(
            shutdown.getToken(), app.co_build())),
    [&]() -> folly::coro::now_task<void> {
      // What a SIGTERM handler does.
      shutdown.requestCancellation();
      co_return;
    }());
```

```mermaid
sequenceDiagram
  participant S as SIGTERM handler
  participant B as co_build
  participant D as connectDatabase
  B->>D: start: awaits the network
  S->>B: requestCancellation()
  B->>D: cancel
  B->>B: roll back whatever was built
  B-->>B: throw di::StartupError (empty failingKey)
```

**What you get:** `co_build` throws `di::StartupError` with an empty
`failingKey`, because no node failed, and the server is never constructed
(`AsyncServer.CancelledStartupRollsBack`).

## Next

- [When startup fails](04-startup-failure.md)
- [Back to the overview](../README.md)
