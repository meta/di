/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Guide 07: ship a feature behind a gate.

#include <memory>
#include <string>
#include <vector>

#include <di/Bind.h>
#include <di/Container.h>
#include <di/Fwd.h>
#include <di/Module.h>

namespace gate {

namespace di = facebook::di;

struct Built {
  std::shared_ptr<std::vector<std::string>> names =
      std::make_shared<std::vector<std::string>>();
};

// [doc:select]
// The new ranker needs a model store; the old behavior needs nothing. One
// flag, read once at startup, picks the implementation.
struct Flags {
  bool mlRanking = false;
};

struct IModelStore {
  virtual ~IModelStore() = default;
};
struct ModelStore : IModelStore {
  explicit ModelStore(const Built& built) {
    built.names->emplace_back("ModelStore");
  }
};

struct IRanker {
  virtual ~IRanker() = default;
  virtual std::string rank() const = 0;
};
struct MlRanker : IRanker {
  explicit MlRanker(IModelStore&) {}
  std::string rank() const override {
    return "ml";
  }
};
// The null object: what the feature does when it is off.
struct ChronologicalRanker : IRanker {
  std::string rank() const override {
    return "chronological";
  }
};

inline bool useMlRanking(const Flags& flags) {
  return flags.mlRanking;
}

struct Feed : di::Module<
                  di::Instance<Flags>,
                  di::Instance<Built>,
                  di::Bind<IModelStore, ModelStore, di::Ctor<const Built&>>,
                  di::Bind<
                      IRanker,
                      di::Select<
                          &useMlRanking,
                          di::Alt<MlRanker, di::Ctor<IModelStore&>>,
                          di::Alt<ChronologicalRanker, di::Ctor<>>>>,
                  di::MaySkip<IModelStore>,
                  di::SyncOnly> {};
// [/doc:select]

} // namespace gate

extern template class facebook::di::Container<gate::Feed>;
