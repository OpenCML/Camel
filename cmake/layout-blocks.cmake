# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

# The blocks of the build, and the directories each block is built from. The top-level
# `CMakeLists.txt` includes this file and calls `camel_layout_add_blocks()`: `cmake/components.json`
# says what the blocks are and which directories each one is built from, and this file derives the
# object libraries from that answer. No block list is written here.
#
# A component is a block: `kernel` (`src/kernel`), `compiler` (`src/parse` and `src/compile`) and
# `std` (`src/stdlib/std`). One object library per component, in the order the table gives them,
# dependencies first -- that is the order the objects are linked in.
#
# A directory with a `CMakeLists.txt` of its own is a module: it is built by its `.cmo` target
# (`cmake/camel_module.cmake`) and never by `libcamel`; `modules.roots` in the table is where those
# directories live. A host that consumes the library is a `consumers` entry, not a block. A
# third-party directory is not a block either: a component writes its external dependencies in its
# own entry. Those four rules are stated here and nowhere else.
#
# The include roots below are compile-line data, not attribution: `CAMEL_LAYOUT_CATCHALL_ROOTS` is
# the union every block compiles against while `CAMEL_LAYOUT_TRANSITIONAL` is on.
option(CAMEL_LAYOUT_TRANSITIONAL
    "Give every block the union of the include roots: a half-moved tree compiles, and the cross-layer references stay in the violation sheet instead of being compiled out."
    ON)
set(CAMEL_LAYOUT_CATCHALL_ROOTS
    ${PROJECT_SOURCE_DIR}/.
    ${PROJECT_SOURCE_DIR}/cmake
    ${PROJECT_SOURCE_DIR}/src/compile/include
    ${PROJECT_SOURCE_DIR}/src/compile/semantic
    ${PROJECT_SOURCE_DIR}/src/compile/src
    ${PROJECT_SOURCE_DIR}/include
    ${PROJECT_SOURCE_DIR}/src/kernel
    ${PROJECT_SOURCE_DIR}/src/kernel/abi
    ${PROJECT_SOURCE_DIR}/src/kernel/builtin
    ${PROJECT_SOURCE_DIR}/src/kernel/builtin/include
    ${PROJECT_SOURCE_DIR}/src/kernel/core
    ${PROJECT_SOURCE_DIR}/src/kernel/diagnostics
    ${PROJECT_SOURCE_DIR}/src/kernel/execute
    ${PROJECT_SOURCE_DIR}/src/kernel/facts
    ${PROJECT_SOURCE_DIR}/src/kernel/facts/include
    ${PROJECT_SOURCE_DIR}/src/kernel/graph
    ${PROJECT_SOURCE_DIR}/src/kernel/graph/include
    ${PROJECT_SOURCE_DIR}/src/kernel/include
    ${PROJECT_SOURCE_DIR}/src/kernel/ops
    ${PROJECT_SOURCE_DIR}/src/kernel/ops/include
    ${PROJECT_SOURCE_DIR}/src/kernel/profile
    ${PROJECT_SOURCE_DIR}/src/kernel/runtime
    ${PROJECT_SOURCE_DIR}/src/kernel/utils
    ${PROJECT_SOURCE_DIR}/src/stdlib
    ${PROJECT_SOURCE_DIR}/src/stdlib/array
    ${PROJECT_SOURCE_DIR}/src/stdlib/autodiff
    ${PROJECT_SOURCE_DIR}/src/stdlib/autodiff/signatures
    ${PROJECT_SOURCE_DIR}/src/stdlib/bytes
    ${PROJECT_SOURCE_DIR}/src/stdlib/ckpt
    ${PROJECT_SOURCE_DIR}/src/stdlib/ckpt/include
    ${PROJECT_SOURCE_DIR}/src/stdlib/ckpt/signatures
    ${PROJECT_SOURCE_DIR}/src/stdlib/env
    ${PROJECT_SOURCE_DIR}/src/stdlib/fs
    ${PROJECT_SOURCE_DIR}/src/stdlib/graph
    ${PROJECT_SOURCE_DIR}/src/stdlib/hash
    ${PROJECT_SOURCE_DIR}/src/stdlib/io
    ${PROJECT_SOURCE_DIR}/src/stdlib/json
    ${PROJECT_SOURCE_DIR}/src/stdlib/laws
    ${PROJECT_SOURCE_DIR}/src/stdlib/math
    ${PROJECT_SOURCE_DIR}/src/stdlib/nn
    ${PROJECT_SOURCE_DIR}/src/stdlib/nn/signatures
    ${PROJECT_SOURCE_DIR}/src/stdlib/onnx
    ${PROJECT_SOURCE_DIR}/src/stdlib/opt
    ${PROJECT_SOURCE_DIR}/src/stdlib/optim
    ${PROJECT_SOURCE_DIR}/src/stdlib/para
    ${PROJECT_SOURCE_DIR}/src/stdlib/perf
    ${PROJECT_SOURCE_DIR}/src/stdlib/process
    ${PROJECT_SOURCE_DIR}/src/stdlib/pyplot
    ${PROJECT_SOURCE_DIR}/src/stdlib/python
    ${PROJECT_SOURCE_DIR}/src/stdlib/random
    ${PROJECT_SOURCE_DIR}/src/stdlib/re
    ${PROJECT_SOURCE_DIR}/src/stdlib/rewrite
    ${PROJECT_SOURCE_DIR}/src/stdlib/rules
    ${PROJECT_SOURCE_DIR}/src/stdlib/rulesets
    ${PROJECT_SOURCE_DIR}/src/stdlib/sim
    ${PROJECT_SOURCE_DIR}/src/stdlib/state
    ${PROJECT_SOURCE_DIR}/src/stdlib/statistics
    ${PROJECT_SOURCE_DIR}/src/stdlib/std
    ${PROJECT_SOURCE_DIR}/src/stdlib/std/include
    ${PROJECT_SOURCE_DIR}/src/stdlib/std/cml
    ${PROJECT_SOURCE_DIR}/src/stdlib/std/cml/include
    ${PROJECT_SOURCE_DIR}/src/stdlib/std/cpp
    ${PROJECT_SOURCE_DIR}/src/stdlib/std/cpp/include
    ${PROJECT_SOURCE_DIR}/src/stdlib/std/fvm/include
    ${PROJECT_SOURCE_DIR}/src/stdlib/std/cxx/opt
    ${PROJECT_SOURCE_DIR}/src/stdlib/std/cxx/opt/include
    ${PROJECT_SOURCE_DIR}/src/stdlib/std/exec
    ${PROJECT_SOURCE_DIR}/src/stdlib/std/exec/include
    ${PROJECT_SOURCE_DIR}/src/stdlib/std/fvm
    ${PROJECT_SOURCE_DIR}/src/stdlib/std/fvm/include
    ${PROJECT_SOURCE_DIR}/src/stdlib/std/gc
    ${PROJECT_SOURCE_DIR}/src/stdlib/std/gir
    ${PROJECT_SOURCE_DIR}/src/stdlib/std/gir/dot
    ${PROJECT_SOURCE_DIR}/src/stdlib/std/gir/dot/include
    ${PROJECT_SOURCE_DIR}/src/stdlib/std/gir/include
    ${PROJECT_SOURCE_DIR}/src/stdlib/std/gir/json
    ${PROJECT_SOURCE_DIR}/src/stdlib/std/gir/json/include
    ${PROJECT_SOURCE_DIR}/src/stdlib/std/macro
    ${PROJECT_SOURCE_DIR}/src/stdlib/std/macro/include
    ${PROJECT_SOURCE_DIR}/src/stdlib/std/nop
    ${PROJECT_SOURCE_DIR}/src/stdlib/std/nvm
    ${PROJECT_SOURCE_DIR}/src/stdlib/std/prl
    ${PROJECT_SOURCE_DIR}/src/stdlib/std/profile
    ${PROJECT_SOURCE_DIR}/src/stdlib/std/rulesets
    ${PROJECT_SOURCE_DIR}/src/stdlib/std/selftest
    ${PROJECT_SOURCE_DIR}/src/stdlib/std/stats
    ${PROJECT_SOURCE_DIR}/src/stdlib/std/tns
    ${PROJECT_SOURCE_DIR}/src/stdlib/str
    ${PROJECT_SOURCE_DIR}/src/stdlib/stream
    ${PROJECT_SOURCE_DIR}/src/stdlib/tensor
    ${PROJECT_SOURCE_DIR}/src/stdlib/tensor/signatures
    ${PROJECT_SOURCE_DIR}/src/stdlib/tensor_definitions
    ${PROJECT_SOURCE_DIR}/test/passes/test
    ${PROJECT_SOURCE_DIR}/test/passes/test/include
    ${PROJECT_SOURCE_DIR}/src/stdlib/test_support
    ${PROJECT_SOURCE_DIR}/src/stdlib/this
    ${PROJECT_SOURCE_DIR}/src/stdlib/tiles
    ${PROJECT_SOURCE_DIR}/src/stdlib/tiles/include
    ${PROJECT_SOURCE_DIR}/src/stdlib/tiles/signatures
    ${PROJECT_SOURCE_DIR}/src/stdlib/time
    ${PROJECT_SOURCE_DIR}/src/stdlib/transforms
    ${PROJECT_SOURCE_DIR}/src/stdlib/transforms/signatures
    ${PROJECT_SOURCE_DIR}/src/stdlib/tree
    ${PROJECT_SOURCE_DIR}/src/stdlib/types
    ${PROJECT_SOURCE_DIR}/src/stdlib/rewrite/verify
    ${PROJECT_SOURCE_DIR}/src/stdlib/vjp
    ${PROJECT_SOURCE_DIR}/src/parse/include
    ${PROJECT_SOURCE_DIR}/src/parse/src
    ${PROJECT_SOURCE_DIR}/src
    ${PROJECT_SOURCE_DIR}/third_party
    ${PROJECT_SOURCE_DIR}/src/tools
    ${PROJECT_SOURCE_DIR}/src/tools/codegen/source
    ${PROJECT_SOURCE_DIR}/src/tools/debugger/src
)

if(CAMEL_LAYOUT_TRANSITIONAL)
    set(CAMEL_LAYOUT_TRANSITIONAL_ROOTS ${CAMEL_LAYOUT_CATCHALL_ROOTS})
else()
    set(CAMEL_LAYOUT_TRANSITIONAL_ROOTS "")
endif()

# Sources no block compiles, though a block's directory contains them. One list: the generated
# ANTLR runtime is built where the parser's own target compiles it, not by the block that owns
# `src/parse`; and `std`'s shape-(c) start-up object, which cmake/components.cmake compiles on its
# own so that shape (b) keeps the same object list it had (no boot object there).
set(CAMEL_LAYOUT_SOURCE_EXCLUSIONS
    "/parse/src/src/antlr/"
    "/src/stdlib/std/boot\\.cpp$"
)

# The block table, read once. `components.json` is the one truth for attribution: a component is a
# block, and its `dirs` are the directories that block is built from.
set(CAMEL_LAYOUT_TABLE "${PROJECT_SOURCE_DIR}/cmake/components.json")
file(READ "${CAMEL_LAYOUT_TABLE}" _camel_table)
string(JSON _camel_component_count LENGTH "${_camel_table}" components)
math(EXPR _camel_last "${_camel_component_count} - 1")

foreach(_i RANGE ${_camel_last})
    string(JSON _name GET "${_camel_table}" components ${_i} name)
    # `GET` hands back an array as its JSON text, so each list is read element by element.
    string(JSON _dir_count LENGTH "${_camel_table}" components ${_i} dirs)
    set(_dirs "")
    if(_dir_count GREATER 0)
        math(EXPR _dir_last "${_dir_count} - 1")
        foreach(_d RANGE ${_dir_last})
            string(JSON _dir GET "${_camel_table}" components ${_i} dirs ${_d})
            list(APPEND _dirs "${_dir}")
        endforeach()
    endif()
    string(JSON _dep_count LENGTH "${_camel_table}" components ${_i} deps)
    set(_deps "")
    if(_dep_count GREATER 0)
        math(EXPR _dep_last "${_dep_count} - 1")
        foreach(_d RANGE ${_dep_last})
            string(JSON _dep GET "${_camel_table}" components ${_i} deps ${_d})
            list(APPEND _deps "${_dep}")
        endforeach()
    endif()
    set(CAMEL_LAYOUT_COMPONENT_${_i}_NAME "${_name}")
    set(CAMEL_LAYOUT_COMPONENT_${_i}_DIRS "${_dirs}")
    set(CAMEL_LAYOUT_COMPONENT_${_i}_DEPS "${_deps}")
endforeach()

# Dependencies first, then by name: the order the objects are linked in is a property of the table.
set(_camel_ordered "")
while(TRUE)
    set(_camel_ready "")
    foreach(_i RANGE ${_camel_last})
        if(_i IN_LIST _camel_ordered)
            continue()
        endif()
        set(_ready TRUE)
        foreach(_dep IN LISTS CAMEL_LAYOUT_COMPONENT_${_i}_DEPS)
            set(_dep_placed FALSE)
            foreach(_j IN LISTS _camel_ordered)
                if("${CAMEL_LAYOUT_COMPONENT_${_j}_NAME}" STREQUAL "${_dep}")
                    set(_dep_placed TRUE)
                endif()
            endforeach()
            if(NOT _dep_placed)
                set(_ready FALSE)
            endif()
        endforeach()
        if(_ready)
            list(APPEND _camel_ready "${CAMEL_LAYOUT_COMPONENT_${_i}_NAME}|${_i}")
        endif()
    endforeach()
    list(LENGTH _camel_ordered _camel_placed_count)
    if(_camel_placed_count EQUAL _camel_component_count)
        break()
    endif()
    if(NOT _camel_ready)
        message(FATAL_ERROR "camel layout: cmake/components.json has a dependency cycle")
    endif()
    list(SORT _camel_ready)
    foreach(_pair IN LISTS _camel_ready)
        string(FIND "${_pair}" "|" _sep)
        math(EXPR _index "${_sep} + 1")
        string(SUBSTRING "${_pair}" ${_index} -1 _index)
        list(APPEND _camel_ordered "${_index}")
    endforeach()
endwhile()

set(CAMEL_LAYOUT_BLOCKS "")
foreach(_i IN LISTS _camel_ordered)
    set(_name "${CAMEL_LAYOUT_COMPONENT_${_i}_NAME}")
    set(CAMEL_LAYOUT_BLOCK_${_name}_DIRS "${CAMEL_LAYOUT_COMPONENT_${_i}_DIRS}")
    list(APPEND CAMEL_LAYOUT_BLOCKS "${_name}")
endforeach()

# The modules are the directories with a `CMakeLists.txt` of their own: each is built by its `.cmo`
# target and never by `libcamel`. `modules.roots` is where they live.
string(JSON _camel_module_root_count LENGTH "${_camel_table}" modules roots)
math(EXPR _camel_module_root_last "${_camel_module_root_count} - 1")
set(CAMEL_LAYOUT_MODULES "")
foreach(_m RANGE ${_camel_module_root_last})
    string(JSON _root GET "${_camel_table}" modules roots ${_m})
    file(GLOB _manifests CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/${_root}/*/CMakeLists.txt")
    foreach(_manifest IN LISTS _manifests)
        get_filename_component(_module_dir "${_manifest}" DIRECTORY)
        list(APPEND CAMEL_LAYOUT_MODULES "${_module_dir}")
    endforeach()
endforeach()

# `consumers` are the hosts that link the library: they compile their own sources, so no block here
# builds them.
string(JSON _camel_consumer_count LENGTH "${_camel_table}" consumers)
math(EXPR _camel_consumer_last "${_camel_consumer_count} - 1")
set(CAMEL_LAYOUT_CONSUMERS "")
foreach(_c RANGE ${_camel_consumer_last})
    string(JSON _consumer GET "${_camel_table}" consumers ${_c} name)
    list(APPEND CAMEL_LAYOUT_CONSUMERS "${_consumer}")
endforeach()

# Attribution, checked against the table: a block never builds a module's directory.
foreach(_block IN LISTS CAMEL_LAYOUT_BLOCKS)
    foreach(_dir IN LISTS CAMEL_LAYOUT_BLOCK_${_block}_DIRS)
        foreach(_module IN LISTS CAMEL_LAYOUT_MODULES)
            string(FIND "${PROJECT_SOURCE_DIR}/${_dir}/" "${_module}/" _at)
            if(_at EQUAL 0)
                message(FATAL_ERROR
                    "camel layout: block '${_block}' builds '${_dir}', which is a module's "
                    "('${_module}') and is built by its own .cmo target")
            endif()
        endforeach()
    endforeach()
endforeach()

# A block's sources: every `.cpp` under the directories the table gives it, minus
# `CAMEL_LAYOUT_SOURCE_EXCLUSIONS`. No list of files is written down.
function(camel_layout_derive_sources)
    foreach(_block IN LISTS CAMEL_LAYOUT_BLOCKS)
        set(_sources "")
        foreach(_dir IN LISTS CAMEL_LAYOUT_BLOCK_${_block}_DIRS)
            file(GLOB_RECURSE _under CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/${_dir}/*.cpp")
            list(APPEND _sources ${_under})
        endforeach()
        list(REMOVE_DUPLICATES _sources)
        foreach(_pattern IN LISTS CAMEL_LAYOUT_SOURCE_EXCLUSIONS)
            list(FILTER _sources EXCLUDE REGEX "${_pattern}")
        endforeach()
        set(CAMEL_LAYOUT_BLOCK_${_block}_SOURCES "${_sources}" PARENT_SCOPE)
    endforeach()
endfunction()

function(camel_layout_add_blocks)
    camel_layout_derive_sources()
    list(LENGTH CAMEL_LAYOUT_MODULES _camel_module_count)
    list(LENGTH CAMEL_LAYOUT_SOURCE_EXCLUSIONS _camel_exclusion_count)
    message(STATUS
        "camel layout: ${_camel_component_count} block(s) from cmake/components.json "
        "(${CAMEL_LAYOUT_BLOCKS}), ${_camel_module_count} module(s), "
        "${_camel_consumer_count} consumer(s), ${_camel_exclusion_count} exclusion(s)")
    foreach(_block IN LISTS CAMEL_LAYOUT_BLOCKS)
        set(_sources ${CAMEL_LAYOUT_BLOCK_${_block}_SOURCES})
        if(NOT _sources)
            message(STATUS "camel layout: block '${_block}' compiles no source, no object library")
            continue()
        endif()
        add_library(camel_layout_${_block}_objects OBJECT ${_sources})
        set_property(GLOBAL APPEND PROPERTY CAMEL_LAYOUT_BLOCK_TARGETS camel_layout_${_block}_objects)
    endforeach()

    # Sources sitting directly in `src/` belong to no block: the table has no place for them, so
    # they are compiled by the `unplaced` block and their number and names are printed here. The
    # debt is to have none, and nothing fails on it.
    file(GLOB CONFIGURE_DEPENDS _camel_unplaced "${PROJECT_SOURCE_DIR}/src/*.cpp")
    list(LENGTH _camel_unplaced _camel_unplaced_count)
    if(_camel_unplaced_count GREATER 0)
        add_library(camel_layout_unplaced_objects OBJECT ${_camel_unplaced})
        set_property(GLOBAL APPEND PROPERTY CAMEL_LAYOUT_BLOCK_TARGETS camel_layout_unplaced_objects)
        message(STATUS "camel layout: ${_camel_unplaced_count} unplaced source(s), which no block names: ${_camel_unplaced}")
    else()
        message(STATUS "camel layout: 0 unplaced source(s) (nothing directly under src/)")
    endif()

    get_property(_targets GLOBAL PROPERTY CAMEL_LAYOUT_BLOCK_TARGETS)
    set(_objects "")
    foreach(_t IN LISTS _targets)
        list(APPEND _objects "$<TARGET_OBJECTS:${_t}>")
    endforeach()
    set(CAMEL_LAYOUT_ALL_OBJECTS "${_objects}" PARENT_SCOPE)
    add_custom_target(camel_layout_blocks DEPENDS ${_targets})
endfunction()
function(camel_layout_block_standards)
    get_property(_targets GLOBAL PROPERTY CAMEL_LAYOUT_BLOCK_TARGETS)
    foreach(_t IN LISTS _targets)
        target_compile_features(${_t} PRIVATE cxx_std_23)
        set_target_properties(${_t} PROPERTIES
            CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF POSITION_INDEPENDENT_CODE ON)
    endforeach()
endfunction()

function(camel_layout_block_definitions)
    get_property(_targets GLOBAL PROPERTY CAMEL_LAYOUT_BLOCK_TARGETS)
    foreach(_t IN LISTS _targets)
        set(_block "")
        if(_t MATCHES "^camel_layout_(.+)_objects$")
            set(_block "${CMAKE_MATCH_1}")
        endif()
        if(CAMEL_COMPONENT_SHARED)
            target_compile_definitions(${_t} PRIVATE CAMEL_COMPONENT_SHARED=1)
            # Only the kernel owns the DLL entry points in shape (c); std and compiler see the
            # kernel's headers as imports, and each defines its own data macros for its own
            # objects.
            if(_block STREQUAL "kernel")
                target_compile_definitions(${_t} PRIVATE CAMEL_DLL_EXPORTS CAMEL_KERNEL_EXPORTS)
            elseif(_block STREQUAL "std")
                target_compile_definitions(${_t} PRIVATE CAMEL_STD_EXPORTS)
            elseif(_block STREQUAL "compiler")
                target_compile_definitions(${_t} PRIVATE CAMEL_COMPILER_EXPORTS)
            endif()
        else()
            # Shape (b): one library carries all three blocks, so every object defines all block
            # export macros and the kernel's DLL entry points.
            target_compile_definitions(${_t} PRIVATE CAMEL_COMPONENT_SHARED=0 CAMEL_DLL_EXPORTS
                CAMEL_KERNEL_EXPORTS CAMEL_STD_EXPORTS CAMEL_COMPILER_EXPORTS)
        endif()
    endforeach()
endfunction()

function(camel_layout_block_includes)
    # The include roots are compile-line data, not attribution: while the tree is transitional every
    # block compiles against the union, which is a superset of the roots its own sources need. A
    # block's own directories come first, though: a quoted `#include "registrations.gen.h"` is
    # resolved by the include path order, and the modules under `src/stdlib` each carry one of that
    # name. The order inside each half is the union's own, so the roots are the same list.
    get_property(_targets GLOBAL PROPERTY CAMEL_LAYOUT_BLOCK_TARGETS)
    foreach(_t IN LISTS _targets)
        string(REPLACE "camel_layout_" "" _block "${_t}")
        string(REPLACE "_objects" "" _block "${_block}")
        set(_own "")
        set(_rest "")
        foreach(_root IN LISTS CAMEL_LAYOUT_TRANSITIONAL_ROOTS)
            set(_mine FALSE)
            foreach(_dir IN LISTS CAMEL_LAYOUT_BLOCK_${_block}_DIRS)
                string(FIND "${_root}/" "${PROJECT_SOURCE_DIR}/${_dir}/" _at)
                if(_at EQUAL 0)
                    set(_mine TRUE)
                endif()
            endforeach()
            if(_mine)
                list(APPEND _own "${_root}")
            else()
                list(APPEND _rest "${_root}")
            endif()
        endforeach()
        set(_roots ${_own} ${_rest})
        list(REMOVE_DUPLICATES _roots)
        target_include_directories(${_t} PRIVATE ${_roots})
    endforeach()
endfunction()
function(camel_layout_block_options)
    # The flags the top-level build gave its one object library, given to each block, so a
    # block compiles with exactly the options the library it came from did.
    get_property(_targets GLOBAL PROPERTY CAMEL_LAYOUT_BLOCK_TARGETS)
    foreach(_t IN LISTS _targets)
        target_compile_options(${_t} PRIVATE ${ARGN})
    endforeach()
endfunction()

function(camel_layout_block_links)
    get_property(_targets GLOBAL PROPERTY CAMEL_LAYOUT_BLOCK_TARGETS)
    foreach(_t IN LISTS _targets)
        target_link_libraries(${_t} PRIVATE
            camel_options camel_warnings_libcamel fmt::fmt
            nlohmann_json::nlohmann_json Taskflow::Taskflow)
    endforeach()
endfunction()

function(camel_layout_block_taskflow)
    get_property(_targets GLOBAL PROPERTY CAMEL_LAYOUT_BLOCK_TARGETS)
    foreach(_t IN LISTS _targets)
        camel_taskflow_with_worker_stack(${_t})
    endforeach()
endfunction()

function(camel_layout_append_catchall)
    if(NOT CAMEL_LAYOUT_TRANSITIONAL)
        return()
    endif()
    get_property(_targets GLOBAL PROPERTY CAMEL_LAYOUT_LATE_CATCHALL_TARGETS)
    if(NOT _targets)
        return()
    endif()
    list(REMOVE_DUPLICATES _targets)
    foreach(_t IN LISTS _targets)
        if(NOT TARGET ${_t})
            continue()
        endif()
        target_include_directories(${_t} PRIVATE ${CAMEL_LAYOUT_CATCHALL_ROOTS})
    endforeach()
endfunction()
