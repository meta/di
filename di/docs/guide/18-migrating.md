# Migrate from boost.di and from folly::Singleton

You need clang >= 21 with `-std=gnu++20`, and folly.

## From boost.di

| boost.di | facebook::di |
|---|---|
| `make_injector(bind<I>().to<Impl>(), ...)` | `struct M : di::Module<di::Bind<I, Impl>, ...> {};` |
| one injector type per call site, no linkage | one named module type, declared in a header |
| `shared_config` / `extension::shared` singletons, one per injector *type* | one object per key per container instance |
| `named = "x"` | `di::Named<I, "x">` |
| `static_assert(is_creatable<...>)` | automatic: every request is checked, with its path |
| constructor deduction | aggregates, `using Deps`, or a constructor taking one Deps aggregate; explicit `di::Ctor`, `di::Fn`, `di::CoFn`; opt-in `di::Probe` |
| a mocking provider: unbound interfaces become mocks | `di::testing::MockUnbound` in a test base |
| no async construction or teardown | `di::CoFn`, `co_cleanup`, `di::Background`, ordered concurrent teardown |

### Example: Bindings become a module

boost.di builds an injector from bindings at a call site:

<!-- sketch -->
```cpp
auto injector = boost::di::make_injector(
    boost::di::bind<IStore>().to<SqlStore>(),
    boost::di::bind<IClock>().to<SystemClock>());
```

The same bindings as a named module, declared once in a header and owned by one
`.cpp` file:

<!-- example: Migrating.h#bindings -->
```cpp
// boost.di's bind<I>().to<Impl>() entries become a module, one Bind each.
struct IStore {
  virtual ~IStore() = default;
};
struct SqlStore : IStore {};
struct IClock {
  virtual ~IClock() = default;
};
struct SystemClock : IClock {};

struct StorageModule : di::Module<
                           di::Bind<IStore, SqlStore, di::Ctor<>>,
                           di::Bind<IClock, SystemClock, di::Ctor<>>> {};
```

<!-- graph: migrate.StorageModule -->
```mermaid
graph BT
  n0["migrate::IStore<br/>migrate::SqlStore"]
  n1["migrate::IClock<br/>migrate::SystemClock"]
```

**What you get:** a module type that any number of containers, tests and units
can include; each container has its own objects, so tests never share state.

### Example: Deps structs of any width

boost.di value-initializes the fields of an aggregate past the tenth without a
diagnostic, so the `shared_ptr` fields of a wide `Deps` struct silently stay
null. Here every field is injected, and a field that cannot be injected is a
compile error:

<!-- example: Migrating.h#wide_deps -->
```cpp
// A Deps struct of any width: every field is injected. (boost.di leaves the
// shared_ptr fields past the tenth null.)
template <int K>
struct IService {
  virtual ~IService() = default;
};
template <int K>
struct Service : IService<K> {};

struct WideDeps {
  std::shared_ptr<IService<0>> s0;
  std::shared_ptr<IService<1>> s1;
  std::shared_ptr<IService<2>> s2;
  std::shared_ptr<IService<3>> s3;
  std::shared_ptr<IService<4>> s4;
  std::shared_ptr<IService<5>> s5;
  std::shared_ptr<IService<6>> s6;
  std::shared_ptr<IService<7>> s7;
  std::shared_ptr<IService<8>> s8;
  std::shared_ptr<IService<9>> s9;
  std::shared_ptr<IService<10>> s10;
  std::shared_ptr<IService<11>> s11;
};

class Gateway {
 public:
  using Deps = WideDeps;
  explicit Gateway(WideDeps deps) : last_(std::move(deps.s11)) {}
  const IService<11>* last() const {
    return last_.get();
  }

 private:
  std::shared_ptr<IService<11>> last_;
};
```

<!-- graph: migrate.GatewayModule -->
```mermaid
graph BT
  n0["migrate::IService#lt;0#gt;<br/>migrate::Service#lt;0#gt;"]
  n1["migrate::IService#lt;1#gt;<br/>migrate::Service#lt;1#gt;"]
  n2["migrate::IService#lt;2#gt;<br/>migrate::Service#lt;2#gt;"]
  n3["migrate::IService#lt;3#gt;<br/>migrate::Service#lt;3#gt;"]
  n4["migrate::IService#lt;4#gt;<br/>migrate::Service#lt;4#gt;"]
  n5["migrate::IService#lt;5#gt;<br/>migrate::Service#lt;5#gt;"]
  n6["migrate::IService#lt;6#gt;<br/>migrate::Service#lt;6#gt;"]
  n7["migrate::IService#lt;7#gt;<br/>migrate::Service#lt;7#gt;"]
  n8["migrate::IService#lt;8#gt;<br/>migrate::Service#lt;8#gt;"]
  n9["migrate::IService#lt;9#gt;<br/>migrate::Service#lt;9#gt;"]
  n10["migrate::IService#lt;10#gt;<br/>migrate::Service#lt;10#gt;"]
  n11["migrate::IService#lt;11#gt;<br/>migrate::Service#lt;11#gt;"]
  n12["migrate::Gateway<br/>migrate::Gateway"]
  n12 --> n0
  n12 --> n1
  n12 --> n2
  n12 --> n3
  n12 --> n4
  n12 --> n5
  n12 --> n6
  n12 --> n7
  n12 --> n8
  n12 --> n9
  n12 --> n10
  n12 --> n11
```

**What you get:** the twelfth field is the container's `IService<11>`
(`Migrating.EveryFieldOfAWideDepsIsInjected`).

### Migrating a module step by step

1. Write the module header: the interfaces, forward-declared impls, the module,
   and `extern template class facebook::di::Container<M>;`.
2. Write its owner `.cpp` file: include `ContainerImpl.h` and the impl headers,
   and `template class facebook::di::Container<M>;`. Fix what it reports; every
   error names its fix.
3. Replace the injector at the composition root with `di::Container<M>`, then
   `build()`, or `co_build()` once anything is async.
4. Replace test fixtures with a `di::testing::TestBase` (see
   [unit tests](10-unit-tests.md)); `di::testing::MockUnbound` mocks every
   interface the module reads but does not bind, as a mocking provider did.

## From folly::Singleton

| folly::Singleton | facebook::di |
|---|---|
| `folly::Singleton<T> s;` registered at static initialization | a `di::Bind` in the composition root's module |
| `Singleton<T>::try_get()` anywhere | `T&` (or `std::shared_ptr<T>`) in the constructor of whoever needs it |
| eager or lazy creation, decided per singleton | built in dependency order before you serve; `di::LazyContainer` for lazy |
| vault destruction, reverse creation order | teardown in reverse dependency order, async cleanup awaited |
| one per process; tests reset the vault | one per container; each test builds its own |

### Example: A former singleton

A class that called `folly::Singleton<ConfigSource>::try_get()` asks for the
config source in its constructor instead, and the composition root binds it:

<!-- example: Migrating.h#singleton_after -->
```cpp
// A former folly::Singleton<ConfigSource> becomes a binding in the
// composition root, and its users ask for it in their constructors.
struct IConfigSource {
  virtual ~IConfigSource() = default;
  virtual std::string get(const std::string& key) const = 0;
};
struct ConfigSource : IConfigSource {
  std::string get(const std::string& key) const override {
    return key + "=1";
  }
};

class FeatureFlags {
 public:
  explicit FeatureFlags(IConfigSource& config) : config_(config) {}
  bool enabled(const std::string& name) const {
    return config_.get(name) == name + "=1";
  }

 private:
  IConfigSource& config_;
};

struct AppModule
    : di::Module<
          di::Bind<IConfigSource, ConfigSource, di::Ctor<>>,
          di::Bind<FeatureFlags, FeatureFlags, di::Ctor<IConfigSource&>>,
          di::SyncOnly> {};
```

<!-- graph: migrate.AppModule -->
```mermaid
graph BT
  n0["migrate::IConfigSource<br/>migrate::ConfigSource"]
  n1["migrate::FeatureFlags<br/>migrate::FeatureFlags"]
  n1 --> n0
```

**What you get:** feature flags read the bound config source
(`Migrating.FormerSingletonIsAnInjectedDependency`). Migrate one singleton at a
time: start at the leaves (singletons that use no other singletons) and move
up, so every migrated class only asks for injected dependencies.

## Next

- [Back to the overview](../README.md)
