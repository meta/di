/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

#include <cstdint>
#include <memory>
#include <type_traits>

#include <di/Fwd.h>
#include <folly/Executor.h>
#include <folly/memory/not_null.h>

namespace facebook::di::detail {

enum class Shape : std::uint8_t {
  Ref,
  ConstRef,
  Ptr,
  KeepAlive,
  Shared,
  Weak,
  NotNullShared,
  // `di::Background&`: served by the requesting node itself, never an edge.
  Background,
  // An alias node's edge to the node that owns its object; reads the owner's
  // slot directly, so the owner needs no getter for it.
  Owner,
  // `di::Optional<T>`: the object, or nothing when T is `di::Absent`.
  Optional,
  // `di::Provider<T>`: both getters, shared only for a non-Inline node.
  Provider,
  // `di::Lazy<T>`: like Provider, without an ordering edge.
  Lazy,
  // `std::unique_ptr<T>` or `folly::not_null_unique_ptr<T>`: a new object
  // from a di::Transient node.
  Unique,
  // A class type by value: a new object from a di::Transient node whose impl
  // is that type.
  Value
};

// Splits a request (constructor parameter or Deps field type) into the key it
// resolves to and the shape it is handed over in. Keys never carry cv
// qualifiers: `const T*` and `shared_ptr<const T>` resolve to `T`. Anything
// without a `key` is not injectable.
template <class K, Shape S>
struct RequestOf {
  using key = std::remove_cv_t<K>;
  static constexpr Shape shape = S;
};

template <class R>
struct ValueRequest {};
template <class R>
  requires std::is_class_v<R>
struct ValueRequest<R> : RequestOf<R, Shape::Value> {};

// Every shape below is a partial specialization, so it wins over a class
// taken by value.
template <class R>
struct RequestTraits : ValueRequest<R> {};

template <class T>
struct RequestTraits<T&> : RequestOf<T, Shape::Ref> {};
template <class T>
struct RequestTraits<const T&> : RequestOf<T, Shape::ConstRef> {};
template <class T>
struct RequestTraits<T*> : RequestOf<T, Shape::Ptr> {};
// An executor node, handed over as a keep-alive token.
template <class E>
struct RequestTraits<folly::Executor::KeepAlive<E>>
    : RequestOf<E, Shape::KeepAlive> {};
template <class E>
struct RequestTraits<const folly::Executor::KeepAlive<E>&>
    : RequestOf<E, Shape::KeepAlive> {};
template <class T>
struct RequestTraits<std::shared_ptr<T>> : RequestOf<T, Shape::Shared> {};
template <class T>
struct RequestTraits<std::weak_ptr<T>> : RequestOf<T, Shape::Weak> {};
template <class T>
struct RequestTraits<folly::not_null_shared_ptr<T>>
    : RequestOf<T, Shape::NotNullShared> {};

// The usual way to take shared ownership is `const std::shared_ptr<T>&`; it is
// the Shared shape, not a reference to a `std::shared_ptr<T>` key.
template <class T>
struct RequestTraits<const std::shared_ptr<T>&> : RequestOf<T, Shape::Shared> {
};
template <class T>
struct RequestTraits<const std::weak_ptr<T>&> : RequestOf<T, Shape::Weak> {};
template <class T>
struct RequestTraits<const folly::not_null_shared_ptr<T>&>
    : RequestOf<T, Shape::NotNullShared> {};

template <class T>
struct RequestTraits<std::unique_ptr<T>> : RequestOf<T, Shape::Unique> {};
template <class T>
struct RequestTraits<folly::not_null_unique_ptr<T>>
    : RequestOf<T, Shape::Unique> {};

template <class T>
struct RequestTraits<Optional<T>> : RequestOf<T, Shape::Optional> {};
template <class T>
struct RequestTraits<Provider<T>> : RequestOf<T, Shape::Provider> {};
template <class T>
struct RequestTraits<Lazy<T>> : RequestOf<T, Shape::Lazy> {};

template <class R, FixedString Name>
struct RequestTraits<Named<R, Name>> {
  using key = Named<typename RequestTraits<R>::key, Name>;
  static constexpr Shape shape = RequestTraits<R>::shape;
};

struct BackgroundKey;
template <>
struct RequestTraits<Background&> {
  using key = BackgroundKey;
  static constexpr Shape shape = Shape::Background;
};

template <class K>
struct OwnerRef {};
template <class K>
struct RequestTraits<OwnerRef<K>> : RequestOf<K, Shape::Owner> {};

template <class R>
concept IsRequest = requires { typename RequestTraits<R>::key; };

} // namespace facebook::di::detail
