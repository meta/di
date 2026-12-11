/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Guide 13: untangle a dependency cycle. The cycle itself is the negative
// case docs_cycle: SessionManager needs PresenceTracker, which needs
// SessionManager.

#include <functional>
#include <string>
#include <utility>
#include <vector>

#include <di/Bind.h>
#include <di/Container.h>
#include <di/Module.h>

namespace cycles {

namespace di = facebook::di;

// [doc:split]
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
// [/doc:split]

// [doc:callback]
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
// [/doc:callback]

// [doc:project]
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
// [/doc:project]

} // namespace cycles

extern template class facebook::di::Container<cycles::SplitModule>;
extern template class facebook::di::Container<cycles::CallbackModule>;
extern template class facebook::di::Container<cycles::MatchModule>;
