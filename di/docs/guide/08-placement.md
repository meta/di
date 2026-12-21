# Run work off the strand

By default every constructor and every coroutine resumption of a container runs
on one strand, one at a time. That keeps constructors written for a
single-threaded startup correct. Three modifiers move a node elsewhere when
that is what it needs.

| Modifier | Where the node runs |
|---|---|
| `di::On<E>` | its whole lifecycle (constructor, cleanup, destructor) on executor node `E`, still one at a time with the rest |
| `di::Parallel` | its constructor and destructor on the strand's parent executor, concurrently with others: it declares them thread-safe |
| `di::Blocking` | its constructor and destructor on a small pool the container owns, for code that blocks |

Async work has one more knob: `BuildOptions::maxConcurrentAsync` (default 64)
caps how many async factories and cleanups are in flight at once, on the strand
or off it.

### Example: A listener built on its event loop

<!-- example: Placement.h#on -->
```cpp
// The event loop is a node like any other; it is an executor, so other nodes
// can be placed on it.
class IoLoop : public folly::ScopedEventBaseThread {
 public:
  IoLoop() = default;
};

// A listener must be created and destroyed on its loop's thread.
class Listener {
 public:
  Listener(IoLoop& io, const Events& events) : io_(io), events_(events) {
    events_.add(onLoop() ? "built on the loop" : "built off the loop");
  }
  ~Listener() {
    events_.add(onLoop() ? "destroyed on the loop" : "destroyed off the loop");
  }

 private:
  bool onLoop() const {
    return io_.getEventBase()->isInEventBaseThread();
  }
  IoLoop& io_;
  Events events_;
};

struct NetworkModule : di::Module<
                           di::Instance<Events>,
                           di::Bind<IoLoop, IoLoop, di::Ctor<>>,
                           di::Bind<
                               Listener,
                               Listener,
                               di::Ctor<IoLoop&, const Events&>,
                               di::On<IoLoop>>> {};
```

`Listener` has two edges to the loop: it requests it, and it runs on it.

<!-- graph: placement.NetworkModule -->
```mermaid
graph BT
  n1["placement::IoLoop<br/>placement::IoLoop"]
  n2["placement::Listener<br/>placement::Listener"]
  n3["placement::Events<br/>placement::Events"]
  n2 --> n1
  n2 --> n3
```

```mermaid
sequenceDiagram
  participant S as Container strand
  participant L as IoLoop thread
  S->>S: construct IoLoop
  S->>L: construct Listener on the loop
  L-->>S: Listener ready
```

**What you get:** the listener is built and destroyed on the loop's thread
(`Placement.OnBuildsOnTheLoop`). Placing a node on something that is not an
executor does not compile:

<!-- golden: on_not_an_executor -->
```text
di: `di::On<di_diag_test::I<0>>` needs an executor, but `di_diag_test::I<0>` is not a `folly::Executor`
  fix:  bind `di_diag_test::I<0>` to a type that derives from `folly::Executor`, or remove the `di::On`
```

### Example: A blocking legacy constructor

<!-- example: Placement.h#blocking -->
```cpp
// A legacy client whose constructor blocks on the network. di::Blocking runs
// it on a small pool owned by the container, so it does not hold up the
// strand that resumes everyone else.
class LegacyClient {
 public:
  explicit LegacyClient(const Events& events) : events_(events) {
    std::this_thread::sleep_for(std::chrono::milliseconds(60));
    events_.add("legacy client connected");
  }
  ~LegacyClient() {
    events_.add(
        folly::getCurrentThreadName().value_or("").starts_with("di-blocking")
            ? "legacy client closed on the pool"
            : "legacy client closed off the pool");
  }

 private:
  Events events_;
};

struct Metrics {};

inline folly::coro::movable_task<std::unique_ptr<Metrics>> connectMetrics(
    const Events& events) {
  co_await folly::coro::sleep(std::chrono::milliseconds(5));
  events.add("metrics connected");
  co_return std::make_unique<Metrics>();
}

struct LegacyModule
    : di::Module<
          di::Instance<Events>,
          di::Bind<
              LegacyClient,
              LegacyClient,
              di::Ctor<const Events&>,
              di::Blocking>,
          di::Bind<Metrics, Metrics, di::CoFn<&connectMetrics>>> {};
```

<!-- graph: placement.LegacyModule -->
```mermaid
graph BT
  n1["placement::LegacyClient<br/>placement::LegacyClient"]
  n2["placement::Metrics<br/>placement::Metrics"]
  n3["placement::Events<br/>placement::Events"]
  n1 --> n3
  n2 --> n3
```

```mermaid
gantt
  title Blocking constructor off the strand
  dateFormat x
  axisFormat %L ms
  section Blocking pool
  LegacyClient constructor (sleeps) :b1, 0, 60ms
  section Strand
  connectMetrics resumes, done      :s1, 0, 5ms
```

**What you get:** the metrics connection finishes while the legacy constructor
is still blocking, and the client's destructor runs on the pool too
(`Placement.BlockingConstructorDoesNotHoldUpOthers`). On the strand, that
constructor would have delayed every resumption behind it.

## Next

- [Enforce architecture rules](09-policies.md)
- [Back to the overview](../README.md)
