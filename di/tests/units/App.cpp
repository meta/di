/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

// The roots' owner TU. It sees the units' summaries and keys only: no unit
// impl header is included here.

#include <di/tests/units/App.h>

#include <di/ContainerImpl.h>

namespace di_unit_test {

class App : public IApp {
 public:
  App(const Config& config,
      IMessenger& messenger,
      IJobs& jobs,
      std::shared_ptr<IStore> store)
      : log_(config.log),
        messenger_(messenger),
        jobs_(jobs),
        store_(std::move(store)) {
    log_->add("+App");
  }
  ~App() override {
    log_->add("-App");
  }
  int run() const override {
    return jobs_.run() == messenger_.send() ? store_->value() + 2 : -1;
  }

 private:
  std::shared_ptr<Log> log_;
  IMessenger& messenger_;
  IJobs& jobs_;
  std::shared_ptr<IStore> store_;
};

class RootShapes : public IRootShapes {
 public:
  RootShapes(
      std::shared_ptr<IStore> shared,
      folly::not_null_shared_ptr<IStore> notNull,
      std::weak_ptr<IStore> weak,
      const IStore& ref,
      IStore* ptr)
      : stores_{shared.get(), notNull.get(), weak.lock().get(), &ref, ptr} {}
  std::array<const IStore*, 5> stores() const override {
    return stores_;
  }

 private:
  std::array<const IStore*, 5> stores_;
};

class A : public IA {
 public:
  explicit A(IStore& store) : store_(store) {}
  const IStore* store() const override {
    return &store_;
  }

 private:
  IStore& store_;
};

class B : public IB {
 public:
  explicit B(IStore& store) : store_(store) {}
  const IStore* store() const override {
    return &store_;
  }

 private:
  IStore& store_;
};

class Early : public IEarly {
 public:
  explicit Early(const Config& config) : log_(config.log) {
    log_->add("+Early");
  }
  ~Early() override {
    log_->add("-Early");
  }
  std::string name() const override {
    return "early";
  }

 private:
  std::shared_ptr<Log> log_;
};

class OtherEarly : public IEarly {
 public:
  std::string name() const override {
    return "other";
  }
};

class RootStore : public IStore {
 public:
  int value() const override {
    return 7;
  }
};

class Disk : public IDisk {
 public:
  explicit Disk(const Config& config) : log_(config.log) {
    log_->add("+Disk");
  }
  ~Disk() override {
    log_->add("-Disk");
  }

 private:
  std::shared_ptr<Log> log_;
};

struct WidgetDeps {};
class Widget : public IWidget {
 public:
  using Deps = WidgetDeps;
  explicit Widget(WidgetDeps) {}
  int size() const override {
    return 3;
  }
};

class Reader : public IReader {
 public:
  explicit Reader(IStore& store) : store_(store) {}
  const IStore* store() const override {
    return &store_;
  }

 private:
  IStore& store_;
};

} // namespace di_unit_test

template class facebook::di::Container<di_unit_test::AppModule>;
template class facebook::di::Container<di_unit_test::SyncAppModule>;
template class facebook::di::Container<di_unit_test::ShapesApp>;
template class facebook::di::Container<di_unit_test::DiamondApp>;
template class facebook::di::Container<di_unit_test::EarlyApp>;
template class facebook::di::Container<di_unit_test::SyncEarlyApp>;
template class facebook::di::Container<di_unit_test::OverrideEarlyApp>;
template class facebook::di::Container<di_unit_test::RootServedShapesApp>;
template class facebook::di::Container<di_unit_test::BlockingApp>;
template class facebook::di::Container<di_unit_test::FactoryApp>;
template class facebook::di::Container<di_unit_test::ScopeOverUnitsApp>;
template class facebook::di::Container<di_unit_test::ReadWriteApp>;
