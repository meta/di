/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Modules for TransientTest. TransientModules.cpp is their owner TU.

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <di/Bind.h>
#include <di/Container.h>
#include <di/Fwd.h>
#include <di/LazyContainer.h>
#include <di/Module.h>
#include <folly/memory/not_null.h>

namespace di_transient_test {

namespace di = facebook::di;

struct Log {
  std::shared_ptr<std::vector<std::string>> lines =
      std::make_shared<std::vector<std::string>>();

  void add(std::string line) const {
    lines->push_back(std::move(line));
  }
};

// Numbers the tokens a container makes.
class Counter {
 public:
  int take() {
    return ++next_;
  }

 private:
  int next_ = 0;
};

struct IStore {
  virtual ~IStore() = default;
};
struct Store : IStore {
  explicit Store(const Log& log) : log_(log) {}
  ~Store() override {
    log_.add("-Store");
  }

 private:
  Log log_;
};

struct IToken {
  virtual ~IToken() = default;
  virtual int serial() const = 0;
};
struct Token : IToken {
  Token(Counter& counter, IStore&, const Log& log)
      : serial_(counter.take()), log_(log) {}
  ~Token() override {
    log_.add("-Token");
  }
  int serial() const override {
    return serial_;
  }

 private:
  int serial_;
  Log log_;
};
// What a harness swaps in: serials from 100 on.
struct OtherToken : IToken {
  explicit OtherToken(Counter& counter) : serial_(100 + counter.take()) {}
  int serial() const override {
    return serial_;
  }

 private:
  int serial_;
};

struct IUser {
  virtual ~IUser() = default;
  virtual int serial() const = 0;
};
struct User : IUser {
  User(std::unique_ptr<IToken> token, const Log& log)
      : token_(std::move(token)), log_(log) {}
  ~User() override {
    log_.add("-User");
  }
  int serial() const override {
    return token_->serial();
  }

 private:
  std::unique_ptr<IToken> token_;
  Log log_;
};
struct IAuditor {
  virtual ~IAuditor() = default;
  virtual int serial() const = 0;
};
struct Auditor : IAuditor {
  explicit Auditor(std::unique_ptr<IToken> token) : token_(std::move(token)) {}
  int serial() const override {
    return token_->serial();
  }

 private:
  std::unique_ptr<IToken> token_;
};
struct ISharedUser {
  virtual ~ISharedUser() = default;
  virtual int serial() const = 0;
};
struct SharedUser : ISharedUser {
  explicit SharedUser(std::shared_ptr<IToken> token)
      : token_(std::move(token)) {}
  int serial() const override {
    return token_->serial();
  }

 private:
  std::shared_ptr<IToken> token_;
};
struct INotNullUser {
  virtual ~INotNullUser() = default;
  virtual int serial() const = 0;
};
struct NotNullUser : INotNullUser {
  explicit NotNullUser(folly::not_null_unique_ptr<IToken> token)
      : token_(std::move(token)) {}
  int serial() const override {
    return token_->serial();
  }

 private:
  folly::not_null_unique_ptr<IToken> token_;
};

// A value type made fresh for every by-value request.
struct Config {
  explicit Config(Counter& counter) : serial(counter.take()) {}
  int serial;
};
struct IValueUser {
  virtual ~IValueUser() = default;
  virtual int first() const = 0;
  virtual int second() const = 0;
};
struct ValueUser : IValueUser {
  ValueUser(Config a, Config b) : a_(a), b_(b) {}
  int first() const override {
    return a_.serial;
  }
  int second() const override {
    return b_.serial;
  }

 private:
  Config a_;
  Config b_;
};

struct TokenModule
    : di::Module<
          di::Instance<Log>,
          di::Bind<Counter, Counter, di::Ctor<>>,
          di::Bind<IStore, Store, di::Ctor<const Log&>>,
          di::Bind<
              IToken,
              Token,
              di::Ctor<Counter&, IStore&, const Log&>,
              di::Transient>,
          di::Bind<IUser, User, di::Ctor<std::unique_ptr<IToken>, const Log&>>,
          di::Bind<IAuditor, Auditor, di::Ctor<std::unique_ptr<IToken>>>,
          di::Bind<ISharedUser, SharedUser, di::Ctor<std::shared_ptr<IToken>>>,
          di::Bind<
              INotNullUser,
              NotNullUser,
              di::Ctor<folly::not_null_unique_ptr<IToken>>>,
          di::Bind<Config, Config, di::Ctor<Counter&>, di::Transient>,
          di::Bind<IValueUser, ValueUser, di::Ctor<Config, Config>>,
          di::SyncOnly> {};
struct HarnessModule
    : di::Module<
          TokenModule,
          di::Override<IToken, OtherToken, di::Ctor<Counter&>, di::Transient>> {
};

} // namespace di_transient_test

extern template class facebook::di::Container<di_transient_test::TokenModule>;
extern template class facebook::di::Container<di_transient_test::HarnessModule>;
extern template class facebook::di::LazyContainer<
    di_transient_test::TokenModule>;
