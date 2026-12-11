/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Guide 06: create objects at runtime.

#include <memory>
#include <string>
#include <utility>

#include <di/Bind.h>
#include <di/Container.h>
#include <di/Fwd.h>
#include <di/Module.h>

namespace runtime {

namespace di = facebook::di;

// [doc:factory]
// One connection per endpoint, made when a request needs it. The container
// injects what every connection shares (the pool); the caller passes what
// differs (the endpoint).
struct IPool {
  virtual ~IPool() = default;
  virtual int id() const = 0;
};
struct Pool : IPool {
  int id() const override {
    return 9;
  }
};

struct Endpoint {
  std::string host;
};

struct IConnection {
  virtual ~IConnection() = default;
  virtual std::string describe() const = 0;
};

struct ConnectionDeps {
  IPool& pool;
};

class Connection : public IConnection {
 public:
  using Deps = ConnectionDeps;
  Connection(ConnectionDeps deps, Endpoint endpoint)
      : pool_(deps.pool), endpoint_(std::move(endpoint)) {}
  std::string describe() const override {
    return endpoint_.host + " via pool " + std::to_string(pool_.id());
  }

 private:
  IPool& pool_;
  Endpoint endpoint_;
};

using ConnectionFactory = di::Factory<di::Owned<IConnection>(Endpoint)>;

class Router {
 public:
  explicit Router(ConnectionFactory& connect) : connect_(connect) {}
  di::Owned<IConnection> open(const std::string& host) {
    return connect_(Endpoint{host});
  }

 private:
  ConnectionFactory& connect_;
};

struct RouterModule
    : di::Module<
          di::Bind<IPool, Pool, di::Ctor<>>,
          di::Bind<ConnectionFactory, Connection>,
          di::Bind<Router, Router, di::Ctor<ConnectionFactory&>>> {};
// [/doc:factory]

// [doc:transient]
// A fresh object for every requester: each job gets its own trace.
struct ITrace {
  virtual ~ITrace() = default;
  virtual int number() const = 0;
};

// One counter per container, shared by every trace it makes.
class TraceCounter {
 public:
  int next() {
    return ++last_;
  }

 private:
  int last_ = 0;
};

class Trace : public ITrace {
 public:
  explicit Trace(TraceCounter& counter) : number_(counter.next()) {}
  int number() const override {
    return number_;
  }

 private:
  int number_;
};

class Job {
 public:
  explicit Job(std::unique_ptr<ITrace> trace) : trace_(std::move(trace)) {}
  int trace() const {
    return trace_->number();
  }

 private:
  std::unique_ptr<ITrace> trace_;
};

struct IngestJob : Job {
  using Job::Job;
};
struct ExportJob : Job {
  using Job::Job;
};

struct JobModule
    : di::Module<
          di::Bind<TraceCounter, TraceCounter, di::Ctor<>>,
          di::Bind<ITrace, Trace, di::Ctor<TraceCounter&>, di::Transient>,
          di::Bind<IngestJob, IngestJob, di::Ctor<std::unique_ptr<ITrace>>>,
          di::Bind<ExportJob, ExportJob, di::Ctor<std::unique_ptr<ITrace>>>,
          di::SyncOnly> {};
// [/doc:transient]

// [doc:provider]
// A deferred accessor: the scheduler keeps a handle to the store and reads it
// when a job runs, not when it is built.
struct IStore {
  virtual ~IStore() = default;
  virtual std::string read() const = 0;
};
struct Store : IStore {
  std::string read() const override {
    return "rows";
  }
};

class Scheduler {
 public:
  explicit Scheduler(di::Provider<IStore> store) : store_(store) {}
  std::string runJob() const {
    return "job read " + store_.get().read();
  }

 private:
  di::Provider<IStore> store_;
};

struct SchedulerModule
    : di::Module<
          di::Bind<IStore, Store, di::Ctor<>>,
          di::Bind<Scheduler, Scheduler, di::Ctor<di::Provider<IStore>>>,
          di::SyncOnly> {};
// [/doc:provider]

} // namespace runtime

extern template class facebook::di::Container<runtime::RouterModule>;
extern template class facebook::di::Container<runtime::JobModule>;
extern template class facebook::di::Container<runtime::SchedulerModule>;
