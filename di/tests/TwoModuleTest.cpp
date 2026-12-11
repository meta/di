/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

// A holder TU: it sees keys only, never an impl.

#include <di/tests/twomodule/App.h>
#include <di/tests/twomodule/Storage.h>
#include <folly/portability/GTest.h>

namespace t = di_two_module;
namespace di = facebook::di;

TEST(TwoModuleTest, AppUsesBothModules) {
  di::Container<t::AppModule> c;
  c.build();
  EXPECT_EQ(c.get<t::IApp>().run(), (40 + 2) * 2);
}

TEST(TwoModuleTest, SubmoduleBuildsAlone) {
  di::Container<t::StorageModule> c;
  c.build();
  EXPECT_EQ(c.get<t::IStore>().value(), 40);
}
