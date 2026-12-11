/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Names-only (rule R7): a separately compiled module (a unit). A module with
// `di::Export` entries is a unit; its header declares
// `extern template class facebook::di::Unit<M>;` and its owner TU includes
// UnitImpl.h and writes `template class facebook::di::Unit<M>;`, which checks
// every export's summary against the unit's plan. Containers composing the
// unit see only the summaries.

#include <di/Bind.h>
#include <di/Module.h>

namespace facebook::di {

namespace detail {
struct UnitDescriptor;
} // namespace detail

template <class M>
concept IsUnit = detail::Own<M>::isUnit;

template <class M>
class Unit {
 public:
  // Everything a composing container needs to run the unit's nodes.
  static const detail::UnitDescriptor& descriptor();
};

} // namespace facebook::di
