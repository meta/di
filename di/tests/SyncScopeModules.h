/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Sync scopes for SyncScopeTest: a request scope and an account scope with a
// request scope nested inside. SyncScopeModules.cpp is their owner TU.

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
#include <folly/synchronization/Baton.h>

namespace di_sync_scope_test {

namespace di = facebook::di;

using Lines = std::shared_ptr<std::vector<std::string>>;

// Scoped objects log from many threads in the concurrency test.
struct Log {
  Lines lines = std::make_shared<std::vector<std::string>>();
  std::shared_ptr<std::mutex> mutex = std::make_shared<std::mutex>();

  void add(std::string line) const {
    const std::lock_guard<std::mutex> lock(*mutex);
    lines->push_back(std::move(line));
  }
};

// A seed. A moved-from request logs nothing.
struct Request {
  Request(int id, Lines log) : id(id), log(std::move(log)) {}
  Request(Request&& other) noexcept
      : id(other.id), log(std::exchange(other.log, nullptr)) {}
  ~Request() {
    if (log) {
      log->emplace_back("-Request");
    }
  }
  int id;
  Lines log;
};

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

struct IHandler {
  virtual ~IHandler() = default;
  virtual int requestId() const = 0;
  virtual const IStore* store() const = 0;
};
struct Handler : IHandler {
  Handler(IStore& store, Request& request, const Log& log)
      : store_(store), request_(request), log_(log) {}
  ~Handler() override {
    log_.add("-Handler");
  }
  int requestId() const override {
    return request_.id;
  }
  const IStore* store() const override {
    return &store_;
  }

 private:
  IStore& store_;
  Request& request_;
  Log log_;
};
// What a harness swaps in: request ids negated.
struct FakeHandler : IHandler {
  explicit FakeHandler(Request& request) : request_(request) {}
  int requestId() const override {
    return -request_.id;
  }
  const IStore* store() const override {
    return nullptr;
  }

 private:
  Request& request_;
};

struct IAudit {
  virtual ~IAudit() = default;
};
struct Audit : IAudit {
  Audit(IHandler&, const Log& log) : log_(log) {}
  ~Audit() override {
    log_.add("-Audit");
  }

 private:
  Log log_;
};
// Fails to build for negative request ids, after the handler is built.
struct IFlaky {
  virtual ~IFlaky() = default;
};
struct Flaky : IFlaky {
  Flaky(IHandler&, Request& request) {
    if (request.id < 0) {
      throw std::runtime_error("flaky");
    }
  }
};

struct RequestScope
    : di::Module<
          di::Bind<IHandler, Handler, di::Ctor<IStore&, Request&, const Log&>>,
          di::Bind<IAudit, Audit, di::Ctor<IHandler&, const Log&>>,
          di::Bind<IFlaky, Flaky, di::Ctor<IHandler&, Request&>>,
          di::Instance<Request>> {};

struct AccountId {
  int id = 0;
};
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
  virtual const IAccountSession& session() const = 0;
  virtual const IStore& store() const = 0;
};
struct SendHandler : ISendHandler {
  SendHandler(IAccountSession& session, IStore& store, Request&)
      : session_(session), store_(store) {}
  const IAccountSession& session() const override {
    return session_;
  }
  const IStore& store() const override {
    return store_;
  }

 private:
  IAccountSession& session_;
  IStore& store_;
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

// A seed whose move into the scope's arena blocks until the test lets it
// go: it holds an enter in flight while the container is torn down.
struct Gate {
  Gate(folly::Baton<>* entered, folly::Baton<>* proceed)
      : entered(entered), proceed(proceed) {}
  Gate(Gate&& other) noexcept : entered(other.entered), proceed(other.proceed) {
    entered->post();
    proceed->wait();
  }
  folly::Baton<>* entered;
  folly::Baton<>* proceed;
};
struct Gated {
  Gated(IStore&, Gate&) {}
};
struct GateScope : di::Module<
                       di::Bind<Gated, Gated, di::Ctor<IStore&, Gate&>>,
                       di::Instance<Gate>> {};

// Reads a parent di::Transient key (as a unique_ptr and by value), a parent
// di::Absent key through di::Optional, and a parent key through di::Provider.
struct Ticket {
  Ticket() = default;
  int id = 7;
};
struct IMetrics {
  virtual ~IMetrics() = default;
};
struct DynamicReader {
  DynamicReader(
      std::unique_ptr<Ticket> unique,
      Ticket value,
      di::Optional<IMetrics> metrics,
      di::Provider<IStore> store)
      : uniqueId(unique->id),
        valueId(value.id),
        hasMetrics(static_cast<bool>(metrics)),
        store(&store.get()) {}
  int uniqueId;
  int valueId;
  bool hasMetrics;
  const IStore* store;
};
struct DynamicScope : di::Module<
                          di::Bind<
                              DynamicReader,
                              DynamicReader,
                              di::Ctor<
                                  std::unique_ptr<Ticket>,
                                  Ticket,
                                  di::Optional<IMetrics>,
                                  di::Provider<IStore>>>,
                          di::Instance<Request>> {};

struct App : di::Module<
                 di::Instance<Log>,
                 di::Bind<IStore, Store, di::Ctor<const Log&>>,
                 di::Bind<Ticket, Ticket, di::Ctor<>, di::Transient>,
                 di::Absent<IMetrics>,
                 di::Scope<RequestScope>,
                 di::Scope<AccountScope>,
                 di::Scope<GateScope>,
                 di::Scope<DynamicScope>,
                 di::SyncOnly> {};
struct Harness
    : di::Module<App, di::Override<IHandler, FakeHandler, di::Ctor<Request&>>> {
};

using RequestFactory = di::ScopeFactory<RequestScope(Request)>;
using AccountFactory = di::ScopeFactory<AccountScope(AccountId)>;
using AccountRequestFactory = di::ScopeFactory<AccountRequestScope(Request)>;
using GateFactory = di::ScopeFactory<GateScope(Gate)>;
using DynamicFactory = di::ScopeFactory<DynamicScope(Request)>;

} // namespace di_sync_scope_test

extern template class facebook::di::Container<di_sync_scope_test::App>;
extern template class facebook::di::Container<di_sync_scope_test::Harness>;
