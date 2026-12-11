/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/tests/UnitSummaryModules.h>

#include <di/UnitImpl.h> // IWYU pragma: keep

template class facebook::di::Unit<di_unit_summary::StoreUnit>;
template class facebook::di::Unit<di_unit_summary::MessengerUnit>;
template class facebook::di::Unit<di_unit_summary::AsyncUnit>;
template class facebook::di::Unit<di_unit_summary::PrivateUnit>;
