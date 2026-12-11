# Wire up your first service

A service is a handful of objects that need each other: a handler needs a store
and a clock. With `facebook::di` each class says what it needs, one module says
which implementation serves each interface, and the container builds them in
the right order. This guide builds the smallest such service.

### Example: Classes ask for what they need

`Handler` takes its collaborators in a `Deps` struct, by reference. It never
creates a store or looks one up; whoever builds it decides which store it gets.

<!-- example: FirstService.h#classes -->
```cpp
struct IClock {
  virtual ~IClock() = default;
  virtual std::int64_t nowMs() const = 0;
};

struct IStore {
  virtual ~IStore() = default;
  virtual std::string get(std::string_view key) const = 0;
};

// What the handler needs, by reference: it never creates or looks up its
// collaborators.
struct HandlerDeps {
  IStore& store;
  IClock& clock;
};

class Handler {
 public:
  using Deps = HandlerDeps;
  explicit Handler(HandlerDeps deps) : store_(deps.store), clock_(deps.clock) {}

  std::string handle(std::string_view key) const {
    return store_.get(key) + " @" + std::to_string(clock_.nowMs());
  }

 private:
  IStore& store_;
  IClock& clock_;
};
```

The implementations are ordinary classes:

<!-- example: FirstService.h#impls -->
```cpp
struct SystemClock : IClock {
  std::int64_t nowMs() const override {
    return 1700000000000;
  }
};

struct MemoryStore : IStore {
  std::string get(std::string_view key) const override {
    auto it = values_.find(std::string(key));
    return it == values_.end() ? "" : it->second;
  }

 private:
  std::map<std::string, std::string> values_{{"greeting", "hello"}};
};
```

A module binds each interface to its implementation. `di::Ctor<>` says a class
is built with no dependencies; `Handler` needs no modifier, because its `Deps`
struct already says what it needs. The `using Deps` line is optional: a class
whose constructor takes one aggregate (`Handler(HandlerDeps)` or
`Handler(const HandlerDeps&)`) is read the same way. `di::SyncOnly` declares that nothing here
starts asynchronously, which enables the plain `build()`.

<!-- example: FirstService.h#module -->
```cpp
struct App : di::Module<
                 di::Bind<IClock, SystemClock, di::Ctor<>>,
                 di::Bind<IStore, MemoryStore, di::Ctor<>>,
                 di::Bind<Handler, Handler>,
                 di::SyncOnly> {};
```

The library derives this graph from the module (each box is a key and the
implementation serving it; arrows point at dependencies):

<!-- graph: first.App -->
```mermaid
graph BT
  n0["first::IClock<br/>first::SystemClock"]
  n1["first::IStore<br/>first::MemoryStore"]
  n2["first::Handler<br/>first::Handler"]
  n2 --> n1
  n2 --> n0
```

**What you get:** every key is served by one object per container
(`FirstService.OneObjectPerKey`).

### Example: Build the container and use it

One `.cpp` file, the module's *owner TU*, instantiates the container. It is the
only file that compiles the recipes and checks the graph:

<!-- example: FirstServiceTest.cpp#owner -->
```cpp
#include <di/ContainerImpl.h>

template class facebook::di::Container<first::App>;
```

Then build it and ask for what you need:

<!-- example: FirstServiceTest.cpp#main -->
```cpp
di::Container<first::App> app;
app.build();
std::string reply = app.get<first::Handler>().handle("greeting");
```

`build()` constructs every object dependencies-first, one after another. The
order was computed when the owner TU compiled, so at runtime it is a loop over
a constant table:

```mermaid
sequenceDiagram
  participant Main
  participant Container
  Main->>Container: build()
  Container->>Container: construct SystemClock
  Container->>Container: construct MemoryStore
  Container->>Container: construct Handler(store, clock)
  Main->>Container: get#lt;Handler#gt;()
  Container-->>Main: Handler& (one slot read)
```

**What you get:** `reply` is `"hello @1700000000000"`
(`FirstService.HandlerGetsItsDependencies`), and the objects are built in the
order shown (`FirstService.BuildsInTheComputedOrder`).

### Example: Use the container from other files

Every other file includes only the module's header. The header declares the
container instantiation as `extern`:

<!-- example: FirstService.h#extern -->
```cpp
extern template class facebook::di::Container<first::App>;
```

so a file that only holds the container and calls `get<T>()` pays to parse the
keys, not to compile the recipes or check the graph:

<!-- example: FirstServiceHolder.cpp#holder -->
```cpp
#include <di/docs/examples/FirstService.h>

std::string greet(facebook::di::Container<first::App>& app) {
  return app.get<first::Handler>().handle("greeting");
}
```

```mermaid
flowchart LR
  H["FirstService.h<br/>interfaces, impls, module"]
  O["Owner TU<br/>includes ContainerImpl.h<br/>checks the graph, generates the build"]
  U["Holder TU<br/>parses the keys only"]
  H --> O
  H --> U
  U -. "links against" .-> O
```

**What you get:** `greet` serves the same handler as the owner TU
(`FirstService.HolderReadsWithoutTheRecipes`).

## If you forget a binding

Leave out the store binding and the owner TU stops compiling. The message names
the missing key, who needs it, the path from what you asked for, and the fix:

<!-- golden: docs_first_unbound -->
```text
di: no binding for `di_diag_test::IStore` (required by `di_diag_test::Handler`)
  path: `di_diag_test::Handler` -> `di_diag_test::IStore`
  fix:  add `di::Bind<di_diag_test::IStore, Impl>` to a module of `di_diag_test::App`, or `di::Instance<di_diag_test::IStore>`
```

```mermaid
flowchart LR
  Handler["Handler"] --> IStore["IStore<br/>(no binding)"]
  Handler --> IClock["IClock<br/>SystemClock"]
  style IStore stroke-dasharray: 5 5
```

No binary with this wiring can be built, so the mistake never reaches a host.

## Next

- [Grow it into modules owned by different teams](02-modules.md)
- [Back to the overview](../README.md)
