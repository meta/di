/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

#include <memory>

#include <di/tests/units/Shapes.h>

namespace di_unit_test {

class StoreShapesImpl {
 public:
  StoreShapesImpl(
      std::shared_ptr<IStore> shared,
      folly::not_null_shared_ptr<IStore> notNull,
      std::weak_ptr<IStore> weak,
      const IStore& ref,
      IStore* ptr)
      : stores_{shared.get(), notNull.get(), weak.lock().get(), &ref, ptr} {}
  std::array<const IStore*, 5> stores() const {
    return stores_;
  }

 private:
  std::array<const IStore*, 5> stores_;
};

class UnitShapes : public IShapes {
 public:
  template <class... A>
  explicit UnitShapes(A&&... a) : impl_(std::forward<A>(a)...) {}
  std::array<const IStore*, 5> stores() const override {
    return impl_.stores();
  }

 private:
  StoreShapesImpl impl_;
};

} // namespace di_unit_test
