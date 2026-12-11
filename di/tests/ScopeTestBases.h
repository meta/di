/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Test bases for ScopeTestContainerTest: a scope tested against mocked parent
// keys, and the app that declares it. ScopeTestBases.cpp is their owner TU.

#include <memory>
#include <string>

#include <di/Bind.h>
#include <di/Module.h>
#include <di/Scope.h>
#include <di/testing/TestContainer.h>
#include <folly/portability/GMock.h>

namespace di_scope_testc {

namespace di = facebook::di;

struct IStore {
  virtual ~IStore() = default;
  virtual std::string load(int id) const = 0;
};
struct Store : IStore {
  std::string load(int id) const override {
    return "stored " + std::to_string(id);
  }
};
struct MockStore : IStore {
  MOCK_METHOD(std::string, load, (int), (const, override));
};

// No MockFor: a scope test must override it.
struct Config {
  std::string prefix;
};
inline Config makeConfig() {
  return Config{.prefix = "default"};
}

struct Request {
  int id = 0;
};

struct IHandler {
  virtual ~IHandler() = default;
  virtual std::string handle() const = 0;
};
struct Handler : IHandler {
  Handler(Request& request, IStore& store) : request_(request), store_(store) {}
  std::string handle() const override {
    return store_.load(request_.id);
  }

 private:
  Request& request_;
  IStore& store_;
};
struct MockHandler : IHandler {
  MOCK_METHOD(std::string, handle, (), (const, override));
};
struct FakeHandler : IHandler {
  explicit FakeHandler(Request& request) : request_(request) {}
  std::string handle() const override {
    return "fake " + std::to_string(request_.id);
  }

 private:
  Request& request_;
};

struct Auditor {
  Auditor(const Config& config, Request& request)
      : line(config.prefix + " " + std::to_string(request.id)) {}
  std::string line;
};

struct RequestScope
    : di::Module<
          di::Bind<IHandler, Handler, di::Ctor<Request&, IStore&>>,
          di::Bind<Auditor, Auditor, di::Ctor<const Config&, Request&>>,
          di::Instance<Request>> {};
using RequestFactory = di::ScopeFactory<RequestScope(Request)>;

// A scope reading a parent di::Absent key (mockable, but absent) and a parent
// di::Transient key.
struct IMetrics {
  virtual ~IMetrics() = default;
};
struct MockMetrics : IMetrics {};
struct Ticket {
  Ticket() = default;
  int id = 7;
};
struct DynamicReader {
  DynamicReader(di::Optional<IMetrics> metrics, std::unique_ptr<Ticket> ticket)
      : hasMetrics(static_cast<bool>(metrics)), ticketId(ticket->id) {}
  bool hasMetrics;
  int ticketId;
};
struct DynamicScope
    : di::Module<
          di::Bind<
              DynamicReader,
              DynamicReader,
              di::Ctor<di::Optional<IMetrics>, std::unique_ptr<Ticket>>>,
          di::Instance<Request>> {};

struct AppModule : di::Module<
                       di::Bind<IStore, Store, di::Ctor<>>,
                       di::Instance<Config>,
                       di::Absent<IMetrics>,
                       di::Bind<Ticket, Ticket, di::Ctor<>, di::Transient>,
                       di::Scope<RequestScope>,
                       di::Scope<DynamicScope>> {};

struct RequestBase
    : di::testing::TestBase<RequestScope, di::testing::Parent<AppModule>> {};
struct DynamicBase
    : di::testing::TestBase<DynamicScope, di::testing::Parent<AppModule>> {};
struct AppBase
    : di::testing::TestBase<AppModule, di::testing::Defaults<&makeConfig>> {};

// IStore (mockable) and Config (no MockFor) are requested and bound by none.
struct HandlerModule
    : di::Module<
          di::Bind<IHandler, Handler, di::Ctor<Request&, IStore&>>,
          di::Bind<Auditor, Auditor, di::Ctor<const Config&, Request&>>,
          di::Instance<Request>> {};
inline Request makeRequest() {
  return Request{.id = 3};
}
struct UnboundBase : di::testing::TestBase<
                         HandlerModule,
                         di::testing::Real<IHandler>,
                         di::testing::Defaults<&makeRequest>,
                         di::testing::MockUnbound> {};

} // namespace di_scope_testc

template <>
struct facebook::di::testing::MockFor<di_scope_testc::IStore> {
  using type = di_scope_testc::MockStore;
};
template <>
struct facebook::di::testing::MockFor<di_scope_testc::IMetrics> {
  using type = di_scope_testc::MockMetrics;
};
template <>
struct facebook::di::testing::MockFor<di_scope_testc::IHandler> {
  using type = di_scope_testc::MockHandler;
};

extern template class facebook::di::testing::TestContainer<
    di_scope_testc::RequestBase>;
extern template class facebook::di::testing::TestContainer<
    di_scope_testc::AppBase>;
extern template class facebook::di::testing::TestContainer<
    di_scope_testc::DynamicBase>;
extern template class facebook::di::testing::TestContainer<
    di_scope_testc::UnboundBase>;
