/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Modules for FactoryTest. FactoryModules.cpp is their owner TU.

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <di/Bind.h>
#include <di/Container.h>
#include <di/Fwd.h>
#include <di/Module.h>

namespace di_factory_test {

namespace di = facebook::di;

struct Log {
  std::shared_ptr<std::vector<std::string>> lines =
      std::make_shared<std::vector<std::string>>();

  void add(std::string line) const {
    lines->push_back(std::move(line));
  }
};

struct Endpoint {
  std::string host;
  int port = 0;
};

struct IPool {
  virtual ~IPool() = default;
  virtual int id() const = 0;
};
struct Pool : IPool {
  int id() const override {
    return 9;
  }
};

struct IConn {
  virtual ~IConn() = default;
  // "host:port@pool".
  virtual std::string describe() const = 0;
};
struct ConnDeps {
  IPool& pool;
  const Log& log;
};
struct Conn : IConn {
  using Deps = ConnDeps;
  Conn(ConnDeps deps, Endpoint endpoint)
      : pool_(deps.pool), log_(deps.log), endpoint_(std::move(endpoint)) {}
  ~Conn() override {
    log_.add("-Conn " + endpoint_.host);
  }
  std::string describe() const override {
    return endpoint_.host + ":" + std::to_string(endpoint_.port) + "@" +
        std::to_string(pool_.id());
  }

 private:
  IPool& pool_;
  Log log_;
  Endpoint endpoint_;
};
// What a harness swaps in.
struct OtherConn : IConn {
  using Deps = ConnDeps;
  OtherConn(ConnDeps, Endpoint endpoint) : endpoint_(std::move(endpoint)) {}
  std::string describe() const override {
    return "other " + endpoint_.host;
  }

 private:
  Endpoint endpoint_;
};

using ConnFactory = di::Factory<di::Owned<IConn>(Endpoint)>;
using UncountedConnFactory = di::Factory<std::unique_ptr<IConn>(Endpoint)>;

struct IClient {
  virtual ~IClient() = default;
  virtual std::string describe() const = 0;
};
struct Client : IClient {
  explicit Client(ConnFactory& factory) : conn_(factory(Endpoint{"a", 1})) {}
  std::string describe() const override {
    return conn_->describe();
  }

 private:
  di::Owned<IConn> conn_;
};

struct FactoryModule : di::Module<
                           di::Instance<Log>,
                           di::Bind<IPool, Pool, di::Ctor<>>,
                           di::Bind<ConnFactory, Conn>,
                           di::Bind<IClient, Client, di::Ctor<ConnFactory&>>> {
};
struct UncountedModule : di::Module<
                             di::Instance<Log>,
                             di::Bind<IPool, Pool, di::Ctor<>>,
                             di::Bind<UncountedConnFactory, Conn>,
                             di::SyncOnly> {};
struct HarnessModule
    : di::Module<FactoryModule, di::Override<ConnFactory, OtherConn>> {};

} // namespace di_factory_test

extern template class facebook::di::Container<di_factory_test::FactoryModule>;
extern template class facebook::di::Container<di_factory_test::UncountedModule>;
extern template class facebook::di::Container<di_factory_test::HarnessModule>;
