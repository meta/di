/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <memory>

#include <di/Bind.h>
#include <di/Container.h>

namespace di = facebook::di;

namespace di_diag_test {
struct Flags {
  bool fast = true;
};
struct IToken {
  virtual ~IToken() = default;
};
struct Token;
struct IFeature {
  virtual ~IFeature() = default;
};
struct TokenUser;
struct NullFeature;
bool gate(const Flags&);
struct App : di::Module<
                 di::Instance<Flags>,
                 di::Bind<IToken, Token, di::Ctor<>, di::Transient>,
                 di::Bind<
                     IFeature,
                     di::Select<
                         &gate,
                         di::Alt<TokenUser, di::Ctor<std::unique_ptr<IToken>>>,
                         di::Alt<NullFeature, di::Ctor<>>>>,
                 di::MaySkip<IToken>,
                 di::SyncOnly> {};
} // namespace di_diag_test

extern template class facebook::di::Container<di_diag_test::App>;

void use(di::Container<di_diag_test::App>& c) {
  c.tryGet<di_diag_test::IToken>();
}
