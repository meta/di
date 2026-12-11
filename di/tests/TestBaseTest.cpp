/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/Bind.h>
#include <di/Module.h>
#include <di/testing/TestBase.h>
#include <folly/portability/GTest.h>

namespace di = facebook::di;
namespace dt = facebook::di::testing;

namespace di_test_base_test {

struct IStore {
  virtual ~IStore() = default;
};
struct IReadable {
  virtual ~IReadable() = default;
};
struct Store : IStore, IReadable {};
struct MockStore : IStore {};
struct IClock {
  virtual ~IClock() = default;
};
struct Clock : IClock {};
struct INoMock {
  virtual ~INoMock() = default;
};
struct NoMock : INoMock {};
struct NotAMock {};

struct Mod : di::Module<
                 di::Bind<IStore, Store, di::Ctor<>>,
                 di::Alias<IReadable, IStore>,
                 di::Bind<IClock, Clock, di::Ctor<>>,
                 di::Bind<INoMock, NoMock, di::Ctor<>>> {};
struct Base : dt::TestBase<Mod, dt::Real<IClock>> {};

} // namespace di_test_base_test

template <>
struct facebook::di::testing::MockFor<di_test_base_test::IStore> {
  using type = di_test_base_test::MockStore;
};
// A MockFor whose type is not a mock of the key is not Mockable.
template <>
struct facebook::di::testing::MockFor<di_test_base_test::IClock> {
  using type = di_test_base_test::NotAMock;
};

namespace t = di_test_base_test;

static_assert(dt::realInBase_v<t::Base, t::IClock>);
static_assert(!dt::realInBase_v<t::Base, t::IStore>);
static_assert(dt::Mockable<t::IStore>);
static_assert(!dt::Mockable<t::INoMock>);
static_assert(!dt::Mockable<t::IClock>);

TEST(TestBaseTest, SiblingsShareOneObject) {
  constexpr auto store = dt::siblingsOf_v<t::Base, t::IStore>;
  EXPECT_EQ(store.count, 2u);
  EXPECT_TRUE(store.contains(dt::keyNode_v<t::Base, t::IStore>));
  EXPECT_TRUE(store.contains(dt::keyNode_v<t::Base, t::IReadable>));
  constexpr auto clock = dt::siblingsOf_v<t::Base, t::IClock>;
  EXPECT_EQ(clock.count, 1u);
  EXPECT_TRUE(clock.contains(dt::keyNode_v<t::Base, t::IClock>));
}
