/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// A test base with Absent, Transient, Factory, Provider/Optional readers and
// a Named key, for TestContainerDynamicTest. DynamicTestBases.cpp is its
// owner TU.

#include <memory>
#include <string>
#include <utility>

#include <di/Bind.h>
#include <di/Fwd.h>
#include <di/Module.h>
#include <di/testing/TestContainer.h>
#include <folly/portability/GMock.h>

namespace di_dyn_test {

namespace di = facebook::di;

// Absent in the base: users see -1 unless a test supplies a clock.
struct IClock {
  virtual ~IClock() = default;
  virtual int now() const = 0;
};
struct Clock : IClock {
  int now() const override {
    return 7;
  }
};
struct MockClock : IClock {
  MOCK_METHOD(int, now, (), (const, override));
};
struct IUser {
  virtual ~IUser() = default;
  virtual int now() const = 0;
};
struct User : IUser {
  explicit User(di::Optional<IClock> clock) : clock_(clock) {}
  int now() const override {
    return clock_ ? clock_->now() : -1;
  }

 private:
  di::Optional<IClock> clock_;
};

class Counter {
 public:
  int take() {
    return ++next_;
  }

 private:
  int next_ = 0;
};
// Transient in the base: real tokens count from 1, fakes from 101.
struct IToken {
  virtual ~IToken() = default;
  virtual int serial() const = 0;
};
struct Token : IToken {
  explicit Token(Counter& counter) : serial_(counter.take()) {}
  int serial() const override {
    return serial_;
  }

 private:
  int serial_;
};
struct FakeToken : IToken {
  explicit FakeToken(Counter& counter) : serial_(100 + counter.take()) {}
  int serial() const override {
    return serial_;
  }

 private:
  int serial_;
};
struct MockToken : IToken {
  MOCK_METHOD(int, serial, (), (const, override));
};
struct IHolder {
  virtual ~IHolder() = default;
  virtual int first() const = 0;
  virtual int second() const = 0;
};
struct Holder : IHolder {
  Holder(std::unique_ptr<IToken> a, std::unique_ptr<IToken> b)
      : a_(std::move(a)), b_(std::move(b)) {}
  int first() const override {
    return a_->serial();
  }
  int second() const override {
    return b_->serial();
  }

 private:
  std::unique_ptr<IToken> a_;
  std::unique_ptr<IToken> b_;
};

struct Endpoint {
  std::string host;
};
struct IConn {
  virtual ~IConn() = default;
  virtual std::string describe() const = 0;
};
struct ConnDeps {
  Counter& counter;
};
struct Conn : IConn {
  using Deps = ConnDeps;
  Conn(ConnDeps, Endpoint endpoint) : host_(std::move(endpoint.host)) {}
  std::string describe() const override {
    return "real " + host_;
  }

 private:
  std::string host_;
};
struct FakeConn : IConn {
  using Deps = ConnDeps;
  FakeConn(ConnDeps deps, Endpoint endpoint)
      : host_(std::move(endpoint.host)), serial_(deps.counter.take()) {}
  std::string describe() const override {
    return "fake " + host_ + " #" + std::to_string(serial_);
  }

 private:
  std::string host_;
  int serial_;
};
using ConnFactory = di::Factory<di::Owned<IConn>(Endpoint)>;

// Mocked by default; a reader takes it by reference, Provider and Optional.
struct IStore {
  virtual ~IStore() = default;
};
struct Store : IStore {};
struct MockStore : IStore {};
struct FakeStore : IStore {};
struct IReader {
  virtual ~IReader() = default;
  virtual const IStore* viaRef() const = 0;
  virtual const IStore* viaProvider() const = 0;
  virtual const IStore* viaOptional() const = 0;
};
struct Reader : IReader {
  Reader(IStore& ref, di::Provider<IStore> provider, di::Optional<IStore> opt)
      : ref_(ref), provider_(provider), opt_(opt) {}
  const IStore* viaRef() const override {
    return &ref_;
  }
  const IStore* viaProvider() const override {
    return &provider_.get();
  }
  const IStore* viaOptional() const override {
    return opt_.get();
  }

 private:
  IStore& ref_;
  di::Provider<IStore> provider_;
  di::Optional<IStore> opt_;
};

struct IExec {
  virtual ~IExec() = default;
  virtual int lanes() const = 0;
};
struct Exec : IExec {
  int lanes() const override {
    return 4;
  }
};
struct FakeExec : IExec {
  int lanes() const override {
    return 1;
  }
};
using IoExec = di::Named<IExec, "io">;
struct IScheduler {
  virtual ~IScheduler() = default;
  virtual int lanes() const = 0;
};
struct Scheduler : IScheduler {
  explicit Scheduler(di::Named<IExec&, "io"> exec) : exec_(exec) {}
  int lanes() const override {
    return exec_.lanes();
  }

 private:
  IExec& exec_;
};

struct DynamicModule
    : di::Module<
          di::Absent<IClock>,
          di::Bind<IUser, User, di::Ctor<di::Optional<IClock>>>,
          di::Bind<Counter, Counter, di::Ctor<>>,
          di::Bind<IToken, Token, di::Ctor<Counter&>, di::Transient>,
          di::Bind<
              IHolder,
              Holder,
              di::Ctor<std::unique_ptr<IToken>, std::unique_ptr<IToken>>>,
          di::Bind<ConnFactory, Conn>,
          di::Bind<IStore, Store, di::Ctor<>>,
          di::Bind<
              IReader,
              Reader,
              di::Ctor<IStore&, di::Provider<IStore>, di::Optional<IStore>>>,
          di::Bind<IoExec, Exec, di::Ctor<>>,
          di::Bind<IScheduler, Scheduler, di::Ctor<di::Named<IExec&, "io">>>> {
};
struct DynamicBase : di::testing::TestBase<DynamicModule> {};

} // namespace di_dyn_test

template <>
struct facebook::di::testing::MockFor<di_dyn_test::IClock> {
  using type = di_dyn_test::MockClock;
};
template <>
struct facebook::di::testing::MockFor<di_dyn_test::IToken> {
  using type = di_dyn_test::MockToken;
};
template <>
struct facebook::di::testing::MockFor<di_dyn_test::IStore> {
  using type = di_dyn_test::MockStore;
};

extern template class facebook::di::testing::TestContainer<
    di_dyn_test::DynamicBase>;
