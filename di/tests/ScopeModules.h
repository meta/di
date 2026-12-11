/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

#include <memory>

// Modules with scopes, shaped like the messaging service: a binary container,
// request scopes, and account scopes with request scopes nested inside.
// ScopeModules.cpp is their owner TU.

#include <di/Bind.h>
#include <di/Container.h>
#include <di/Fwd.h>
#include <di/Module.h>

namespace di_scope_test {

namespace di = facebook::di;

struct Request {
  int id = 0;
};
struct AccountId {
  int id = 0;
};

struct IStore {
  virtual ~IStore() = default;
};
struct Store : IStore {};
struct IClock {
  virtual ~IClock() = default;
};
struct Clock : IClock {};

struct IHandler {
  virtual ~IHandler() = default;
  virtual int requestId() const = 0;
};
struct Handler : IHandler {
  Handler(IStore&, Request& request) : request_(request) {}
  int requestId() const override {
    return request_.id;
  }

 private:
  Request& request_;
};
// What a harness swaps in: request ids negated.
struct FakeHandler : IHandler {
  explicit FakeHandler(Request& request) : request_(request) {}
  int requestId() const override {
    return -request_.id;
  }

 private:
  Request& request_;
};
struct RequestScope
    : di::Module<
          di::Bind<IHandler, Handler, di::Ctor<IStore&, Request&>>,
          di::Instance<Request>> {};

struct IAccountSession {
  virtual ~IAccountSession() = default;
  virtual int account() const = 0;
};
struct Session : IAccountSession {
  explicit Session(AccountId& id) : id_(id.id) {}
  int account() const override {
    return id_;
  }

 private:
  int id_;
};
struct ISendHandler {
  virtual ~ISendHandler() = default;
  virtual int account() const = 0;
};
struct SendHandler : ISendHandler {
  SendHandler(IAccountSession& session, IStore&, Request&)
      : session_(session) {}
  int account() const override {
    return session_.account();
  }

 private:
  IAccountSession& session_;
};
struct AccountRequestScope
    : di::Module<
          di::Bind<
              ISendHandler,
              SendHandler,
              di::Ctor<IAccountSession&, IStore&, Request&>>,
          di::Instance<Request>> {};
struct AccountScope
    : di::Module<
          di::Bind<IAccountSession, Session, di::Ctor<AccountId&>>,
          di::Instance<AccountId>,
          di::Scope<AccountRequestScope>> {};

struct App : di::Module<
                 di::Bind<IStore, Store, di::Ctor<>>,
                 di::Bind<IClock, Clock, di::Ctor<>>,
                 di::Scope<RequestScope>,
                 di::Scope<AccountScope>,
                 di::SyncOnly> {};
struct Harness
    : di::Module<App, di::Override<IHandler, FakeHandler, di::Ctor<Request&>>> {
};

// A scope reading a parent di::Transient key (as a unique_ptr and by value)
// and a parent di::Absent key (through di::Optional).
struct Ticket {
  Ticket() = default;
  int id = 7;
};
struct IMetrics {
  virtual ~IMetrics() = default;
};
struct DynamicReader {
  DynamicReader(std::unique_ptr<Ticket>, Ticket, di::Optional<IMetrics>) {}
};
struct DynamicScope : di::Module<
                          di::Bind<
                              DynamicReader,
                              DynamicReader,
                              di::Ctor<
                                  std::unique_ptr<Ticket>,
                                  Ticket,
                                  di::Optional<IMetrics>>>,
                          di::Instance<Request>> {};
struct DynamicApp : di::Module<
                        di::Bind<Ticket, Ticket, di::Ctor<>, di::Transient>,
                        di::Absent<IMetrics>,
                        di::Scope<DynamicScope>,
                        di::SyncOnly> {};

} // namespace di_scope_test

extern template class facebook::di::Container<di_scope_test::App>;
extern template class facebook::di::Container<di_scope_test::Harness>;
