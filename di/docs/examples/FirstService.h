/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Guide 01: wire up your first service.

#include <cstdint>
#include <map>
#include <string>
#include <string_view>

#include <di/Bind.h>
#include <di/Container.h>
#include <di/Module.h>

namespace first {

namespace di = facebook::di;

// [doc:classes]
struct IClock {
  virtual ~IClock() = default;
  virtual std::int64_t nowMs() const = 0;
};

struct IStore {
  virtual ~IStore() = default;
  virtual std::string get(std::string_view key) const = 0;
};

// What the handler needs, by reference: it never creates or looks up its
// collaborators.
struct HandlerDeps {
  IStore& store;
  IClock& clock;
};

class Handler {
 public:
  using Deps = HandlerDeps;
  explicit Handler(HandlerDeps deps) : store_(deps.store), clock_(deps.clock) {}

  std::string handle(std::string_view key) const {
    return store_.get(key) + " @" + std::to_string(clock_.nowMs());
  }

 private:
  IStore& store_;
  IClock& clock_;
};
// [/doc:classes]

// [doc:impls]
struct SystemClock : IClock {
  std::int64_t nowMs() const override {
    return 1700000000000;
  }
};

struct MemoryStore : IStore {
  std::string get(std::string_view key) const override {
    auto it = values_.find(std::string(key));
    return it == values_.end() ? "" : it->second;
  }

 private:
  std::map<std::string, std::string> values_{{"greeting", "hello"}};
};
// [/doc:impls]

// [doc:module]
struct App : di::Module<
                 di::Bind<IClock, SystemClock, di::Ctor<>>,
                 di::Bind<IStore, MemoryStore, di::Ctor<>>,
                 di::Bind<Handler, Handler>,
                 di::SyncOnly> {};
// [/doc:module]

} // namespace first

// [doc:extern]
extern template class facebook::di::Container<first::App>;
// [/doc:extern]
