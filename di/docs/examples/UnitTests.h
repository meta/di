/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Guide 10: unit-test a class with everything else mocked.

#include <string>

#include <di/Bind.h>
#include <di/Module.h>
#include <di/docs/examples/Scopes.h>
#include <di/testing/TestContainer.h>
#include <folly/portability/GMock.h>

namespace unit {

namespace di = facebook::di;

// [doc:production]
// Production code: the deduper under test, and what it uses.
struct IMessageStore {
  virtual ~IMessageStore() = default;
  virtual bool hasMessage(int id) const = 0;
};
struct MessageStore : IMessageStore {
  bool hasMessage(int id) const override {
    return id % 2 == 0;
  }
};

struct IClock {
  virtual ~IClock() = default;
  virtual int nowSeconds() const = 0;
};
struct SystemClock : IClock {
  int nowSeconds() const override {
    return 100;
  }
};

struct IDeduper {
  virtual ~IDeduper() = default;
  virtual bool isDuplicate(int id) const = 0;
};
struct DeduperDeps {
  IMessageStore& store;
  IClock& clock;
};
class Deduper : public IDeduper {
 public:
  using Deps = DeduperDeps;
  explicit Deduper(DeduperDeps deps) : store_(deps.store) {}
  bool isDuplicate(int id) const override {
    return store_.hasMessage(id);
  }

 private:
  IMessageStore& store_;
};

struct MessagingModule : di::Module<
                             di::Bind<IMessageStore, MessageStore, di::Ctor<>>,
                             di::Bind<IClock, SystemClock, di::Ctor<>>,
                             di::Bind<IDeduper, Deduper>> {};
// [/doc:production]

// [doc:mocks]
struct MockMessageStore : IMessageStore {
  MOCK_METHOD(bool, hasMessage, (int), (const, override));
};
// [/doc:mocks]

// [doc:base]
// Every key starts as its mock (when it has one); the class under test is
// real. One owner TU precompiles both builders for every key.
struct MessagingTestBase
    : di::testing::TestBase<MessagingModule, di::testing::Real<IDeduper>> {};
// [/doc:base]

// [doc:scope_base]
struct RequestTestBase
    : di::testing::
          TestBase<scopes::RequestScope, di::testing::Parent<scopes::App>> {};
// [/doc:scope_base]

struct MockStore : scopes::IStore {
  MOCK_METHOD(std::string, profile, (int), (const, override));
};

} // namespace unit

// [doc:mock_for]
template <>
struct facebook::di::testing::MockFor<unit::IMessageStore> {
  using type = unit::MockMessageStore;
};
// [/doc:mock_for]

template <>
struct facebook::di::testing::MockFor<scopes::IStore> {
  using type = unit::MockStore;
};

extern template class facebook::di::testing::TestContainer<
    unit::MessagingTestBase>;
extern template class facebook::di::testing::TestContainer<
    unit::RequestTestBase>;
