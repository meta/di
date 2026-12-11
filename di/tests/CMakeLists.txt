# Copyright (c) Meta Platforms, Inc. and affiliates.
#
# This source code is licensed under the MIT license found in the
# LICENSE file in the root directory of this source tree.

# Sets <out> to the helper sources that <source> needs from this directory:
# for every header it includes from here, transitively, the .cpp of the same
# name (FooModules.h -> FooModules.cpp). Each cpp_unittest in BUCK lists those
# sources by hand; in the exported tree, which has no BUCK files, this scan is
# what decides them. An include resolves against the including file's
# directory, then the project root, as the compiler's search does. A helper
# the scan misses fails the test's link; one it adds needlessly (an include
# under `#if 0`) only compiles one more TU into the test.
function(di_test_helpers out source)
  set(pending "${source}")
  set(seen "")
  set(helpers "")
  while(pending)
    list(POP_FRONT pending file)
    if(file IN_LIST seen)
      continue()
    endif()
    list(APPEND seen "${file}")
    get_filename_component(directory "${file}" DIRECTORY)
    file(STRINGS "${file}" includes
      REGEX "^[ \t]*#[ \t]*include[ \t]*[<\"][^>\"]+\\.h[>\"]")
    foreach(line IN LISTS includes)
      string(REGEX REPLACE "^[ \t]*#[ \t]*include[ \t]*[<\"]([^>\"]+)\\.h[>\"].*"
        "\\1" stem "${line}")
      set(stem_path "")
      foreach(root IN ITEMS "${directory}" "${PROJECT_SOURCE_DIR}")
        if(NOT stem_path AND EXISTS "${root}/${stem}.h")
          get_filename_component(stem_path "${root}/${stem}" ABSOLUTE)
        endif()
      endforeach()
      string(FIND "${stem_path}" "${CMAKE_CURRENT_SOURCE_DIR}/" position)
      if(NOT stem_path OR NOT position EQUAL 0)
        continue()
      endif()
      list(APPEND pending "${stem_path}.h")
      if(EXISTS "${stem_path}.cpp")
        list(APPEND pending "${stem_path}.cpp")
        list(APPEND helpers "${stem_path}.cpp")
      endif()
    endforeach()
  endwhile()
  list(REMOVE_DUPLICATES helpers)
  # Re-run the scan when an include changes.
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${seen})
  set(${out} ${helpers} PARENT_SCOPE)
endfunction()

# Adding or removing a source here re-runs the configure, and the scan with it,
# so a new helper for an already included header is picked up.
file(GLOB_RECURSE DI_TEST_TREE CONFIGURE_DEPENDS
  "${CMAKE_CURRENT_SOURCE_DIR}/*.h" "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp")

# Every *Test.cpp is a test binary. BUCK bundles LazyAsyncTest.cpp with
# LazyContainerTest.cpp; here each is its own binary. BUCK builds
# ScopeAllocationTest with `allocator = "malloc"`; here every test already uses
# the system allocator.
file(GLOB DI_TESTS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*Test.cpp")
foreach(test_source IN LISTS DI_TESTS)
  get_filename_component(name "${test_source}" NAME_WE)
  di_test_helpers(helpers "${test_source}")
  add_executable(di_${name} "${test_source}" ${helpers})
  target_link_libraries(di_${name} PRIVATE di_testing di_test_main)
  gtest_discover_tests(di_${name} DISCOVERY_TIMEOUT 120)
endforeach()

# The 14000-node fan-in plan exceeds the default constexpr step limit.
if(TARGET di_AnalyzeTest)
  target_compile_options(di_AnalyzeTest PRIVATE -fconstexpr-steps=50000000)
endif()
