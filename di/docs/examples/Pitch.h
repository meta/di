/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// The pitch page: docs/README.md.

#include <chrono>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <di/Bind.h>
#include <di/Container.h>
#include <di/LazyContainer.h>
#include <di/Module.h>
#include <folly/coro/Sleep.h>
#include <folly/coro/Task.h>
#include <folly/coro/safe/NowTask.h>

namespace pitch {

namespace di = facebook::di;

// ---- Dependency injection in two minutes ------------------------------------

// [doc:globals]
struct Store {
  std::string get(std::string_view) const {
    return "hello";
  }
};

// Built on first touch, destroyed in static destruction order.
inline Store& globalStore() {
  static Store store;
  return store;
}

class GlobalHandler {
 public:
  // Nothing in the constructor says this needs a store.
  std::string handle() const {
    return globalStore().get("greeting");
  }
};
// [/doc:globals]

// [doc:injected]
struct IStore {
  virtual ~IStore() = default;
  virtual std::string get(std::string_view key) const = 0;
};

struct HandlerDeps {
  IStore& store;
};

class Handler {
 public:
  using Deps = HandlerDeps;
  explicit Handler(HandlerDeps deps) : store_(deps.store) {}
  std::string handle() const {
    return store_.get("greeting");
  }

 private:
  IStore& store_;
};

struct MemoryStore : IStore {
  std::string get(std::string_view) const override {
    return "hello";
  }
};

struct Injected : di::Module<
                      di::Bind<IStore, MemoryStore, di::Ctor<>>,
                      di::Bind<Handler, Handler>,
                      di::SyncOnly> {};
// [/doc:injected]

// ---- How this prevents outages ----------------------------------------------

struct IBlobClient {
  virtual ~IBlobClient() = default;
  virtual bool upload(std::string_view blob) = 0;
};
struct BlobApiClient : IBlobClient {
  bool upload(std::string_view blob) override {
    return !blob.empty();
  }
};

// [doc:outage_wiring]
// The provider now needs a client binding wherever it is linked.
struct MediaUploaderDeps {
  IBlobClient& client;
};
class MediaUploader {
 public:
  using Deps = MediaUploaderDeps;
  explicit MediaUploader(MediaUploaderDeps deps) : client_(deps.client) {}
  bool upload(std::string_view blob) {
    return client_.upload(blob);
  }

 private:
  IBlobClient& client_;
};

// Shared by every binary that uploads media.
struct MediaModule : di::Module<di::Bind<MediaUploader, MediaUploader>> {};

// The media binary binds the client.
struct MediaBinary : di::Module<
                         MediaModule,
                         di::Bind<IBlobClient, BlobApiClient, di::Ctor<>>,
                         di::SyncOnly> {};
// [/doc:outage_wiring]

// ---- Async startup at maximum concurrency -----------------------------------

// Latencies of the fake remote calls, in milliseconds.
inline constexpr int kConfigMs = 60;
inline constexpr int kDiscoveryMs = 40;
inline constexpr int kAuthMs = 30;
inline constexpr int kClientsMs = 20;
inline constexpr int kDatabaseMs = 80;
inline constexpr int kCacheMs = 70;

inline folly::coro::now_task<void> remoteCall(int ms) {
  co_await folly::coro::sleep(std::chrono::milliseconds(ms));
}

struct Config {};
struct Discovery {};
struct AuthToken {};
struct ThriftClients {};
struct Database {};
struct Cache {};

// [doc:server_startup]
inline folly::coro::movable_task<std::unique_ptr<Config>> loadConfig() {
  co_await remoteCall(kConfigMs);
  co_return std::make_unique<Config>();
}
inline folly::coro::movable_task<std::unique_ptr<Discovery>> discover(
    const Config&) {
  co_await remoteCall(kDiscoveryMs);
  co_return std::make_unique<Discovery>();
}
inline folly::coro::movable_task<std::unique_ptr<AuthToken>> fetchToken(
    Discovery&) {
  co_await remoteCall(kAuthMs);
  co_return std::make_unique<AuthToken>();
}
inline folly::coro::movable_task<std::unique_ptr<ThriftClients>> connectClients(
    Discovery&,
    AuthToken&) {
  co_await remoteCall(kClientsMs);
  co_return std::make_unique<ThriftClients>();
}
inline folly::coro::movable_task<std::unique_ptr<Database>> connectDatabase(
    const Config&) {
  co_await remoteCall(kDatabaseMs);
  co_return std::make_unique<Database>();
}
inline folly::coro::movable_task<std::unique_ptr<Cache>> warmCache(Database&) {
  co_await remoteCall(kCacheMs);
  co_return std::make_unique<Cache>();
}

struct Server {
  Server(ThriftClients&, Cache&) {}
};

struct ServerModule
    : di::Module<
          di::Bind<Config, Config, di::CoFn<&loadConfig>>,
          di::Bind<Discovery, Discovery, di::CoFn<&discover>>,
          di::Bind<AuthToken, AuthToken, di::CoFn<&fetchToken>>,
          di::Bind<ThriftClients, ThriftClients, di::CoFn<&connectClients>>,
          di::Bind<Database, Database, di::CoFn<&connectDatabase>>,
          di::Bind<Cache, Cache, di::CoFn<&warmCache>>,
          di::Bind<Server, Server, di::Ctor<ThriftClients&, Cache&>>> {};
// [/doc:server_startup]

// ---- Fast command-line tools ------------------------------------------------

// What the subcommands' dependencies record when they are built.
struct Built {
  std::shared_ptr<std::vector<std::string>> names =
      std::make_shared<std::vector<std::string>>();
};

struct BlobStore {
  explicit BlobStore(const Built& built) {
    built.names->emplace_back("BlobStore");
  }
};
struct MetricsDb {
  explicit MetricsDb(const Built& built) {
    built.names->emplace_back("MetricsDb");
  }
};

// [doc:cli_closure]
struct UploadCommand {
  explicit UploadCommand(BlobStore&) {}
};
struct ReportCommand {
  explicit ReportCommand(MetricsDb&) {}
};

struct Cli : di::Module<
                 di::Instance<Built>,
                 di::Bind<BlobStore, BlobStore, di::Ctor<const Built&>>,
                 di::Bind<MetricsDb, MetricsDb, di::Ctor<const Built&>>,
                 di::Bind<UploadCommand, UploadCommand, di::Ctor<BlobStore&>>,
                 di::Bind<ReportCommand, ReportCommand, di::Ctor<MetricsDb&>>,
                 di::Roots<UploadCommand, ReportCommand>,
                 di::SyncOnly> {};
// [/doc:cli_closure]

} // namespace pitch

extern template class facebook::di::Container<pitch::Injected>;
extern template class facebook::di::Container<pitch::MediaBinary>;
extern template class facebook::di::Container<pitch::ServerModule>;
extern template class facebook::di::LazyContainer<pitch::Cli>;
