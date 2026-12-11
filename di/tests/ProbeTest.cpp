/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <memory>
#include <utility>

#include <di/ContainerImpl.h>
#include <di/experimental/Probe.h>
#include <folly/memory/not_null.h>
#include <folly/portability/GTest.h>

namespace di_probe_test {

namespace di = facebook::di;

struct IStore {
  virtual ~IStore() = default;
};
struct Store : IStore {};
struct IToken {
  virtual ~IToken() = default;
};
struct Token : IToken {};

// What a probed constructor received, one pointer per parameter.
struct IShapes {
  virtual ~IShapes() = default;
};
struct Received {
  const IStore* ref;
  const IStore* constRef;
  const IStore* pointer;
  const IStore* shared;
  const IStore* sharedRef;
  const IStore* notNull;
  const IStore* weak;
  const IToken* token;
};
struct Shapes : IShapes {
  Shapes(
      IStore& ref,
      const IStore& constRef,
      IStore* pointer,
      std::shared_ptr<IStore> shared,
      const std::shared_ptr<IStore>& sharedRef,
      folly::not_null_shared_ptr<IStore> notNull,
      std::weak_ptr<IStore> weak,
      std::unique_ptr<IToken> token)
      : received{&ref, &constRef, pointer, shared.get(), sharedRef.get(), notNull.get(), weak.lock().get(), token.get()},
        token_(std::move(token)) {}
  Received received;

 private:
  std::unique_ptr<IToken> token_;
};

// Probing would recover `DepsWinsDeps` by value, which is not a request.
struct IDepsWins {
  virtual ~IDepsWins() = default;
  virtual const IStore& store() const = 0;
};
struct DepsWinsDeps {
  IStore& store;
};
class DepsWins : public IDepsWins {
 public:
  using Deps = DepsWinsDeps;
  explicit DepsWins(DepsWinsDeps deps) : store_(deps.store) {}
  const IStore& store() const override {
    return store_;
  }

 private:
  IStore& store_;
};

struct IDefault {
  virtual ~IDefault() = default;
};
struct Default : IDefault {
  Default() {}
};

struct IA {
  virtual ~IA() = default;
};
struct IB {
  virtual ~IB() = default;
};
struct Both : IA, IB {
  explicit Both(IStore&) {}
};

// `T&&` is recovered as `T`.
struct IMover {
  virtual ~IMover() = default;
  virtual const IStore* store() const = 0;
};
struct Mover : IMover {
  explicit Mover(std::shared_ptr<IStore>&& store) : store_(std::move(store)) {}
  const IStore* store() const override {
    return store_.get();
  }

 private:
  std::shared_ptr<IStore> store_;
};

struct IInlined {
  virtual ~IInlined() = default;
  virtual const IStore* store() const = 0;
};
struct Inlined : IInlined {
  explicit Inlined(IStore& store) : store_(store) {}
  const IStore* store() const override {
    return &store_;
  }

 private:
  IStore& store_;
};

struct ProbeModule : di::Module<
                         di::Bind<IStore, Store, di::Ctor<>>,
                         di::Bind<IToken, Token, di::Ctor<>, di::Transient>,
                         di::Bind<IShapes, Shapes, di::Probe>,
                         di::Bind<IDepsWins, DepsWins, di::Probe>,
                         di::Bind<IDefault, Default, di::Probe>,
                         di::Bind<IA, Both, di::Probe>,
                         di::Bind<IB, Both, di::Ctor<IStore&>>,
                         di::Bind<IMover, Mover, di::Probe>,
                         di::Bind<IInlined, Inlined, di::Probe, di::Inline>,
                         di::SyncOnly> {};

} // namespace di_probe_test

template class facebook::di::Container<di_probe_test::ProbeModule>;

namespace {

namespace di = facebook::di;
namespace t = di_probe_test;

TEST(ProbeTest, RecoversEveryRequestShape) {
  di::Container<t::ProbeModule> c;
  c.build();
  const auto& shapes = dynamic_cast<const t::Shapes&>(c.get<t::IShapes>());
  const t::IStore* store = &c.get<t::IStore>();
  EXPECT_EQ(shapes.received.ref, store);
  EXPECT_EQ(shapes.received.constRef, store);
  EXPECT_EQ(shapes.received.pointer, store);
  EXPECT_EQ(shapes.received.shared, store);
  EXPECT_EQ(shapes.received.sharedRef, store);
  EXPECT_EQ(shapes.received.notNull, store);
  EXPECT_EQ(shapes.received.weak, store);
  EXPECT_NE(shapes.received.token, nullptr);
}

TEST(ProbeTest, DepsWins) {
  di::Container<t::ProbeModule> c;
  c.build();
  EXPECT_EQ(&c.get<t::IDepsWins>().store(), &c.get<t::IStore>());
}

TEST(ProbeTest, DefaultConstructorProbesToNoRequests) {
  di::Container<t::ProbeModule> c;
  c.build();
  EXPECT_NE(dynamic_cast<const t::Default*>(&c.get<t::IDefault>()), nullptr);
}

TEST(ProbeTest, RecoversAnRvalueReferenceAsAValue) {
  di::Container<t::ProbeModule> c;
  c.build();
  EXPECT_EQ(c.get<t::IMover>().store(), &c.get<t::IStore>());
}

TEST(ProbeTest, ProbesAnInlineBinding) {
  di::Container<t::ProbeModule> c;
  c.build();
  EXPECT_EQ(c.get<t::IInlined>().store(), &c.get<t::IStore>());
}

TEST(ProbeTest, ProbedNodeMergesWithExplicitBinding) {
  di::Container<t::ProbeModule> c;
  c.build();
  EXPECT_EQ(
      dynamic_cast<const t::Both*>(&c.get<t::IA>()),
      dynamic_cast<const t::Both*>(&c.get<t::IB>()));
}

} // namespace
