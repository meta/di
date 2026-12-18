/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Async scopes for AsyncScopeTest. AsyncScopeModules.cpp is their owner TU.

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
#include <folly/coro/Cleanup.h>
#include <folly/coro/Task.h>

namespace di_async_scope_test {

namespace di = facebook::di;

struct Log {
  std::shared_ptr<std::vector<std::string>> lines =
      std::make_shared<std::vector<std::string>>();
  std::shared_ptr<std::mutex> mutex = std::make_shared<std::mutex>();

  void add(std::string line) const {
    const std::lock_guard<std::mutex> lock(*mutex);
    lines->push_back(std::move(line));
  }
  bool has(const std::string& line) const {
    const std::lock_guard<std::mutex> lock(*mutex);
    for (const auto& l : *lines) {
      if (l == line) {
        return true;
      }
    }
    return false;
  }
};

struct Request {
  int id = 0;
};

struct IStore {
  virtual ~IStore() = default;
};
struct Store : IStore {};

// Built by an async factory, which fails for negative request ids.
struct ILoaded {
  virtual ~ILoaded() = default;
  virtual int requestId() const = 0;
};
struct Loaded : ILoaded {
  explicit Loaded(int id) : id_(id) {}
  int requestId() const override {
    return id_;
  }

 private:
  int id_;
};
inline folly::coro::movable_task<std::unique_ptr<Loaded>> load(
    Request& request) {
  if (request.id < 0) {
    throw std::runtime_error("load failed");
  }
  co_return std::make_unique<Loaded>(request.id);
}

// Has an awaited teardown step.
struct IFlushed {
  virtual ~IFlushed() = default;
};
struct Flushed : IFlushed {
  Flushed(ILoaded&, IStore&, const Log& log) : log_(log) {}
  ~Flushed() override {
    log_.add("-Flushed");
  }
  friend folly::coro::movable_task<void> tag_invoke(
      folly::coro::co_cleanup_fn,
      Flushed&& self) {
    self.log_.add("cleanup Flushed");
    co_return;
  }

 private:
  Log log_;
};

struct AsyncRequestScope
    : di::Module<
          di::Bind<ILoaded, Loaded, di::CoFn<&load>>,
          di::Bind<IFlushed, Flushed, di::Ctor<ILoaded&, IStore&, const Log&>>,
          di::Instance<Request>> {};

struct App : di::Module<
                 di::Instance<Log>,
                 di::Bind<IStore, Store, di::Ctor<>>,
                 di::AsyncScope<AsyncRequestScope>> {};

using RequestFactory = di::AsyncScopeFactory<AsyncRequestScope(Request)>;

} // namespace di_async_scope_test

extern template class facebook::di::Container<di_async_scope_test::App>;
