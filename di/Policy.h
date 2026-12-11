/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Edge policies: consteval predicates the owner TU runs over every edge of a
// module tree (`di::Policies<P...>`), at no runtime cost.
//   struct NoRawPointers {
//     static consteval bool allows(const di::PolicyEdge& e) {
//       return e.shape != di::EdgeShape::Ptr;
//     }
//     static constexpr std::string_view rule = "inject references";
//   };

#include <concepts>
#include <cstdint>
#include <string_view>

namespace facebook::di {

// How a request takes its dependency. `Selector` is a di::Select key's edge
// on its selector.
enum class EdgeShape : std::uint8_t {
  Ref,
  ConstRef,
  Ptr,
  KeepAlive,
  Shared,
  Weak,
  NotNullShared,
  Optional,
  Provider,
  Lazy,
  Unique,
  Value,
  Selector
};

// One request of one node, by name. `consumerImpl` is the requesting impl (a
// di::Select alternative for its own requests); `dependencyImpl` is the impl
// serving the request (each alternative in turn when a di::Select serves it);
// `request` is the requested type as written, e.g. `IDb&`.
struct PolicyEdge {
  std::string_view consumerKey;
  std::string_view consumerImpl;
  std::string_view dependencyKey;
  std::string_view dependencyImpl;
  std::string_view request;
  EdgeShape shape = EdgeShape::Ref;
};

// Signature only: the owner TU evaluates `allows` on the module's real edges.
template <class P>
concept EdgePolicy = requires(const PolicyEdge& e) {
  { P::allows(e) } -> std::same_as<bool>;
  { P::rule } -> std::convertible_to<std::string_view>;
};

} // namespace facebook::di
