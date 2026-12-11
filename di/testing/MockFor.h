/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Names the gmock class that mocks key K for di::testing test bases. Include
// nothing else: mock headers specialize it next to their mock.
//   template <> struct facebook::di::testing::MockFor<IStore> {
//     using type = MockStore;
//   };

namespace facebook::di::testing {

template <class K>
struct MockFor;

} // namespace facebook::di::testing
