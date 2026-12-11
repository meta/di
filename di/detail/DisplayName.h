/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

#include <array>
#include <cstddef>
#include <initializer_list>
#include <memory>
#include <string_view>

#include <di/Fwd.h>
#include <di/detail/TypeName.h>

namespace facebook::di::detail {

// How diagnostics spell a type: its typeName, except that di::Named shows its
// name as written instead of the compiler's `detail::FixedString<5>{"port"}`.
// Key hashes and collision checks keep using typeName.
template <class T>
struct DisplayName {
  static consteval std::string_view get() {
    return typeName<T>();
  }
};

template <std::size_t N>
struct Text {
  char data[N + 1]{};
  constexpr std::string_view view() const {
    return {data, N};
  }
};

// One constant buffer per Named type, rendered only where a diagnostic or a
// graph query names it.
template <class R, FixedString Name>
struct NamedText {
  static constexpr std::string_view inner = DisplayName<R>::get();
  static constexpr std::size_t size =
      sizeof("di::Named<") - 1 + inner.size() + 3 + Name.view().size() + 2;
  static consteval Text<size> render() {
    Text<size> t;
    std::size_t at = 0;
    for (const std::string_view part :
         {std::string_view("di::Named<"),
          inner,
          std::string_view(", \""),
          Name.view(),
          std::string_view("\">")}) {
      for (const char c : part) {
        t.data[at++] = c;
      }
    }
    return t;
  }
  static constexpr Text<size> text = render();
};

template <class R, FixedString Name>
struct DisplayName<Named<R, Name>> {
  static consteval std::string_view get() {
    return NamedText<R, Name>::text.view();
  }
};

// One constant buffer joining `Parts::parts`, an array of string_views.
template <class Parts>
struct JoinedText {
  static constexpr std::size_t size = [] {
    std::size_t n = 0;
    for (const std::string_view p : Parts::parts) {
      n += p.size();
    }
    return n;
  }();
  static consteval Text<size> render() {
    Text<size> t;
    std::size_t at = 0;
    for (const std::string_view p : Parts::parts) {
      for (const char c : p) {
        t.data[at++] = c;
      }
    }
    return t;
  }
  static constexpr Text<size> text = render();
};

template <class I>
struct OwnedParts {
  static constexpr std::string_view parts[] = {
      "di::Owned<",
      DisplayName<I>::get(),
      ">"};
};
template <class I>
struct DisplayName<std::unique_ptr<I, OwnedDeleter>> {
  static consteval std::string_view get() {
    return JoinedText<OwnedParts<I>>::text.view();
  }
};
template <class I>
struct UniqueParts {
  static constexpr std::string_view parts[] = {
      "std::unique_ptr<",
      DisplayName<I>::get(),
      ">"};
};
template <class I>
struct DisplayName<std::unique_ptr<I>> {
  static consteval std::string_view get() {
    return JoinedText<UniqueParts<I>>::text.view();
  }
};

// `di::Factory<di::Owned<IConn>(Endpoint, int)>`.
template <class R, class... A>
struct FactoryParts {
  static constexpr auto parts = [] {
    constexpr std::size_t n = sizeof...(A);
    const std::string_view args[n + 1] = {DisplayName<A>::get()..., {}};
    std::array<std::string_view, 4 + (n == 0 ? 0 : 2 * n - 1)> p{};
    std::size_t at = 0;
    p[at++] = "di::Factory<";
    p[at++] = DisplayName<R>::get();
    p[at++] = "(";
    for (std::size_t i = 0; i < n; ++i) {
      if (i > 0) {
        p[at++] = ", ";
      }
      p[at++] = args[i];
    }
    p[at++] = ")>";
    return p;
  }();
};
template <class R, class... A>
struct DisplayName<Factory<R(A...)>> {
  static consteval std::string_view get() {
    return JoinedText<FactoryParts<R, A...>>::text.view();
  }
};

// `di::ScopeFactory<RequestScope(Request)>`.
template <ScopeKind Kind, class S, class... Seeds>
struct ScopeFactoryParts {
  static constexpr auto parts = [] {
    constexpr std::size_t n = sizeof...(Seeds);
    const std::string_view seeds[n + 1] = {DisplayName<Seeds>::get()..., {}};
    std::array<std::string_view, 4 + (n == 0 ? 0 : 2 * n - 1)> p{};
    std::size_t at = 0;
    p[at++] = Kind == ScopeKind::Async ? "di::AsyncScopeFactory<"
                                       : "di::ScopeFactory<";
    p[at++] = DisplayName<S>::get();
    p[at++] = "(";
    for (std::size_t i = 0; i < n; ++i) {
      if (i > 0) {
        p[at++] = ", ";
      }
      p[at++] = seeds[i];
    }
    p[at++] = ")>";
    return p;
  }();
};
template <class S, class... Seeds>
struct DisplayName<ScopeFactory<S(Seeds...)>> {
  static consteval std::string_view get() {
    return JoinedText<ScopeFactoryParts<ScopeKind::Sync, S, Seeds...>>::text
        .view();
  }
};
template <class S, class... Seeds>
struct DisplayName<AsyncScopeFactory<S(Seeds...)>> {
  static consteval std::string_view get() {
    return JoinedText<ScopeFactoryParts<ScopeKind::Async, S, Seeds...>>::text
        .view();
  }
};

// `di::SelectorOf<IFoo>`.
template <class I>
struct SelectorParts {
  static constexpr std::array<std::string_view, 3> parts = {
      "di::SelectorOf<",
      DisplayName<I>::get(),
      ">"};
};
template <class I>
struct DisplayName<SelectorOf<I>> {
  static consteval std::string_view get() {
    return JoinedText<SelectorParts<I>>::text.view();
  }
};

template <class T>
consteval std::string_view displayName() {
  return DisplayName<T>::get();
}

} // namespace facebook::di::detail
