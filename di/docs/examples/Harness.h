/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Guide 11: run production wiring with fakes.

#include <memory>
#include <string>
#include <vector>

#include <di/Bind.h>
#include <di/Container.h>
#include <di/Module.h>
#include <di/testing/TestContainer.h>

namespace harness {

namespace di = facebook::di;

// [doc:production]
struct IEmailSender {
  virtual ~IEmailSender() = default;
  virtual void send(const std::string& to, const std::string& body) = 0;
};
// Talks to a real mail server.
struct SmtpSender : IEmailSender {
  void send(const std::string&, const std::string&) override {}
};

struct ITemplates {
  virtual ~ITemplates() = default;
  virtual std::string welcome(const std::string& name) const = 0;
};
struct Templates : ITemplates {
  std::string welcome(const std::string& name) const override {
    return "Welcome, " + name;
  }
};

class Notifier {
 public:
  Notifier(IEmailSender& sender, ITemplates& templates)
      : sender_(sender), templates_(templates) {}
  void welcome(const std::string& name) {
    sender_.send(name, templates_.welcome(name));
  }

 private:
  IEmailSender& sender_;
  ITemplates& templates_;
};

struct NotifierModule
    : di::Module<
          di::Bind<IEmailSender, SmtpSender, di::Ctor<>>,
          di::Bind<ITemplates, Templates, di::Ctor<>>,
          di::Bind<Notifier, Notifier, di::Ctor<IEmailSender&, ITemplates&>>> {
};
// [/doc:production]

// [doc:harness]
// A fake that records what it would have sent.
struct Outbox {
  std::shared_ptr<std::vector<std::string>> sent =
      std::make_shared<std::vector<std::string>>();
};
class FakeSender : public IEmailSender {
 public:
  explicit FakeSender(const Outbox& outbox) : outbox_(outbox) {}
  void send(const std::string& to, const std::string& body) override {
    outbox_.sent->push_back(to + ": " + body);
  }

 private:
  Outbox outbox_;
};

// The production module with one replacement: everything else stays real.
struct NotifierHarness
    : di::Module<
          NotifierModule,
          di::Instance<Outbox>,
          di::Override<IEmailSender, FakeSender, di::Ctor<const Outbox&>>,
          di::SyncOnly> {};
// [/doc:harness]

// [doc:per_key]
// One object behind two keys: the cache serves reads and writes.
struct IReader {
  virtual ~IReader() = default;
  virtual std::string read() const = 0;
};
struct IWriter {
  virtual ~IWriter() = default;
  virtual void write(std::string value) = 0;
};
class Cache : public IReader, public IWriter {
 public:
  std::string read() const override {
    return value_;
  }
  void write(std::string value) override {
    value_ = std::move(value);
  }

 private:
  std::string value_ = "cached";
};
struct CacheModule : di::Module<
                         di::Bind<IReader, Cache, di::Ctor<>>,
                         di::Bind<IWriter, Cache, di::Ctor<>>> {};

struct FrozenReader : IReader {
  std::string read() const override {
    return "frozen";
  }
};
// Replacing only reads splits the cache in two, so the override says so.
struct FrozenReads
    : di::Module<
          CacheModule,
          di::Override<IReader, FrozenReader, di::Ctor<>, di::PerKey>,
          di::SyncOnly> {};
// [/doc:per_key]

// [doc:test_base]
struct NotifierTestBase : di::testing::TestBase<NotifierModule> {};
// [/doc:test_base]

} // namespace harness

extern template class facebook::di::Container<harness::NotifierHarness>;
extern template class facebook::di::Container<harness::FrozenReads>;
extern template class facebook::di::testing::TestContainer<
    harness::NotifierTestBase>;
