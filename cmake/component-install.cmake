# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

# The install entry of each component: the library it builds, and the headers it publishes.
#
# Which headers are public is read off the tree rather than listed again: a header is public when it
# sits under a directory named `include` anywhere inside one of the component's own directories, and
# it installs under `include/` at its path below that directory -- so
# `src/kernel/graph/include/camel/graph/x.h` lands as `include/camel/graph/x.h`, and the include a
# consumer writes is the same one a translation unit inside the tree writes. The component table
# names the component's directories; this file adds nothing to it and keeps no second list of its
# own, so a component that gains a public directory (the compiler's two, which the install carried
# for neither before) is installed by having one, not by an edit here.
#
# Every file below an `include` directory is installed, not only the `.h` ones: two of them are
# X-macro lists (`*.def`) that a public header includes, and a header whose include is missing is a
# header that cannot be used.
#
# The install copies; it does not build. `scripts/collect-out.js` is still what fills `out/<tag>`
# for the tools and the tests, and the two agree on the layout names below (`bin`, `libs`, `include`)
# because a consumer should not have to know which one produced the tree it reads.
function(camel_component_install)
    camel_component_table(_names _dirs)
    foreach(_name IN LISTS _names)
        if(TARGET libcamel_${_name})
            # A component library is loaded by path or not at all, so it goes where the collected
            # install puts a library (`libs`), not `lib`: nothing reads `lib` for the core.
            install(TARGETS libcamel_${_name}
                LIBRARY DESTINATION libs
                RUNTIME DESTINATION bin
                ARCHIVE DESTINATION libs)
        endif()
        set(_include_dirs "")
        set(_file_count 0)
        foreach(_root IN LISTS _dirs_${_name})
            file(GLOB_RECURSE _paths LIST_DIRECTORIES true "${_root}*")
            foreach(_path IN LISTS _paths)
                if(NOT IS_DIRECTORY "${_path}")
                    continue()
                endif()
                get_filename_component(_base "${_path}" NAME)
                if(NOT _base STREQUAL "include")
                    continue()
                endif()
                list(APPEND _include_dirs "${_path}")
                file(GLOB_RECURSE _files "${_path}/*")
                list(LENGTH _files _count)
                math(EXPR _file_count "${_file_count} + ${_count}")
            endforeach()
        endforeach()
        foreach(_include_dir IN LISTS _include_dirs)
            install(DIRECTORY "${_include_dir}/" DESTINATION include)
        endforeach()
        if(_include_dirs)
            message(STATUS "component ${_name}: ${_file_count} public file(s) in ${_include_dirs}")
        else()
            message(STATUS "component ${_name}: no public header directory")
        endif()
    endforeach()
endfunction()