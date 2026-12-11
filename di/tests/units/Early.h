/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Units whose needs the root binds itself: a root binding (IEarly) and a
// root factory (WidgetFactory).

#include <memory>
#include <string>

#include <di/Bind.h>
#include <di/Fwd.h>
#include <di/Module.h>
#include <di/Unit.h>
#include <di/tests/units/Common.h>

namespace di_unit_test {

namespace di = facebook::di;

struct IEarly {
  virtual ~IEarly() = default;
  virtual std::string name() const = 0;
};
struct ILate {
  virtual ~ILate() = default;
  virtual std::string earlyName() const = 0;
};
class Late;
struct EarlyUnit : di::Module<
                       di::Bind<ILate, Late, di::Ctor<IEarly&, const Config&>>,
                       di::Export<ILate, Late, di::Needs<Config, IEarly>>> {};

struct IWidget {
  virtual ~IWidget() = default;
  virtual int size() const = 0;
};
using WidgetFactory = di::Factory<std::unique_ptr<IWidget>()>;
struct IWidgets {
  virtual ~IWidgets() = default;
  virtual int total() const = 0;
};
class Widgets;
struct FactoryUnit
    : di::Module<
          di::Bind<IWidgets, Widgets, di::Ctor<WidgetFactory&>>,
          di::Export<IWidgets, Widgets, di::Needs<WidgetFactory>>> {};

// One object under two exported keys (node identity is (impl, qualifier)).
struct IReader2 {
  virtual ~IReader2() = default;
};
struct IWriter2 {
  virtual ~IWriter2() = default;
};
class ReadWrite;
struct ReadWriteUnit : di::Module<
                           di::Bind<IReader2, ReadWrite, di::Ctor<>>,
                           di::Bind<IWriter2, ReadWrite, di::Ctor<>>,
                           di::Export<IReader2, ReadWrite>,
                           di::Export<IWriter2, ReadWrite>> {};

} // namespace di_unit_test

extern template class facebook::di::Unit<di_unit_test::EarlyUnit>;
extern template class facebook::di::Unit<di_unit_test::FactoryUnit>;
extern template class facebook::di::Unit<di_unit_test::ReadWriteUnit>;
