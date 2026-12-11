/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Guide 17: less boilerplate with di::Probe (experimental).

#include <memory>
#include <string>

#include <di/Bind.h>
#include <di/Container.h>
#include <di/Module.h>
#include <di/experimental/Probe.h>

namespace probed {

namespace di = facebook::di;

struct ISender {
  virtual ~ISender() = default;
  virtual std::string name() const = 0;
};
struct Sender : ISender {
  std::string name() const override {
    return "sender";
  }
};
struct IMetrics {
  virtual ~IMetrics() = default;
};
struct Metrics : IMetrics {};

// [doc:probe]
// An ordinary class with one constructor: no Deps struct, no di::Ctor.
class Notifier {
 public:
  Notifier(ISender& sender, std::shared_ptr<IMetrics> metrics)
      : sender_(sender), metrics_(std::move(metrics)) {}
  std::string via() const {
    return sender_.name();
  }
  bool hasMetrics() const {
    return metrics_ != nullptr;
  }

 private:
  ISender& sender_;
  std::shared_ptr<IMetrics> metrics_;
};

// di::Probe recovers (ISender&, std::shared_ptr<IMetrics>) from the
// constructor at compile time.
struct App : di::Module<
                 di::Bind<ISender, Sender, di::Ctor<>>,
                 di::Bind<IMetrics, Metrics, di::Ctor<>>,
                 di::Bind<Notifier, Notifier, di::Probe>,
                 di::SyncOnly> {};
// [/doc:probe]

} // namespace probed

extern template class facebook::di::Container<probed::App>;
