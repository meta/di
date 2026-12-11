/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Modules for LazyEdgeTest. LazyEdgeModules.cpp is their owner TU.

#include <memory>

#include <di/Bind.h>
#include <di/Container.h>
#include <di/Fwd.h>
#include <di/Module.h>

namespace di_lazy_edge_test {

namespace di = facebook::di;

struct IParent {
  virtual ~IParent() = default;
  virtual int id() const = 0;
};

struct IChild {
  virtual ~IChild() = default;
  // The parent's id, read through the child's di::Lazy<IParent>.
  virtual int parentId() const = 0;
};

// The parent needs the child to be built first; the child reaches back to the
// parent only after the graph is built, so a Provider here would be a cycle.
struct Parent : IParent {
  explicit Parent(std::shared_ptr<IChild> child) : child_(std::move(child)) {}
  int id() const override {
    return 7;
  }

 private:
  std::shared_ptr<IChild> child_;
};

struct Child : IChild {
  explicit Child(di::Lazy<IParent> parent) : parent_(parent) {}
  int parentId() const override {
    return parent_.get().id();
  }
  std::shared_ptr<IParent> sharedParent() const {
    return parent_.shared();
  }

 private:
  di::Lazy<IParent> parent_;
};

// A child that reads its parent while it is being constructed.
struct EagerChild : IChild {
  explicit EagerChild(di::Lazy<IParent> parent) : id_(parent.get().id()) {}
  int parentId() const override {
    return id_;
  }

 private:
  int id_;
};

struct RecursiveModule
    : di::Module<
          di::Bind<IParent, Parent, di::Ctor<std::shared_ptr<IChild>>>,
          di::Bind<IChild, Child, di::Ctor<di::Lazy<IParent>>>,
          di::SyncOnly> {};

struct EagerModule
    : di::Module<
          di::Bind<IParent, Parent, di::Ctor<std::shared_ptr<IChild>>>,
          di::Bind<IChild, EagerChild, di::Ctor<di::Lazy<IParent>>>,
          di::SyncOnly> {};

} // namespace di_lazy_edge_test
