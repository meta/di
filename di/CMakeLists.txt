# Copyright (c) Meta Platforms, Inc. and affiliates.
#
# This source code is licensed under the MIT license found in the
# LICENSE file in the root directory of this source tree.

# Installs <headers> under include/di, keeping their paths below this directory.
function(di_install_headers)
  foreach(header IN LISTS ARGN)
    file(RELATIVE_PATH relative "${CMAKE_CURRENT_SOURCE_DIR}" "${header}")
    get_filename_component(directory "${relative}" DIRECTORY)
    install(
      FILES "${header}"
      DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/di/${directory}")
  endforeach()
endfunction()

# One library for everything outside testing/, like edencommon's utils: a
# consumer builds the whole package anyway, and globbing keeps this file in
# step with BUCK without listing its targets twice.
file(GLOB DI_HEADERS CONFIGURE_DEPENDS
  "${CMAKE_CURRENT_SOURCE_DIR}/*.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/detail/*.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/experimental/*.h")
file(GLOB DI_SOURCES CONFIGURE_DEPENDS
  "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/detail/*.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/experimental/*.cpp")

add_library(di ${DI_SOURCES} ${DI_HEADERS})
add_library(di::di ALIAS di)
target_include_directories(di
  PUBLIC
    $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
target_link_libraries(di PUBLIC Folly::folly)
target_compile_features(di PUBLIC cxx_std_20)
install(
  TARGETS di
  EXPORT di-targets
  ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
  LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
  RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
di_install_headers(${DI_HEADERS})

if(TARGET GTest::gmock)
  file(GLOB DI_TESTING_HEADERS CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/testing/*.h"
    "${CMAKE_CURRENT_SOURCE_DIR}/testing/detail/*.h")
  file(GLOB DI_TESTING_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/testing/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/testing/detail/*.cpp")
  add_library(di_testing ${DI_TESTING_SOURCES} ${DI_TESTING_HEADERS})
  add_library(di::di_testing ALIAS di_testing)
  target_link_libraries(di_testing PUBLIC di GTest::gmock GTest::gtest)
  install(
    TARGETS di_testing
    EXPORT di-testing-targets
    ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
    LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
    RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
  di_install_headers(${DI_TESTING_HEADERS})
endif()

if(BUILD_TESTS)
  # The tests' main: gtest, then folly::Init. An object library, so that it
  # wins over the gmock_main that Folly::folly_test_util links.
  add_library(di_test_main OBJECT "${PROJECT_SOURCE_DIR}/CMake/TestMain.cpp")
  target_link_libraries(di_test_main PUBLIC Folly::folly GTest::gtest)
  # folly's test utilities, such as folly::TestLogHandler.
  if(TARGET Folly::folly_test_util)
    target_link_libraries(di_test_main PUBLIC Folly::folly_test_util)
  endif()

  add_subdirectory(tests)
  add_subdirectory(tests/negative)
  add_subdirectory(docs)
endif()
