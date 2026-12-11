# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

# One shared library per component of `cmake/components.json`, each built from the layout's own
# object files. The table is read, not repeated: a block belongs to the component whose `dirs` hold
# every one of its sources, and a block that no single component holds is named in the configure
# output instead of being placed by a second list kept here.
#
# Nothing is compiled for these libraries. `camel_layout_<block>_objects` are the objects the layout
# compiles once, and a component library is a second link of the same objects -- the same bit of code
# appears in a component library and in no other library, because the three cover the blocks exactly.
# `libcamel` is the name every consumer links and is an interface target naming the three: the tools,
# the modules and the Python binding link it as before and reach the component libraries through it.
#
# Why membership is read off a block's source paths instead of a list of block names kept here: the
# table is the one statement of what each component holds, and a list beside it would be a second
# statement that can disagree with the first without anything noticing. A block is a unit the layout
# compiles, not a component, so it is a component's when every one of its sources sits under that
# component's directories -- the whole block or nothing.
#
# A block that fails that test is named in the configure output and left out, not folded into a
# neighbour: `third_party` is nobody's code, `lib_module` is the support code a module owns and
# ships as its own `.cmo`, `tools` and a source at the root of `src/` are hosts rather than library
# parts. Assigning one of them by guesswork would put a boundary in the build that no one decided,
# and the assignment would then be invisible -- it would read as a component's content.
#
# The two consequences of the whole-block rule, both intended: a component library does not carry a
# block's sources that another component also needs, because a block belongs to one component; and a
# block split across two components is refused rather than split, because the split is a design
# question about the layout and not a decision this file may take.

set(CAMEL_COMPONENT_TABLE "${PROJECT_SOURCE_DIR}/cmake/components.json")

# The component names the table declares, and the directories each one owns.
function(camel_component_table out_names out_dirs_prefix)
    file(READ "${CAMEL_COMPONENT_TABLE}" _table)
    string(JSON _count LENGTH "${_table}" components)
    math(EXPR _last "${_count} - 1")
    set(_names "")
    foreach(_index RANGE ${_last})
        string(JSON _name GET "${_table}" components ${_index} name)
        string(JSON _dir_count LENGTH "${_table}" components ${_index} dirs)
        math(EXPR _dir_last "${_dir_count} - 1")
        set(_dirs "")
        foreach(_dir_index RANGE ${_dir_last})
            string(JSON _dir GET "${_table}" components ${_index} dirs ${_dir_index})
            list(APPEND _dirs "${PROJECT_SOURCE_DIR}/${_dir}/")
        endforeach()
        list(APPEND _names "${_name}")
        set(${out_dirs_prefix}_${_name} "${_dirs}" PARENT_SCOPE)
    endforeach()
    set(${out_names} "${_names}" PARENT_SCOPE)
endfunction()

# The component a source file belongs to: empty when no component's directories hold it.
function(camel_source_component out name_list dir_prefix source)
    get_filename_component(_absolute "${source}" ABSOLUTE BASE_DIR "${PROJECT_SOURCE_DIR}")
    foreach(_name IN LISTS ${name_list})
        foreach(_dir IN LISTS ${dir_prefix}_${_name})
            string(FIND "${_absolute}" "${_dir}" _at)
            if(_at EQUAL 0)
                set(${out} "${_name}" PARENT_SCOPE)
                return()
            endif()
        endforeach()
    endforeach()
    set(${out} "" PARENT_SCOPE)
endfunction()

function(camel_component_libs)
    if(NOT EXISTS "${CAMEL_COMPONENT_TABLE}")
        message(WARNING "no component table at ${CAMEL_COMPONENT_TABLE}: no component libraries")
        return()
    endif()

    camel_component_table(_component_names _component_dirs)
    get_property(_blocks GLOBAL PROPERTY CAMEL_LAYOUT_BLOCK_TARGETS)

    set(_unplaced_blocks "")
    foreach(_block IN LISTS _blocks)
        get_target_property(_sources ${_block} SOURCES)
        set(_owner "")
        set(_mixed FALSE)
        foreach(_source IN LISTS _sources)
            camel_source_component(_component _component_names _component_dirs "${_source}")
            if(_component STREQUAL "")
                set(_mixed TRUE)
            elseif(_owner STREQUAL "")
                set(_owner "${_component}")
            elseif(NOT _owner STREQUAL "${_component}")
                set(_mixed TRUE)
            endif()
        endforeach()
        if(_mixed OR _owner STREQUAL "")
            list(APPEND _unplaced_blocks "${_block}")
        else()
            list(APPEND _component_objects_${_owner} "$<TARGET_OBJECTS:${_block}>")
        endif()
    endforeach()

    foreach(_name IN LISTS _component_names)
        if(NOT _component_objects_${_name})
            continue()
        endif()
        add_library(libcamel_${_name} SHARED ${_component_objects_${_name}})
        set_target_properties(libcamel_${_name} PROPERTIES
            LINKER_LANGUAGE CXX
            PREFIX "")
        target_link_libraries(libcamel_${_name} PRIVATE
            camel_options
            fmt::fmt
            nlohmann_json::nlohmann_json
            Taskflow::Taskflow)
        # A call from a library to a function of its own is bound when it is linked (the same option
        # the single library carried): only functions, so data stays interposable.
        target_link_options(libcamel_${_name} PRIVATE
            $<$<PLATFORM_ID:Linux>:LINKER:-Bsymbolic-functions>)
        if(UNIX)
            set_target_properties(libcamel_${_name} PROPERTIES
                BUILD_RPATH "$ORIGIN;$ORIGIN/../libs"
                INSTALL_RPATH "$ORIGIN;$ORIGIN/../libs")
        endif()
        list(APPEND _component_libs "libcamel_${_name}")
        message(STATUS "component library: libcamel_${_name} (${_name})")
    endforeach()

    # What each component library needs from another, as the libraries' own symbols say: with the
    # core split three ways, std leaves 546 kernel symbols and one compiler symbol
    # (`camel_install_compiler`) undefined, the compiler leaves 539 kernel symbols, and the kernel
    # leaves none. The table's `deps` says std depends on the kernel alone; the code says std also
    # calls the compiler's install entry, and the libraries follow the code.
    set(CAMEL_COMPONENT_LINK_DEPS_kernel "")
    set(CAMEL_COMPONENT_LINK_DEPS_std kernel compiler)
    set(CAMEL_COMPONENT_LINK_DEPS_compiler kernel)
    foreach(_name IN LISTS _component_names)
        foreach(_dep IN LISTS CAMEL_COMPONENT_LINK_DEPS_${_name})
            if(TARGET libcamel_${_dep})
                target_link_libraries(libcamel_${_name} PRIVATE libcamel_${_dep})
            endif()
        endforeach()
    endforeach()

    # The name every consumer links. It carries the include directory (set in CMakeLists.txt) and the
    # three libraries, so the Python binding, the tools and the modules are unchanged by name.
    if(_component_libs)
        target_link_libraries(libcamel INTERFACE ${_component_libs})
    endif()
    if(_unplaced_blocks)
        message(STATUS "blocks no component holds: ${_unplaced_blocks}")
    endif()
endfunction()