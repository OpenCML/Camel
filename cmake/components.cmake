# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

# The core products, read from `cmake/components.json`.
#
# One component is one block. The layout has already compiled each block's sources into its
# `camel_layout_<name>_objects` library; every product below is a link of those objects and never
# a second compilation:
#
#   - `camel-<name>-static`  the three static libraries, built in both shapes;
#   - `libcamel`            shape (b), the one shared library carrying all three blocks;
#   - `camel-<name>`        shape (c), one shared library per block, the non-kernel ones linking
#                            only `camel-kernel`;
#   - `camel-boot`          shape (c), the host-side start-up object, linked statically.
#
# `CAMEL_COMPONENT_SHARED` selects (c); OFF is the full-host shape (b). The object libraries are
# the one list of sources, and the table names the components, their dependencies and their public
# headers. No block list is repeated here.

set(CAMEL_COMPONENT_TABLE "${PROJECT_SOURCE_DIR}/cmake/components.json")

# Reads the table into `CAMEL_COMPONENT_NAMES` (table order) and per-name `..._DEPS`, `..._DIRS`
# and `..._PUBLIC` in the caller's scope. The CMake side has no other list of blocks.
function(camel_component_table out_names)
    file(READ "${CAMEL_COMPONENT_TABLE}" _table)
    string(JSON _count LENGTH "${_table}" components)
    set(_names "")
    if(_count GREATER 0)
        math(EXPR _last "${_count} - 1")
        foreach(_i RANGE ${_last})
            string(JSON _name GET "${_table}" components ${_i} name)
            set(_dirs "")
            string(JSON _dir_count LENGTH "${_table}" components ${_i} dirs)
            if(_dir_count GREATER 0)
                math(EXPR _dir_last "${_dir_count} - 1")
                foreach(_d RANGE ${_dir_last})
                    string(JSON _dir GET "${_table}" components ${_i} dirs ${_d})
                    list(APPEND _dirs "${_dir}")
                endforeach()
            endif()
            set(_deps "")
            string(JSON _dep_count LENGTH "${_table}" components ${_i} deps)
            if(_dep_count GREATER 0)
                math(EXPR _dep_last "${_dep_count} - 1")
                foreach(_d RANGE ${_dep_last})
                    string(JSON _dep GET "${_table}" components ${_i} deps ${_d})
                    list(APPEND _deps "${_dep}")
                endforeach()
            endif()
            set(_public "")
            # A component without a `public` field installs no header roots of its own (the compiler
            # has none: its API is internal to a host build).
            string(JSON _public_count ERROR_VARIABLE _public_error LENGTH "${_table}" components ${_i} public)
            if(_public_error)
                set(_public_count 0)
            endif()
            if(_public_count GREATER 0)
                math(EXPR _public_last "${_public_count} - 1")
                foreach(_p RANGE ${_public_last})
                    string(JSON _root GET "${_table}" components ${_i} public ${_p})
                    list(APPEND _public "${_root}")
                endforeach()
            endif()
            list(APPEND _names "${_name}")
            set(CAMEL_COMPONENT_DIRS_${_name} "${_dirs}" PARENT_SCOPE)
            set(CAMEL_COMPONENT_DEPS_${_name} "${_deps}" PARENT_SCOPE)
            set(CAMEL_COMPONENT_PUBLIC_${_name} "${_public}" PARENT_SCOPE)
        endforeach()
    endif()
    set(${out_names} "${_names}" PARENT_SCOPE)
endfunction()

function(camel_component_products)
    camel_component_table(_names)
    set(CAMEL_COMPONENT_NAMES "${_names}" PARENT_SCOPE)
    foreach(_name IN LISTS _names)
        set(CAMEL_COMPONENT_PUBLIC_${_name} "${CAMEL_COMPONENT_PUBLIC_${_name}}" PARENT_SCOPE)
    endforeach()

    # Objects per component: the layout target named by the block. A block a build leaves out gets
    # no target; the products below are still made so a product's absence is a link failure naming
    # the file, not a configure error in the middle of a selected subset.
    foreach(_name IN LISTS _names)
        set(_target "camel_layout_${_name}_objects")
        if(TARGET ${_target})
            set(_objects "$<TARGET_OBJECTS:${_target}>")
        else()
            set(_objects "")
        endif()
        set(CAMEL_COMPONENT_OBJECT_TARGETS_${_name} "${_target}" PARENT_SCOPE)
        set(CAMEL_COMPONENT_OBJECTS_${_name} "${_objects}" PARENT_SCOPE)
        # `PARENT_SCOPE` writes the caller's copy only; the product loops below run in this
        # function and need the local one.
        set(_product_objects_${_name} "${_objects}")
    endforeach()

    # Static libraries: built in both shapes. Their Unix names are `libcamel-<name>.a` and their
    # Windows names `camel-<name>-static.lib`, so a static archive never shares a name with the
    # import library of a DLL.
    foreach(_name IN LISTS _names)
        set(_objects "${_product_objects_${_name}}")
        if(NOT _objects)
            message(STATUS "component ${_name}: no layout object target, no static library")
            continue()
        endif()
        set(_static "camel-${_name}-static")
        add_library(${_static} STATIC ${_objects})
        set_target_properties(${_static} PROPERTIES LINKER_LANGUAGE CXX)
        if(WIN32)
            set_target_properties(${_static} PROPERTIES OUTPUT_NAME "camel-${_name}-static")
        else()
            set_target_properties(${_static} PROPERTIES OUTPUT_NAME "camel-${_name}")
        endif()
        target_link_libraries(${_static} PRIVATE
            camel_options fmt::fmt nlohmann_json::nlohmann_json Taskflow::Taskflow)
    endforeach()
    foreach(_name IN LISTS _names)
        if(NOT TARGET camel-${_name}-static)
            continue()
        endif()
        foreach(_dep IN LISTS CAMEL_COMPONENT_DEPS_${_name})
            if(TARGET camel-${_dep}-static)
                target_link_libraries(camel-${_name}-static PUBLIC camel-${_dep}-static)
            endif()
        endforeach()
    endforeach()

    if(CAMEL_COMPONENT_SHARED)
        # Shape (c): one shared library per component. `std` and `compiler` link only the kernel,
        # as the table says; the other dependencies are the packages the objects were compiled
        # against.
        foreach(_name IN LISTS _names)
            set(_objects "${_product_objects_${_name}}")
            if(NOT _objects)
                message(STATUS "component ${_name}: no layout object target, no shared library")
                continue()
            endif()
            add_library(camel-${_name} SHARED ${_objects})
            set_target_properties(camel-${_name} PROPERTIES
                LINKER_LANGUAGE CXX
                OUTPUT_NAME "camel-${_name}"
                PREFIX ""
            )
            target_link_libraries(camel-${_name} PRIVATE
                camel_options fmt::fmt nlohmann_json::nlohmann_json Taskflow::Taskflow)
            if(UNIX)
                if(APPLE)
                    set_target_properties(camel-${_name} PROPERTIES
                        INSTALL_RPATH "@loader_path;@loader_path/../libs"
                        BUILD_RPATH "@loader_path;@loader_path/../libs")
                else()
                    set_target_properties(camel-${_name} PROPERTIES
                        INSTALL_RPATH "$ORIGIN;$ORIGIN/../libs"
                        BUILD_RPATH "$ORIGIN;$ORIGIN/../libs")
                    target_link_options(camel-${_name} PRIVATE "-Wl,-Bsymbolic-functions" "-Wl,--no-undefined")
                endif()
            endif()
        endforeach()
        foreach(_name IN LISTS _names)
            if(NOT TARGET camel-${_name})
                continue()
            endif()
            foreach(_dep IN LISTS CAMEL_COMPONENT_DEPS_${_name})
                if(TARGET camel-${_dep})
                    target_link_libraries(camel-${_name} PRIVATE camel-${_dep})
                endif()
            endforeach()
        endforeach()
    else()
        # Shape (b): the one shared library. The target is created before the layout's objects
        # exist; its link line and properties are set here, after the package targets are found.
        if(TARGET libcamel)
            set_target_properties(libcamel PROPERTIES PREFIX "" LINKER_LANGUAGE CXX)
            target_link_libraries(libcamel PRIVATE
                camel_options fmt::fmt nlohmann_json::nlohmann_json Taskflow::Taskflow)
            if(UNIX)
                if(APPLE)
                    set_target_properties(libcamel PROPERTIES
                        INSTALL_RPATH "@loader_path;@loader_path/../libs"
                        BUILD_RPATH "@loader_path;@loader_path/../libs")
                else()
                    set_target_properties(libcamel PROPERTIES
                        INSTALL_RPATH "$ORIGIN;$ORIGIN/../libs"
                        BUILD_RPATH "$ORIGIN;$ORIGIN/../libs")
                    target_link_options(libcamel PRIVATE "-Wl,-Bsymbolic-functions")
                endif()
            endif()
        endif()
    endif()
endfunction()

# The host-side start-up object and the interface every host links. Shape (b) has its start-up
# entry in `std`'s installation file, so there is no new object and `libcamel` stays the one
# library. Shape (c) needs an entry a host links without linking the compiler: `camel-boot` holds
# `camel::boot()` and the compiler provider and is linked statically into the host, while
# `camel-host` names the shared libraries a host loads at start-up.
function(camel_component_finish)
    if(CAMEL_COMPONENT_SHARED)
        set(_boot_objects camel_boot_objects)
        add_library(${_boot_objects} OBJECT "${PROJECT_SOURCE_DIR}/src/stdlib/std/boot.cpp")
        target_compile_features(${_boot_objects} PRIVATE cxx_std_23)
        set_target_properties(${_boot_objects} PROPERTIES
            CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF POSITION_INDEPENDENT_CODE ON)
        target_compile_definitions(${_boot_objects} PRIVATE CAMEL_COMPONENT_SHARED=1)
        target_include_directories(${_boot_objects} PRIVATE
            ${CAMEL_LAYOUT_TRANSITIONAL_ROOTS}
            ${PROJECT_SOURCE_DIR}/include)
        target_link_libraries(${_boot_objects} PRIVATE
            camel_options camel_warnings_libcamel)
        add_library(camel-boot STATIC $<TARGET_OBJECTS:${_boot_objects}>)
        set_target_properties(camel-boot PROPERTIES LINKER_LANGUAGE CXX OUTPUT_NAME "camel-boot")
        target_link_libraries(camel-boot PUBLIC
            camel_options camel-kernel camel-std ${CMAKE_DL_LIBS})
        # Boot's own imports of kernel and std belong to their export tables.
        camel_register_export_scan_target(${_boot_objects})

        add_library(camel-host INTERFACE)
        target_link_libraries(camel-host INTERFACE camel-kernel camel-std camel-boot)
    else()
        add_library(camel-host INTERFACE)
        target_link_libraries(camel-host INTERFACE libcamel)
    endif()
    target_include_directories(camel-host INTERFACE ${PROJECT_SOURCE_DIR}/include)
endfunction()

# The install entries: the libraries a shape produces and the public headers the table names.
# `src/stdlib/std/cpp/include` is copied until `std::cpp`'s standalone headers move into the kernel
# and std's public surface; `std`'s own public roots are the table's, including its installation
# entry `src/stdlib/std/include`.
function(camel_component_install)
    if(CAMEL_COMPONENT_SHARED)
        foreach(_name IN LISTS CAMEL_COMPONENT_NAMES)
            if(TARGET camel-${_name})
                install(TARGETS camel-${_name}
                    LIBRARY DESTINATION libs
                    RUNTIME DESTINATION bin
                    ARCHIVE DESTINATION libs)
            endif()
        endforeach()
    else()
        if(TARGET libcamel)
            install(TARGETS libcamel
                LIBRARY DESTINATION libs
                RUNTIME DESTINATION bin
                ARCHIVE DESTINATION libs)
        endif()
    endif()
    foreach(_name IN LISTS CAMEL_COMPONENT_NAMES)
        if(TARGET camel-${_name}-static)
            install(TARGETS camel-${_name}-static ARCHIVE DESTINATION libs)
        endif()
    endforeach()

    foreach(_name IN LISTS CAMEL_COMPONENT_NAMES)
        foreach(_root IN LISTS CAMEL_COMPONENT_PUBLIC_${_name})
            if(IS_DIRECTORY "${PROJECT_SOURCE_DIR}/${_root}")
                install(DIRECTORY "${PROJECT_SOURCE_DIR}/${_root}/" DESTINATION include)
            else()
                message(WARNING "component ${_name}: public header root ${_root} is not a directory")
            endif()
        endforeach()
    endforeach()
    if(IS_DIRECTORY "${PROJECT_SOURCE_DIR}/src/stdlib/std/cpp/include")
        # Transitional until the standalone headers move: generated programs and the standalone
        # writer still include camel/standalone.
        install(DIRECTORY "${PROJECT_SOURCE_DIR}/src/stdlib/std/cpp/include/" DESTINATION include)
    endif()
endfunction()