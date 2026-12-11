/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Guide 05: per-request and per-account state.

#include <string>

#include <di/Bind.h>
#include <di/Container.h>
#include <di/Fwd.h>
#include <di/Module.h>

namespace scopes {

namespace di = facebook::di;

// [doc:service]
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
// [/doc:service]

// [doc:request]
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
// [/doc:request]

// [doc:account]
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
// [/doc:account]

} // namespace scopes

extern template class facebook::di::Container<scopes::App>;
extern template class facebook::di::Container<scopes::AccountApp>;
