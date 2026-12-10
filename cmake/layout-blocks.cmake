# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

# The blocks of the build and the directories each block owns. The top-level `CMakeLists.txt`
# includes this file and calls `camel_layout_add_blocks()`, which globs each block's sources and
# puts only the lower layers' include roots on its compile line. `CAMEL_LAYOUT_BLOCKS` below is the
# layer order: a block sees its own roots plus every block under it.
#
# Maintained by hand. A directory that moves, a block that splits, a new include root -- the edit
# is here, and it is reviewed as the layout itself. Nothing derives these roots: `src/` is the
# umbrella the blocks live under, so every root below is spelled `src/...`, and a tree that still
# has the pre-move directories is a tree this file does not describe.
#
# `kernel` is six blocks. Three of them -- `kernel_ops`, `kernel_facts` and `kernel_graph` -- own
# pure-header directories (`src/kernel/ops/`, `src/kernel/facts/`, `src/kernel/graph/`) whose
# headers the layers above include and that no other block may claim.
#
# A directory no block names is compiled into no block: the top-level glob keeps only
# `third_party/` and sources sitting directly in `src/`, which is the `unplaced` block's rule
# without the recursion. A block added under `src/` is added here and to that glob's exclude list.

option(CAMEL_LAYOUT_TRANSITIONAL
    "Give every block the union of the include roots: a half-moved tree compiles, and the cross-layer references stay in the violation sheet instead of being compiled out."
    ON)

set(CAMEL_LAYOUT_BLOCKS
    third_party
    kernel_utils
    kernel_core
    kernel_ops
    kernel_facts
    kernel_graph
    kernel_runtime
    kernel_builtin
    parse
    compile
    lib_std
    lib_module
    unplaced
    tools
)

# Strictly the lower layers: the own roots plus every block below it in the layer order.
set(CAMEL_LAYOUT_BLOCK_third_party_ROOTS
    ${PROJECT_SOURCE_DIR}/.
    ${PROJECT_SOURCE_DIR}/third_party
)
set(CAMEL_LAYOUT_BLOCK_kernel_utils_ROOTS
    ${PROJECT_SOURCE_DIR}/.
    ${PROJECT_SOURCE_DIR}/src/kernel
    ${PROJECT_SOURCE_DIR}/src/kernel/utils
)
set(CAMEL_LAYOUT_BLOCK_kernel_core_ROOTS
    ${PROJECT_SOURCE_DIR}/.
    ${PROJECT_SOURCE_DIR}/src/kernel
    ${PROJECT_SOURCE_DIR}/src/kernel/abi
    ${PROJECT_SOURCE_DIR}/src/kernel/core
    ${PROJECT_SOURCE_DIR}/src/kernel/diagnostics
    ${PROJECT_SOURCE_DIR}/src/kernel/execute
    ${PROJECT_SOURCE_DIR}/src/kernel/include
    ${PROJECT_SOURCE_DIR}/src/kernel/profile
)
set(CAMEL_LAYOUT_BLOCK_kernel_ops_ROOTS
    ${PROJECT_SOURCE_DIR}/.
    ${PROJECT_SOURCE_DIR}/src/kernel
    ${PROJECT_SOURCE_DIR}/src/kernel/ops
    ${PROJECT_SOURCE_DIR}/src/kernel/ops/include
)
set(CAMEL_LAYOUT_BLOCK_kernel_facts_ROOTS
    ${PROJECT_SOURCE_DIR}/.
    ${PROJECT_SOURCE_DIR}/src/kernel
    ${PROJECT_SOURCE_DIR}/src/kernel/facts
    ${PROJECT_SOURCE_DIR}/src/kernel/facts/include
)
set(CAMEL_LAYOUT_BLOCK_kernel_graph_ROOTS
    ${PROJECT_SOURCE_DIR}/.
    ${PROJECT_SOURCE_DIR}/src/kernel
    ${PROJECT_SOURCE_DIR}/src/kernel/graph
    ${PROJECT_SOURCE_DIR}/src/kernel/graph/include
)
set(CAMEL_LAYOUT_BLOCK_kernel_runtime_ROOTS
    ${PROJECT_SOURCE_DIR}/.
    ${PROJECT_SOURCE_DIR}/src/kernel
    ${PROJECT_SOURCE_DIR}/src/kernel/runtime
)
set(CAMEL_LAYOUT_BLOCK_kernel_builtin_ROOTS
    ${PROJECT_SOURCE_DIR}/.
    ${PROJECT_SOURCE_DIR}/src/kernel
    ${PROJECT_SOURCE_DIR}/src/kernel/builtin
)
set(CAMEL_LAYOUT_BLOCK_parse_ROOTS
    ${PROJECT_SOURCE_DIR}/.
    ${PROJECT_SOURCE_DIR}/src/parse/include
    ${PROJECT_SOURCE_DIR}/src/parse/src
)
set(CAMEL_LAYOUT_BLOCK_compile_ROOTS
    ${PROJECT_SOURCE_DIR}/.
    ${PROJECT_SOURCE_DIR}/src/compile/include
    ${PROJECT_SOURCE_DIR}/src/compile/semantic
    ${PROJECT_SOURCE_DIR}/src/compile/src
)
set(CAMEL_LAYOUT_BLOCK_lib_std_ROOTS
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
)
set(CAMEL_LAYOUT_BLOCK_lib_module_ROOTS
    ${PROJECT_SOURCE_DIR}/.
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
)
set(CAMEL_LAYOUT_BLOCK_unplaced_ROOTS
    ${PROJECT_SOURCE_DIR}/.
    ${PROJECT_SOURCE_DIR}/cmake
    ${PROJECT_SOURCE_DIR}/include
    ${PROJECT_SOURCE_DIR}/src
)
set(CAMEL_LAYOUT_BLOCK_tools_ROOTS
    ${PROJECT_SOURCE_DIR}/src/tools
    ${PROJECT_SOURCE_DIR}/src/tools/codegen/source
    ${PROJECT_SOURCE_DIR}/src/tools/debugger/src
)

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

set(CAMEL_LAYOUT_ALL_OBJECTS "")
set(CAMEL_LAYOUT_BLOCK_TARGETS "")

function(camel_layout_add_blocks)
    foreach(_block IN LISTS CAMEL_LAYOUT_BLOCKS)
        set(_sources "")
        if(_block STREQUAL "third_party")
            file(GLOB_RECURSE _sources CONFIGURE_DEPENDS
                "${PROJECT_SOURCE_DIR}/third_party/*.cpp"
            )
            list(FILTER _sources EXCLUDE REGEX "/parse/src/src/antlr/")
        endif()
        if(_block STREQUAL "kernel_utils")
            file(GLOB_RECURSE _sources CONFIGURE_DEPENDS
                "${PROJECT_SOURCE_DIR}/src/kernel/utils/*.cpp"
            )
            list(FILTER _sources EXCLUDE REGEX "/parse/src/src/antlr/")
        endif()
        if(_block STREQUAL "kernel_core")
            file(GLOB_RECURSE _sources CONFIGURE_DEPENDS
                "${PROJECT_SOURCE_DIR}/src/kernel/abi/*.cpp"
                "${PROJECT_SOURCE_DIR}/src/kernel/core/*.cpp"
                "${PROJECT_SOURCE_DIR}/src/kernel/diagnostics/*.cpp"
                "${PROJECT_SOURCE_DIR}/src/kernel/execute/*.cpp"
                "${PROJECT_SOURCE_DIR}/src/kernel/include/camel/common/*.cpp"
                "${PROJECT_SOURCE_DIR}/src/kernel/include/camel/core/*.cpp"
                "${PROJECT_SOURCE_DIR}/src/kernel/include/camel/execute/pass/*.cpp"
                "${PROJECT_SOURCE_DIR}/src/kernel/include/camel/profile/*.cpp"
                "${PROJECT_SOURCE_DIR}/src/kernel/include/camel/runtime/*.cpp"
                "${PROJECT_SOURCE_DIR}/src/kernel/include/camel/utils/*.cpp"
                "${PROJECT_SOURCE_DIR}/src/kernel/profile/*.cpp"
            )
            list(FILTER _sources EXCLUDE REGEX "/parse/src/src/antlr/")
        endif()
        if(_block STREQUAL "kernel_ops")
            file(GLOB_RECURSE _sources CONFIGURE_DEPENDS
                "${PROJECT_SOURCE_DIR}/src/kernel/ops/*.cpp"
            )
            list(FILTER _sources EXCLUDE REGEX "/parse/src/src/antlr/")
        endif()
        if(_block STREQUAL "kernel_facts")
            file(GLOB_RECURSE _sources CONFIGURE_DEPENDS
                "${PROJECT_SOURCE_DIR}/src/kernel/facts/*.cpp"
            )
            list(FILTER _sources EXCLUDE REGEX "/parse/src/src/antlr/")
        endif()
        if(_block STREQUAL "kernel_graph")
            file(GLOB_RECURSE _sources CONFIGURE_DEPENDS
                "${PROJECT_SOURCE_DIR}/src/kernel/graph/*.cpp"
            )
            list(FILTER _sources EXCLUDE REGEX "/parse/src/src/antlr/")
        endif()
        if(_block STREQUAL "kernel_runtime")
            file(GLOB_RECURSE _sources CONFIGURE_DEPENDS
                "${PROJECT_SOURCE_DIR}/src/kernel/runtime/*.cpp"
            )
            list(FILTER _sources EXCLUDE REGEX "/parse/src/src/antlr/")
        endif()
        if(_block STREQUAL "kernel_builtin")
            file(GLOB_RECURSE _sources CONFIGURE_DEPENDS
                "${PROJECT_SOURCE_DIR}/src/kernel/builtin/*.cpp"
            )
            list(FILTER _sources EXCLUDE REGEX "/parse/src/src/antlr/")
        endif()
        if(_block STREQUAL "parse")
            file(GLOB_RECURSE _sources CONFIGURE_DEPENDS
                "${PROJECT_SOURCE_DIR}/src/parse/include/camel/parse/*.cpp"
                "${PROJECT_SOURCE_DIR}/src/parse/src/*.cpp"
            )
            list(FILTER _sources EXCLUDE REGEX "/parse/src/src/antlr/")
        endif()
        if(_block STREQUAL "compile")
            file(GLOB_RECURSE _sources CONFIGURE_DEPENDS
                "${PROJECT_SOURCE_DIR}/src/compile/include/camel/compile/*.cpp"
                "${PROJECT_SOURCE_DIR}/src/compile/include/camel/service/*.cpp"
                "${PROJECT_SOURCE_DIR}/src/compile/semantic/*.cpp"
                "${PROJECT_SOURCE_DIR}/src/compile/src/*.cpp"
            )
            list(FILTER _sources EXCLUDE REGEX "/parse/src/src/antlr/")
        endif()
        if(_block STREQUAL "lib_std")
            file(GLOB_RECURSE _sources CONFIGURE_DEPENDS
                # The block's own directory: this is where its installation entry lives
                # (src/stdlib/std/install.cpp), and the globs below name subdirectories only.
                "${PROJECT_SOURCE_DIR}/src/stdlib/std/*.cpp"
                "${PROJECT_SOURCE_DIR}/src/stdlib/std/cml/*.cpp"
                "${PROJECT_SOURCE_DIR}/src/stdlib/std/cml/include/camel/passes/trans/cml/*.cpp"
                "${PROJECT_SOURCE_DIR}/src/stdlib/std/cpp/*.cpp"
                "${PROJECT_SOURCE_DIR}/src/stdlib/std/cpp/include/camel/standalone/*.cpp"
                "${PROJECT_SOURCE_DIR}/src/stdlib/std/cxx/opt/*.cpp"
                "${PROJECT_SOURCE_DIR}/src/stdlib/std/cxx/opt/include/camel/passes/opt/*.cpp"
                "${PROJECT_SOURCE_DIR}/src/stdlib/std/exec/*.cpp"
                "${PROJECT_SOURCE_DIR}/src/stdlib/std/fvm/*.cpp"
                "${PROJECT_SOURCE_DIR}/src/stdlib/std/gc/*.cpp"
                "${PROJECT_SOURCE_DIR}/src/stdlib/std/gir/*.cpp"
                "${PROJECT_SOURCE_DIR}/src/stdlib/std/gir/dot/*.cpp"
                "${PROJECT_SOURCE_DIR}/src/stdlib/std/gir/dot/include/camel/passes/trans/dot/*.cpp"
                "${PROJECT_SOURCE_DIR}/src/stdlib/std/gir/json/*.cpp"
                "${PROJECT_SOURCE_DIR}/src/stdlib/std/gir/json/include/camel/passes/trans/json/*.cpp"
                "${PROJECT_SOURCE_DIR}/src/stdlib/std/macro/*.cpp"
                "${PROJECT_SOURCE_DIR}/src/stdlib/std/macro/include/camel/passes/macro/*.cpp"
                "${PROJECT_SOURCE_DIR}/src/stdlib/std/nop/*.cpp"
                "${PROJECT_SOURCE_DIR}/src/stdlib/std/nvm/*.cpp"
                "${PROJECT_SOURCE_DIR}/src/stdlib/std/prl/*.cpp"
                "${PROJECT_SOURCE_DIR}/src/stdlib/std/profile/*.cpp"
                "${PROJECT_SOURCE_DIR}/src/stdlib/std/rulesets/*.cpp"
                "${PROJECT_SOURCE_DIR}/src/stdlib/std/selftest/*.cpp"
                "${PROJECT_SOURCE_DIR}/src/stdlib/std/stats/*.cpp"
                "${PROJECT_SOURCE_DIR}/src/stdlib/std/tns/*.cpp"
            )
            list(FILTER _sources EXCLUDE REGEX "/parse/src/src/antlr/")
        endif()
        if(_block STREQUAL "lib_module")
            # `test/passes/test` is not globbed here: its test-only passes were
            # compiled into libcamel, so the library carried the whole `test::` channel and every
            # symbol one of those passes needed became an export of libcamel. They are `test.cmo`
            # now (test/passes/test/CMakeLists.txt, entered from the top-level CMakeLists.txt), and
            # this block globs none of them. A regeneration of this file would leave the directory
            # out by itself, because this block's rule skips a directory that has a
            # `CMakeLists.txt` -- a module is built by its own `.cmo` target, never by `libcamel`.
            # `rulesets/` stays: it holds no C++ today, and the glob is what says so.
            file(GLOB_RECURSE _sources CONFIGURE_DEPENDS
                "${PROJECT_SOURCE_DIR}/src/stdlib/rulesets/*.cpp"
            )
            list(FILTER _sources EXCLUDE REGEX "/parse/src/src/antlr/")
        endif()
        if(_block STREQUAL "unplaced")
            # Not recursive: `src/` is the umbrella
            # the blocks were moved under, so `GLOB_RECURSE` over it collected every block's sources
            # into a second object library and the link of libcamel failed on duplicate symbols. A
            # source is unplaced when it sits directly in `src/`; anything under `src/<block>/` is
            # that block's, above, and the standard library's is a module target of its own.
            file(GLOB _sources CONFIGURE_DEPENDS
                "${PROJECT_SOURCE_DIR}/src/*.cpp"
            )
            list(FILTER _sources EXCLUDE REGEX "/parse/src/src/antlr/")
        endif()
        if(_block STREQUAL "tools")
            # The profiler is not here: the built-in operators and `fvm` call it at run time, so its
            # four directories moved to `src/kernel/profile/` and the `kernel_core` glob walks them
            # (`docs/design/...`/`libcamel-split-design` 5.1 item 4). What is left of
            # `src/tools/profiler` is `main.cpp`, the source of the `camel-pr` executable, which no
            # block owns.
            #
            # The AST code generator is not here either: it is the reading side of `camel --gen`,
            # so `camel-cli` compiles it in its own source list and the library every other tool
            # links no longer carries a tool's implementation. The glob stays so a directory that
            # comes back under `src/tools/codegen/source/` is named here and then ruled out in the
            # open, rather than silently joining the library again.
            file(GLOB_RECURSE _sources CONFIGURE_DEPENDS
                "${PROJECT_SOURCE_DIR}/src/tools/codegen/source/*.cpp"
            )
            list(FILTER _sources EXCLUDE REGEX "/tools/codegen/source/")
            list(FILTER _sources EXCLUDE REGEX "/parse/src/src/antlr/")
        endif()
        if(NOT _sources)
            continue()
        endif()
        add_library(camel_layout_${_block}_objects OBJECT ${_sources})
        set_property(GLOBAL APPEND PROPERTY CAMEL_LAYOUT_BLOCK_TARGETS camel_layout_${_block}_objects)
    endforeach()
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
        target_compile_definitions(${_t} PRIVATE CAMEL_DLL_EXPORTS)
    endforeach()
endfunction()

function(camel_layout_block_includes)
    get_property(_targets GLOBAL PROPERTY CAMEL_LAYOUT_BLOCK_TARGETS)
    foreach(_t IN LISTS _targets)
        string(REPLACE "camel_layout_" "" _block "${_t}")
        string(REPLACE "_objects" "" _block "${_block}")
        set(_roots ${CAMEL_LAYOUT_BLOCK_${_block}_ROOTS})
        if(CAMEL_LAYOUT_TRANSITIONAL)
            list(APPEND _roots ${CAMEL_LAYOUT_CATCHALL_ROOTS})
        endif()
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
