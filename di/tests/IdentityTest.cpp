/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <algorithm>
#include <cstddef>
#include <memory>
#include <string>
#include <vector>

#include <di/tests/IdentityModules.h>
#include <folly/coro/Cleanup.h>
#include <folly/coro/GtestHelpers.h>
#include <folly/portability/GTest.h>

namespace t = di_identity_test;
namespace di = facebook::di;

namespace {

std::size_t count(const std::vector<std::string>& lines, const std::string& e) {
  return static_cast<std::size_t>(std::count(lines.begin(), lines.end(), e));
}

std::size_t at(const std::vector<std::string>& lines, const std::string& e) {
  return static_cast<std::size_t>(
      std::find(lines.begin(), lines.end(), e) - lines.begin());
}

} // namespace

TEST(IdentityTest, SharedImplIsOneObject) {
  t::Log log;
  di::Container<t::SharedImpl> c{di::provide(log)};
  c.build();
  EXPECT_EQ(
      dynamic_cast<t::Both*>(&c.get<t::IA>()),
      dynamic_cast<t::Both*>(&c.get<t::IB>()));
  EXPECT_EQ(
      dynamic_cast<t::Both*>(&c.get<t::UsesA>().a()),
      dynamic_cast<t::Both*>(&c.get<t::UsesB>().b()));
  EXPECT_EQ(count(log.lines(), "+Both"), 1u);
}

TEST(IdentityTest, QualifierKeepsTwoObjects) {
  t::Log log;
  di::Container<t::QualifiedImpl> c{di::provide(log)};
  c.build();
  EXPECT_NE(
      dynamic_cast<t::Both*>(&c.get<t::IA>()),
      dynamic_cast<t::Both*>(&c.get<di::Named<t::IB, "x">>()));
  EXPECT_EQ(count(log.lines(), "+Both"), 2u);
}

TEST(IdentityTest, MergedNodeOutlivesConsumersOfEveryKey) {
  t::Log log;
  {
    di::Container<t::SharedImpl> c{di::provide(log)};
    c.build();
  }
  const auto lines = log.lines();
  EXPECT_EQ(count(lines, "-Both"), 1u);
  EXPECT_LT(at(lines, "-UsesA"), at(lines, "-Both"));
  EXPECT_LT(at(lines, "-UsesB"), at(lines, "-Both"));
}

CO_TEST(IdentityTest, MergedAsyncNodeBuildsOnce) {
  t::Log log;
  di::Container<t::SharedAsyncImpl> c{di::provide(log)};
  co_await c.co_build();
  EXPECT_EQ(
      dynamic_cast<t::Both*>(&c.get<t::IA>()),
      dynamic_cast<t::Both*>(&c.get<t::IB>()));
  EXPECT_EQ(count(log.lines(), "+Both"), 1u);
  co_await folly::coro::co_cleanup(std::move(c));
}

TEST(IdentityTest, AliasServesTheSameObject) {
  t::Log log;
  di::Container<t::AliasModule> c{di::provide(log)};
  c.build();
  EXPECT_EQ(
      dynamic_cast<t::Both*>(&c.get<t::UsesA>().a()),
      dynamic_cast<t::Both*>(&c.get<t::UsesB>().b()));
  EXPECT_EQ(count(log.lines(), "+Both"), 1u);
}

TEST(IdentityTest, AliasChainIsOneObject) {
  t::Log log;
  di::Container<t::AliasChainModule> c{di::provide(log)};
  c.build();
  EXPECT_EQ(
      dynamic_cast<t::Both*>(&c.get<t::IA>()),
      dynamic_cast<t::Both*>(&c.get<t::IC>()));
  EXPECT_EQ(count(log.lines(), "+Both"), 1u);
}

TEST(IdentityTest, AliasedNodeOutlivesAliasConsumers) {
  t::Log log;
  {
    di::Container<t::AliasModule> c{di::provide(log)};
    c.build();
  }
  const auto lines = log.lines();
  EXPECT_EQ(count(lines, "-Both"), 1u);
  EXPECT_LT(at(lines, "-UsesB"), at(lines, "-Both"));
}

TEST(IdentityTest, ProjectionSharesOwnership) {
  t::Log log;
  std::shared_ptr<t::IA> held;
  {
    di::Container<t::ProjectModule> c{di::provide(log)};
    c.build();
    held = c.shared<t::IA>();
  }
  EXPECT_EQ(count(log.lines(), "-Pair"), 0u);
  held.reset();
  EXPECT_EQ(count(log.lines(), "-Pair"), 1u);
}

TEST(IdentityTest, ProjectionBreaksACycle) {
  t::Log log;
  di::Container<t::ProjectModule> c{di::provide(log)};
  c.build();
  auto& a = dynamic_cast<t::PartA&>(c.get<t::UsesA>().a());
  auto& b = dynamic_cast<t::PartB&>(c.get<t::UsesB>().b());
  EXPECT_EQ(a.peer, &b);
  EXPECT_EQ(b.peer, &a);
  EXPECT_EQ(count(log.lines(), "+Pair"), 1u);
}

TEST(IdentityTest, ProjectedNodeOutlivesProjectionConsumers) {
  t::Log log;
  {
    di::Container<t::ProjectModule> c{di::provide(log)};
    c.build();
  }
  const auto lines = log.lines();
  EXPECT_LT(at(lines, "-UsesA"), at(lines, "-Pair"));
  EXPECT_LT(at(lines, "-UsesB"), at(lines, "-Pair"));
}

TEST(IdentityTest, AliasOfAProjectionServesTheMember) {
  t::Log log;
  di::Container<t::ProjectChainModule> c{di::provide(log)};
  c.build();
  auto& part = c.get<t::PartA>();
  EXPECT_EQ(dynamic_cast<t::PartA*>(&c.get<t::IA2>()), &part);
  EXPECT_EQ(dynamic_cast<t::PartA*>(&c.get<t::IA>()), &part);
}

TEST(IdentityTest, ProjectionOfAProjectionServesTheInnerMember) {
  t::Log log;
  di::Container<t::ProjectChainModule> c{di::provide(log)};
  c.build();
  EXPECT_EQ(dynamic_cast<t::Leaf*>(&c.get<t::IX>()), &c.get<t::PartA>().leaf);
  EXPECT_EQ(count(log.lines(), "+Pair"), 1u);
}

TEST(IdentityTest, OverrideReplacesTheBinding) {
  di::Container<t::Harness> c;
  c.build();
  EXPECT_EQ(c.get<t::Reader>().read(), 2);
}

TEST(IdentityTest, OverrideOfEveryKeyKeepsOneObject) {
  t::Log log;
  di::Container<t::OverrideBoth> c{di::provide(log)};
  c.build();
  EXPECT_EQ(
      dynamic_cast<t::Other*>(&c.get<t::IA>()),
      dynamic_cast<t::Other*>(&c.get<t::IB>()));
  EXPECT_EQ(count(log.lines(), "+Other"), 1u);
  EXPECT_EQ(count(log.lines(), "+Both"), 0u);
}

TEST(IdentityTest, PerKeySplitsDeliberately) {
  t::Log log;
  di::Container<t::SplitBoth> c{di::provide(log)};
  c.build();
  EXPECT_NE(dynamic_cast<t::OtherA*>(&c.get<t::IA>()), nullptr);
  EXPECT_NE(dynamic_cast<t::Both*>(&c.get<t::IB>()), nullptr);
  EXPECT_EQ(count(log.lines(), "+OtherA"), 1u);
  EXPECT_EQ(count(log.lines(), "+Both"), 1u);
}

TEST(IdentityTest, AliasFollowsAnOverrideOfItsTarget) {
  t::Log log;
  di::Container<t::OverrideAliased> c{di::provide(log)};
  c.build();
  EXPECT_EQ(
      dynamic_cast<t::Other*>(&c.get<t::IA>()),
      dynamic_cast<t::Other*>(&c.get<t::IB>()));
  EXPECT_NE(dynamic_cast<t::Other*>(&c.get<t::IB>()), nullptr);
  EXPECT_EQ(count(log.lines(), "+Both"), 0u);
}
