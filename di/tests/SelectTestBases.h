/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// A test base over a module with a di::Select. SelectTestBases.cpp is its
// owner TU.

#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include <di/Bind.h>
#include <di/Module.h>
#include <di/testing/TestContainer.h>
#include <folly/portability/GMock.h>

namespace di_select_tb {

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
inline Log makeLog() {
  return Log{};
}

struct IFooADep {
  virtual ~IFooADep() = default;
};
struct FooADep : IFooADep {};
struct IFoo {
  virtual ~IFoo() = default;
  virtual std::string name() const = 0;
};
struct FooA : IFoo {
  explicit FooA(IFooADep&) {}
  std::string name() const override {
    return "FooA";
  }
};
struct FooB : IFoo {
  std::string name() const override {
    return "FooB";
  }
};
struct MockFoo : IFoo {
  MOCK_METHOD(std::string, name, (), (const, override));
};
inline bool pickFirst(const Log& log) {
  log.add("pick");
  return true;
}

struct FooModule : di::Module<
                       di::Instance<Log>,
                       di::Bind<IFooADep, FooADep, di::Ctor<>>,
                       di::Bind<
                           IFoo,
                           di::Select<
                               &pickFirst,
                               di::Alt<FooA, di::Ctor<IFooADep&>>,
                               di::Alt<FooB, di::Ctor<>>>>> {};
struct FooBase
    : di::testing::TestBase<FooModule, di::testing::Defaults<&makeLog>> {};

// A di::Transient key only one alternative needs.
struct IToken {
  virtual ~IToken() = default;
};
struct Token : IToken {};
struct IGate {
  virtual ~IGate() = default;
  virtual bool open() const = 0;
};
struct Open : IGate {
  explicit Open(std::unique_ptr<IToken>) {}
  bool open() const override {
    return true;
  }
};
struct Shut : IGate {
  bool open() const override {
    return false;
  }
};
struct GateModule
    : di::Module<
          di::Instance<Log>,
          di::Bind<IToken, Token, di::Ctor<>, di::Transient>,
          di::Bind<
              IGate,
              di::Select<
                  &pickFirst,
                  di::Alt<Open, di::Ctor<std::unique_ptr<IToken>>>,
                  di::Alt<Shut, di::Ctor<>>>>> {};
struct GateBase
    : di::testing::TestBase<GateModule, di::testing::Defaults<&makeLog>> {};

} // namespace di_select_tb

template <>
struct facebook::di::testing::MockFor<di_select_tb::IFoo> {
  using type = di_select_tb::MockFoo;
};

extern template class facebook::di::testing::TestContainer<
    di_select_tb::FooBase>;
extern template class facebook::di::testing::TestContainer<
    di_select_tb::GateBase>;
