/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

// A holder TU: it includes only the module's header, never ContainerImpl.h or
// the impl headers, and compiles in the time it takes to parse the keys.

// [doc:holder]
#include <di/docs/examples/FirstService.h>

std::string greet(facebook::di::Container<first::App>& app) {
  return app.get<first::Handler>().handle("greeting");
}
// [/doc:holder]
