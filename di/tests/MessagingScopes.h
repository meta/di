/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// The motivating workload: a service binary's container, an async account
// scope per account (owned by a registry node of the container), and a sync
// request scope nested in each account scope (owned by the account's state).
// MessagingScopes.cpp is their owner TU.

#include <algorithm>
#include <map>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <di/Bind.h>
#include <di/Container.h>
#include <di/Fwd.h>
#include <di/Module.h>
#include <di/Scope.h>
#include <folly/coro/Cleanup.h>
#include <folly/coro/Task.h>

namespace di_messaging_test {

namespace di = facebook::di;

struct Log {
  std::shared_ptr<std::vector<std::string>> lines =
      std::make_shared<std::vector<std::string>>();
  std::shared_ptr<std::mutex> mutex = std::make_shared<std::mutex>();

  void add(std::string line) const {
    const std::lock_guard<std::mutex> lock(*mutex);
    lines->push_back(std::move(line));
  }
  // The position of `line`, or the line count when it is absent.
  std::size_t at(const std::string& line) const {
    const std::lock_guard<std::mutex> lock(*mutex);
    return std::find(lines->begin(), lines->end(), line) - lines->begin();
  }
  bool has(const std::string& line) const {
    const std::lock_guard<std::mutex> lock(*mutex);
    return std::find(lines->begin(), lines->end(), line) != lines->end();
  }
};

// ---- Binary scope (the container) ----
struct IStore {
  virtual ~IStore() = default;
};
struct Store : IStore {
  explicit Store(const Log& log) : log_(log) {}
  ~Store() override {
    log_.add("-Store");
  }

 private:
  Log log_;
};

// ---- Request scope ----
struct Request {
  int id = 0;
};
// What an account object receives as a method argument when it works in the
// context of a request: never a dependency, since the account outlives it.
struct RequestContext {
  int requestId = 0;
};
struct IAccountSession {
  virtual ~IAccountSession() = default;
  virtual int account() const = 0;
};
struct RequestLogger {
  RequestLogger(Request& request, const Log& log)
      : request_(request), log_(log) {}
  ~RequestLogger() {
    log_.add("-RequestLogger " + std::to_string(request_.id));
  }

 private:
  Request& request_;
  Log log_;
};
struct SendHandler {
  SendHandler(
      IAccountSession& session,
      IStore& store,
      Request& request,
      RequestLogger&,
      const Log& log)
      : session_(session), store_(store), request_(request), log_(log) {}
  ~SendHandler() {
    log_.add("-SendHandler " + std::to_string(request_.id));
  }
  int account() const {
    return session_.account();
  }
  const IStore& store() const {
    return store_;
  }

 private:
  IAccountSession& session_;
  IStore& store_;
  Request& request_;
  Log log_;
};
struct RequestScope : di::Module<
                          di::Bind<
                              RequestLogger,
                              RequestLogger,
                              di::Ctor<Request&, const Log&>>,
                          di::Bind<
                              SendHandler,
                              SendHandler,
                              di::Ctor<
                                  IAccountSession&,
                                  IStore&,
                                  Request&,
                                  RequestLogger&,
                                  const Log&>>,
                          di::Instance<Request>> {};
using RequestFactory = di::ScopeFactory<RequestScope(Request)>;

// ---- Account scope ----
struct AccountId {
  int id = 0;
};
// Opened asynchronously; closed with an awaited cleanup.
struct Session : IAccountSession {
  Session(int id, const Log& log) : id_(id), log_(log) {}
  ~Session() override {
    log_.add("-Session " + std::to_string(id_));
  }
  int account() const override {
    return id_;
  }
  friend folly::coro::movable_task<void> tag_invoke(
      folly::coro::co_cleanup_fn,
      Session&& self) {
    self.log_.add("cleanup Session " + std::to_string(self.id_));
    co_return;
  }

 private:
  int id_;
  Log log_;
};
// Account 13 fails to open.
inline folly::coro::movable_task<std::unique_ptr<Session>>
openSession(AccountId& id, IStore&, const Log& log) {
  if (id.id == 13) {
    throw std::runtime_error("cannot open account 13");
  }
  co_return std::make_unique<Session>(id.id, log);
}
// Owns the account's request scope in flight.
struct AccountState {
  AccountState(IAccountSession& session, RequestFactory& requests)
      : session_(session), requests_(requests) {}
  void startRequest(Request request) {
    inFlight_ = requests_.enter(request);
  }
  std::string send(const RequestContext& context) const {
    return "account " + std::to_string(session_.account()) + " request " +
        std::to_string(context.requestId);
  }

 private:
  IAccountSession& session_;
  RequestFactory& requests_;
  di::Entered<RequestScope> inFlight_;
};
struct AccountScope
    : di::Module<
          di::Bind<IAccountSession, Session, di::CoFn<&openSession>>,
          di::Bind<
              AccountState,
              AccountState,
              di::Ctor<IAccountSession&, RequestFactory&>>,
          di::Instance<AccountId>,
          di::Scope<RequestScope>> {};
using AccountFactory = di::AsyncScopeFactory<AccountScope(AccountId)>;

// A container node owning one account scope per registered account; its
// awaited teardown tears every account down.
class AccountRegistry {
 public:
  explicit AccountRegistry(AccountFactory& factory) : factory_(factory) {}

  folly::coro::movable_task<void> add(AccountId id) {
    accounts_.emplace(id.id, co_await factory_.co_enter(id));
  }
  folly::coro::movable_task<void> remove(int id) {
    auto it = accounts_.find(id);
    if (it == accounts_.end()) {
      throw std::out_of_range("no account " + std::to_string(id));
    }
    auto scope = std::move(it->second);
    accounts_.erase(it);
    co_await folly::coro::co_cleanup(std::move(scope));
  }
  di::AsyncEntered<AccountScope>& at(int id) {
    return accounts_.at(id);
  }
  bool contains(int id) const {
    return accounts_.contains(id);
  }

  friend folly::coro::movable_task<void> tag_invoke(
      folly::coro::co_cleanup_fn,
      AccountRegistry&& self) {
    while (!self.accounts_.empty()) {
      co_await self.remove(self.accounts_.begin()->first);
    }
  }

 private:
  AccountFactory& factory_;
  std::map<int, di::AsyncEntered<AccountScope>> accounts_;
};

struct Service
    : di::Module<
          di::Instance<Log>,
          di::Bind<IStore, Store, di::Ctor<const Log&>>,
          di::Bind<AccountRegistry, AccountRegistry, di::Ctor<AccountFactory&>>,
          di::AsyncScope<AccountScope>> {};

} // namespace di_messaging_test

extern template class facebook::di::Container<di_messaging_test::Service>;
