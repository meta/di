/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

// Type-level checks any TU can run without analysis: the Container
// constructor's provided Instances and get<T>()'s exported keys. Messages are
// rendered only in the failing branch.

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <type_traits>

#include <folly/Portability.h>

#include <di/Module.h>
#include <di/detail/DisplayName.h>
#include <di/detail/Keys.h>
#include <di/detail/List.h>
#include <di/detail/TypeName.h>

namespace facebook::di::detail {

struct Message {
  char text[8192]{};
  std::uint32_t len = 0;

  constexpr std::string_view view() const {
    return {text, len};
  }

  constexpr Message& operator<<(std::string_view s) {
    for (const char c : s) {
      if (len + 1 < sizeof(text)) {
        text[len++] = c;
      }
    }
    return *this;
  }

  constexpr Message& operator<<(std::uint32_t n) {
    char digits[10]{};
    std::uint32_t count = 0;
    do {
      digits[count++] = static_cast<char>('0' + n % 10);
      n /= 10;
    } while (n != 0);
    while (count != 0) {
      *this << std::string_view{&digits[--count], 1};
    }
    return *this;
  }

  constexpr Message& quoted(std::string_view s) {
    return *this << "`" << s << "`";
  }
};

template <class T, class... P>
constexpr std::size_t countIn() {
  return (std::size_t{0} + ... + std::size_t{std::is_same_v<T, P>});
}

template <class T, class... P>
constexpr bool inPack() {
  return (false || ... || std::is_same_v<T, P>);
}

template <class Declared, class... P>
struct InstanceCheck;
template <class... T, class... P>
struct InstanceCheck<List<T...>, P...> {
  static constexpr bool ok = (true && ... && inPack<T, P...>()) &&
      (true && ... && inPack<P, T...>()) &&
      (true && ... && (countIn<P, P...>() == 1));

  static consteval Message render(std::string_view module) {
    const bool provided[] = {inPack<T, P...>()..., true};
    const std::string_view declared[] = {displayName<T>()..., {}};
    const bool known[] = {inPack<P, T...>()..., true};
    const std::string_view given[] = {displayName<P>()..., {}};
    const bool twice[] = {(countIn<P, P...>() > 1)..., false};
    Message m;
    for (std::size_t i = 0; i < sizeof...(P); ++i) {
      if (twice[i]) {
        m << "di: ";
        m.quoted(given[i]) << " is provided twice\n";
        m << "  fix:  pass one `di::provide(" << given[i] << "{...})`\n";
        return m;
      }
    }
    for (std::size_t i = 0; i < sizeof...(T); ++i) {
      if (!provided[i]) {
        m << "di: ";
        m.quoted(declared[i]) << " is declared with `di::Instance` in ";
        m.quoted(module) << " but not provided\n";
        m << "  fix:  pass `di::provide(" << declared[i]
          << "{...})` to the Container constructor\n";
        return m;
      }
    }
    for (std::size_t i = 0; i < sizeof...(P); ++i) {
      if (!known[i]) {
        m << "di: ";
        m.quoted(given[i]) << " is provided but ";
        m.quoted(module) << " declares no `di::Instance<" << given[i] << ">`\n";
        m << "  fix:  remove that `di::provide`, or add `di::Instance<"
          << given[i] << ">` to a module\n";
        return m;
      }
    }
    return m;
  }
};

template <class M, class... P>
inline constexpr bool instancesOk_v =
    InstanceCheck<typename Flatten<M>::instances, P...>::ok;

template <class M, class... P>
inline constexpr Message instancesMessage_v =
    InstanceCheck<typename Flatten<M>::instances, P...>::render(typeName<M>());

template <class M, class T>
consteval Message unboundGetMessage() {
  Message m;
  m << "di: get<";
  m << displayName<T>() << ">() asks for a key ";
  m.quoted(typeName<M>()) << " does not bind\n";
  m << "  fix:  add `di::Bind<" << displayName<T>()
    << ", Impl>` to a module, or ask for a bound key\n";
  return m;
}

template <class M, class T>
consteval Message unexportedGetMessage() {
  Message m;
  m << "di: ";
  m.quoted(displayName<T>()) << " is not exported by ";
  m.quoted(typeName<M>()) << ": with `di::Roots` declared, only roots have "
                             "getters\n";
  m << "  fix:  add `" << displayName<T>() << "` to `di::Roots`\n";
  return m;
}

template <class M, class T>
inline constexpr Message unboundGetMessage_v = unboundGetMessage<M, T>();
template <class M, class T>
inline constexpr Message unexportedGetMessage_v = unexportedGetMessage<M, T>();

template <class M, class T>
consteval Message inlineSharedGetMessage() {
  Message m;
  m << "di: ";
  m.quoted(displayName<T>()) << " is `di::Inline` in ";
  m.quoted(typeName<M>()) << ": it has no shared getter\n";
  m << "  fix:  use `get<" << displayName<T>() << ">()`\n";
  return m;
}
template <class M, class T>
inline constexpr Message inlineSharedGetMessage_v =
    inlineSharedGetMessage<M, T>();

template <class M, class T>
consteval Message absentGetMessage() {
  Message m;
  m << "di: ";
  m.quoted(displayName<T>()) << " is `di::Absent` in ";
  m.quoted(typeName<M>()) << ": it has no object\n";
  m << "  fix:  request `di::Optional<" << displayName<T>()
    << ">` in a constructor\n";
  return m;
}
template <class M, class T>
inline constexpr Message absentGetMessage_v = absentGetMessage<M, T>();

template <class M, class T>
consteval Message maySkipGetMessage() {
  Message m;
  m << "di: ";
  m.quoted(displayName<T>()) << " is declared `di::MaySkip` in ";
  m.quoted(typeName<M>()) << ": a `di::Select` may skip it\n";
  m << "  fix:  use `tryGet<" << displayName<T>()
    << ">()`, which returns nullptr when it was skipped\n";
  return m;
}
template <class M, class T>
inline constexpr Message maySkipGetMessage_v = maySkipGetMessage<M, T>();

template <class M, class T>
consteval Message tryGetOfLiveKeyMessage() {
  Message m;
  m << "di: ";
  m.quoted(displayName<T>()) << " is not declared `di::MaySkip` in ";
  m.quoted(typeName<M>()) << ", so it is always built\n";
  m << "  fix:  use `get<" << displayName<T>() << ">()`\n";
  return m;
}
template <class M, class T>
inline constexpr Message tryGetOfLiveKeyMessage_v =
    tryGetOfLiveKeyMessage<M, T>();

template <class M, class T>
consteval Message tryCreateOfLiveKeyMessage() {
  Message m;
  m << "di: ";
  m.quoted(displayName<T>()) << " is not declared `di::MaySkip` in ";
  m.quoted(typeName<M>()) << ", so it can always be created\n";
  m << "  fix:  use `create<" << displayName<T>() << ">()`\n";
  return m;
}
template <class M, class T>
inline constexpr Message tryCreateOfLiveKeyMessage_v =
    tryCreateOfLiveKeyMessage<M, T>();

template <class M, class T>
consteval Message tryGetOfTransientMessage() {
  Message m;
  m << "di: ";
  m.quoted(displayName<T>()) << " is `di::Transient` in ";
  m.quoted(typeName<M>()) << ": every request makes a new object\n";
  m << "  fix:  use `tryCreate<" << displayName<T>() << ">()`\n";
  return m;
}
template <class M, class T>
inline constexpr Message tryGetOfTransientMessage_v =
    tryGetOfTransientMessage<M, T>();

template <class M, class T>
consteval Message tryCreateOfNodeMessage() {
  Message m;
  m << "di: ";
  m.quoted(displayName<T>()) << " is one object of ";
  m.quoted(typeName<M>()) << ", not `di::Transient`\n";
  m << "  fix:  use `tryGet<" << displayName<T>() << ">()`\n";
  return m;
}
template <class M, class T>
inline constexpr Message tryCreateOfNodeMessage_v =
    tryCreateOfNodeMessage<M, T>();

// The compile-time contract of tryGet/tryCreate, shared by every container
// and scope handle.
template <class M, class T>
constexpr void checkTryGet() {
  FOLLY_PUSH_WARNING
  FOLLY_CLANG_DISABLE_WARNING("-Wc++26-extensions")
  if constexpr (!maySkip_v<M, T>) {
    static_assert(false, tryGetOfLiveKeyMessage_v<M, T>.view());
  } else if constexpr (transientKey_v<M, T>) {
    static_assert(false, tryGetOfTransientMessage_v<M, T>.view());
  }
  FOLLY_POP_WARNING
}
template <class M, class T>
constexpr void checkTryCreate() {
  FOLLY_PUSH_WARNING
  FOLLY_CLANG_DISABLE_WARNING("-Wc++26-extensions")
  if constexpr (!maySkip_v<M, T>) {
    static_assert(false, tryCreateOfLiveKeyMessage_v<M, T>.view());
  } else if constexpr (!transientKey_v<M, T>) {
    static_assert(false, tryCreateOfNodeMessage_v<M, T>.view());
  }
  FOLLY_POP_WARNING
}

template <class M, class T>
consteval Message transientGetMessage() {
  Message m;
  m << "di: ";
  m.quoted(displayName<T>()) << " is `di::Transient` in ";
  m.quoted(typeName<M>()) << ": every request makes a new object\n";
  m << "  fix:  use `create<" << displayName<T>() << ">()`\n";
  return m;
}
template <class M, class T>
inline constexpr Message transientGetMessage_v = transientGetMessage<M, T>();

template <class M, class T>
consteval Message createOfNodeMessage() {
  Message m;
  m << "di: ";
  m.quoted(displayName<T>()) << " is one object of ";
  m.quoted(typeName<M>()) << ", not `di::Transient`\n";
  m << "  fix:  use `get<" << displayName<T>()
    << ">()`, or bind it with `di::Transient`\n";
  return m;
}
template <class M, class T>
inline constexpr Message createOfNodeMessage_v = createOfNodeMessage<M, T>();

template <class T, class Roots>
struct IsExported;
template <class T, class... R>
struct IsExported<T, List<R...>> {
  static constexpr bool value = sizeof...(R) == 0 || inPack<T, R...>();
};

template <class M, class T>
inline constexpr bool exported_v =
    IsExported<T, typename Flatten<M>::roots>::value;

} // namespace facebook::di::detail
