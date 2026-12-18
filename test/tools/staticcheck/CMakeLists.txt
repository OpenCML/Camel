# camel-staticcheck: a host linked from the static components and module archives, with no libcamel
# and no compiler. It creates its context with `EntryConfig::staticModulesOnly`, registers five
# modules through the kernel's static entry, calls one operator of each through the executor table,
# and reads the refusal of a `.cmo` from that context. See main.cpp.
include(${PROJECT_SOURCE_DIR}/src/tools/libcamel_tool.cmake)

add_executable(camel-staticcheck main.cpp)
target_libcamel_tool_options(camel-staticcheck)
target_camel_stack_size(camel-staticcheck)
if(UNIX AND NOT APPLE)
    # The link map is the reading for which objects the closed host pulls: the compiler and the
    # std executors/passes must be absent. The map is build output and stays beside the build tree.
    target_link_options(camel-staticcheck PRIVATE
        "-Wl,-Map=${CMAKE_BINARY_DIR}/camel-staticcheck.map")
endif()
target_link_libraries(camel-staticcheck PRIVATE
    camel-module-math-static
    camel-module-str-static
    camel-module-random-static
    camel-module-time-static
    camel-module-env-static
    # `random`'s declared `LINK_MODULES` closure. The closure is also on `random`'s interface, and
    # CMake appends an interface dependency after the libraries named here; naming it before std
    # keeps its references to `std` shared executor objects resolvable in the archive scan. It is
    # not a sixth module entry: the host registers the five above and calls no operator of this one.
    camel-module-tensor-static
    camel-std-static
    camel-kernel-static
)