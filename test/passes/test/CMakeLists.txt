# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

# The test channel: the test-only passes a plan names as `test::<name>`. They are a `.cmo` of their
# own so that libcamel does not carry them -- see module.cpp for what that buys, and the top-level
# CMakeLists.txt for why this directory is entered before the `.cmo` manifest is written.
#
# There is no `.cml` beside this: the passes are not names a program exports or imports through a
# module, and the pass-declaration check exempts the `test` module by name for exactly that reason.

include(${PROJECT_SOURCE_DIR}/cmake/camel_module.cmake)

# One translation unit per pass, and the list of them is not written here: the directory is the list.
# A pass added as a file is in the module with no edit here, which is what the glob this replaces
# did (cmake/layout-blocks.cmake compiled this directory into libcamel), so the two cannot drift.
# `CONFIGURE_DEPENDS` makes a new file a reason to re-configure rather than a pass that silently
# does not exist until the next build from scratch.
#
# `module.cpp` is taken out of the glob and named on its own: it is the module's entry point and not
# one of the passes, and a source named twice is a target CMake refuses.
set(_camel_test_pass_sources "")
file(GLOB _camel_test_pass_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp")
list(REMOVE_ITEM _camel_test_pass_sources "${CMAKE_CURRENT_SOURCE_DIR}/module.cpp")
# Three moved passes drive modules that a package may leave out; the pass and its call into the
# module are compiled only when that module is part of this build.
set(_camel_test_links "")
set(_camel_test_definitions "")
foreach(_module IN ITEMS tensor graph tiles)
    if(${_module} IN_LIST _camel_modules)
        list(APPEND _camel_test_links ${_module})
        string(TOUPPER ${_module} _upper)
        list(APPEND _camel_test_definitions CAMEL_TEST_WITH_${_upper}=1)
    else()
        if(_module STREQUAL "tensor")
            list(REMOVE_ITEM _camel_test_pass_sources "${CMAKE_CURRENT_SOURCE_DIR}/index_eval_test.cpp")
        elseif(_module STREQUAL "graph")
            list(REMOVE_ITEM _camel_test_pass_sources "${CMAKE_CURRENT_SOURCE_DIR}/graph_probe_test.cpp")
        elseif(_module STREQUAL "tiles")
            list(REMOVE_ITEM _camel_test_pass_sources "${CMAKE_CURRENT_SOURCE_DIR}/tiles_region_test_pass.cpp")
        endif()
    endif()
endforeach()
if(NOT _camel_test_pass_sources)
    message(FATAL_ERROR
        "test/passes/test has no pass source beside its module.cpp: the `test::` passes would be missing from "
        "test.cmo and every plan that names one would fail with `Unrecognized pass`. This is a build error and "
        "not an empty module.")
endif()

add_camel_module(
    NAME test
    SOURCES ${_camel_test_pass_sources} module.cpp
    EXTRA_INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/include
    LINK_MODULES ${_camel_test_links}
    COMPILER
)
# The module helper only forwards EXTRA_DEFINITIONS on Windows; the test module needs these on every
# platform, so the object target carries them directly.
if(_camel_test_definitions)
    target_compile_definitions(test_cmo_objects PRIVATE ${_camel_test_definitions})
endif()