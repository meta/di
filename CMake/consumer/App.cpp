/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <string>

#include <di/Bind.h>
#include <di/ContainerImpl.h>

namespace di = facebook::di;

struct Greeter {
  std::string greet() const {
    return "hello";
  }
};

struct AppDeps {
  Greeter& greeter;
};

class App {
 public:
  using Deps = AppDeps;
  explicit App(AppDeps deps) : greeting_(deps.greeter.greet()) {}
  const std::string& greeting() const {
    return greeting_;
  }

 private:
  std::string greeting_;
};

struct AppModule : di::Module<
                       di::Bind<Greeter, Greeter, di::Ctor<>>,
                       di::Bind<App, App>,
                       di::SyncOnly> {};

template class facebook::di::Container<AppModule>;

int main() {
  di::Container<AppModule> app;
  app.build();
  return app.get<App>().greeting() == "hello" ? 0 : 1;
}
