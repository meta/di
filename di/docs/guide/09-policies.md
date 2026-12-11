# Enforce architecture rules

Layering rules usually live in a wiki page. With `di::Policies` they live in
the module, and the compiler checks every edge of the module tree against
them, scopes and every `di::Select` alternative included, at no runtime cost.

### Example: Handlers reach the database through a repository

A policy is a struct with a `consteval` predicate over one edge and the rule it
enforces:

<!-- example: Layers.h#policy -->
```cpp
// A layering rule, checked by the compiler on every edge of the module tree:
// handlers reach the database only through a repository.
struct HandlersUseRepositories {
  static consteval bool allows(const di::PolicyEdge& e) {
    return !(
        e.consumerImpl.ends_with("Handler") &&
        e.dependencyKey == "layers::IDb");
  }
  static constexpr std::string_view rule =
      "handlers reach the database through a repository";
};
```

A module lists it with `di::Policies`; every module that includes this one is
checked too:

<!-- example: Layers.h#layers -->
```cpp
struct IDb {
  virtual ~IDb() = default;
  virtual std::string query(std::string_view sql) const = 0;
};
struct Db : IDb {
  std::string query(std::string_view sql) const override {
    return std::string("rows for ") + std::string(sql);
  }
};

class UserRepository {
 public:
  explicit UserRepository(IDb& db) : db_(db) {}
  std::string user(int id) const {
    return db_.query("user " + std::to_string(id));
  }

 private:
  IDb& db_;
};

class ProfileHandler {
 public:
  explicit ProfileHandler(UserRepository& users) : users_(users) {}
  std::string handle(int id) const {
    return users_.user(id);
  }

 private:
  UserRepository& users_;
};

struct App
    : di::Module<
          di::Bind<IDb, Db, di::Ctor<>>,
          di::Bind<UserRepository, UserRepository, di::Ctor<IDb&>>,
          di::Bind<ProfileHandler, ProfileHandler, di::Ctor<UserRepository&>>,
          di::Policies<HandlersUseRepositories>,
          di::SyncOnly> {};
```

<!-- graph: layers.App -->
```mermaid
graph BT
  n0["layers::IDb<br/>layers::Db"]
  n1["layers::UserRepository<br/>layers::UserRepository"]
  n2["layers::ProfileHandler<br/>layers::ProfileHandler"]
  n1 --> n0
  n2 --> n1
```

```mermaid
flowchart BT
  ProfileHandler --> UserRepository --> IDb
  ProfileHandler -. "forbidden by the policy" .-> IDb
  linkStyle 2 stroke-dasharray: 5 5
```

**What you get:** the layered handler compiles and serves
(`Layers.LayeredHandlerCompilesAndServes`). A handler that asks for the
database directly does not compile, and the error quotes the rule:

<!-- golden: policy_violation -->
```text
di: `di_diag_test::Handler` requests `di_diag_test::IDb&` (bound to `di_diag_test::Db`), which policy `di_diag_test::HandlersDoNotTouchStorage` forbids: handlers reach storage through repositories
  fix:  change the dependency, or the policy
```

Each edge carries the consumer's key and implementation, the dependency's key
and implementation, the request as written, and its shape (`di::EdgeShape`),
so a policy can also forbid raw pointers or shared ownership across a layer.

## Next

- [Unit-test a class with everything else mocked](10-unit-tests.md)
- [Back to the overview](../README.md)
