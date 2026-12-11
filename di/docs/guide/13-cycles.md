# Untangle a dependency cycle

Two objects that need each other cannot both be built first. A runtime
container finds such a cycle when a request reaches it; here the owner TU does
not compile, and the message shows the whole loop:

<!-- golden: docs_cycle -->
```text
di: dependency cycle through `di_diag_test::SessionManager`
  path: `di_diag_test::SessionManager` -> `di_diag_test::PresenceTracker` -> `di_diag_test::SessionManager`
  fix:  remove one dependency on this path; a graph built at startup cannot contain a cycle
```

```mermaid
flowchart LR
  SessionManager --> PresenceTracker
  PresenceTracker --> SessionManager
  linkStyle 1 stroke:#d33
```

Every edge counts, including a `di::Provider`, which defers a read but not the
construction:

<!-- golden: cycle_through_provider -->
```text
di: dependency cycle through `di_diag_test::A`
  path: `di_diag_test::A` -> `di_diag_test::B` -> `di_diag_test::A`
  fix:  remove one dependency on this path; a graph built at startup cannot contain a cycle
```

There are three common ways out.

### Example: Ask for less: split the interface

The tracker only needed to look sessions up. It asks for that narrower
interface, which a third object serves, and the back edge disappears:

<!-- example: Cycles.h#split -->
```cpp
// Fix 1: the tracker only needs to look sessions up, so it asks for that
// narrower interface, which a third object serves.
struct ISessionLookup {
  virtual ~ISessionLookup() = default;
  virtual bool online(int user) const = 0;
};
struct SessionDirectory : ISessionLookup {
  bool online(int user) const override {
    return user == 1;
  }
};

class PresenceTracker {
 public:
  explicit PresenceTracker(ISessionLookup& sessions) : sessions_(sessions) {}
  std::string status(int user) const {
    return sessions_.online(user) ? "online" : "away";
  }

 private:
  ISessionLookup& sessions_;
};

class SessionManager {
 public:
  explicit SessionManager(PresenceTracker& presence) : presence_(presence) {}
  std::string describe(int user) const {
    return "user " + std::to_string(user) + " is " + presence_.status(user);
  }

 private:
  PresenceTracker& presence_;
};

struct SplitModule
    : di::Module<
          di::Bind<ISessionLookup, SessionDirectory, di::Ctor<>>,
          di::Bind<PresenceTracker, PresenceTracker, di::Ctor<ISessionLookup&>>,
          di::Bind<SessionManager, SessionManager, di::Ctor<PresenceTracker&>>,
          di::SyncOnly> {};
```

<!-- graph: cycles.SplitModule -->
```mermaid
graph BT
  n0["cycles::ISessionLookup<br/>cycles::SessionDirectory"]
  n1["cycles::PresenceTracker<br/>cycles::PresenceTracker"]
  n2["cycles::SessionManager<br/>cycles::SessionManager"]
  n1 --> n0
  n2 --> n1
```

**What you get:** the manager reports `user 1 is online`
(`Cycles.SplitInterfaceRemovesTheBackEdge`).

### Example: Call back instead of depending

`Notifications` reports changes through a callback the manager registers when
it is built, so it never names the manager:

<!-- example: Cycles.h#callback -->
```cpp
// Fix 2: Notifications reports changes through a callback the manager
// registers, so it never names the manager.
class Notifications {
 public:
  void subscribe(std::function<void(int)> onChange) {
    listeners_.push_back(std::move(onChange));
  }
  void changed(int user) const {
    for (const auto& listener : listeners_) {
      listener(user);
    }
  }

 private:
  std::vector<std::function<void(int)>> listeners_;
};

class Manager {
 public:
  explicit Manager(Notifications& notifications) {
    notifications.subscribe([this](int user) { changes_.push_back(user); });
  }
  const std::vector<int>& changes() const {
    return changes_;
  }

 private:
  std::vector<int> changes_;
};

struct CallbackModule
    : di::Module<
          di::Bind<Notifications, Notifications, di::Ctor<>>,
          di::Bind<Manager, Manager, di::Ctor<Notifications&>>,
          di::SyncOnly> {};
```

<!-- graph: cycles.CallbackModule -->
```mermaid
graph BT
  n0["cycles::Notifications<br/>cycles::Notifications"]
  n1["cycles::Manager<br/>cycles::Manager"]
  n1 --> n0
```

```mermaid
sequenceDiagram
  participant N as Notifications
  participant M as Manager
  M->>N: subscribe(callback) in its constructor
  N-->>M: changed(4) calls back later
```

**What you get:** a change reaches the manager
(`Cycles.CallbackReachesTheManager`).

### Example: Build both together: Project

When two parts truly need each other, one composite builds both and links
them, and `di::Project` serves each part under its own key:

<!-- example: Cycles.h#project -->
```cpp
// Fix 3: two parts that really need each other are built together, by one
// composite, and served under their own keys with di::Project.
struct IPlayer {
  virtual ~IPlayer() = default;
  virtual std::string opponent() const = 0;
};
struct IOpponent {
  virtual ~IOpponent() = default;
  virtual std::string name() const = 0;
};

struct Black;
struct White : IPlayer {
  Black* peer = nullptr;
  std::string opponent() const override;
};
struct Black : IOpponent {
  std::string name() const override {
    return "black";
  }
};
inline std::string White::opponent() const {
  return peer->name();
}

class Match {
 public:
  Match() {
    white.peer = &black;
  }
  White white;
  Black black;
};

struct MatchModule : di::Module<
                         di::Bind<Match, Match, di::Ctor<>>,
                         di::Project<IPlayer, &Match::white>,
                         di::Project<IOpponent, &Match::black>,
                         di::SyncOnly> {};
```

<!-- graph: cycles.MatchModule -->
```mermaid
graph BT
  n0["cycles::Match<br/>cycles::Match"]
  n1["cycles::IPlayer<br/>facebook::di::Project#lt;cycles::IPlayer, #amp;cycles::Match::white#gt;"]
  n2["cycles::IOpponent<br/>facebook::di::Project#lt;cycles::IOpponent, #amp;cycles::Match::black#gt;"]
  n1 --> n0
  n2 --> n0
```

**What you get:** the player sees its opponent, and the opponent key serves the
composite's own member (`Cycles.ProjectServesBothPartsOfOneComposite`).

## Next

- [Keep a large app's build fast](14-build-speed.md)
- [Back to the overview](../README.md)
