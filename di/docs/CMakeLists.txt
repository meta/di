# Copyright (c) Meta Platforms, Inc. and affiliates.
#
# This source code is licensed under the MIT license found in the
# LICENSE file in the root directory of this source tree.

# Every example's claims, as gtests. Graphs.cpp is the docs checker's
# graph printer, not a test.
file(GLOB DI_DOCS_EXAMPLES CONFIGURE_DEPENDS
  "${CMAKE_CURRENT_SOURCE_DIR}/examples/*.cpp")
list(REMOVE_ITEM DI_DOCS_EXAMPLES
  "${CMAKE_CURRENT_SOURCE_DIR}/examples/Graphs.cpp")
add_executable(di_docs_examples_test ${DI_DOCS_EXAMPLES})
target_link_libraries(di_docs_examples_test PRIVATE di_testing di_test_main)
gtest_discover_tests(di_docs_examples_test DISCOVERY_TIMEOUT 120)

# Prints every example module's graph as Mermaid, keyed by name: the graphs
# the docs show.
add_executable(di_docs_graphs "${CMAKE_CURRENT_SOURCE_DIR}/examples/Graphs.cpp")
target_link_libraries(di_docs_graphs PRIVATE di_testing)
add_test(NAME di_docs_graphs COMMAND di_docs_graphs)
