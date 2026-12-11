# Unit-test a class with everything else mocked

The usual way to unit-test a class is to hand-build it with mocks for every
collaborator, and to repeat that wiring in every test file. With
`facebook::di` a team defines one *test base* for a module: a container in
which every key that has a mock starts as its mock. Each test then switches on the real code
it is testing, and nothing is shared between tests.

```mermaid
classDiagram
  class MessagingModule {
    production bindings
  }
  class MessagingTestBase {
    keys with a MockFor start mocked
    one real and one mock builder per key
  }
  class TestContainer {
    fresh per test
    real() mock() strict()
    override() overrideType() provide()
    get()
  }
  MessagingTestBase --> MessagingModule : wraps
  TestContainer --> MessagingTestBase : one per test
```

### Example: The test base

The production module:

<!-- example: UnitTests.h#production -->
```cpp
// Production code: the deduper under test, and what it uses.
struct IMessageStore {
  virtual ~IMessageStore() = default;
  virtual bool hasMessage(int id) const = 0;
};
struct MessageStore : IMessageStore {
  bool hasMessage(int id) const override {
    return id % 2 == 0;
  }
};

struct IClock {
  virtual ~IClock() = default;
  virtual int nowSeconds() const = 0;
};
struct SystemClock : IClock {
  int nowSeconds() const override {
    return 100;
  }
};

struct IDeduper {
  virtual ~IDeduper() = default;
  virtual bool isDuplicate(int id) const = 0;
};
struct DeduperDeps {
  IMessageStore& store;
  IClock& clock;
};
class Deduper : public IDeduper {
 public:
  using Deps = DeduperDeps;
  explicit Deduper(DeduperDeps deps) : store_(deps.store) {}
  bool isDuplicate(int id) const override {
    return store_.hasMessage(id);
  }

 private:
  IMessageStore& store_;
};

struct MessagingModule : di::Module<
                             di::Bind<IMessageStore, MessageStore, di::Ctor<>>,
                             di::Bind<IClock, SystemClock, di::Ctor<>>,
                             di::Bind<IDeduper, Deduper>> {};
```

<!-- graph: unit.MessagingModule -->
```mermaid
graph BT
  n0["unit::IMessageStore<br/>unit::MessageStore"]
  n1["unit::IClock<br/>unit::SystemClock"]
  n2["unit::IDeduper<br/>unit::Deduper"]
  n2 --> n0
  n2 --> n1
```

A mock for each interface that should start mocked, and the base. Keys
without a `MockFor` start real; `di::testing::Real<...>` makes a mocked key
start real, here the class under test:

<!-- example: UnitTests.h#mocks -->
```cpp
struct MockMessageStore : IMessageStore {
  MOCK_METHOD(bool, hasMessage, (int), (const, override));
};
```

<!-- example: UnitTests.h#mock_for -->
```cpp
template <>
struct facebook::di::testing::MockFor<unit::IMessageStore> {
  using type = unit::MockMessageStore;
};
```

<!-- example: UnitTests.h#base -->
```cpp
// Every key starts as its mock (when it has one); the class under test is
// real. One owner TU precompiles both builders for every key.
struct MessagingTestBase
    : di::testing::TestBase<MessagingModule, di::testing::Real<IDeduper>> {};
```

One `.cpp` file precompiles the base, so test files compile in the time it
takes to parse its keys:

<!-- example: UnitTestsTest.cpp#owner -->
```cpp
#include <di/testing/TestContainerImpl.h>

template class facebook::di::testing::TestContainer<unit::MessagingTestBase>;
```

**What you get:** a container per test, built on first use, in which
`IMessageStore` is a `MockMessageStore`, `IClock`, which has no mock, is the
real clock, and `IDeduper` is the real deduper
(`DeduperTest.KeysWithAMockStartMocked`).

### Example: Expect a call on a mock

<!-- example: UnitTestsTest.cpp#mock_test -->
```cpp
TEST(DeduperTest, DuplicateWhenTheStoreHasIt) {
  di::testing::TestContainer<unit::MessagingTestBase> c;
  EXPECT_CALL(c.mock<unit::IMessageStore>(), hasMessage(7))
      .WillOnce(Return(true));
  EXPECT_TRUE(c.get<unit::IDeduper>().isDuplicate(7));
}
```

```mermaid
flowchart BT
  Deduper["IDeduper: Deduper (real)"] --> Store["IMessageStore: MockMessageStore"]
  Deduper --> Clock["IClock: SystemClock (no mock, real)"]
```

**What you get:** the deduper receives the same mock the test configured
(`DeduperTest.DuplicateWhenTheStoreHasIt`).

### Example: Run the real dependency instead

`real<I>()` switches one key to its precompiled production recipe; nothing is
compiled in the test file:

<!-- example: UnitTestsTest.cpp#real_test -->
```cpp
TEST(DeduperTest, WithTheRealStore) {
  di::testing::TestContainer<unit::MessagingTestBase> c;
  c.real<unit::IMessageStore>();
  EXPECT_TRUE(c.get<unit::IDeduper>().isDuplicate(2));
  EXPECT_FALSE(c.get<unit::IDeduper>().isDuplicate(3));
}
```

```mermaid
flowchart BT
  Deduper["IDeduper: Deduper (real)"] --> Store["IMessageStore: MessageStore (real)"]
  Deduper --> Clock["IClock: SystemClock (real)"]
```

**What you get:** the real store answers (`DeduperTest.WithTheRealStore`).

### Example: Fail on calls nobody expected

`strict<I>()` makes the mock a `StrictMock`:

<!-- example: UnitTestsTest.cpp#strict_test -->
```cpp
TEST(DeduperTest, StrictStoreRejectsUnexpectedCalls) {
  di::testing::TestContainer<unit::MessagingTestBase> c;
  c.strict<unit::IMessageStore>();
  auto& deduper = c.get<unit::IDeduper>();
  EXPECT_NONFATAL_FAILURE(
      deduper.isDuplicate(1), "Uninteresting mock function call");
}
```

```mermaid
sequenceDiagram
  participant T as Test
  participant D as Deduper
  participant M as StrictMock store
  T->>D: isDuplicate(1)
  D->>M: hasMessage(1)
  M-->>T: failure: uninteresting call
```

**What you get:** the unexpected call fails the test
(`DeduperTest.StrictStoreRejectsUnexpectedCalls`).

### Example: Test a request scope on its own

A scope is tested as a base of its own, against the module that declares it.
Its seeds become Instances the test provides, and every key it reads from the
enclosing container starts as its mock:

<!-- example: UnitTests.h#scope_base -->
```cpp
struct RequestTestBase
    : di::testing::
          TestBase<scopes::RequestScope, di::testing::Parent<scopes::App>> {};
```

<!-- example: UnitTestsTest.cpp#scope_test -->
```cpp
di::testing::TestContainer<unit::RequestTestBase> c;
c.provide(scopes::Request{.user = 7});
ON_CALL(c.mock<scopes::IStore>(), profile(7))
    .WillByDefault(Return("mocked profile 7"));
EXPECT_EQ(c.get<scopes::RequestHandler>().handle(), "mocked profile 7");
```

```mermaid
flowchart BT
  Handler["RequestHandler (real)"] --> Request["Request: provided by the test"]
  Handler --> Store["IStore: read from the app, mocked"]
```

**What you get:** the handler reads the user from the provided request and the
profile from the mocked store (`RequestTest.HandlerReadsTheMockedStore`).

### Mock what no module binds

A module that reads other teams' interfaces is tested on its own by mocking
what it requests but does not bind. Add `di::testing::MockUnbound` to its test
base: each such key starts as its mock, and a test overrides it like any other
key. A key without a `MockFor` fails at its first use until the test overrides
it.

<!-- sketch -->
```cpp
// HandlerModule binds IHandler, which reads IStore; nothing binds IStore.
struct HandlerTestBase : di::testing::TestBase<
                             HandlerModule,
                             di::testing::Real<IHandler>,
                             di::testing::MockUnbound> {};

di::testing::TestContainer<HandlerTestBase> c;
EXPECT_CALL(c.mock<IStore>(), load(3)).WillOnce(Return("mocked"));
EXPECT_EQ(c.get<IHandler>().handle(), "mocked");
```

The unbound keys are found from the bindings' recipes, so every file that
includes the test base's header needs each impl's definition, not only its
declaration: include the impl headers in the test base's header.

## Next

- [Run production wiring with fakes](11-harness.md)
- [Back to the overview](../README.md)
