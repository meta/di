/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// A 600-link chain, deeper than the template depth (512) at which boost.di
// fails. ChainModules.cpp is its owner TU.

#include <memory>
#include <utility>
#include <vector>

#include <di/Bind.h>
#include <di/Container.h>
#include <di/Module.h>

namespace di_chain_test {

namespace di = facebook::di;

inline constexpr int kLinks = 600;

// Owned by each test and provided as a di::Instance.
struct Log {
  std::shared_ptr<std::vector<int>> built =
      std::make_shared<std::vector<int>>();
};

template <int K>
struct I {
  virtual ~I() = default;
};

template <int K>
class Link : public I<K> {
 public:
  Link(const Log& log, I<K - 1>&) {
    log.built->push_back(K);
  }
};
template <>
class Link<0> : public I<0> {
 public:
  explicit Link(const Log& log) {
    log.built->push_back(0);
  }
};

template <int K>
struct LinkBind {
  using type = di::Bind<I<K>, Link<K>, di::Ctor<const Log&, I<K - 1>&>>;
};
template <>
struct LinkBind<0> {
  using type = di::Bind<I<0>, Link<0>, di::Ctor<const Log&>>;
};

template <class Seq>
struct ChainOf;
template <int... K>
struct ChainOf<std::integer_sequence<int, K...>> {
  using type = di::
      Module<di::Instance<Log>, di::SyncOnly, typename LinkBind<K>::type...>;
};
struct Chain600 : ChainOf<std::make_integer_sequence<int, kLinks>>::type {};

} // namespace di_chain_test

extern template class facebook::di::Container<di_chain_test::Chain600>;
