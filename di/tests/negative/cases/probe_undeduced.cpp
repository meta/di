/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/ContainerImpl.h>
#include <di/experimental/Probe.h>

namespace di = facebook::di;

namespace di_diag_test {
struct IDep {
  virtual ~IDep() = default;
};
struct Dep : IDep {};
struct IFoo {
  virtual ~IFoo() = default;
};
// Converts from anything: probing cannot see which type it wants.
struct Wide {
  template <class U>
  Wide(U&&) {}
};
struct Foo : IFoo {
  Foo(IDep&, Wide) {}
};
struct App : di::Module<
                 di::Bind<IDep, Dep, di::Ctor<>>,
                 di::Bind<IFoo, Foo, di::Probe>> {};
} // namespace di_diag_test

template class facebook::di::Container<di_diag_test::App>;
