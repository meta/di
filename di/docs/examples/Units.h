/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Guide 14: keep a large app's build fast. The storage unit's impls live in
// UnitsStorageImpl.h and its owner TU is UnitsStorage.cpp; this header has its
// keys and summary only, which is all the root needs.

#include <string>
#include <string_view>

#include <di/Bind.h>
#include <di/Container.h>
#include <di/Module.h>
#include <di/Unit.h>

namespace units {

namespace di = facebook::di;

// [doc:unit]
struct StoreConfig {
  std::string table;
};

struct IStore {
  virtual ~IStore() = default;
  virtual std::string read(std::string_view key) const = 0;
};

// Defined only in the unit's own files.
class SqlStore;

// A unit: its di::Export entries are its summary. The root sees the summary;
// the unit's owner TU checks it against the unit's real graph.
struct StorageUnit
    : di::Module<
          di::Bind<IStore, SqlStore, di::Ctor<const StoreConfig&>>,
          di::Export<IStore, SqlStore, di::Needs<StoreConfig>>> {};
// [/doc:unit]

// [doc:root]
class Feed {
 public:
  explicit Feed(IStore& store) : store_(store) {}
  std::string render() const {
    return "feed: " + store_.read("posts");
  }

 private:
  IStore& store_;
};

// The root composes the unit without its impls: it checks the whole graph,
// cycles and duplicates included, from the unit's summary.
struct App : di::Module<
                 StorageUnit,
                 di::Instance<StoreConfig>,
                 di::Bind<Feed, Feed, di::Ctor<IStore&>>,
                 di::SyncOnly> {};
// [/doc:root]

} // namespace units

extern template class facebook::di::Unit<units::StorageUnit>;
extern template class facebook::di::Container<units::App>;
