/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Modules for ContainerTest. TestModules.cpp is their owner TU; every other
// TU sees only these keys and the names-only Container.h.

#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <di/Bind.h>
#include <di/Container.h>
#include <di/Module.h>
#include <folly/executors/ManualExecutor.h>
#include <folly/memory/not_null.h>

namespace di_container_test {

namespace di = facebook::di;

// Owned by each test and provided as a di::Instance, never a global.
struct Log {
  std::shared_ptr<std::vector<std::string>> lines =
      std::make_shared<std::vector<std::string>>();
  int throwAt = -1;

  void add(std::string line) const {
    lines->push_back(std::move(line));
  }
};

template <int K>
struct I {
  virtual ~I() = default;
  virtual int id() const = 0;
};

template <int K>
class Node : public I<K> {
 public:
  explicit Node(const Log& log) : log_(log) {
    if (log.throwAt == K) {
      throw std::runtime_error("node " + std::to_string(K));
    }
    log_.add("+" + std::to_string(K));
  }
  Node(const Log& log, I<K - 1>&) : Node(log) {}
  ~Node() override {
    log_.add("-" + std::to_string(K));
  }
  int id() const override {
    return K;
  }

 private:
  Log log_;
};

template <int K>
using LeafBind = di::Bind<I<K>, Node<K>, di::Ctor<const Log&>>;
template <int K>
using ChainBind = di::Bind<I<K>, Node<K>, di::Ctor<const Log&, I<K - 1>&>>;

// 4 -> 3 -> 2 -> 1 -> 0, declared in reverse so declaration order differs
// from topological order.
struct ChainModule : di::Module<
                         di::Instance<Log>,
                         ChainBind<4>,
                         ChainBind<3>,
                         ChainBind<2>,
                         ChainBind<1>,
                         LeafBind<0>,
                         di::Roots<I<4>>,
                         di::SyncOnly> {};

struct Config {
  int value = 0;
};
struct IUsesConfig {
  virtual ~IUsesConfig() = default;
  virtual int value() const = 0;
};
class UsesConfig : public IUsesConfig {
 public:
  explicit UsesConfig(const Config& config) : value_(config.value) {}
  int value() const override {
    return value_;
  }

 private:
  int value_;
};
struct ConfigModule
    : di::Module<
          di::Instance<Config>,
          di::Bind<IUsesConfig, UsesConfig, di::Ctor<const Config&>>,
          di::Roots<IUsesConfig>,
          di::SyncOnly> {};

// I<9> is bound but nothing the root needs reaches it.
struct PartialModule : di::Module<
                           di::Instance<Log>,
                           LeafBind<0>,
                           LeafBind<9>,
                           di::Roots<I<0>>,
                           di::SyncOnly> {};

template <int K>
struct J {
  virtual ~J() = default;
};
template <int K>
struct JImpl : J<K> {};
struct IRoot57 {
  virtual ~IRoot57() = default;
};
struct Deps57 {
  J<0>& f0;
  const J<1>& f1;
  folly::not_null_shared_ptr<J<2>> f2;
  std::shared_ptr<J<3>> f3;
  J<4>& f4;
  const J<5>& f5;
  folly::not_null_shared_ptr<J<6>> f6;
  std::shared_ptr<J<7>> f7;
  J<8>& f8;
  const J<9>& f9;
  folly::not_null_shared_ptr<J<10>> f10;
  std::shared_ptr<J<11>> f11;
  J<12>& f12;
  const J<13>& f13;
  folly::not_null_shared_ptr<J<14>> f14;
  std::shared_ptr<J<15>> f15;
  J<16>& f16;
  const J<17>& f17;
  folly::not_null_shared_ptr<J<18>> f18;
  std::shared_ptr<J<19>> f19;
  J<20>& f20;
  const J<21>& f21;
  folly::not_null_shared_ptr<J<22>> f22;
  std::shared_ptr<J<23>> f23;
  J<24>& f24;
  const J<25>& f25;
  folly::not_null_shared_ptr<J<26>> f26;
  std::shared_ptr<J<27>> f27;
  J<28>& f28;
  const J<29>& f29;
  folly::not_null_shared_ptr<J<30>> f30;
  std::shared_ptr<J<31>> f31;
  J<32>& f32;
  const J<33>& f33;
  folly::not_null_shared_ptr<J<34>> f34;
  std::shared_ptr<J<35>> f35;
  J<36>& f36;
  const J<37>& f37;
  folly::not_null_shared_ptr<J<38>> f38;
  std::shared_ptr<J<39>> f39;
  J<40>& f40;
  const J<41>& f41;
  folly::not_null_shared_ptr<J<42>> f42;
  std::shared_ptr<J<43>> f43;
  J<44>& f44;
  const J<45>& f45;
  folly::not_null_shared_ptr<J<46>> f46;
  std::shared_ptr<J<47>> f47;
  J<48>& f48;
  const J<49>& f49;
  folly::not_null_shared_ptr<J<50>> f50;
  std::shared_ptr<J<51>> f51;
  J<52>& f52;
  const J<53>& f53;
  folly::not_null_shared_ptr<J<54>> f54;
  std::shared_ptr<J<55>> f55;
  J<56>& f56;
};
struct Root57 : IRoot57 {
  using Deps = Deps57;
  explicit Root57(Deps57 d)
      : addrs{static_cast<const void*>(&d.f0),
              static_cast<const void*>(&d.f1),
              static_cast<const void*>(d.f2.get()),
              static_cast<const void*>(d.f3.get()),
              static_cast<const void*>(&d.f4),
              static_cast<const void*>(&d.f5),
              static_cast<const void*>(d.f6.get()),
              static_cast<const void*>(d.f7.get()),
              static_cast<const void*>(&d.f8),
              static_cast<const void*>(&d.f9),
              static_cast<const void*>(d.f10.get()),
              static_cast<const void*>(d.f11.get()),
              static_cast<const void*>(&d.f12),
              static_cast<const void*>(&d.f13),
              static_cast<const void*>(d.f14.get()),
              static_cast<const void*>(d.f15.get()),
              static_cast<const void*>(&d.f16),
              static_cast<const void*>(&d.f17),
              static_cast<const void*>(d.f18.get()),
              static_cast<const void*>(d.f19.get()),
              static_cast<const void*>(&d.f20),
              static_cast<const void*>(&d.f21),
              static_cast<const void*>(d.f22.get()),
              static_cast<const void*>(d.f23.get()),
              static_cast<const void*>(&d.f24),
              static_cast<const void*>(&d.f25),
              static_cast<const void*>(d.f26.get()),
              static_cast<const void*>(d.f27.get()),
              static_cast<const void*>(&d.f28),
              static_cast<const void*>(&d.f29),
              static_cast<const void*>(d.f30.get()),
              static_cast<const void*>(d.f31.get()),
              static_cast<const void*>(&d.f32),
              static_cast<const void*>(&d.f33),
              static_cast<const void*>(d.f34.get()),
              static_cast<const void*>(d.f35.get()),
              static_cast<const void*>(&d.f36),
              static_cast<const void*>(&d.f37),
              static_cast<const void*>(d.f38.get()),
              static_cast<const void*>(d.f39.get()),
              static_cast<const void*>(&d.f40),
              static_cast<const void*>(&d.f41),
              static_cast<const void*>(d.f42.get()),
              static_cast<const void*>(d.f43.get()),
              static_cast<const void*>(&d.f44),
              static_cast<const void*>(&d.f45),
              static_cast<const void*>(d.f46.get()),
              static_cast<const void*>(d.f47.get()),
              static_cast<const void*>(&d.f48),
              static_cast<const void*>(&d.f49),
              static_cast<const void*>(d.f50.get()),
              static_cast<const void*>(d.f51.get()),
              static_cast<const void*>(&d.f52),
              static_cast<const void*>(&d.f53),
              static_cast<const void*>(d.f54.get()),
              static_cast<const void*>(d.f55.get()),
              static_cast<const void*>(&d.f56)} {}
  const void* addrs[57];
};

template <class Seq>
struct Deps57ModuleFor;
template <int... K>
struct Deps57ModuleFor<std::integer_sequence<int, K...>> {
  using type = di::Module<
      di::Bind<J<K>, JImpl<K>, di::Ctor<>>...,
      di::Bind<IRoot57, Root57>,
      di::SyncOnly>;
};
// No Roots: every key is exported, so the test can compare each field.
struct Deps57Module
    : Deps57ModuleFor<std::make_integer_sequence<int, 57>>::type {};

struct IConsumer {
  virtual ~IConsumer() = default;
  virtual const I<0>* seen() const = 0;
};
class Consumer : public IConsumer {
 public:
  explicit Consumer(I<0>& zero) : seen_(&zero) {}
  const I<0>* seen() const override {
    return seen_;
  }

 private:
  const I<0>* seen_;
};
struct InlineModule
    : di::Module<
          di::Instance<Log>,
          di::Bind<I<0>, Node<0>, di::Ctor<const Log&>, di::Inline>,
          di::Bind<IConsumer, Consumer, di::Ctor<I<0>&>>,
          di::SyncOnly> {};

std::unique_ptr<Node<0>> makeNullNode(const Log& log);
struct NullFnModule : di::Module<
                          di::Instance<Log>,
                          di::Bind<I<0>, Node<0>, di::Fn<&makeNullNode>>,
                          di::Roots<I<0>>,
                          di::SyncOnly> {};

// A provided value under a qualified key.
using Port = di::Named<Config, "port">;
class UsesPort : public IUsesConfig {
 public:
  explicit UsesPort(di::Named<const Config&, "port"> port)
      : value_(port.get().value) {}
  int value() const override {
    return value_;
  }

 private:
  int value_;
};
struct NamedInstanceModule
    : di::Module<
          di::Instance<Port>,
          di::Bind<
              IUsesConfig,
              UsesPort,
              di::Ctor<di::Named<const Config&, "port">>>,
          di::SyncOnly> {};

// Common constructor parameter spellings for one dependency.
struct ISpellings {
  virtual ~ISpellings() = default;
};
struct Spellings : ISpellings {
  Spellings(
      const std::shared_ptr<I<0>>& constRefShared,
      std::shared_ptr<const I<0>> sharedConst,
      const I<0>* constPtr,
      const std::weak_ptr<I<0>>& constRefWeak)
      : seen{
            constRefShared.get(),
            sharedConst.get(),
            constPtr,
            constRefWeak.lock().get()} {}
  const I<0>* seen[4];
};
struct SpellingsModule : di::Module<
                             di::Instance<Log>,
                             LeafBind<0>,
                             di::Bind<
                                 ISpellings,
                                 Spellings,
                                 di::Ctor<
                                     const std::shared_ptr<I<0>>&,
                                     std::shared_ptr<const I<0>>,
                                     const I<0>*,
                                     const std::weak_ptr<I<0>>&>>,
                             di::SyncOnly> {};

struct UsesExecutor {
  explicit UsesExecutor(folly::Executor::KeepAlive<> executor)
      : executor{std::move(executor)} {}
  folly::Executor::KeepAlive<> executor;
};
struct KeepAliveModule
    : di::Module<
          di::Bind<folly::Executor, folly::ManualExecutor, di::Ctor<>>,
          di::Bind<
              UsesExecutor,
              UsesExecutor,
              di::Ctor<folly::Executor::KeepAlive<>>>,
          di::SyncOnly> {};

} // namespace di_container_test

extern template class facebook::di::Container<di_container_test::ChainModule>;
extern template class facebook::di::Container<di_container_test::ConfigModule>;
extern template class facebook::di::Container<di_container_test::PartialModule>;
extern template class facebook::di::Container<di_container_test::Deps57Module>;
extern template class facebook::di::Container<di_container_test::InlineModule>;
extern template class facebook::di::Container<di_container_test::NullFnModule>;
extern template class facebook::di::Container<
    di_container_test::SpellingsModule>;
extern template class facebook::di::Container<
    di_container_test::NamedInstanceModule>;
extern template class facebook::di::Container<
    di_container_test::KeepAliveModule>;
