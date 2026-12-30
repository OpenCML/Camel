cmake_minimum_required(VERSION 3.25)
project(camel)

# Two builds of one commit and one configuration are the same bytes only if the linker is told to
# leave the clock out. It writes the link time into the COFF header and mints a CodeView GUID per
# link, so two builds a minute apart differ in bytes that mean nothing about the build; and it writes
# the absolute path of the PDB into the binary, so two builds of one tree differ by where the tree was
# checked out. `/Brepro` makes the stamp a function of the input and the GUID follow it, and it is the
# one of the two flags both Windows linkers know. `/pathmap` makes the remap report the build
# directory as `/build` rather than as a machine's path, and only `link.exe` has it: `lld-link`, which
# is what a `clang++` driver on Windows links with, has no such option under any spelling and reads a
# `/pathmap:...` it does not know as an input file, so the whole link fails -- it is asked of the
# MSVC linker alone.
if(WIN32)
    add_link_options("LINKER:/Brepro")
    if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
        add_link_options("LINKER:/pathmap:${CMAKE_BINARY_DIR}=/build")
    endif()
endif()

# ========== Sanitizer (named once, for one build) ==========
# CAMEL_SANITIZE=thread|address instruments the whole build: ThreadSanitizer finds the data races a
# concurrent run takes (the plan case that could not be reproduced without it), AddressSanitizer
# finds the heap shapes the allocator work touches. The value is a *name*, not a flag: the two
# flags it stands for are written here once, and this block stands before the first target, because
# `add_compile_options` reaches only the targets created after it -- an instrumented build whose
# core compiled uninstrumented is the one reading that lies.
#
# Where the name comes from: the environment first, then the cache option `cmake/options.json`
# declares, then OFF. A build script passes `--sanitize <value>` through `CAMEL_SANITIZE` for that
# one configure and writes nothing into `.camel-opts.json`, so an instrumented build leaves the
# tree's settings alone -- and `scripts/common.js: buildOptions` records the same variable in the
# build stamp, which is what keeps a `-NoBuild` run from reusing an install built the other way.
#
# An unknown name is refused here. A mistyped value that configure quietly ignored would compile an
# ordinary binary under a name that says instrumented, and the next run would read it as one.
set(_camel_sanitize_name "OFF")
if(DEFINED CAMEL_SANITIZE AND NOT "${CAMEL_SANITIZE}" STREQUAL "")
    set(_camel_sanitize_name "${CAMEL_SANITIZE}")
endif()
if(DEFINED ENV{CAMEL_SANITIZE} AND NOT "$ENV{CAMEL_SANITIZE}" STREQUAL "")
    set(_camel_sanitize_name "$ENV{CAMEL_SANITIZE}")
endif()
string(TOLOWER "${_camel_sanitize_name}" _camel_sanitize_name)
if(_camel_sanitize_name STREQUAL "off")
    message(STATUS "CAMEL_SANITIZE=OFF (an ordinary build)")
elseif((_camel_sanitize_name STREQUAL "thread") OR (_camel_sanitize_name STREQUAL "address"))
    if(MSVC)
        message(FATAL_ERROR "CAMEL_SANITIZE=${_camel_sanitize_name} needs the clang/gcc sanitizer flags (-fsanitize=${_camel_sanitize_name}), which this configure's compiler (MSVC) does not take: configure with clang (CC/CXX) for an instrumented build.")
    endif()
    add_compile_options(-fsanitize=${_camel_sanitize_name} -fno-omit-frame-pointer)
    add_link_options(-fsanitize=${_camel_sanitize_name})
    message(STATUS "CAMEL_SANITIZE=${_camel_sanitize_name} (every target compiles and links instrumented)")
else()
    message(FATAL_ERROR "CAMEL_SANITIZE='${_camel_sanitize_name}' is not a sanitizer this build knows: name OFF (none), thread (ThreadSanitizer) or address (AddressSanitizer). An unknown value is refused rather than compiled as an ordinary build.")
endif()
# `-CompileCheck`: the promotion's compile is a question ("does this commit still compile and link
# with CAMEL_PROFILE_BUILD=1?"), not a measurement, and its tree is thrown away. It builds the
# Release configuration -- Release's own flags, no debug information -- with that one macro set to
# 1, for every target (see the CAMEL_PROFILE_BUILD definition below): each command line is the
# Release build's but for the definition, and a translation unit that does not read the macro
# preprocesses to exactly what its Release build did, so the same commit's Release objects answer
# the check from the shared cache. The build script (`scripts/profile.js`) collects no install for
# it and drops the Release outputs it compiled; a normal profile build is untouched. The switch is
# one environment variable the build script sets from --compile-check and
# `scripts/common.js: buildOptions` records, so a build that carries it cannot pass for a Release.
set(_camel_compile_check FALSE)
if(DEFINED ENV{CAMEL_COMPILE_CHECK_ONLY} AND NOT "$ENV{CAMEL_COMPILE_CHECK_ONLY}" STREQUAL "")
    string(TOLOWER "$ENV{CAMEL_COMPILE_CHECK_ONLY}" _camel_compile_check_env)
    if(_camel_compile_check_env MATCHES "^(1|true|yes|on)$")
        set(_camel_compile_check TRUE)
    endif()
endif()
if(_camel_compile_check)
    message(STATUS "CAMEL_COMPILE_CHECK_ONLY=ON (profile compile check: the Release configuration with CAMEL_PROFILE_BUILD=1; every target compiled and linked, no install collected)")
else()
    message(STATUS "CAMEL_COMPILE_CHECK_ONLY=OFF (profile: -O3 -g3)")
endif()

# Object libraries whose undefined symbols decide what libcamel exports. Every target that
# is compiled separately and links libcamel registers its OBJECT library here; the generation at
# the end of this file reads them all. The function is defined in the top-level directory, so the
# subdirectories added below can call it.
function(camel_register_export_scan_target target)
    set_property(GLOBAL APPEND PROPERTY CAMEL_EXPORT_SCAN_TARGETS "${target}")
    set_property(GLOBAL APPEND PROPERTY CAMEL_EXPORT_HOST_TARGETS "${target}")
endfunction()
# A module's objects are imported by kernel and std, and by compiler only when the module is one
# of the compiler-dependent ones. The host list above is for tools, tests and the host start-up
# object; a module is kept apart so the compiler's export table does not see modules that must not
# depend on it.
function(camel_register_module_export_target target)
    set_property(GLOBAL APPEND PROPERTY CAMEL_EXPORT_SCAN_TARGETS "${target}")
    set_property(GLOBAL APPEND PROPERTY CAMEL_EXPORT_MODULE_TARGETS "${target}")
endfunction()
function(camel_register_compiler_module_export_target target)
    set_property(GLOBAL APPEND PROPERTY CAMEL_EXPORT_SCAN_TARGETS "${target}")
    set_property(GLOBAL APPEND PROPERTY CAMEL_EXPORT_MODULE_TARGETS "${target}")
    set_property(GLOBAL APPEND PROPERTY CAMEL_EXPORT_COMPILER_MODULE_TARGETS "${target}")
endfunction()

# The core's product shape. OFF is the full-host shape: one `libcamel` carries the three blocks.
# ON is the component shape: `camel-kernel`, `camel-std` and `camel-compiler` are separate shared
# libraries, and a host links `camel-boot` for the start-up entry. The environment overrides the
# cache option the way `CAMEL_SANITIZE` does, so `-Env CAMEL_COMPONENT_SHARED=ON` names the shape
# for one build without writing it into `.camel-opts.json`; `buildOptions` records the variable in
# the build stamp.
option(CAMEL_COMPONENT_SHARED "Build the core as camel-kernel, camel-std and camel-compiler shared libraries" OFF)
if(DEFINED ENV{CAMEL_COMPONENT_SHARED} AND NOT "$ENV{CAMEL_COMPONENT_SHARED}" STREQUAL "")
    string(TOLOWER "$ENV{CAMEL_COMPONENT_SHARED}" _camel_component_shared_env)
    if(_camel_component_shared_env MATCHES "^(1|true|yes|on)$")
        set(CAMEL_COMPONENT_SHARED ON CACHE BOOL "component shared libraries, from CAMEL_COMPONENT_SHARED" FORCE)
    else()
        set(CAMEL_COMPONENT_SHARED OFF CACHE BOOL "full-host libcamel, from CAMEL_COMPONENT_SHARED" FORCE)
    endif()
endif()
if(CAMEL_COMPONENT_SHARED)
    message(STATUS "CAMEL_COMPONENT_SHARED=ON (camel-kernel, camel-std, camel-compiler)")
else()
    message(STATUS "CAMEL_COMPONENT_SHARED=OFF (one libcamel)")
endif()

# A build's name is a function of its sources and configuration, never of when it was configured:
# `scripts/common.js` hands a content key in, and the CLI compiles whatever arrives here into its
# `--version`. A clock stood in this place and made that string name a moment instead of a build --
# a configure of unchanged sources printed a new name, so two builds of one tree read as two builds.
# Directly configuring with `cmake` (not through the build script) gets this name, which says that it
# is not one; nothing here may read the clock.
if(NOT DEFINED BUILD_FOOTPRINT)
    set(BUILD_FOOTPRINT "unversioned")
endif()

# CLI config is compiled in camel-cli; this file only reserves BUILD_FOOTPRINT (passed in by camel-cli).
if(NOT DEFINED BUILD_FOOTPRINT_FOR_CLI)
    set(BUILD_FOOTPRINT_FOR_CLI "${BUILD_FOOTPRINT}")
endif()

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

# Cross-platform RPATH settings
if(APPLE)
    set(CMAKE_MACOSX_RPATH OFF)
    set(CMAKE_INSTALL_RPATH "@loader_path")
elseif(UNIX)
    set(CMAKE_INSTALL_RPATH "$ORIGIN")
endif()

if(WIN32)
    add_definitions(-DPLATFORM_WINDOWS)
elseif(UNIX)
    add_definitions(-DPLATFORM_LINUX)
endif()

# `src/` is the umbrella the blocks were moved under on 2026-11-22: `src/kernel`, `src/parse`,
# `src/compile`, `src/bindings`, `src/tools` and the standard library `src/stdlib`. None of them is
# collected here, and that is the point of the exclude below:
#
#   * `cmake/layout-blocks.cmake` globs every block's sources itself (`camel_layout_add_blocks`) and
#     its objects are what libcamel is linked from;
#   * a module directory under `src/stdlib/<module>/` is its own `.cmo` target (`CMakeLists.txt`,
#     `CAMEL_ALL_MODULES`), not a part of libcamel;
#   * `src/tools/` and `src/bindings/` are separate executables and the CPython extension, each of
#     which links libcamel.
#
# A recursive glob over `src/` therefore compiles the same translation units a second time and the
# link fails on duplicate symbols -- which is exactly what happened the day the move landed. So the
# glob keeps only what no block claims: `third_party/`, and a source sitting directly in `src/`
# (the `unplaced` block of `layout-blocks.cmake` applies the same rule, without recursing).
# A block added under `src/` later has to be added to this list as well as to the layout.
file(GLOB_RECURSE _ALL_SRC CONFIGURE_DEPENDS
    "${PROJECT_SOURCE_DIR}/src/*.cpp"
    "${PROJECT_SOURCE_DIR}/third_party/*.cpp"
)
list(FILTER _ALL_SRC EXCLUDE REGEX
    "^${PROJECT_SOURCE_DIR}/src/(kernel|parse|compile|bindings|tools|stdlib)/")
# A checkout older than the handwritten front end can still carry `src/parse/src/antlr/` on disk: that
# path was ignored for the ANTLR-generated sources until 2026-11-02, when the ignore rules went. This
# filter is not a dependency on it and nothing in this tree needs it -- the globs above take every
# block, and this keeps a stale output directory out of a build that finds one.
list(FILTER _ALL_SRC EXCLUDE REGEX "/src/parse/src/antlr/")
set(LIBCAMEL_SRC ${_ALL_SRC})

find_package(fmt REQUIRED)
find_package(nlohmann_json REQUIRED)

# glibc before 2.34 keeps libpthread, libdl and librt apart from libc; a newer one carries them
# inside it. Where they are apart, the link of a target that reaches pthread_join through
# libstdc++ fails with "/lib64/libpthread.so.0: error adding symbols: DSO missing from command
# line" and libcamel's own dlopen fails the same way through libdl -- exactly the two failures the
# manylinux_2_28 wheel build meets (AlmaLinux 8, glibc 2.28). Both libraries therefore go on every
# link line: Threads::Threads is the pthread library of the platform (nothing on Windows, and the
# stub for it where glibc has merged it) and CMAKE_DL_LIBS is dl or the empty string (macOS).
# Link-only: no compile flag, definition or source changes, so a platform that linked before
# links the same libraries it did.
if(UNIX AND NOT APPLE)
    find_package(Threads REQUIRED)
    link_libraries(Threads::Threads ${CMAKE_DL_LIBS})
endif()

add_definitions(-DNOMINMAX)

# Every floating-point expression is rounded as written: no contraction of a * b + c into one
# fused multiply-add. Clang contracts by default wherever the target has an FMA instruction,
# which is always on arm64 and only with -mfma (or -march levels that imply it) on x86-64, so
# the same source printed different numbers on macOS (docs/design-principles.cn.md 11.5: the
# output is the same bytes on every platform). Applies to libcamel, the modules and the tools.
# The tensor unary kernels opt back in (src/stdlib/tensor/CMakeLists.txt); the GEMM writes its
# fused multiply-adds explicitly.
add_compile_options(-ffp-contract=off)

# The Camel core. `CAMEL_COMPONENT_SHARED=OFF` (the default) is the full-host shape: one `libcamel`
# shared library carrying all three blocks. `CAMEL_COMPONENT_SHARED=ON` is the component shape:
# `camel-kernel`, `camel-std` and `camel-compiler` shared libraries, with `camel-host` as the
# interface a host links. Both shapes are read from cmake/components.json by cmake/components.cmake
# and built from the layout's objects; the static libraries of the three blocks are built in both.
# The target is created before the layout's objects exist and linked after they are.
#
# The sources are compiled into OBJECT libraries and the libraries are linked from those objects. That
# split is how the export list stops being a hand-maintained file without a dependency cycle:
# compiling a dependent target's sources needs only the headers, so its objects exist before the
# libraries link, and the undefined symbols in them can be read to decide what is exported (the
# generation is at the end of this file; cmake/generate_libcamel_exports.mjs does the read).
include(${PROJECT_SOURCE_DIR}/cmake/layout-blocks.cmake)
camel_layout_add_blocks()
if(NOT CAMEL_COMPONENT_SHARED)
    add_library(libcamel SHARED ${CAMEL_LAYOUT_ALL_OBJECTS})
endif()

# Diagnostic codes are assigned in src/kernel/diagnostics/registry.tsv, not written by hand: the
# headers and message tables under core/error/diagnostics/messages are generated from it, and
# this step refuses a duplicate number, a number outside its section's range, a duplicate name
# and a generated file that no longer matches the registry. It runs before libcamel_objects, so
# no translation unit is compiled against a stale code table.
find_program(CAMEL_DIAGNOSTICS_NODE NAMES node nodejs REQUIRED)
set(_camel_diagnostic_sources
    "${PROJECT_SOURCE_DIR}/src/kernel/diagnostics/registry.tsv"
    "${PROJECT_SOURCE_DIR}/scripts/diagnostics-catalog.mjs"
    "${PROJECT_SOURCE_DIR}/src/kernel/include/camel/core/error/diagnostics/base.h")
foreach(_section internal lexical syntax semantic runtime)
    list(APPEND _camel_diagnostic_sources
        "${PROJECT_SOURCE_DIR}/src/kernel/include/camel/core/error/diagnostics/messages/${_section}.h"
        "${PROJECT_SOURCE_DIR}/src/kernel/core/error/diagnostics/messages/${_section}.cpp")
endforeach()
add_custom_command(
    OUTPUT "${PROJECT_BINARY_DIR}/diagnostics-registry.stamp"
    COMMAND "${CAMEL_DIAGNOSTICS_NODE}" "${PROJECT_SOURCE_DIR}/scripts/diagnostics-catalog.mjs" --check
    COMMAND "${CMAKE_COMMAND}" -E touch "${PROJECT_BINARY_DIR}/diagnostics-registry.stamp"
    WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
    DEPENDS ${_camel_diagnostic_sources}
    COMMENT "Checking src/kernel/diagnostics/registry.tsv against the generated code tables"
    VERBATIM)
add_custom_target(camel_diagnostics_check DEPENDS "${PROJECT_BINARY_DIR}/diagnostics-registry.stamp")
add_dependencies(camel_layout_blocks camel_diagnostics_check)

# A pass kernel is a `CAMEL_PASS_KERNEL` macro in the file that implements the pass, and the
# registries the install entries walk are collected from those macros: the kernel's table, walked by
# `camel::runtime::install()`, and the standard module's, walked by the module's load entry
# (scripts/generate-pass-kernel-registry.mjs). Nothing registers while a library loads, so a table
# that no longer matches the macros is the only thing that can go missing -- and it is refused here,
# before any block compiles, rather than as a pass the pipeline cannot find.
find_program(CAMEL_PASS_KERNELS_NODE NAMES node nodejs REQUIRED)
add_custom_target(
    camel_pass_kernels_check
    COMMAND "${CAMEL_PASS_KERNELS_NODE}" "${PROJECT_SOURCE_DIR}/scripts/generate-pass-kernel-registry.mjs" --check
    WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
    COMMENT "Checking the generated pass kernel tables against the CAMEL_PASS_KERNEL macros"
    VERBATIM)
add_dependencies(camel_layout_blocks camel_pass_kernels_check)

# Every other registration kind is a macro in the translation unit that owns the thing, and each
# block's table (`registrations.gen.h` / `.cpp`, at the block's root) is written from those macros:
# the graph caller today, the remaining kinds as each is turned into one. Nothing registers while a
# library loads, so a table that no longer matches the macros is the only thing that can go missing
# -- and it is refused here, before any block compiles, rather than as a slot that stays empty.
find_program(CAMEL_REGISTRATIONS_NODE NAMES node nodejs REQUIRED)
add_custom_target(
    camel_registrations_check
    COMMAND "${CAMEL_REGISTRATIONS_NODE}" "${PROJECT_SOURCE_DIR}/scripts/gen-registrations.mjs" --check
    WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
    COMMENT "Checking the generated registration tables against the registration macros"
    VERBATIM)
add_dependencies(camel_layout_blocks camel_registrations_check)

# On Windows every library of the core has an explicit export list (the generation is at the end
# of this file). WINDOWS_EXPORT_ALL_SYMBOLS is off: a Debug build emits every inline and template
# function as a real symbol, so "export everything" exceeded the PE limit of 65,535 exported names
# (lld-link: "too many exported symbols (got 75682, max 65535)") and only the Release build ever
# linked. The list is the intersection of the symbols the dependent objects leave undefined and
# the symbols the library's own objects define; the manual entries are the ones no object file
# names. Shape (b) has one list on `libcamel`; shape (c) has one for each component library.
if(WIN32 AND NOT CAMEL_COMPONENT_SHARED)
    set_target_properties(libcamel PROPERTIES
        LINKER_LANGUAGE CXX
        PREFIX ""
        WINDOWS_EXPORT_ALL_SYMBOLS FALSE)
endif()

camel_layout_block_standards()

if (NOT ("${CMAKE_CXX_COMPILER_ID}" STREQUAL "Clang"))
    message(FATAL_ERROR "This project requires Clang as the C++ compiler. Current compiler is ${CMAKE_CXX_COMPILER_ID}.")
endif()

# Enable LTO support
include(CheckIPOSupported)
check_ipo_supported(RESULT result OUTPUT output)

if(result)
    set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)
    set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELWITHDEBINFO FALSE)
endif()

# Apply options through a shared interface library so libcamel and camel-cli use the same definitions.
add_library(camel_options INTERFACE)
set(CAMEL_OPTIONS_TARGET camel_options)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/Options.cmake)

# The one switch that decides whether a build carries the run-time diagnostics
# (src/kernel/include/camel/profile/build_mode.h): 1 for the profile configuration (`npm run
# profile`, RelWithDebInfo) and 0 for Release and Debug, given to every target that links
# `camel_options` -- libcamel, the blocks and the tools. A translation unit that sees no definition
# compiles as Release, so a file added later cannot become a diagnostic by omission. Both
# configurations compile every line of the guarded code: the switch is a `constexpr bool` read by
# `if constexpr`, never `#if`, so a merge that builds one configuration still sees the other's
# compile errors. The compile check (`-CompileCheck`) builds the Release configuration with the
# macro at 1: it is the one place Release carries the diagnostics, and every command line that
# differs from a Release build's is that definition.
if(_camel_compile_check)
    target_compile_definitions(camel_options INTERFACE
        $<$<CONFIG:Release>:CAMEL_PROFILE_BUILD=1>
        $<$<CONFIG:RelWithDebInfo>:CAMEL_PROFILE_BUILD=1>
        $<$<CONFIG:Debug>:CAMEL_PROFILE_BUILD=0>)
else()
    target_compile_definitions(camel_options INTERFACE
        $<$<CONFIG:Release>:CAMEL_PROFILE_BUILD=0>
        $<$<CONFIG:RelWithDebInfo>:CAMEL_PROFILE_BUILD=1>
        $<$<CONFIG:Debug>:CAMEL_PROFILE_BUILD=0>)
endif()

# The warning set is written once, in cmake/Warnings.cmake, and reaches a target by the interface
# target that carries that target's list: camel_warnings_libcamel here, camel_warnings_tool for the
# tools (src/tools/libcamel_tool.cmake), camel_warnings_module for the modules (cmake/camel_module.cmake).
# No file writes a warning flag of its own.
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/Warnings.cmake)

# The profile configuration is the Release optimization with symbols: it differs from Release by
# CAMEL_PROFILE_BUILD and -g alone, so a measurement it reports is a Release measurement. The
# compile check (`-CompileCheck`) builds the Release configuration itself with CAMEL_PROFILE_BUILD=1
# (above), so the flags below are the profile build's and nothing else's: a check's Release command
# lines are a Release build's, without a branch of their own here. Pie is left at its default in
# both: a shared library cannot be linked from non-PIC objects, and Release links a pie, so turning
# it off would also make the configurations differ by more than their intended switches.
set(_camel_profile_flags
    $<$<CONFIG:RelWithDebInfo>:-O3>
    $<$<CONFIG:RelWithDebInfo>:-g3>)
camel_layout_block_options(
    $<$<CONFIG:Release>:-O3>
    ${_camel_profile_flags}
    $<$<CONFIG:Debug>:-O0>
    $<$<CONFIG:Debug>:-g3>
    -fcolor-diagnostics
    -fansi-escape-codes # windows only
    ${CAMEL_TARGET_ARCH_FLAGS} # cmake/Options.cmake: CAMEL_TARGET_ARCH
    # -ffast-math # Do not enable this; build-mode optimization can make results inaccurate.
)

# A call from a library to a function of its own is bound when it is linked, not looked up in every
# library at the first call: the loader's symbol lookups were a tenth of what a run of the empty
# program executed. Only functions: the data a module reads through the core's symbols stays
# interposable. cmake/components.cmake sets the option on the libraries each shape links.
camel_layout_block_definitions()

camel_layout_block_includes()

# The object library compiles the same sources, so it needs the same usage requirements. Linking
# it to the interface and header-only packages gives its translation units the definitions
# (ENABLE_FASTVM_JIT and friends) and include paths the library had when it was one target.
camel_layout_block_links()

# The products of the table: static libraries for the three blocks in both shapes, `libcamel` in
# shape (b) or the three component shared libraries in shape (c), `camel-boot` and `camel-host` in
# shape (c), and the install entries. They are created here, after the layout's objects and before
# the modules and tools that link them.
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/components.cmake)
camel_component_products()
camel_component_finish()
camel_component_install()

# External modules: compile python / pyplot / io and similar sources into .cmo.
# Python embedding (python.cmo, pyplot.cmo, py_bridge*) requires Development headers and import libraries.
# Without a venv/SDK, src/stdlib/python/CMakeLists.txt returns early; calling add_subdirectory(pyplot) anyway will fail on find_package(REQUIRED).
# Set CAMEL_SKIP_PYTHON=1 or -DCAMEL_ENABLE_PYTHON=OFF to skip python + pyplot while building the rest normally (options live in cmake/Options.cmake and options.json).
set(_camel_skip_python_modules FALSE)
if(NOT CAMEL_ENABLE_PYTHON OR CAMEL_PACKAGE_MINIMAL)
    set(_camel_skip_python_modules TRUE)
    set(_camel_skip_python_why "")
    if(CAMEL_PACKAGE_MINIMAL)
        set(_camel_skip_python_why " CAMEL_PACKAGE_MINIMAL is on.")
    endif()
    message(STATUS "Skipping src/stdlib/python and src/stdlib/pyplot.${_camel_skip_python_why}")
endif()
if(NOT _camel_skip_python_modules)
    add_subdirectory(src/stdlib/python)
    if(CAMEL_PYTHON_DEV_AVAILABLE)
        add_subdirectory(src/stdlib/pyplot)
    else()
        message(STATUS "Skipping modules/pyplot: no Python development environment (same condition as python.cmo).")
    endif()
endif()

# ---------------------------------------------------------------------------------------------
# The module set: one list, one place.
#
# Every module is a separate `<name>.cmo` that a Camel program imports by name, so the set decides
# what an install can run and nothing else does -- except the one relation CMake cannot discover,
# a module that *links* another one's target. A module names that relation beside its own sources
# (LINK_MODULES in modules/<name>/CMakeLists.txt) and the check below reads the pairs back, so no
# list of links is kept here; a subset that drops a dependency fails at configure, by name, instead
# of at the link of a target several minutes later.
#
# CAMEL_MODULES (cmake/Options.cmake) selects a subset; empty means the full list below, or -- with
# CAMEL_PACKAGE_MINIMAL -- the full list minus the modules CAMEL_MINIMAL_DROPS names.
set(CAMEL_ALL_MODULES
    io process math time random this fs hash re str env json test_support
    sim tensor tiles jit nn transforms autodiff laws ckpt bytes graph state rewrite onnx debug
)
# The only place the minimal package's module set is written: what a minimal package leaves out is
# the GPU back end, the deployment exporter, and the checkpoint library built on tensor, plus the
# two Python directions (in/bindings above). Of the four modules this switch chooses between --
# tiles, onnx, nn, ckpt -- three go and `nn` stays, because the case study and the MLP/transformer
# training steps import it for `sgd` and `save_params`.
set(CAMEL_MINIMAL_DROPS tiles onnx ckpt)

if(CAMEL_PACKAGE_MINIMAL)
    set(_camel_modules ${CAMEL_ALL_MODULES})
    foreach(_dropped IN LISTS CAMEL_MINIMAL_DROPS)
        list(REMOVE_ITEM _camel_modules ${_dropped})
    endforeach()
    message(STATUS "CAMEL_PACKAGE_MINIMAL: building ${_camel_modules}")
else()
    set(_camel_modules ${CAMEL_ALL_MODULES})
endif()
if(NOT "${CAMEL_MODULES}" STREQUAL "")
    set(_camel_modules "")
    foreach(_requested IN LISTS CAMEL_MODULES)
        if(NOT _requested IN_LIST CAMEL_ALL_MODULES)
            message(FATAL_ERROR
                "CAMEL_MODULES names \"${_requested}\", which is not a module. The modules are: ${CAMEL_ALL_MODULES}")
        endif()
        list(APPEND _camel_modules ${_requested})
    endforeach()
    message(STATUS "CAMEL_MODULES: building ${_camel_modules}")
endif()

set(CAMEL_TILES_CUDA 0)
if(tiles IN_LIST _camel_modules)
    include(${PROJECT_SOURCE_DIR}/cmake/TilesCuda.cmake)
    camel_find_tiles_cuda()
else()
    message(STATUS "GPU backend: none (tiles module is disabled)")
endif()

foreach(_module IN LISTS _camel_modules)
    add_subdirectory(src/stdlib/${_module})
endforeach()

# The link relations the modules declared, checked against what the build has. Each entry is
# "<module>|<module it links>"; a dependent whose dependency is not in the build is a configure
# error naming both, which is earlier than the link that would otherwise fail.
#
# The dependency counts as present when it is in the selected set, or when its target exists: the
# Python module is added by the condition above the module loop rather than by the selection (its
# headers decide whether it is built at all), so a module that links it -- `pyplot` -- names a
# dependency the selection never lists. What makes the pair safe either way is the same thing: no
# `<name>_cmo` target means no module of that name in this build.
get_property(_camel_module_links GLOBAL PROPERTY CAMEL_MODULE_LINKS)
foreach(_entry IN LISTS _camel_module_links)
    string(REPLACE "|" ";" _linked_pair "${_entry}")
    list(GET _linked_pair 0 _dependent)
    list(GET _linked_pair 1 _needed)
    if(NOT _needed IN_LIST _camel_modules AND NOT TARGET ${_needed}_cmo)
        message(FATAL_ERROR
            "src/stdlib/${_dependent} links src/stdlib/${_needed} (LINK_MODULES in src/stdlib/${_dependent}/CMakeLists.txt), "
            "and this build has no ${_needed} module. Add ${_needed}, or drop ${_dependent} as well.")
    endif()
endforeach()
# The same relations as a reading a static-link check can take: one line `<module> <module it links>`
# per declared pair. The link graph is CMake's, so the reading follows this configure rather than
# parsing module sources again.
set(_camel_module_link_lines "")
foreach(_entry IN LISTS _camel_module_links)
    string(REPLACE "|" " " _linked_pair "${_entry}")
    string(APPEND _camel_module_link_lines "${_linked_pair}\n")
endforeach()
file(GENERATE
    OUTPUT "${CMAKE_BINARY_DIR}/camel-module-links-$<CONFIG>.txt"
    CONTENT "${_camel_module_link_lines}")

# The static Camel archives call fmt, whose Conan target is an interface target with the actual
# archive in the package folder. The install carries that archive beside the Camel archives so a
# generated program that links statically needs no build-host path, and a generated program that
# is standalone never links it.
if(NOT DEFINED fmt_PACKAGE_FOLDER_RELEASE)
    message(FATAL_ERROR "fmt's package folder is unknown; cannot name its static archive")
endif()
set(_camel_fmt_archive
    "$<IF:$<CONFIG:Debug>,${fmt_PACKAGE_FOLDER_DEBUG},$<IF:$<CONFIG:RelWithDebInfo>,${fmt_PACKAGE_FOLDER_RELWITHDEBINFO},${fmt_PACKAGE_FOLDER_RELEASE}>>/lib/${CMAKE_STATIC_LIBRARY_PREFIX}fmt${CMAKE_STATIC_LIBRARY_SUFFIX}")
file(GENERATE
    OUTPUT "${CMAKE_BINARY_DIR}/camel-link-support-$<CONFIG>.txt"
    CONTENT "${_camel_fmt_archive}\n")

# The Python binding: the CPython extension `camel._camel`, a host of libcamel that a
# Python project calls a Camel module through. Independent of src/stdlib/python (which embeds Python
# in Camel, the other direction), so it is added whether or not CAMEL_ENABLE_PYTHON is on; the
# directory itself returns early when Python's development files are absent.
if(CAMEL_ENABLE_PYTHON_BINDINGS AND NOT CAMEL_PACKAGE_MINIMAL)
    add_subdirectory(src/bindings/python)
else()
    message(STATUS "Skipping src/bindings/python (CAMEL_ENABLE_PYTHON_BINDINGS=OFF or CAMEL_PACKAGE_MINIMAL=ON).")
endif()

# The test channel: the test-only passes a plan names as `test::<name>`, built as a `.cmo` of their
# own and never part of libcamel (test/passes/test/module.cpp says what that buys and what makes it
# safe). It is not in CAMEL_ALL_MODULES -- the language has no `test` module, nothing exports
# through it, and that list is what the module loop turns into the set of importable names -- but it
# is a module target all the same: the same wrapper, the same manifest, the same install, so a
# `test::` name resolves exactly the way a `tiles::` one does.
#
# It is added here, and not beside the tools below, because two steps that run later read globals it
# appends to: the `.cmo` manifest (a `.cmo` the manifest does not list is not installed, and the
# install then removes it from stdlib/) and `camel_layout_append_catchall()`, which hands the
# transition include roots to every module target that exists when it runs.
#
# Every configuration builds it, `CAMEL_PACKAGE_MINIMAL` included: a plan run against a packaged
# tree needs the channel that tree's plans name, and a package without it fails with `Unrecognized
# pass 'test::...'` rather than with a sentence about a missing module.
add_subdirectory(test/passes/test)

# The test channel's second kind: a module a test imports that no install carries. Its declarations
# and its C++ kernels are one module, built by the same `add_camel_module` as a library's (its
# declaration module `test/passes/impl_body.cml` is read exactly as `src/stdlib/array.cml` is), and
# `TEST_ONLY` is the one difference: the target stays out of the `.cmo` manifest below and out of
# CAMEL_ALL_MODULES, and its `.cmo` and `.cml` land together in `build/test-modules`, the one
# directory test/tools/run-tests.mjs puts on `CAMEL_PACKAGES`.
#
# It is here for the judgement on the body of an `#impl` function
# (`RuntimeDiag::ImplBodyBeyondDeclaration`): the body a case reads it on writes `console`, which no
# released module may carry, and a case program cannot declare that body itself -- a body must be in
# the module that declares the operator it implements. The module whose body is within its declaration
# is a second one (`test/passes/impl_body_ok`): the judgement is on every body of the module it loads,
# so the control cannot share the module with the body it is the control of.
add_subdirectory(test/passes/impl_body)
add_subdirectory(test/passes/impl_body_ok)

# The module a protocol-registration case imports (`test/plans/feat/modules/dup_protocol.plan.toml`):
# it registers a protocol another module owns, which the executor manager refuses in every build.
# It is here for the same reasons as the test channel above -- not in CAMEL_ALL_MODULES, a module
# target all the same, so the `.cmo` is built, installed and importable by that one case.
add_subdirectory(src/stdlib/dup_probe)

# ---------------------------------------------------------------------------------------------
# The module manifest: one line per .cmo this configure builds, per configuration.
#
# The build tree keeps the output of a module after the module is renamed or removed, because
# CMake does not delete the artifact of a target that no longer exists. scripts/common.js used to
# copy every `.cmo` it found under build/{libs,modules}/<dir>/<config>/ into stdlib/, so a retired
# module's leftover was reinstalled on every build and `import <retired name>` kept working; the
# install then copied stdlib/ into out/latest/stdlib, which is on the module search path. The
# install step now copies exactly what this manifest lists (and removes any other .cmo it finds
# in stdlib/), so a .cmo cannot outlive the module that produced it.
#
# file(GENERATE) is evaluated at generate time: $<TARGET_FILE:...> is the real path of the file
# this configuration links, and $<CONFIG> in OUTPUT writes one manifest per configuration.
get_property(_camel_cmo_targets GLOBAL PROPERTY CAMEL_CMO_TARGETS)
set(_camel_cmo_manifest "")
foreach(_camel_cmo_target IN LISTS _camel_cmo_targets)
    string(APPEND _camel_cmo_manifest "$<TARGET_FILE:${_camel_cmo_target}>\n")
endforeach()
file(GENERATE
    OUTPUT "${CMAKE_BINARY_DIR}/camel-module-outputs-$<CONFIG>.txt"
    CONTENT "${_camel_cmo_manifest}")

# The static module libraries, the same set of modules the `.cmo` manifest names. TEST_ONLY
# modules are absent from both: they exist for test link readings only and no install carries
# them. The collector copies exactly these files into `libs/`.
get_property(_camel_module_static_targets GLOBAL PROPERTY CAMEL_MODULE_STATIC_TARGETS)
set(_camel_module_static_manifest "")
foreach(_camel_module_static_target IN LISTS _camel_module_static_targets)
    string(APPEND _camel_module_static_manifest "$<TARGET_FILE:${_camel_module_static_target}>\n")
endforeach()
file(GENERATE
    OUTPUT "${CMAKE_BINARY_DIR}/camel-module-static-outputs-$<CONFIG>.txt"
    CONTENT "${_camel_module_static_manifest}")
if(_camel_module_static_targets)
    install(TARGETS ${_camel_module_static_targets} ARCHIVE DESTINATION libs)
endif()

# CLI and tools: link the libcamel shell (camel-cli lives under tools).
add_subdirectory(src/tools)
add_subdirectory(test/tools/parsecheck)
add_subdirectory(test/tools/oprecord)
add_subdirectory(test/tools/facts)
add_subdirectory(test/tools/installcheck)
add_subdirectory(test/tools/staticcheck)
add_subdirectory(test/tools/unitcache)
add_subdirectory(test/tools/envtable)
add_subdirectory(test/tools/value-handles)
add_subdirectory(test/tools/value-allocation)
add_subdirectory(test/tools/mm-graded)
add_subdirectory(test/tools/child-cpu)
camel_layout_append_catchall()

# ---------------------------------------------------------------------------------------------
# The export lists, generated per configuration.
#
# The cycle this breaks: the modules and the tools link the core, but a core library needs the list
# of symbols they import. Their *objects* are what carry the imports, and compiling an object needs
# only headers, so every dependent target's sources are staged as an OBJECT library and compiled
# before the core links. This step intersects the undefined symbols of those objects with the
# defined symbols of the library's own objects.
#
# Shape (b) has one list on `libcamel`, and only Windows needs it (ELF exports every symbol by
# default). Shape (c) has one list per component on Windows and an ELF version script on Linux, so
# the three shared libraries do not export each other's surface: kernel imports what std, compiler,
# the modules and the hosts import; std imports what the modules and hosts import; compiler imports
# what the hosts and the compiler-dependent modules import. `camel-boot` is a host object for these
# lists. A target that links a core library without registering its objects fails at its own link
# with the symbol named; the helpers in cmake/camel_module.cmake and src/tools/libcamel_tool.cmake
# register every target they create.
function(camel_add_export_table library target core_targets import_targets manual_files format)
    if(format STREQUAL "def")
        set(_suffix "def")
    else()
        set(_suffix "map")
    endif()
    set(_out "${PROJECT_BINARY_DIR}/exports/${library}_exports_$<CONFIG>.${_suffix}")
    file(MAKE_DIRECTORY "${PROJECT_BINARY_DIR}/exports")
    set(_core_manifest "${PROJECT_BINARY_DIR}/exports/${library}_core_$<CONFIG>.txt")
    set(_import_manifest "${PROJECT_BINARY_DIR}/exports/${library}_imports_$<CONFIG>.txt")
    set(_core_objects "")
    set(_core_content "")
    foreach(_t IN LISTS core_targets)
        list(APPEND _core_objects "$<TARGET_OBJECTS:${_t}>")
        string(APPEND _core_content "$<TARGET_OBJECTS:${_t}>\n")
    endforeach()
    set(_import_objects "")
    set(_import_content "")
    foreach(_t IN LISTS import_targets)
        list(APPEND _import_objects "$<TARGET_OBJECTS:${_t}>")
        string(APPEND _import_content "$<TARGET_OBJECTS:${_t}>\n")
    endforeach()
    file(GENERATE OUTPUT "${_core_manifest}" CONTENT "${_core_content}")
    file(GENERATE OUTPUT "${_import_manifest}" CONTENT "${_import_content}")
    set(_manual_args "")
    foreach(_m IN LISTS manual_files)
        list(APPEND _manual_args --manual "${_m}")
    endforeach()

    add_custom_command(
        OUTPUT "${_out}"
        COMMAND "${CAMEL_EXPORTS_NODE}"
            "${PROJECT_SOURCE_DIR}/cmake/generate_libcamel_exports.mjs"
            --nm "${CAMEL_EXPORTS_NM}"
            --config "$<CONFIG>"
            --core "${_core_manifest}"
            --imports "${_import_manifest}"
            ${_manual_args}
            --out "${_out}"
            --format "${format}"
            --library "${library}"
        DEPENDS
            ${_core_objects}
            ${_import_objects}
            ${manual_files}
            "${PROJECT_SOURCE_DIR}/cmake/generate_libcamel_exports.mjs"
            "${_core_manifest}"
            "${_import_manifest}"
        COMMENT "Generating ${library} exports for $<CONFIG> from the dependent targets' objects"
        VERBATIM)
    add_custom_target(${library}_exports_scan DEPENDS "${_out}")
    add_dependencies(${library}_exports_scan camel_layout_blocks ${core_targets} ${import_targets})
    add_dependencies(${target} ${library}_exports_scan)
    set_property(TARGET ${target} APPEND PROPERTY LINK_DEPENDS "${_out}")
    if(format STREQUAL "def")
        set_target_properties(${target} PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS FALSE)
        target_link_options(${target} PRIVATE "LINKER:/DEF:${_out}")
    else()
        target_link_options(${target} PRIVATE "-Wl,--version-script=${_out}")
    endif()
endfunction()

if(WIN32 OR (UNIX AND NOT APPLE))
    find_program(CAMEL_EXPORTS_NM NAMES llvm-nm REQUIRED)
    find_program(CAMEL_EXPORTS_NODE NAMES node nodejs REQUIRED)

    get_property(_camel_host_targets GLOBAL PROPERTY CAMEL_EXPORT_HOST_TARGETS)
    get_property(_camel_module_targets GLOBAL PROPERTY CAMEL_EXPORT_MODULE_TARGETS)
    get_property(_camel_compiler_module_targets GLOBAL PROPERTY CAMEL_EXPORT_COMPILER_MODULE_TARGETS)

    if(CAMEL_COMPONENT_SHARED)
        foreach(_name IN LISTS CAMEL_COMPONENT_NAMES)
            if(NOT TARGET camel-${_name})
                continue()
            endif()
            set(_core_targets "${CAMEL_COMPONENT_OBJECT_TARGETS_${_name}}")
            if(NOT _core_targets)
                continue()
            endif()
            if(_name STREQUAL "kernel")
                set(_imports
                    "${CAMEL_COMPONENT_OBJECT_TARGETS_std}"
                    "${CAMEL_COMPONENT_OBJECT_TARGETS_compiler}"
                    ${_camel_module_targets} ${_camel_host_targets})
            elseif(_name STREQUAL "std")
                set(_imports ${_camel_module_targets} ${_camel_host_targets})
            elseif(_name STREQUAL "compiler")
                set(_imports ${_camel_host_targets} ${_camel_compiler_module_targets})
            else()
                message(FATAL_ERROR "no export import set for component '${_name}'")
            endif()
            set(_imports_clean "")
            foreach(_t IN LISTS _imports)
                if(TARGET ${_t})
                    list(APPEND _imports_clean "${_t}")
                endif()
            endforeach()
            list(REMOVE_DUPLICATES _imports_clean)
            if(WIN32)
                set(_manual "${PROJECT_SOURCE_DIR}/cmake/libcamel_exports_manual_${_name}.def")
                set(_format "def")
            else()
                set(_manual "${PROJECT_SOURCE_DIR}/cmake/libcamel_exports_manual_${_name}.linux.def")
                set(_format "version-script")
            endif()
            camel_add_export_table("camel-${_name}" "camel-${_name}" "${_core_targets}"
                "${_imports_clean}" "${_manual}" "${_format}")
        endforeach()
    elseif(WIN32)
        get_property(_core_targets GLOBAL PROPERTY CAMEL_LAYOUT_BLOCK_TARGETS)
        set(_imports ${_camel_host_targets} ${_camel_module_targets})
        set(_imports_clean "")
        foreach(_t IN LISTS _imports)
            if(TARGET ${_t})
                list(APPEND _imports_clean "${_t}")
            endif()
        endforeach()
        list(REMOVE_DUPLICATES _imports_clean)
        camel_add_export_table("libcamel" "libcamel" "${_core_targets}" "${_imports_clean}"
            "${PROJECT_SOURCE_DIR}/cmake/libcamel_exports_manual_kernel.def;${PROJECT_SOURCE_DIR}/cmake/libcamel_exports_manual_std.def;${PROJECT_SOURCE_DIR}/cmake/libcamel_exports_manual_compiler.def"
            "def")
    endif()
endif()
