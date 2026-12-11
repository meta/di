/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/Bind.h>
#include <di/Module.h>
#include <di/testing/TestContainer.h>
#include <di/testing/TestContainerImpl.h>
#include <folly/init/Init.h>
#include <gmock/gmock.h>
#include <gtest/gtest.h>

namespace consumer {

namespace di = facebook::di;

struct IStore {
  virtual ~IStore() = default;
  virtual bool has(int id) const = 0;
};

struct Store : IStore {
  bool has(int id) const override {
    return id % 2 == 0;
  }
};

struct CheckerDeps {
  IStore& store;
};

class Checker {
 public:
  using Deps = CheckerDeps;
  explicit Checker(CheckerDeps deps) : store_(deps.store) {}
  bool check(int id) const {
    return store_.has(id);
  }

 private:
  IStore& store_;
};

struct AppModule : di::Module<
                       di::Bind<IStore, Store, di::Ctor<>>,
                       di::Bind<Checker, Checker>> {};

struct MockStore : IStore {
  MOCK_METHOD(bool, has, (int), (const, override));
};

struct AppTestBase
    : di::testing::TestBase<AppModule, di::testing::Real<Checker>> {};

} // namespace consumer

template <>
struct facebook::di::testing::MockFor<consumer::IStore> {
  using type = consumer::MockStore;
};

template class facebook::di::testing::TestContainer<consumer::AppTestBase>;

TEST(Consumer, MocksAKeyWithTheInstalledTestingLibrary) {
  facebook::di::testing::TestContainer<consumer::AppTestBase> c;
  EXPECT_CALL(c.mock<consumer::IStore>(), has(7))
      .WillOnce(::testing::Return(true));
  EXPECT_TRUE(c.get<consumer::Checker>().check(7));
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  const folly::Init init(&argc, &argv);
  return RUN_ALL_TESTS();
}
