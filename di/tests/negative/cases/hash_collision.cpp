/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/ContainerImpl.h>

namespace di = facebook::di;

// These two names have the same FNV-1a-64 hash (0x4ac3592ec0e248eb), found by
// benchmarks/tools/find_collision.cpp with the argument `di_diag_test::C`.
namespace di_diag_test {
struct C00b5b01876999ad6 {};
struct Cce7468a3eab2ce82 {};
struct Colliding
    : di::Module<
          di::Bind<C00b5b01876999ad6, C00b5b01876999ad6, di::Ctor<>>,
          di::Bind<Cce7468a3eab2ce82, Cce7468a3eab2ce82, di::Ctor<>>> {};
} // namespace di_diag_test

void construct() {
  di::Container<di_diag_test::Colliding> c;
}
