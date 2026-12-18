/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <utility>

#include <di/Bind.h>
#include <di/detail/Args.h>
#include <di/detail/DisplayName.h>
#include <di/detail/Factory.h>
#include <di/detail/List.h>
#include <di/detail/Slots.h>
#include <folly/coro/Task.h>
#include <folly/coro/safe/NowTask.h>

namespace facebook::di::detail {

// One per factory node, real or faked by a test: the di::Factory its
// consumers hold, the slots of its requests, and its live products. The node's
// slot owns it through a shared_ptr; the slot's object is the di::Factory.
template <class Key, class Recipe, class Requests, class Seq, class Args>
class FactoryNode;
template <class Key, class Recipe, class... R, std::size_t... K, class... A>
class FactoryNode<
    Key,
    Recipe,
    List<R...>,
    std::index_sequence<K...>,
    List<A...>> {
  using Traits = FactoryKey<Key>;
  using Result = typename Traits::result;
  using P = std::shared_ptr<FactoryNode>;

 public:
  explicit FactoryNode(Slot* const* requests)
      : factory_(FactoryAccess::make<Key>(this, &call)),
        requests_{requests[K]..., nullptr} {}

  static void publish(Slot& s, Slot* const* requests) {
    static_assert(sizeof(P) == sizeof(s.owner));
    P* p = ::new (static_cast<void*>(s.owner))
        P(std::make_shared<FactoryNode>(requests));
    s.obj = &(*p)->factory_;
    s.refGetter = reinterpret_cast<ErasedFn>(&refAs<Key, Key>);
    s.sharedGetter = reinterpret_cast<ErasedFn>(&shared);
  }
  static std::shared_ptr<Key> shared(const Slot& s) {
    const P& p = owner(s);
    return std::shared_ptr<Key>(p, &p->factory_);
  }
  // The node's teardown step.
  static folly::coro::movable_task<void> stop(Slot& s) {
    return owner(s)->count_.co_stop();
  }
  // A consumer may still hold the factory through shared ownership; its calls
  // throw di::StoppedError from now on.
  static void destroy(Slot& s) {
    P* p = __builtin_launder(reinterpret_cast<P*>(s.owner));
    (*p)->count_.stop();
    p->~P();
  }

 private:
  static const P& owner(const Slot& s) {
    return *__builtin_launder(reinterpret_cast<const P*>(s.owner));
  }

  static Result call(void* state, A&&... a) {
    auto& self = *static_cast<FactoryNode*>(state);
    if constexpr (Traits::counted) {
      if (!self.count_.acquire()) {
        throwFactoryStopped(displayName<Key>());
      }
      try {
        auto made = Recipe::makeProduct(
            Arg<R>{self.requests_[K]}..., std::forward<A>(a)...);
        return Result(
            made.release(),
            OwnedDeleter{&self.count_, &ProductCount::releaseFrom});
      } catch (...) {
        self.count_.release();
        throw;
      }
    } else {
      if (self.count_.stopped()) {
        throwFactoryStopped(displayName<Key>());
      }
      return Result(
          Recipe::makeProduct(
              Arg<R>{self.requests_[K]}..., std::forward<A>(a)...));
    }
  }

  Key factory_;
  ProductCount count_;
  Slot* requests_[sizeof...(R) + 1];
};

template <bool IsFactory, class Key, class Recipe, class Requests, class Seq>
struct FactoryNodeFor {
  using type = void;
};
template <class Key, class Recipe, class Requests, class Seq>
struct FactoryNodeFor<true, Key, Recipe, Requests, Seq> {
  using type =
      FactoryNode<Key, Recipe, Requests, Seq, typename FactoryKey<Key>::args>;
};

} // namespace facebook::di::detail
