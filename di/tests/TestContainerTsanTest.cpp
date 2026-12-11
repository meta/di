/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <memory>
#include <thread>
#include <vector>

#include <di/tests/TestBaseModules.h>
#include <folly/portability/GTest.h>

namespace t = di_testc;
using facebook::di::testing::TestContainer;

namespace {

// Holds exactly its tag.
struct TaggedStore : t::IStore {
  explicit TaggedStore(int tag) : tag_(tag) {}
  bool has(int key) const override {
    return key == tag_;
  }

 private:
  int tag_;
};

} // namespace

TEST(TestContainerTsanTest, SixteenContainersInParallel) {
  constexpr int kThreads = 16;
  std::vector<int> seenOwnTag(kThreads, 0);
  std::vector<std::thread> threads;
  for (int i = 0; i < kThreads; ++i) {
    threads.emplace_back([i, &seenOwnTag] {
      TestContainer<t::DedupBase> c;
      c.override<t::IStore>(std::make_shared<TaggedStore>(i));
      for (int round = 0; round < 100; ++round) {
        const auto& deduper = c.get<t::IDeduper>();
        seenOwnTag[i] +=
            deduper.isDuplicate(i) && !deduper.isDuplicate(i + 1) ? 1 : 0;
      }
    });
  }
  for (auto& thread : threads) {
    thread.join();
  }
  EXPECT_EQ(seenOwnTag, std::vector<int>(kThreads, 100));
}
