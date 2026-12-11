# Copyright (c) Meta Platforms, Inc. and affiliates.
#
# This source code is licensed under the MIT license found in the
# LICENSE file in the root directory of this source tree.

cmake_minimum_required(VERSION 3.20)

# URL downloads timestamp extracted files at extraction time.
if(POLICY CMP0135)
  cmake_policy(SET CMP0135 NEW)
endif()

project(di LANGUAGES CXX)

# The library uses C++26 structured-binding packs and
# __builtin_structured_binding_size; di/Fwd.h refuses anything older too.
if(NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang"
    OR CMAKE_CXX_COMPILER_VERSION VERSION_LESS 21)
  message(FATAL_ERROR
    "facebook::di needs clang >= 21, not ${CMAKE_CXX_COMPILER_ID} "
    "${CMAKE_CXX_COMPILER_VERSION}. Configure with "
    "-DCMAKE_CXX_COMPILER=clang++-21, or set CXX.")
endif()

if(NOT CMAKE_CXX_STANDARD)
  set(CMAKE_CXX_STANDARD 20)
endif()
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# The library is written for -std=gnu++20.
set(CMAKE_CXX_EXTENSIONS ON)

set(CMAKE_MODULE_PATH
  "${CMAKE_CURRENT_SOURCE_DIR}/CMake"
  "${CMAKE_CURRENT_SOURCE_DIR}/tool/fbcode_builder/CMake"
  ${CMAKE_MODULE_PATH})

include(GNUInstallDirs)
include(FBFetchFromManifest)

option(BUILD_TESTS "Build and register the tests" OFF)
# A parent project's BUILD_TESTS is for its own tests.
if(NOT CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
  set(BUILD_TESTS OFF)
endif()

# An installed folly, else the one that tool/deps/github_hashes pins.
fb_find_or_fetch(folly)

# di::di_testing needs googletest's CMake package (GTest::gmock), which its
# install refers to. Projects that use the library link it into their own
# tests, so it is built whenever that package is available.
if(BUILD_TESTS)
  enable_testing()
  include(GoogleTest)
  fb_find_or_fetch_gmock()
  if(NOT TARGET GTest::gmock)
    message(FATAL_ERROR
      "BUILD_TESTS needs googletest's CMake package (GTest::gmock), not only "
      "its libraries. Install googletest 1.8 or newer, or uninstall it so "
      "that CMake fetches it.")
  endif()
else()
  find_package(GTest CONFIG QUIET)
endif()

add_subdirectory(di)

include(CMakePackageConfigHelpers)
set(DI_CMAKE_INSTALL_DIR "${CMAKE_INSTALL_LIBDIR}/cmake/di")
configure_package_config_file(
  CMake/di-config.cmake.in
  "${CMAKE_CURRENT_BINARY_DIR}/di-config.cmake"
  INSTALL_DESTINATION "${DI_CMAKE_INSTALL_DIR}")
install(
  FILES "${CMAKE_CURRENT_BINARY_DIR}/di-config.cmake"
  DESTINATION "${DI_CMAKE_INSTALL_DIR}")
install(
  EXPORT di-targets
  NAMESPACE di::
  FILE di-targets.cmake
  DESTINATION "${DI_CMAKE_INSTALL_DIR}")
if(TARGET di_testing)
  install(
    EXPORT di-testing-targets
    NAMESPACE di::
    FILE di-testing-targets.cmake
    DESTINATION "${DI_CMAKE_INSTALL_DIR}")
endif()

# The install, as a project that uses it sees it: with googletest, and without
# it (di::di alone). Only with an installed folly: a fetched one is not
# installed for the project to find.
if(BUILD_TESTS AND folly_FOUND)
  # The dependencies this build found, as a path list with no semicolons to
  # escape on its way through ctest.
  set(consumer_prefixes ${CMAKE_PREFIX_PATH})
  list(JOIN consumer_prefixes ":" consumer_prefixes)
  if(DEFINED ENV{CMAKE_PREFIX_PATH})
    string(APPEND consumer_prefixes ":$ENV{CMAKE_PREFIX_PATH}")
  endif()
  # A fetched googletest is not installed for the project to find either.
  set(consumer_testing OFF)
  if(GTest_DIR)
    list(APPEND consumer_testing ON)
  endif()
  foreach(testing IN LISTS consumer_testing)
    set(work "${CMAKE_CURRENT_BINARY_DIR}/consumer_testing_${testing}")
    add_test(
      NAME di_consumer_testing_${testing}
      COMMAND "${CMAKE_COMMAND}"
        "-DBUILD_DIR=${PROJECT_BINARY_DIR}"
        "-DPREFIX=${work}/install"
        "-DPREFIXES=${consumer_prefixes}"
        "-DSOURCE=${PROJECT_SOURCE_DIR}/CMake/consumer"
        "-DBINARY=${work}/build"
        "-DCTEST=${CMAKE_CTEST_COMMAND}"
        "-DGENERATOR=${CMAKE_GENERATOR}"
        "-DMAKE_PROGRAM=${CMAKE_MAKE_PROGRAM}"
        "-DCXX=${CMAKE_CXX_COMPILER}"
        "-DMODULE_PATH=${PROJECT_SOURCE_DIR}/tool/fbcode_builder/CMake"
        "-DBUILD_TYPE=${CMAKE_BUILD_TYPE}"
        "-DFOLLY_DIR=${folly_DIR}"
        "-DGTEST_DIR=${GTest_DIR}"
        "-DWITH_TESTING=${testing}"
        -P "${PROJECT_SOURCE_DIR}/CMake/RunConsumerTest.cmake")
  endforeach()
endif()
