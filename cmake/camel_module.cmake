# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

# Camel 模块 (.cmo) 的通用 CMake 封装
# 用法：include 后调用 add_camel_module(...)
#
# add_camel_module(
#   NAME <output_name>           # 输出名，如 io -> io.cmo
#   [SOURCES src1 src2 ...]      # 默认 executor.cpp module.cpp operators.cpp
#   [EXTRA_LIBS lib1 lib2]       # 额外链接库（在 libcamel fmt 之外）
#   [LINK_MODULES mod1 mod2]     # 本模块链接的兄弟模块（模块名，如 tensor），顶层据此校验所选集合
#   [EXTRA_INCLUDES dir1 dir2]   # 额外 include 目录
#   [EXTRA_DEFINITIONS def1]     # 额外编译定义
#   [USE_PYTHON]                 # 启用 Python/pybind11 依赖
#   [TEST_ONLY]                  # 测试侧模块：不进 `.cmo` 清单、不装进安装面，产物落 build/test-modules
#   [COMPILER]                   # 模块直接包含 compiler 的头/符号：形状 (c) 时链 camel-compiler
# )

function(add_camel_module)
  cmake_parse_arguments(ARG "USE_PYTHON;TEST_ONLY;COMPILER" "NAME" "SOURCES;EXTRA_LIBS;LINK_MODULES;EXTRA_INCLUDES;EXTRA_DEFINITIONS" ${ARGN})
  if(NOT ARG_NAME)
    message(FATAL_ERROR "add_camel_module requires NAME")
  endif()

  set(_name ${ARG_NAME})
  set(_target ${_name}_cmo)
  set(_static_target "camel-module-${_name}-static")
  set(_camel_module_abi_source "${CMAKE_SOURCE_DIR}/src/kernel/abi/camel_module_abi.cpp")

  # A module that links a sibling module names it here, beside its own sources: this pair is the
  # relation the top-level CMakeLists.txt checks against the selected set, so a subset that drops a
  # dependency fails at configure with both names instead of at the link of a target several
  # minutes later.
  set(_linked_targets "")
  set(_linked_static_targets "")
  foreach(_linked IN LISTS ARG_LINK_MODULES)
    set_property(GLOBAL APPEND PROPERTY CAMEL_MODULE_LINKS "${_name}|${_linked}")
    list(APPEND _linked_targets ${_linked}_cmo)
    list(APPEND _linked_static_targets "camel-module-${_linked}-static")
  endforeach()

  # The .cmo files this configure builds, for the manifest written at the end of the top-level
  # CMakeLists.txt. scripts/common.js installs exactly these files: a .cmo that a module left in
  # the build tree before it was renamed or removed must not be copied into stdlib/ or the
  # install.
  #
  # A TEST_ONLY module is not one of them: it is built for the tests that import it, an install has
  # no use for it, and the manifest is the whole of what an install carries (so this one entry also
  # keeps it out of `stdlib/`, which is on every module search path). Its output goes to one
  # directory of its own instead, below.
  if(ARG_TEST_ONLY)
    set(_test_module_dir "${CMAKE_BINARY_DIR}/test-modules")
  else()
    set_property(GLOBAL APPEND PROPERTY CAMEL_CMO_TARGETS ${_target})
    set_property(GLOBAL APPEND PROPERTY CAMEL_MODULE_STATIC_TARGETS ${_static_target})
  endif()

  if(ARG_SOURCES)
    set(_sources ${ARG_SOURCES})
  else()
    set(_sources executor.cpp module.cpp operators.cpp)
  endif()
  # The sources are compiled as an OBJECT library and the .cmo is linked from those objects.
  # Compiling a module needs only the headers, so this target's objects exist before libcamel
  # links; their undefined symbols are what decides libcamel's export list. Linking the
  # .cmo against libcamel would be the cycle otherwise.
  # The entry symbol is the module's own name: `camel_module_create_<name>`. The source writes it in
  # full and this function checks that what the source says is what the name says, so a module whose
  # entry drifted from its NAME fails at configure with both names instead of at the first load of
  # its .cmo. The file to read is the one in SOURCES, since a module may keep its sources under src/.
  set(_camel_module_entry_files "")
  foreach(_src IN LISTS _sources)
    if(_src MATCHES "module\\.cpp$")
      if(IS_ABSOLUTE "${_src}")
        list(APPEND _camel_module_entry_files "${_src}")
      else()
        list(APPEND _camel_module_entry_files "${CMAKE_CURRENT_SOURCE_DIR}/${_src}")
      endif()
    endif()
  endforeach()
  set(_camel_module_entry_found FALSE)
  foreach(_entry_file IN LISTS _camel_module_entry_files)
    file(STRINGS "${_entry_file}" _camel_module_entry REGEX "camel_module_create_${_name}\\(")
    if(_camel_module_entry)
      set(_camel_module_entry_found TRUE)
    endif()
  endforeach()
  if(_camel_module_entry_files AND NOT _camel_module_entry_found)
    message(FATAL_ERROR
      "add_camel_module(${_name}): its module.cpp must export camel_module_create_${_name}(...)")
  endif()

  set(_objects ${_target}_objects)
  set(_abi_objects ${_target}_abi_objects)
  add_library(${_objects} OBJECT ${_sources})
  # The ABI version symbol is what the dynamic loader reads out of a .cmo. A module linked
  # statically into a host that already carries the kernel must not define it a second time, so
  # this one object belongs to the .cmo only and stays out of the module's static library.
  add_library(${_abi_objects} OBJECT ${_camel_module_abi_source})
  add_library(${_target} SHARED $<TARGET_OBJECTS:${_objects}> $<TARGET_OBJECTS:${_abi_objects}>)
  add_library(${_static_target} STATIC $<TARGET_OBJECTS:${_objects}>)
  if(ARG_COMPILER)
    camel_register_compiler_module_export_target(${_objects})
  else()
    camel_register_module_export_target(${_objects})
  endif()
  set_target_properties(${_target} PROPERTIES LINKER_LANGUAGE CXX)
  set_target_properties(${_static_target} PROPERTIES LINKER_LANGUAGE CXX)

  set(_camel_module_roots
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_SOURCE_DIR}/include
    ${CMAKE_SOURCE_DIR}/third_party
    ${CMAKE_SOURCE_DIR}
    ${ARG_EXTRA_INCLUDES})
  # The objects need the include paths and definitions of the extra libraries, but not the
  # libraries themselves (and linking another module here would recreate the cycle: that module
  # links libcamel, which waits for these objects). Header-only packages and the system libraries
  # are safe; a sibling module's .cmo is named by LINK_MODULES and only reaches the link line of
  # the shared target below.
  set(_object_libs camel_options fmt::fmt ${ARG_EXTRA_LIBS})
  foreach(_object_target IN ITEMS ${_objects} ${_abi_objects})
    target_compile_features(${_object_target} PRIVATE cxx_std_23)
    set_target_properties(${_object_target} PROPERTIES POSITION_INDEPENDENT_CODE ON)
    target_include_directories(${_object_target} PRIVATE ${_camel_module_roots})
    set_property(GLOBAL APPEND PROPERTY CAMEL_LAYOUT_LATE_CATCHALL_TARGETS ${_object_target})
    target_link_libraries(${_object_target} PRIVATE ${_object_libs})
  endforeach()

  set_target_properties(${_target} PROPERTIES
    OUTPUT_NAME ${_name}
    SUFFIX ".cmo"
    PREFIX ""
  )
  if(WIN32)
    set_target_properties(${_static_target} PROPERTIES OUTPUT_NAME "camel-module-${_name}-static")
  else()
    set_target_properties(${_static_target} PROPERTIES OUTPUT_NAME "camel-module-${_name}")
  endif()

  # A module's declarations are read from the `.cml` beside its `.cmo` (context.cpp, "a .cml beside
  # the .cmo is the declaration module of that module"), and a library keeps the pair apart in the
  # source tree -- `src/stdlib/<name>/` and `src/stdlib/<name>.cml` -- until the install brings them
  # together in `stdlib/`. Nothing installs a TEST_ONLY module, so the build brings the pair together:
  # both files land in one directory, and a module root naming that directory is what a run needs to
  # import the module.
  if(ARG_TEST_ONLY)
    set(_test_module_declaration "${CMAKE_CURRENT_SOURCE_DIR}/../${_name}.cml")
    if(NOT EXISTS "${_test_module_declaration}")
      message(FATAL_ERROR
        "add_camel_module(${_name}): a TEST_ONLY module's declarations must be ${_name}.cml beside "
        "its directory (${_test_module_declaration}): a module whose declarations are missing "
        "compiles and then answers no name when a program imports it.")
    endif()
    # The directory is one, not one per configuration: a multi-configuration generator appends a
    # per-configuration subdirectory to an output directory unless the value names a generator
    # expression, and the declarations are read from the directory the `.cmo` is in (`$<0:>` is the
    # empty one). One name is what a run's module root can be: the run builds the module for the
    # configuration it measures, and the import reads the file that build wrote.
    set_target_properties(${_target} PROPERTIES
      LIBRARY_OUTPUT_DIRECTORY "${_test_module_dir}/$<0:>"
      RUNTIME_OUTPUT_DIRECTORY "${_test_module_dir}/$<0:>"
    )
    add_custom_command(TARGET ${_target} POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${_test_module_declaration}" "${_test_module_dir}/${_name}.cml"
      VERBATIM
    )
  endif()

  # A module that links another module (LINK_MODULES) must resolve it to the copy next to itself,
  # the file the module loader opens. With only build-tree runpaths, importing such a module first
  # loads a second tensor.cmo from the build tree, with its own operator registry and type codes.
  # $ORIGIN comes first; the build-tree entries follow for libcamel.
  if(UNIX AND NOT APPLE)
    set_target_properties(${_target} PROPERTIES
      BUILD_RPATH "\$ORIGIN;\$ORIGIN/../libs"
      INSTALL_RPATH "\$ORIGIN;\$ORIGIN/../libs")
  endif()
  # The same on macOS, where a library is found by the install name recorded in what links it
  # (the absolute path in the build tree by default): a module is named relative to the module
  # that needs it, so nn.cmo opens the tensor.cmo next to itself. Not verified on macOS.
  if(APPLE)
    set_target_properties(${_target} PROPERTIES
      INSTALL_NAME_DIR "@loader_path"
      BUILD_WITH_INSTALL_NAME_DIR ON)
  endif()

  if(WIN32)
    set_target_properties(${_target} PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS TRUE)
  endif()

  if(CAMEL_COMPONENT_SHARED)
    set(_libs camel-kernel camel-std fmt::fmt ${_linked_targets} ${ARG_EXTRA_LIBS})
    if(ARG_COMPILER)
      list(APPEND _libs camel-compiler)
    endif()
  else()
    set(_libs libcamel fmt::fmt ${_linked_targets} ${ARG_EXTRA_LIBS})
  endif()
  if(ARG_USE_PYTHON)
    set(_python_sdks_root "${CMAKE_SOURCE_DIR}/src/stdlib/python/sdks")
    # PyPI rollup only (env set by scripts/build.js when rollupMm passed). Normal build: env unset → full SDK scan.
    set(_rollup_mm "")
    set(_rollup_sdk "")
    if(DEFINED ENV{CAMEL_PYPI_SINGLE_SDK_MM} AND NOT "$ENV{CAMEL_PYPI_SINGLE_SDK_MM}" STREQUAL "")
      set(_rollup_mm "$ENV{CAMEL_PYPI_SINGLE_SDK_MM}")
      set(_rollup_sdk "${_python_sdks_root}/python${_rollup_mm}")
    endif()
    set(_python_dll_repo "${CMAKE_SOURCE_DIR}/src/stdlib/python/dlls")
    if(EXISTS "${_python_dll_repo}")
      file(GLOB _python_repo_dlls "${_python_dll_repo}/python*.dll")
      list(LENGTH _python_repo_dlls _python_repo_dll_count)
      message(STATUS "Python DLL repository: ${_python_dll_repo} (${_python_repo_dll_count} dlls)")
    else()
      message(STATUS "Python DLL repository not found: ${_python_dll_repo} (optional, gitignored)")
    endif()

    if(NOT pybind11_FOUND)
      # Never use Windows registry for Python discovery (isolated sdks / venv builds).
      set(Python_FIND_REGISTRY NEVER)
      set(Python3_FIND_REGISTRY NEVER)
      # Prefer an active venv when CMake picks an interpreter by itself; explicit -DPython*_EXECUTABLE still wins.
      set(Python_FIND_VIRTUALENV FIRST)
      set(Python3_FIND_VIRTUALENV FIRST)

      set(_rollup_sdk_ok FALSE)
      if(NOT _rollup_sdk STREQUAL "" AND EXISTS "${_rollup_sdk}/include/Python.h" AND EXISTS "${_rollup_sdk}/libs")
        set(Python_ROOT_DIR "${_rollup_sdk}")
        if(WIN32 AND EXISTS "${_rollup_sdk}/python.exe")
          set(Python_EXECUTABLE "${_rollup_sdk}/python.exe")
        elseif(EXISTS "${_rollup_sdk}/bin/python3")
          set(Python_EXECUTABLE "${_rollup_sdk}/bin/python3")
        elseif(EXISTS "${_rollup_sdk}/bin/python")
          set(Python_EXECUTABLE "${_rollup_sdk}/bin/python")
        endif()
        message(STATUS "Python from CAMEL_PYPI_SINGLE_SDK_MM (PyPI wheel): ${_rollup_sdk}")
        set(_rollup_sdk_ok TRUE)
      endif()

      if(NOT _rollup_sdk_ok)
        # pypi-rollup + venv: build.js sets CAMEL_PYPI_SDK_ROOT to sys.base_prefix (not under src/stdlib/sdks).
        set(_camel_pypi_interpreter_tree FALSE)
        if(DEFINED ENV{CAMEL_PYPI_SDK_ROOT} AND NOT "$ENV{CAMEL_PYPI_SDK_ROOT}" STREQUAL "")
          set(Python_ROOT_DIR "$ENV{CAMEL_PYPI_SDK_ROOT}")
          if(DEFINED ENV{CAMEL_PYPI_PYTHON_EXECUTABLE} AND NOT "$ENV{CAMEL_PYPI_PYTHON_EXECUTABLE}" STREQUAL "")
            set(Python_EXECUTABLE "$ENV{CAMEL_PYPI_PYTHON_EXECUTABLE}")
            set(Python3_EXECUTABLE "$ENV{CAMEL_PYPI_PYTHON_EXECUTABLE}" CACHE FILEPATH "" FORCE)
          endif()
          message(STATUS "Python PyPI rollup: interpreter tree (CAMEL_PYPI_SDK_ROOT): ${Python_ROOT_DIR}")
          set(_camel_pypi_interpreter_tree TRUE)
        endif()
        if(NOT _camel_pypi_interpreter_tree)
        set(_active_python_exe "")
        if(DEFINED ENV{VIRTUAL_ENV})
          if(WIN32 AND EXISTS "$ENV{VIRTUAL_ENV}/Scripts/python.exe")
            set(_active_python_exe "$ENV{VIRTUAL_ENV}/Scripts/python.exe")
          elseif(EXISTS "$ENV{VIRTUAL_ENV}/bin/python3")
            set(_active_python_exe "$ENV{VIRTUAL_ENV}/bin/python3")
          elseif(EXISTS "$ENV{VIRTUAL_ENV}/bin/python")
            set(_active_python_exe "$ENV{VIRTUAL_ENV}/bin/python")
          endif()
        endif()
        if(_active_python_exe STREQUAL "" AND DEFINED ENV{CONDA_PREFIX})
          if(WIN32 AND EXISTS "$ENV{CONDA_PREFIX}/python.exe")
            set(_active_python_exe "$ENV{CONDA_PREFIX}/python.exe")
          elseif(EXISTS "$ENV{CONDA_PREFIX}/bin/python3")
            set(_active_python_exe "$ENV{CONDA_PREFIX}/bin/python3")
          elseif(EXISTS "$ENV{CONDA_PREFIX}/bin/python")
            set(_active_python_exe "$ENV{CONDA_PREFIX}/bin/python")
          endif()
        endif()
        if(_active_python_exe STREQUAL "")
          find_program(_active_python_exe NAMES python3 python NO_CACHE)
        endif()

        set(_active_mm "")
        if(NOT _active_python_exe STREQUAL "")
          execute_process(
            COMMAND "${_active_python_exe}" -c "import sys;print(f'{sys.version_info.major}{sys.version_info.minor:02d}')"
            OUTPUT_VARIABLE _active_mm
            OUTPUT_STRIP_TRAILING_WHITESPACE
            ERROR_QUIET)
        endif()

        set(_sdk_hit "")
        if(EXISTS "${_python_sdks_root}")
          if(NOT _active_mm STREQUAL "")
            if(EXISTS "${_python_sdks_root}/python${_active_mm}/include/Python.h" AND EXISTS "${_python_sdks_root}/python${_active_mm}/libs")
              set(_sdk_hit "${_python_sdks_root}/python${_active_mm}")
            endif()
          endif()
          if(_sdk_hit STREQUAL "")
            file(GLOB _sdk_dirs LIST_DIRECTORIES true "${_python_sdks_root}/python3*")
            list(SORT _sdk_dirs COMPARE NATURAL ORDER DESCENDING)
            foreach(_d IN LISTS _sdk_dirs)
              if(EXISTS "${_d}/include/Python.h" AND EXISTS "${_d}/libs")
                set(_sdk_hit "${_d}")
                break()
              endif()
            endforeach()
          endif()
        endif()

        if(NOT _sdk_hit STREQUAL "")
          set(Python_ROOT_DIR "${_sdk_hit}")
          if(WIN32 AND EXISTS "${_sdk_hit}/python.exe")
            set(Python_EXECUTABLE "${_sdk_hit}/python.exe")
          elseif(EXISTS "${_sdk_hit}/bin/python3")
            set(Python_EXECUTABLE "${_sdk_hit}/bin/python3")
          elseif(EXISTS "${_sdk_hit}/bin/python")
            set(Python_EXECUTABLE "${_sdk_hit}/bin/python")
          endif()
          message(STATUS "Python SDK selected from src/stdlib/sdks: ${_sdk_hit}")
        elseif(NOT _active_python_exe STREQUAL "")
          get_filename_component(_py_bin_dir "${_active_python_exe}" DIRECTORY)
          get_filename_component(_py_bin_leaf "${_py_bin_dir}" NAME)
          if(_py_bin_leaf STREQUAL "Scripts" OR _py_bin_leaf STREQUAL "bin")
            get_filename_component(Python_ROOT_DIR "${_py_bin_dir}" DIRECTORY)
          else()
            set(Python_ROOT_DIR "${_py_bin_dir}")
          endif()
          set(Python_EXECUTABLE "${_active_python_exe}")
          message(STATUS "Python SDK fallback to active environment: ${Python_ROOT_DIR}")
        endif()
        endif()
      endif()

      # Windows isolated SDK trees: set hints for FindPython3 (matches -DPython3_ROOT_DIR from build.js).
      if(WIN32 AND DEFINED Python_ROOT_DIR AND NOT Python_ROOT_DIR STREQUAL "")
        set(Python3_ROOT_DIR "${Python_ROOT_DIR}" CACHE PATH "" FORCE)
        if(DEFINED Python_EXECUTABLE AND NOT Python_EXECUTABLE STREQUAL "")
          set(Python3_EXECUTABLE "${Python_EXECUTABLE}" CACHE FILEPATH "" FORCE)
        endif()
        if(DEFINED ENV{CAMEL_PYPI_PY_INCLUDE_DIR} AND EXISTS "$ENV{CAMEL_PYPI_PY_INCLUDE_DIR}/Python.h")
          set(Python3_INCLUDE_DIR "$ENV{CAMEL_PYPI_PY_INCLUDE_DIR}" CACHE PATH "" FORCE)
        elseif(EXISTS "${Python_ROOT_DIR}/include/Python.h")
          set(Python3_INCLUDE_DIR "${Python_ROOT_DIR}/include" CACHE PATH "" FORCE)
        elseif(EXISTS "${Python_ROOT_DIR}/Include/Python.h")
          set(Python3_INCLUDE_DIR "${Python_ROOT_DIR}/Include" CACHE PATH "" FORCE)
        endif()
        set(_camel_lib_root "")
        if(DEFINED ENV{CAMEL_PYPI_PY_LIBS_DIR} AND IS_DIRECTORY "$ENV{CAMEL_PYPI_PY_LIBS_DIR}")
          set(_camel_lib_root "$ENV{CAMEL_PYPI_PY_LIBS_DIR}")
        elseif(EXISTS "${Python_ROOT_DIR}/libs")
          set(_camel_lib_root "${Python_ROOT_DIR}/libs")
        elseif(EXISTS "${Python_ROOT_DIR}/Libs")
          set(_camel_lib_root "${Python_ROOT_DIR}/Libs")
        endif()
        if(NOT _camel_lib_root STREQUAL "")
          file(GLOB _camel_py_libs "${_camel_lib_root}/python*.lib")
          list(SORT _camel_py_libs COMPARE NATURAL ORDER DESCENDING)
          set(_camel_import_lib "")
          foreach(_f IN LISTS _camel_py_libs)
            get_filename_component(_n "${_f}" NAME)
            string(TOLOWER "${_n}" _nl)
            # NTFS often preserves case; match case-insensitively (python39.lib, PYTHON39.LIB).
            if(_nl MATCHES "^python3[0-9]+\\.lib$" AND NOT _nl STREQUAL "python3.lib")
              set(_camel_import_lib "${_f}")
              break()
            endif()
          endforeach()
          if(_camel_import_lib STREQUAL "")
            foreach(_f IN LISTS _camel_py_libs)
              get_filename_component(_n "${_f}" NAME)
              string(TOLOWER "${_n}" _nl)
              if(_nl STREQUAL "python3.lib")
                set(_camel_import_lib "${_f}")
                break()
              endif()
            endforeach()
          endif()
          if(NOT _camel_import_lib STREQUAL "")
            set(Python3_LIBRARY "${_camel_import_lib}" CACHE FILEPATH "" FORCE)
          else()
            message(WARNING "No versioned python3*.lib under ${_camel_lib_root} — embeddable-only trees cannot satisfy Development.Embed; use a full CPython install or sync-python-sdks.")
          endif()
        endif()
      endif()

      find_package(Python3 COMPONENTS Interpreter Development Development.Module Development.Embed REQUIRED)
      find_package(pybind11 REQUIRED)
    endif()
    list(APPEND _libs pybind11::embed Python3::Python)
    # The Python headers are needed while compiling the module, so the objects carry the
    # dependency and the definition; the .cmo still links the libraries below.
    target_link_libraries(${_objects} PRIVATE pybind11::embed Python3::Python)
    target_compile_definitions(${_objects} PRIVATE CAMEL_PYTHON_DLL_REPO="${_python_dll_repo}")
  endif()
  target_link_libraries(${_target} PRIVATE ${_libs})

  # A statically linked module's consumers need the libraries its objects call, but not the core
  # library or the compiler: the host names the core libraries itself, and a compiler-dependent
  # module is expected to fail the closed link check rather than carry the compiler.
  set(_static_public_libs ${_linked_static_targets} ${ARG_EXTRA_LIBS})
  if(ARG_USE_PYTHON)
    list(APPEND _static_public_libs pybind11::embed Python3::Python)
  endif()
  if(_static_public_libs)
    target_link_libraries(${_static_target} PUBLIC ${_static_public_libs})
  endif()

  foreach(_object_target IN ITEMS ${_objects} ${_abi_objects})
    target_compile_options(${_object_target} PRIVATE
      $<$<CONFIG:Release>:-O3>
    )
    # The warning set is not written here: cmake/Warnings.cmake holds it, and a module has exactly the
    # list `camel_warnings_module` carries -- the set every target in this tree gets. It does not carry
    # the pedantic group the core library and the tools add, and the switches that group needs travel
    # with it, so a module needs none of them.
    target_link_libraries(${_object_target} PRIVATE camel_warnings_module)
  endforeach()

  if(WIN32)
    target_compile_definitions(${_objects} PRIVATE NOMINMAX ${ARG_EXTRA_DEFINITIONS})
    target_compile_definitions(${_abi_objects} PRIVATE NOMINMAX ${ARG_EXTRA_DEFINITIONS})
  endif()
endfunction()
