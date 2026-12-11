# Copyright (c) Meta Platforms, Inc. and affiliates.
#
# This source code is licensed under the MIT license found in the
# LICENSE file in the root directory of this source tree.

# Installs di's build into PREFIX, then builds and tests the project in SOURCE
# against that install. One test does both, so that no test runner has to run
# an install test first.
file(REMOVE_RECURSE "${PREFIX}" "${BINARY}")
execute_process(
  COMMAND "${CMAKE_COMMAND}" --install "${BUILD_DIR}" --prefix "${PREFIX}"
  RESULT_VARIABLE result)
if(result)
  message(FATAL_ERROR "Installing ${BUILD_DIR} into ${PREFIX} failed: ${result}")
endif()

# The install, then the dependencies di's build found.
set(ENV{CMAKE_PREFIX_PATH} "${PREFIX}:${PREFIXES}")
set(options
  "-DCMAKE_CXX_COMPILER=${CXX}"
  "-DCMAKE_MODULE_PATH=${MODULE_PATH}"
  "-DWITH_TESTING=${WITH_TESTING}")
if(BUILD_TYPE)
  list(APPEND options "-DCMAKE_BUILD_TYPE=${BUILD_TYPE}")
endif()
if(FOLLY_DIR)
  list(APPEND options "-Dfolly_DIR=${FOLLY_DIR}")
endif()
if(NOT WITH_TESTING)
  list(APPEND options "-DCMAKE_DISABLE_FIND_PACKAGE_GTest=ON")
elseif(GTEST_DIR)
  list(APPEND options "-DGTest_DIR=${GTEST_DIR}")
endif()
execute_process(
  COMMAND "${CTEST}" --build-and-test "${SOURCE}" "${BINARY}"
    --build-generator "${GENERATOR}"
    --build-makeprogram "${MAKE_PROGRAM}"
    --build-options ${options}
    --test-command "${CTEST}" --output-on-failure
  RESULT_VARIABLE result)
if(result)
  message(FATAL_ERROR "Building or testing ${SOURCE} failed: ${result}")
endif()
