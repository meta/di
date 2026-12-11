# facebook::di

Compile-time dependency injection for C++ services built on
[folly](https://github.com/meta/folly) coroutines. `facebook::di` builds the
objects a service is made of in dependency order, starts independent
asynchronous pieces concurrently, and tears everything down in reverse. A
missing, ambiguous or cyclic binding is a compile error, not a crash on one
host at 3am.

Start with the [overview](https://meta.github.io/di/), then the
[guide](https://meta.github.io/di/guide/first-service/).

## Requirements

- clang 21 or newer, in `-std=gnu++20` mode. The library is clang-only for now:
  it uses C++26 structured-binding packs and clang's
  `__builtin_structured_binding_size`. GCC 16 has both, and GCC support is
  planned. MSVC and Apple clang are not supported yet.
- [folly](https://github.com/meta/folly), and googletest for the tests and
  `di::di_testing`.
- CMake 3.20 or newer.

## Building

CI builds folly and its dependencies with `getdeps.py`, then the library and
its tests:

    export CC=clang-21 CXX=clang++-21
    sudo -E tool/fbcode_builder/getdeps.py install-system-deps --recursive di
    python3 tool/fbcode_builder/getdeps.py --allow-system-packages build di
    python3 tool/fbcode_builder/getdeps.py --allow-system-packages test di

With folly and googletest installed, plain CMake works too. `BUILD_TESTS`
needs a single-configuration Ninja or Makefiles generator: the compile-fail
tests take their flags from `compile_commands.json`.

    cmake -B build -DCMAKE_CXX_COMPILER=clang++-21 -DBUILD_TESTS=ON
    cmake --build build
    ctest --test-dir build

Without an installed folly, CMake fetches the revision pinned in
`tool/deps/github_hashes`, as folly's own build fetches its dependencies; CI
does not run that path. The fetched folly stays out of the install (with CMake
3.28 or newer), so a project that uses that install needs folly installed.

## Using it

    find_package(di CONFIG REQUIRED)
    target_link_libraries(my_service PRIVATE di::di)

    # di::di_testing needs googletest, at di's build and on this machine.
    find_package(di CONFIG REQUIRED COMPONENTS testing)
    target_link_libraries(my_service_test PRIVATE di::di_testing)

## Contributing

This repository is exported from Meta's internal monorepo, which is the source
of truth. Pull requests are welcome: a Meta engineer imports each one, and it
lands here through the export. See [CONTRIBUTING.md](CONTRIBUTING.md).

## License

`facebook::di` is MIT licensed, as found in the [LICENSE](LICENSE) file.
