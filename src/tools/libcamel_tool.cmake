# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

# A tool that links libcamel is compiled in two steps so that its imports can be read before
# libcamel links: the sources become an OBJECT library, and the executable is linked from
# those objects. Compiling a translation unit needs only the headers, so the object library has
# no dependency on libcamel and the export-list generation can use it.
#
#   camel_add_tool_objects(<name>_objects <sources...>)
#   add_executable(<name> $<TARGET_OBJECTS:<name>_objects>)
#
# Registration with camel_register_export_scan_target is what includes the objects in the scan.
function(camel_add_tool_objects target)
  add_library(${target} OBJECT ${ARGN})
  target_compile_features(${target} PRIVATE cxx_std_23)
  set_target_properties(${target} PROPERTIES
    CXX_STANDARD 23
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
    POSITION_INDEPENDENT_CODE ON
  )
  target_libcamel_tool_options(${target})
  target_link_libraries(${target} PRIVATE camel_options)
  # The profile configuration is the Release optimization with symbols (see the top-level
  # CMakeLists.txt): the same -O3, and no -fno-PIE -- a shared object cannot be linked from
  # non-PIC objects, and the python extension links this target's objects into a .so. The profile
  # compile check is -O0 with no debug information and no -g3 here: the check must compile every
  # target, tools included, with the same flags as the blocks.
  if(_camel_compile_check)
    set(_camel_tool_profile_flags $<$<CONFIG:RelWithDebInfo>:-O0>)
  else()
    set(_camel_tool_profile_flags
      $<$<CONFIG:RelWithDebInfo>:-O3>
      $<$<CONFIG:RelWithDebInfo>:-g3>)
  endif()
  target_compile_options(${target} PRIVATE
    $<$<CONFIG:Release>:-O3>
    ${_camel_tool_profile_flags}
    $<$<CONFIG:Debug>:-O0>
    $<$<CONFIG:Debug>:-g3>
  )
  camel_register_export_scan_target(${target})
endfunction()

# libcamel 工具的通用配置：RPATH、DELAYLOAD、编译选项等
# 用法：include 后调用 target_link_libcamel_runtime(TARGET) 和/或 target_libcamel_tool_defaults(TARGET)

# 运行时查找 libcamel：base、base/libs、base/../libs
# Windows: DELAYLOAD；Linux/macOS: RPATH
function(target_link_libcamel_runtime target)
  if(APPLE)
    set_target_properties(${target} PROPERTIES
      BUILD_RPATH "@loader_path;@loader_path/libs;@loader_path/../libs"
      INSTALL_RPATH "@loader_path;@loader_path/libs;@loader_path/../libs"
    )
  elseif(UNIX)
    set_target_properties(${target} PROPERTIES
      BUILD_RPATH "$ORIGIN;$ORIGIN/libs;$ORIGIN/../libs"
      INSTALL_RPATH "$ORIGIN;$ORIGIN/libs;$ORIGIN/../libs"
    )
  endif()
  if(WIN32 AND NOT CAMEL_COMPONENT_SHARED)
    target_link_libraries(${target} PRIVATE delayimp)
    target_link_options(${target} PRIVATE "-Xlinker" "/DELAYLOAD:libcamel.dll")
  endif()
  target_camel_stack_size(${target})
endfunction()

# The native stack of a Windows tool: 192 MiB, including room for SEH fault unwinding. The
# stack guard keeps fifteen sixteenths of it back for SEH, leaving 12 MiB usable for the 1000
# open calls, the 128 nested static expansions and the 448 expression layers the language
# allows. The interpreters nest on the native stack (docs/cli.md, "Limits"). The Windows default
# is 1 MiB, with which the deepest recursion the default limit allows does not fit (it ends in
# the "native stack is full" diagnostic, or in a stack overflow while the fault unwinds), and
# neither does the compilation of a function of a few thousand statements. On Windows the value
# of the executable is also the default of every thread the process creates, so the workers of
# the parallel scheduler get it too, as on Linux, where a thread's stack has the size of the
# process's stack limit.
set(CAMEL_STACK_SIZE_BYTES 201326592)

# A debug build runs the command on a thread sized for the run's recursion limit
# (src/tools/camel-cli/main.cpp); the linked reserve is the same in every configuration and
# remains the default of threads the process creates without a stated size.
#
# /STACK takes a reserve and, optionally, a commit size. Only the reserve is given, so the commit
# size stays the linker default (one page) and pages are committed as the stack is touched: this
# is address space, not committed memory. The value is also the default of every thread the
# process creates on Windows, and a std::prl worker takes the executable's reserve when it is
# larger than 8 MiB (kernel/include/camel/utils/big_stack_thread.h), so the workers get it too.
function(target_camel_stack_size target)
  if(WIN32)
    target_link_options(${target} PRIVATE "LINKER:/STACK:${CAMEL_STACK_SIZE_BYTES}")
  endif()
endfunction()

# Links the host libraries the shape provides (libcamel, or camel-kernel/camel-std/camel-boot in
# the component shape) and the start-up object. `COMPILER` adds camel-compiler in the component
# shape, for the hosts that call the compiler's API directly; a host without it loads the compiler
# lazily through camel::boot's provider.
function(target_link_libcamel target)
  set(_camel_compiler FALSE)
  if("COMPILER" IN_LIST ARGN)
    set(_camel_compiler TRUE)
  endif()
  target_link_libraries(${target} PRIVATE camel_options camel-host)
  if(_camel_compiler AND CAMEL_COMPONENT_SHARED)
    target_link_libraries(${target} PRIVATE camel-compiler)
  endif()
  target_link_libcamel_runtime(${target})
endfunction()

# 链接 libcamel 并附加 nlohmann_json（用于 camel-cli、lang-server 等需 JSON 输出的工具）
function(target_link_libcamel_with_json target)
  target_link_libcamel(${target} ${ARGN})
  target_link_libraries(${target} PRIVATE nlohmann_json::nlohmann_json)
endfunction()

# libcamel 工具的通用编译选项与 include
function(target_libcamel_tool_options target)
  target_compile_features(${target} PRIVATE cxx_std_23)
  # The warning set is not written here: cmake/Warnings.cmake holds it, and a tool has exactly the
  # list it carries (`camel_warnings_tool` -- the set the core library gets, plus the one extension
  # diagnostic only these sources raise). The CPython extension is built by camel_add_tool_objects
  # above and carries the same list.
  target_link_libraries(${target} PRIVATE camel_warnings_tool)
  set(_camel_tool_roots
    ${CMAKE_SOURCE_DIR}/include
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_SOURCE_DIR}/third_party
    ${CMAKE_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR})
  target_include_directories(${target} PRIVATE ${_camel_tool_roots})
  set_property(GLOBAL APPEND PROPERTY CAMEL_LAYOUT_LATE_CATCHALL_TARGETS ${target})
endfunction()
