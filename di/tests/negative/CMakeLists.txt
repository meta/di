# Copyright (c) Meta Platforms, Inc. and affiliates.
#
# This source code is licensed under the MIT license found in the
# LICENSE file in the root directory of this source tree.

# Each case must fail to compile with its golden di: message, as in BUCK:
# run_negative_cases.py compiles every case with the flags of a library TU,
# keeps each stderr, and runs test_negative.py over them.
find_package(Python3 COMPONENTS Interpreter)
if(NOT Python3_Interpreter_FOUND)
  message(FATAL_ERROR "BUILD_TESTS needs Python 3 for the compile-fail tests")
endif()
# The cases take their flags from compile_commands.json, which only these
# generators write, with one entry per source.
get_property(multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
if(NOT CMAKE_GENERATOR MATCHES "Ninja|Makefiles" OR multi_config)
  message(FATAL_ERROR
    "BUILD_TESTS needs a single-configuration Ninja or Makefiles generator, "
    "not ${CMAKE_GENERATOR}: the compile-fail tests take their flags from "
    "compile_commands.json")
endif()

# A TU that includes nothing, compiled with everything a case may include.
# Its entry in compile_commands.json gives the cases their flags.
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/flags_probe.cpp" "")
add_library(di_negative_flags_probe OBJECT
  "${CMAKE_CURRENT_BINARY_DIR}/flags_probe.cpp")
target_link_libraries(di_negative_flags_probe PRIVATE di_testing)
set_target_properties(di_negative_flags_probe
  PROPERTIES EXPORT_COMPILE_COMMANDS ON)

add_test(
  NAME di_negative
  COMMAND "${Python3_EXECUTABLE}"
    "${PROJECT_SOURCE_DIR}/CMake/run_negative_cases.py"
    --compile-commands "${PROJECT_BINARY_DIR}/compile_commands.json"
    --probe "${CMAKE_CURRENT_BINARY_DIR}/flags_probe.cpp"
    --cases "${CMAKE_CURRENT_SOURCE_DIR}"
    --work "${CMAKE_CURRENT_BINARY_DIR}/run")
set_tests_properties(di_negative PROPERTIES TIMEOUT 1800)

add_test(
  NAME di_negative_runner
  COMMAND "${Python3_EXECUTABLE}" -m unittest run_negative_cases_test
  WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}/CMake")
set_tests_properties(di_negative_runner
  PROPERTIES ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1")
