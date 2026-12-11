/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// A unit whose node takes an import in every shape a node key serves.

#include <array>

#include <di/Bind.h>
#include <di/Module.h>
#include <di/Unit.h>
#include <di/tests/units/Storage.h>
#include <folly/memory/not_null.h>

namespace di_unit_test {

// The IStore objects a consumer was handed, one per request shape.
struct IShapes {
  virtual ~IShapes() = default;
  virtual std::array<const IStore*, 5> stores() const = 0;
};

class UnitShapes;
using StoreShapes = di::Ctor<
    std::shared_ptr<IStore>,
    folly::not_null_shared_ptr<IStore>,
    std::weak_ptr<IStore>,
    const IStore&,
    IStore*>;

struct ShapeUnit : di::Module<
                       di::Bind<IShapes, UnitShapes, StoreShapes>,
                       di::Export<IShapes, UnitShapes, di::Needs<IStore>>> {};

} // namespace di_unit_test

extern template class facebook::di::Unit<di_unit_test::ShapeUnit>;
