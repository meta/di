/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

// docs/guide/13-cycles.md: a session manager and a presence tracker that need
// each other.

#include <di/ContainerImpl.h>

namespace di = facebook::di;

namespace di_diag_test {
struct PresenceTracker;
struct SessionManager {
  explicit SessionManager(PresenceTracker&) {}
};
struct PresenceTracker {
  explicit PresenceTracker(SessionManager&) {}
};
struct App
    : di::Module<
          di::Bind<SessionManager, SessionManager, di::Ctor<PresenceTracker&>>,
          di::Bind<
              PresenceTracker,
              PresenceTracker,
              di::Ctor<SessionManager&>>> {};
} // namespace di_diag_test

template class facebook::di::Container<di_diag_test::App>;
