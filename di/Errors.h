/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <folly/ExceptionWrapper.h>

namespace facebook::di {

namespace detail {
struct BuildPhase;
struct TeardownPhase;
} // namespace detail

// A failure of a whole build or teardown phase, thrown after the phase let go
// of every node it had started.
template <class Phase>
class GraphError : public std::runtime_error {
 public:
  GraphError(
      const std::string& message,
      std::string failingKeyName,
      folly::exception_wrapper primaryError,
      std::vector<folly::exception_wrapper> secondaryErrors)
      : std::runtime_error(message),
        failingKey(std::move(failingKeyName)),
        primary(std::move(primaryError)),
        secondary(std::move(secondaryErrors)) {}

  // The key of the node whose failure is `primary`; empty when the phase was
  // cancelled rather than failed by a node.
  std::string failingKey;
  folly::exception_wrapper primary;
  // Failures of other in-flight nodes, and of the rollback teardown.
  std::vector<folly::exception_wrapper> secondary;
};

// The primary error of a StartupError whose build ran out of time
// (BuildOptions::buildDeadline).
class DeadlineExceeded : public std::runtime_error {
 public:
  using std::runtime_error::runtime_error;
};

// A test override (di::testing overrideType) whose recipe closes a cycle.
// `path` names the keys around it, starting and ending with the same key.
class CycleError : public std::logic_error {
 public:
  CycleError(const std::string& message, std::vector<std::string> cyclePath)
      : std::logic_error(message), path(std::move(cyclePath)) {}

  std::vector<std::string> path;
};

// Thrown by a request to a container whose teardown has started.
class StoppedError : public std::logic_error {
 public:
  using std::logic_error::logic_error;
};

// Thrown by co_build after rollback finished: nothing it built is still alive.
using StartupError = GraphError<detail::BuildPhase>;
// Thrown by teardown after every node was released, failing or not.
using ShutdownError = GraphError<detail::TeardownPhase>;

} // namespace facebook::di
