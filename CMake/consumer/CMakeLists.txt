# Copyright (c) Meta Platforms, Inc. and affiliates.
#
# This source code is licensed under the MIT license found in the
# LICENSE file in the root directory of this source tree.

# A project that uses an installed di, built by di's install tests.
cmake_minimum_required(VERSION 3.20)
project(di_consumer LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_EXTENSIONS ON)

option(WITH_TESTING "Use di::di_testing too" ON)
if(WITH_TESTING)
  find_package(di CONFIG REQUIRED COMPONENTS testing)
else()
  find_package(di CONFIG REQUIRED)
  if(TARGET di::di_testing)
    message(FATAL_ERROR "di::di_testing is defined without googletest")
  endif()
endif()

enable_testing()

add_executable(app App.cpp)
target_link_libraries(app PRIVATE di::di)
add_test(NAME app COMMAND app)

if(WITH_TESTING)
  add_executable(app_test AppTest.cpp)
  target_link_libraries(app_test PRIVATE di::di_testing)
  add_test(NAME app_test COMMAND app_test)
endif()
