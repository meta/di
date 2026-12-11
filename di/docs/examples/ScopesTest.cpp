/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/docs/examples/Scopes.h>

#include <di/ContainerImpl.h>
#include <di/Scope.h>
#include <folly/portability/GTest.h>

template class facebook::di::Container<scopes::App>;
template class facebook::di::Container<scopes::AccountApp>;

namespace {

namespace di = facebook::di;

TEST(Scopes, EachRequestGetsItsOwnHandler) {
  di::Container<scopes::App> app;
  app.build();
  // [doc:enter]
  auto& requests = app.get<scopes::RequestFactory>();
  auto first = requests.enter(scopes::Request{.user = 1});
  auto second = requests.enter(scopes::Request{.user = 2});
  // [/doc:enter]
  EXPECT_EQ(first.get<scopes::RequestHandler>().handle(), "profile 1");
  EXPECT_EQ(second.get<scopes::RequestHandler>().handle(), "profile 2");
  EXPECT_NE(
      &first.get<scopes::RequestHandler>(),
      &second.get<scopes::RequestHandler>());
}

TEST(Scopes, NestedRequestSeesItsAccountSession) {
  di::Container<scopes::AccountApp> app;
  app.build();
  // [doc:nested]
  auto account = app.get<scopes::AccountFactory>().enter(scopes::Account{7});
  auto request = account.get<scopes::AccountRequestFactory>().enter(
      scopes::Request{.user = 3});
  // [/doc:nested]
  EXPECT_EQ(
      request.get<scopes::AccountRequestHandler>().handle(),
      "account 7: profile 3");
}

} // namespace
