/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/detail/Args.h>

#include <stdexcept>

namespace facebook::di::detail {

void ProviderAccess::throwInlineShared() {
  throw std::logic_error(
      "di: di::Provider::shared() on a di::Inline key; an Inline object has "
      "no shared owner, use get()");
}

void LazyAccess::throwNotBuilt() {
  throw std::logic_error(
      "di: di::Lazy read before its node was built; a Lazy must not be read "
      "during construction");
}

} // namespace facebook::di::detail
