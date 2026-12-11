/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <memory>
#include <type_traits>
#include <utility>

#include <di/Bind.h>
#include <di/Module.h>
#include <folly/portability/GTest.h>

namespace di = facebook::di;
using di::detail::Flatten;
using di::detail::List;
using di::detail::ModError;
using di::detail::modError;

namespace {
struct IA {
  virtual ~IA() = default;
};
struct IB {
  virtual ~IB() = default;
};
struct A : IA {};
struct B : IB {};
struct Unrelated {};
struct Config {};
std::shared_ptr<IA> makeA() {
  return std::make_shared<A>();
}

struct Sub : di::Module<di::Bind<IA, A>, di::Roots<IA>> {};
struct App
    : di::Module<Sub, di::Bind<IB, B>, di::Instance<Config>, di::Roots<IB>> {};
// CommonModule is included through both parents and must contribute once.
struct CommonModule : di::Module<di::Bind<IA, A>, di::Roots<IA>> {};
struct Parent1 : di::Module<CommonModule, di::Bind<IB, B>> {};
struct Parent2 : di::Module<CommonModule> {};
struct DiamondApp : di::Module<Parent1, Parent2> {};
} // namespace

static_assert(std::is_same_v<
              Flatten<DiamondApp>::nodes,
              List<
                  di::Bind<IA, A>,
                  di::Roots<IA>,
                  CommonModule,
                  di::Bind<IB, B>,
                  CommonModule,
                  Parent1,
                  Parent2>>);
static_assert(std::is_same_v<Flatten<DiamondApp>::roots, List<IA>>);

static_assert(std::is_same_v<
              Flatten<App>::nodes,
              List<
                  di::Bind<IA, A>,
                  di::Roots<IA>,
                  Sub,
                  di::Bind<IB, B>,
                  di::Instance<Config>,
                  di::Roots<IB>>>);
static_assert(std::is_same_v<Flatten<App>::instances, List<Config>>);
static_assert(std::is_same_v<Flatten<App>::roots, List<IA, IB>>);
static_assert(!di::IsSyncOnly<App>);
static_assert(Flatten<di::Module<App, di::detail::ForTesting>>::forTesting);
static_assert(!Flatten<App>::forTesting);
static_assert(std::is_same_v<
              Flatten<di::Module<App, di::detail::ForTesting>>::roots,
              List<>>);
static_assert(di::IsSyncOnly<di::Module<di::SyncOnly>>);
static_assert(di::IsSyncOnly<di::Module<di::Module<di::SyncOnly>>>);

static_assert(modError<di::Bind<IA, A>> == ModError::None);
static_assert(
    modError<di::Bind<IA, A, di::Ctor<>, di::Fn<&makeA>>> ==
    ModError::TwoRecipes);
static_assert(
    modError<di::Bind<IA, A, di::Inline, di::Inline>> ==
    ModError::StorageTwice);
static_assert(modError<di::Bind<IA, Unrelated>> == ModError::ImplNotDerived);
static_assert(modError<di::Bind<A, A>> == ModError::None);
static_assert(modError<di::Bind<di::Named<IA, "x">, A>> == ModError::None);

TEST(ModuleTest, ProvideWrapsValue) {
  auto provided = di::provide(Config{});
  static_assert(
      std::is_same_v<decltype(provided), di::detail::Provided<Config>>);
  SUCCEED();
}

namespace {
template <int K>
struct Sibling {
  virtual ~Sibling() = default;
};
template <int K>
struct SiblingImpl : Sibling<K> {};
template <int K>
struct SiblingModule
    : di::Module<di::Bind<Sibling<K>, SiblingImpl<K>, di::Ctor<>>> {};
template <class Seq>
struct SiblingsOf;
template <int... K>
struct SiblingsOf<std::integer_sequence<int, K...>> {
  // Every sibling also includes the shared module, which flattens once.
  using type = di::Module<di::Module<SiblingModule<K>, SiblingModule<0>>...>;
};
struct ManySiblings : SiblingsOf<std::make_integer_sequence<int, 600>>::type {};
} // namespace

template <class E>
constexpr bool isBinding = false;
template <class I, class Impl, class... Mods>
constexpr bool isBinding<di::Bind<I, Impl, Mods...>> = true;
template <class... E>
constexpr int bindingCount(List<E...>) {
  const bool binding[] = {isBinding<E>..., false};
  int count = 0;
  for (const bool b : binding) {
    count += b ? 1 : 0;
  }
  return count;
}

// Sibling modules are joined without recursing once per sibling.
static_assert(bindingCount(Flatten<ManySiblings>::nodes{}) == 600);

namespace {
template <int K>
struct PlatformPiece
    : di::Module<
          di::Bind<Sibling<1000 + K>, SiblingImpl<1000 + K>, di::Ctor<>>> {};
template <class Seq>
struct PlatformOf;
template <int... K>
struct PlatformOf<std::integer_sequence<int, K...>> {
  using type = di::Module<PlatformPiece<K>...>;
};
struct Platform : PlatformOf<std::make_integer_sequence<int, 100>>::type {};
template <int K>
struct Feature
    : di::Module<
          di::Bind<Sibling<2000 + K>, SiblingImpl<2000 + K>, di::Ctor<>>,
          Platform> {};
template <class Seq>
struct FeaturesOf;
template <int... K>
struct FeaturesOf<std::integer_sequence<int, K...>> {
  using type = di::Module<Feature<K>...>;
};
// 100 features, each including the same 100-module platform: the cost must
// follow distinct modules and inclusion edges, not copies of the subtree.
struct SharedPlatform : FeaturesOf<std::make_integer_sequence<int, 100>>::type {
};
} // namespace

static_assert(bindingCount(Flatten<SharedPlatform>::nodes{}) == 200);
