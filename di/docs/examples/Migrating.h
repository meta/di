/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Guide 18: migrate from boost.di and from folly::Singleton.

#include <string>

#include <di/Bind.h>
#include <di/Container.h>
#include <di/Module.h>

namespace migrate {

namespace di = facebook::di;

// [doc:bindings]
// boost.di's bind<I>().to<Impl>() entries become a module, one Bind each.
struct IStore {
  virtual ~IStore() = default;
};
struct SqlStore : IStore {};
struct IClock {
  virtual ~IClock() = default;
};
struct SystemClock : IClock {};

struct StorageModule : di::Module<
                           di::Bind<IStore, SqlStore, di::Ctor<>>,
                           di::Bind<IClock, SystemClock, di::Ctor<>>> {};
// [/doc:bindings]

// [doc:wide_deps]
// A Deps struct of any width: every field is injected. (boost.di leaves the
// shared_ptr fields past the tenth null.)
template <int K>
struct IService {
  virtual ~IService() = default;
};
template <int K>
struct Service : IService<K> {};

struct WideDeps {
  std::shared_ptr<IService<0>> s0;
  std::shared_ptr<IService<1>> s1;
  std::shared_ptr<IService<2>> s2;
  std::shared_ptr<IService<3>> s3;
  std::shared_ptr<IService<4>> s4;
  std::shared_ptr<IService<5>> s5;
  std::shared_ptr<IService<6>> s6;
  std::shared_ptr<IService<7>> s7;
  std::shared_ptr<IService<8>> s8;
  std::shared_ptr<IService<9>> s9;
  std::shared_ptr<IService<10>> s10;
  std::shared_ptr<IService<11>> s11;
};

class Gateway {
 public:
  using Deps = WideDeps;
  explicit Gateway(WideDeps deps) : last_(std::move(deps.s11)) {}
  const IService<11>* last() const {
    return last_.get();
  }

 private:
  std::shared_ptr<IService<11>> last_;
};
// [/doc:wide_deps]

template <int K>
using ServiceBind = di::Bind<IService<K>, Service<K>, di::Ctor<>>;

struct GatewayModule : di::Module<
                           ServiceBind<0>,
                           ServiceBind<1>,
                           ServiceBind<2>,
                           ServiceBind<3>,
                           ServiceBind<4>,
                           ServiceBind<5>,
                           ServiceBind<6>,
                           ServiceBind<7>,
                           ServiceBind<8>,
                           ServiceBind<9>,
                           ServiceBind<10>,
                           ServiceBind<11>,
                           di::Bind<Gateway, Gateway>,
                           di::SyncOnly> {};

// [doc:singleton_after]
// A former folly::Singleton<ConfigSource> becomes a binding in the
// composition root, and its users ask for it in their constructors.
struct IConfigSource {
  virtual ~IConfigSource() = default;
  virtual std::string get(const std::string& key) const = 0;
};
struct ConfigSource : IConfigSource {
  std::string get(const std::string& key) const override {
    return key + "=1";
  }
};

class FeatureFlags {
 public:
  explicit FeatureFlags(IConfigSource& config) : config_(config) {}
  bool enabled(const std::string& name) const {
    return config_.get(name) == name + "=1";
  }

 private:
  IConfigSource& config_;
};

struct AppModule
    : di::Module<
          di::Bind<IConfigSource, ConfigSource, di::Ctor<>>,
          di::Bind<FeatureFlags, FeatureFlags, di::Ctor<IConfigSource&>>,
          di::SyncOnly> {};
// [/doc:singleton_after]

} // namespace migrate

extern template class facebook::di::Container<migrate::GatewayModule>;
extern template class facebook::di::Container<migrate::AppModule>;
