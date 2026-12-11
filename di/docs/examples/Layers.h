/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Guide 09: enforce architecture rules.

#include <string>
#include <string_view>

#include <di/Bind.h>
#include <di/Container.h>
#include <di/Module.h>
#include <di/Policy.h>

namespace layers {

namespace di = facebook::di;

// [doc:policy]
// A layering rule, checked by the compiler on every edge of the module tree:
// handlers reach the database only through a repository.
struct HandlersUseRepositories {
  static consteval bool allows(const di::PolicyEdge& e) {
    return !(
        e.consumerImpl.ends_with("Handler") &&
        e.dependencyKey == "layers::IDb");
  }
  static constexpr std::string_view rule =
      "handlers reach the database through a repository";
};
// [/doc:policy]

// [doc:layers]
struct IDb {
  virtual ~IDb() = default;
  virtual std::string query(std::string_view sql) const = 0;
};
struct Db : IDb {
  std::string query(std::string_view sql) const override {
    return std::string("rows for ") + std::string(sql);
  }
};

class UserRepository {
 public:
  explicit UserRepository(IDb& db) : db_(db) {}
  std::string user(int id) const {
    return db_.query("user " + std::to_string(id));
  }

 private:
  IDb& db_;
};

class ProfileHandler {
 public:
  explicit ProfileHandler(UserRepository& users) : users_(users) {}
  std::string handle(int id) const {
    return users_.user(id);
  }

 private:
  UserRepository& users_;
};

struct App
    : di::Module<
          di::Bind<IDb, Db, di::Ctor<>>,
          di::Bind<UserRepository, UserRepository, di::Ctor<IDb&>>,
          di::Bind<ProfileHandler, ProfileHandler, di::Ctor<UserRepository&>>,
          di::Policies<HandlersUseRepositories>,
          di::SyncOnly> {};
// [/doc:layers]

} // namespace layers

extern template class facebook::di::Container<layers::App>;
