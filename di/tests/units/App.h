/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Root modules over the units. App.cpp is their owner TU: it includes the
// units' headers only, never their impls.

#include <memory>

#include <di/Bind.h>
#include <di/Container.h>
#include <di/Module.h>
#include <di/tests/units/Early.h>
#include <di/tests/units/Jobs.h>
#include <di/tests/units/Messaging.h>
#include <di/tests/units/Shapes.h>
#include <di/tests/units/Storage.h>

namespace di_unit_test {

struct IApp {
  virtual ~IApp() = default;
  virtual int run() const = 0;
};
class App;

struct AppModule : di::Module<
                       StorageUnit,
                       MessagingUnit,
                       JobsUnit,
                       di::Instance<Config>,
                       di::Bind<
                           IApp,
                           App,
                           di::Ctor<
                               const Config&,
                               IMessenger&,
                               IJobs&,
                               std::shared_ptr<IStore>>>> {};

struct SyncAppModule : di::Module<
                           StorageUnit,
                           MessagingUnit,
                           di::Instance<Config>,
                           di::SyncOnly> {};

// A root consumer of an export in every shape, next to a unit consumer of the
// same key as an import.
struct IRootShapes : IShapes {};
class RootShapes;
struct ShapesApp : di::Module<
                       StorageUnit,
                       ShapeUnit,
                       di::Instance<Config>,
                       di::Bind<IRootShapes, RootShapes, StoreShapes>,
                       di::SyncOnly> {};

// Two submodules include the same unit.
struct IA {
  virtual ~IA() = default;
  virtual const IStore* store() const = 0;
};
struct IB {
  virtual ~IB() = default;
  virtual const IStore* store() const = 0;
};
class A;
class B;
struct LeftModule
    : di::Module<StorageUnit, di::Bind<IA, A, di::Ctor<IStore&>>> {};
struct RightModule
    : di::Module<StorageUnit, di::Bind<IB, B, di::Ctor<IStore&>>> {};
struct DiamondApp
    : di::Module<LeftModule, RightModule, di::Instance<Config>, di::SyncOnly> {
};

// Units whose needs the root binds itself.
class Early;
class OtherEarly;
struct EarlyApp : di::Module<
                      EarlyUnit,
                      di::Instance<Config>,
                      di::Bind<IEarly, Early, di::Ctor<const Config&>>> {};
struct SyncEarlyApp : di::Module<EarlyApp, di::SyncOnly> {};
// A harness override of a key a unit needs reaches the unit.
struct OverrideEarlyApp
    : di::Module<SyncEarlyApp, di::Override<IEarly, OtherEarly, di::Ctor<>>> {};
// A unit's import in every shape, served by a root binding.
class RootStore;
struct RootServedShapesApp : di::Module<
                                 ShapeUnit,
                                 di::Bind<IStore, RootStore, di::Ctor<>>,
                                 di::SyncOnly> {};
// A root di::Blocking node next to units, for a failing build.
struct IDisk {
  virtual ~IDisk() = default;
};
class Disk;
struct BlockingApp
    : di::Module<
          StorageUnit,
          MessagingUnit,
          di::Instance<Config>,
          di::Bind<IDisk, Disk, di::Ctor<const Config&>, di::Blocking>> {};
// A unit needing a root factory.
class Widget;
struct FactoryApp
    : di::Module<FactoryUnit, di::Bind<WidgetFactory, Widget>, di::SyncOnly> {};
// A scope reading a unit's export.
struct IReader {
  virtual ~IReader() = default;
  virtual const IStore* store() const = 0;
};
class Reader;
struct ReadScope : di::Module<di::Bind<IReader, Reader, di::Ctor<IStore&>>> {};
using ReadFactory = di::ScopeFactory<ReadScope()>;
struct ScopeOverUnitsApp : di::Module<
                               StorageUnit,
                               di::Instance<Config>,
                               di::Scope<ReadScope>,
                               di::SyncOnly> {};

struct ReadWriteApp : di::Module<ReadWriteUnit, di::SyncOnly> {};

} // namespace di_unit_test

extern template class facebook::di::Container<di_unit_test::AppModule>;
extern template class facebook::di::Container<di_unit_test::SyncAppModule>;
extern template class facebook::di::Container<di_unit_test::ShapesApp>;
extern template class facebook::di::Container<di_unit_test::DiamondApp>;
extern template class facebook::di::Container<di_unit_test::EarlyApp>;
extern template class facebook::di::Container<di_unit_test::SyncEarlyApp>;
extern template class facebook::di::Container<di_unit_test::OverrideEarlyApp>;
extern template class facebook::di::Container<
    di_unit_test::RootServedShapesApp>;
extern template class facebook::di::Container<di_unit_test::BlockingApp>;
extern template class facebook::di::Container<di_unit_test::FactoryApp>;
extern template class facebook::di::Container<di_unit_test::ScopeOverUnitsApp>;
extern template class facebook::di::Container<di_unit_test::ReadWriteApp>;
