# Per-request and per-account state

Some objects live as long as the process; others only as long as a request, or
an account's session. A *scope* is a group of bindings built from a few seed
values and torn down when its owner is done with it. Scope objects may use the
enclosing container's objects; the reverse is a compile error.

### Example: One handler per request

The store lives as long as the process:

<!-- example: Scopes.h#service -->
```cpp
// Long-lived: one per process.
struct IStore {
  virtual ~IStore() = default;
  virtual std::string profile(int user) const = 0;
};
struct Store : IStore {
  std::string profile(int user) const override {
    return "profile " + std::to_string(user);
  }
};
```

A request scope is seeded with the request and builds a handler for it:

<!-- example: Scopes.h#request -->
```cpp
// Short-lived: one per request, built from the request and the process's
// store, and gone when the request is done.
struct Request {
  int user = 0;
};

class RequestHandler {
 public:
  RequestHandler(const Request& request, IStore& store)
      : request_(request), store_(store) {}
  std::string handle() const {
    return store_.profile(request_.user);
  }

 private:
  const Request& request_;
  IStore& store_;
};

struct RequestScope : di::Module<
                          di::Instance<Request>,
                          di::Bind<
                              RequestHandler,
                              RequestHandler,
                              di::Ctor<const Request&, IStore&>>> {};
using RequestFactory = di::ScopeFactory<RequestScope(Request)>;

struct App : di::Module<
                 di::Bind<IStore, Store, di::Ctor<>>,
                 di::Scope<RequestScope>,
                 di::SyncOnly> {};
```

<!-- graph: scopes.App -->
```mermaid
graph BT
  n0["scopes::IStore<br/>scopes::Store"]
  n1["di::ScopeFactory#lt;scopes::RequestScope(scopes::Request)#gt;<br/>scopes::RequestScope"]
  n1 --> n0
```

The container serves a `di::ScopeFactory` for each scope; entering it builds
the scope's objects, and leaving it (the returned object's destructor) tears
them down:

<!-- example: ScopesTest.cpp#enter -->
```cpp
auto& requests = app.get<scopes::RequestFactory>();
auto first = requests.enter(scopes::Request{.user = 1});
auto second = requests.enter(scopes::Request{.user = 2});
```

```mermaid
flowchart TB
  subgraph Process["Container#lt;App#gt;"]
    Store["IStore: Store"]
    subgraph R1["request user=1"]
      H1["RequestHandler"]
    end
    subgraph R2["request user=2"]
      H2["RequestHandler"]
    end
  end
  H1 --> Store
  H2 --> Store
```

**What you get:** each request gets its own handler over the shared store
(`Scopes.EachRequestGetsItsOwnHandler`). A sync scope of `di::Inline` bindings
is entered and left in a few hundred nanoseconds, with no allocation.

### Example: Requests inside an account session

Scopes nest. An account session lives across that account's requests, and each
request inside it sees the session, its own request, and the process's store:

<!-- example: Scopes.h#account -->
```cpp
// An account session lives across that account's requests; each request
// inside it sees the session, the request, and the process's store.
struct Account {
  int id = 0;
};

class Session {
 public:
  explicit Session(const Account& account) : account_(account.id) {}
  int account() const {
    return account_;
  }

 private:
  int account_;
};

class AccountRequestHandler {
 public:
  AccountRequestHandler(const Request& request, Session& session, IStore& store)
      : request_(request), session_(session), store_(store) {}
  std::string handle() const {
    return "account " + std::to_string(session_.account()) + ": " +
        store_.profile(request_.user);
  }

 private:
  const Request& request_;
  Session& session_;
  IStore& store_;
};

struct AccountRequestScope
    : di::Module<
          di::Instance<Request>,
          di::Bind<
              AccountRequestHandler,
              AccountRequestHandler,
              di::Ctor<const Request&, Session&, IStore&>>> {};
using AccountRequestFactory = di::ScopeFactory<AccountRequestScope(Request)>;

struct AccountScope : di::Module<
                          di::Instance<Account>,
                          di::Bind<Session, Session, di::Ctor<const Account&>>,
                          di::Scope<AccountRequestScope>> {};
using AccountFactory = di::ScopeFactory<AccountScope(Account)>;

struct AccountApp : di::Module<
                        di::Bind<IStore, Store, di::Ctor<>>,
                        di::Scope<AccountScope>,
                        di::SyncOnly> {};
```

<!-- example: ScopesTest.cpp#nested -->
```cpp
auto account = app.get<scopes::AccountFactory>().enter(scopes::Account{7});
auto request = account.get<scopes::AccountRequestFactory>().enter(
    scopes::Request{.user = 3});
```

```mermaid
flowchart TB
  subgraph Process["Container#lt;AccountApp#gt;"]
    Store["IStore: Store"]
    subgraph Account["account 7"]
      Session
      subgraph Request["request user=3"]
        Handler["AccountRequestHandler"]
      end
    end
  end
  Handler --> Session
  Handler --> Store
```

<!-- graph: scopes.AccountApp -->
```mermaid
graph BT
  n0["scopes::IStore<br/>scopes::Store"]
  n1["di::ScopeFactory#lt;scopes::AccountScope(scopes::Account)#gt;<br/>scopes::AccountScope"]
  n1 --> n0
```

**What you get:** the request's handler reports `account 7: profile 3`
(`Scopes.NestedRequestSeesItsAccountSession`).

## If a long-lived object asks for a short-lived one

A process-wide object holding a per-request one would keep it alive after its
request ended. That is a compile error, with three ways out:

<!-- golden: captive_dependency -->
```text
di: `di_diag_test::Cache` lives as long as `di_diag_test::App` but requests `di_diag_test::IRequestInfo`, which lives only in scope `di_diag_test::RequestScope`
  fix:  move `di_diag_test::Cache` into `di_diag_test::RequestScope`, pass what it needs from the scope as a method argument, or request `di::ScopeFactory<di_diag_test::RequestScope(di_diag_test::Request)>` and enter the scope
```

## Next

- [Create objects at runtime](06-runtime-objects.md)
- [Back to the overview](../README.md)
