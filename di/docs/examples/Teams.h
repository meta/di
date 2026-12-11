/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Guide 02: grow it into modules owned by different teams.

#include <memory>
#include <string>
#include <vector>

#include <di/Bind.h>
#include <di/Container.h>
#include <di/Fwd.h>
#include <di/Module.h>

namespace teams {

namespace di = facebook::di;

// What the examples' constructors record, so tests can see what was built.
struct Built {
  std::shared_ptr<std::vector<std::string>> names =
      std::make_shared<std::vector<std::string>>();
};

// [doc:storage]
// Owned by the storage team: an interface and its implementation.
struct IStore {
  virtual ~IStore() = default;
  virtual std::string read(const std::string& key) const = 0;
};

struct StoreConfig {
  std::string prefix;
};

class SqlStore : public IStore {
 public:
  SqlStore(const StoreConfig& config, const Built& built)
      : prefix_(config.prefix) {
    built.names->emplace_back("SqlStore");
  }
  std::string read(const std::string& key) const override {
    return prefix_ + key;
  }

 private:
  std::string prefix_;
};

struct StorageModule : di::Module<
                           di::Instance<StoreConfig>,
                           di::Bind<
                               IStore,
                               SqlStore,
                               di::Ctor<const StoreConfig&, const Built&>>> {};
// [/doc:storage]

// [doc:messaging]
// Owned by the messaging team: it needs a store, and does not care whose.
struct IMessenger {
  virtual ~IMessenger() = default;
  virtual std::string send(const std::string& to) = 0;
};

class Messenger : public IMessenger {
 public:
  Messenger(IStore& store, const Built& built) : store_(store) {
    built.names->emplace_back("Messenger");
  }
  std::string send(const std::string& to) override {
    return "sent to " + store_.read(to);
  }

 private:
  IStore& store_;
};

struct MessagingModule
    : di::Module<
          di::Bind<IMessenger, Messenger, di::Ctor<IStore&, const Built&>>> {};
// [/doc:messaging]

// [doc:reports]
// A third team's report job reads the same store.
class ReportJob {
 public:
  ReportJob(IStore& store, const Built& built) : store_(store) {
    built.names->emplace_back("ReportJob");
  }
  std::string run() const {
    return "report of " + store_.read("daily");
  }

 private:
  IStore& store_;
};
// [/doc:reports]

// [doc:app]
// The composition root: the service binary's module includes the teams'.
struct App
    : di::Module<
          StorageModule,
          MessagingModule,
          di::Instance<Built>,
          di::Bind<ReportJob, ReportJob, di::Ctor<IStore&, const Built&>>,
          di::SyncOnly> {};
// [/doc:app]

// [doc:cli]
// A command-line tool reuses the same modules but only runs the report:
// di::Roots builds what ReportJob reaches and nothing else.
struct ReportCli : di::Module<App, di::Roots<ReportJob>> {};
// [/doc:cli]

// [doc:named]
// Two objects of one type, told apart by name.
struct Endpoint {
  std::string host;
};

class Replicator {
 public:
  Replicator(
      di::Named<const Endpoint&, "primary"> primary,
      di::Named<const Endpoint&, "replica"> replica)
      : route_(primary.get().host + " -> " + replica.get().host) {}
  const std::string& route() const {
    return route_;
  }

 private:
  std::string route_;
};

struct ReplicationModule : di::Module<
                               di::Instance<di::Named<Endpoint, "primary">>,
                               di::Instance<di::Named<Endpoint, "replica">>,
                               di::Bind<
                                   Replicator,
                                   Replicator,
                                   di::Ctor<
                                       di::Named<const Endpoint&, "primary">,
                                       di::Named<const Endpoint&, "replica">>>,
                               di::SyncOnly> {};
// [/doc:named]

// [doc:alias]
// One object, two interfaces: readers and writers share the same cache.
struct IReader {
  virtual ~IReader() = default;
  virtual int size() const = 0;
};
struct IWriter {
  virtual ~IWriter() = default;
  virtual void put(int value) = 0;
};

class Cache : public IReader, public IWriter {
 public:
  int size() const override {
    return static_cast<int>(values_.size());
  }
  void put(int value) override {
    values_.push_back(value);
  }

 private:
  std::vector<int> values_;
};

struct CacheModule : di::Module<
                         di::Bind<IReader, Cache, di::Ctor<>>,
                         di::Alias<IWriter, IReader>,
                         di::SyncOnly> {};
// [/doc:alias]

// [doc:optional]
// Metrics are optional: a module may leave them out on purpose.
struct IMetrics {
  virtual ~IMetrics() = default;
  virtual void count(const std::string& name) = 0;
};

class Uploader {
 public:
  explicit Uploader(di::Optional<IMetrics> metrics)
      : metrics_(std::move(metrics)) {}
  bool upload() {
    if (metrics_) {
      metrics_->count("upload");
    }
    return true;
  }
  bool hasMetrics() const {
    return static_cast<bool>(metrics_);
  }

 private:
  di::Optional<IMetrics> metrics_;
};

struct UploadModule
    : di::Module<
          di::Absent<IMetrics>,
          di::Bind<Uploader, Uploader, di::Ctor<di::Optional<IMetrics>>>,
          di::SyncOnly> {};
// [/doc:optional]

} // namespace teams

extern template class facebook::di::Container<teams::App>;
extern template class facebook::di::Container<teams::ReportCli>;
extern template class facebook::di::Container<teams::ReplicationModule>;
extern template class facebook::di::Container<teams::CacheModule>;
extern template class facebook::di::Container<teams::UploadModule>;
