/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/docs/examples/Harness.h>

#include <memory>
#include <string>
#include <vector>

#include <di/ContainerImpl.h>
#include <di/Errors.h>
#include <di/testing/TestContainerImpl.h>
#include <folly/portability/GTest.h>

template class facebook::di::Container<harness::NotifierHarness>;
template class facebook::di::Container<harness::FrozenReads>;
template class facebook::di::testing::TestContainer<harness::NotifierTestBase>;

namespace {

namespace di = facebook::di;

TEST(Harness, FakeSenderCapturesTheWelcome) {
  harness::Outbox outbox;
  di::Container<harness::NotifierHarness> app{di::provide(outbox)};
  app.build();
  app.get<harness::Notifier>().welcome("ana");
  const std::vector<std::string> expected{"ana: Welcome, ana"};
  EXPECT_EQ(*outbox.sent, expected);
}

TEST(Harness, PerKeyOverrideSplitsTheObject) {
  di::Container<harness::FrozenReads> c;
  c.build();
  c.get<harness::IWriter>().write("new");
  EXPECT_EQ(c.get<harness::IReader>().read(), "frozen");
}

struct RecordingSender : harness::IEmailSender {
  void send(const std::string& to, const std::string&) override {
    sent.push_back(to);
  }
  std::vector<std::string> sent;
};

TEST(Harness, OverrideInOneTest) {
  // [doc:override_in_test]
  di::testing::TestContainer<harness::NotifierTestBase> c;
  auto sender = std::make_shared<RecordingSender>();
  c.override<harness::IEmailSender>(sender);
  c.get<harness::Notifier>().welcome("bo");
  // [/doc:override_in_test]
  const std::vector<std::string> expected{"bo"};
  EXPECT_EQ(sender->sent, expected);
}

// A fake whose recipe needs the notifier closes a cycle.
struct LoopingSender : harness::IEmailSender {
  explicit LoopingSender(harness::Notifier&) {}
  void send(const std::string&, const std::string&) override {}
};

TEST(Harness, OverrideClosingACycleThrows) {
  di::testing::TestContainer<harness::NotifierTestBase> c;
  c.overrideType<
      harness::IEmailSender,
      LoopingSender,
      di::Ctor<harness::Notifier&>>();
  try {
    c.get<harness::Notifier>();
    ADD_FAILURE() << "expected di::CycleError";
  } catch (const di::CycleError& e) {
    const std::vector<std::string> path{
        "harness::IEmailSender", "harness::Notifier", "harness::IEmailSender"};
    EXPECT_EQ(e.path, path);
  }
}

} // namespace
