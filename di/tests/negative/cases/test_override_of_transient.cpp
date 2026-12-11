/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <memory>

#include <di/Bind.h>
#include <di/testing/TestContainer.h>

namespace di = facebook::di;

namespace di_diag_test {
struct IToken {
  virtual ~IToken() = default;
};
struct Token : IToken {};
struct MockToken : IToken {};
struct IClock {
  virtual ~IClock() = default;
};
struct MockClock : IClock {};
struct Endpoint {};
struct IConn {
  virtual ~IConn() = default;
};
struct ConnDeps {};
struct Conn : IConn {
  using Deps = ConnDeps;
  Conn(ConnDeps, Endpoint) {}
};
using ConnFactory = di::Factory<di::Owned<IConn>(Endpoint)>;
struct Mod : di::Module<
                 di::Bind<IToken, Token, di::Ctor<>, di::Transient>,
                 di::Absent<IClock>,
                 di::Bind<ConnFactory, Conn>> {};
struct Base : di::testing::TestBase<Mod> {};
} // namespace di_diag_test

template <>
struct facebook::di::testing::MockFor<di_diag_test::IToken> {
  using type = di_diag_test::MockToken;
};
template <>
struct facebook::di::testing::MockFor<di_diag_test::IClock> {
  using type = di_diag_test::MockClock;
};

void use(di::testing::TestContainer<di_diag_test::Base>& c) {
  c.override<di_diag_test::IToken>(std::make_shared<di_diag_test::Token>());
}
