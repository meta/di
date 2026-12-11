/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/UnitImpl.h>

namespace di = facebook::di;

namespace di_diag_test {
struct IFoo {
  virtual ~IFoo() = default;
};
struct Foo : IFoo {};
struct IFeature {
  virtual ~IFeature() = default;
};
struct Real : IFeature {
  explicit Real(IFoo&) {}
};
struct Null : IFeature {};
inline bool enabled() {
  return false;
}
struct Unit : di::Module<
                  di::Bind<IFoo, Foo, di::Ctor<>>,
                  di::Bind<
                      IFeature,
                      di::Select<
                          &enabled,
                          di::Alt<Real, di::Ctor<IFoo&>>,
                          di::Alt<Null, di::Ctor<>>>>,
                  di::Export<IFeature, IFeature>,
                  di::Export<IFoo, Foo>> {};
} // namespace di_diag_test

template class facebook::di::Unit<di_diag_test::Unit>;
