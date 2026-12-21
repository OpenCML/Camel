# camel-value-handles-test: the runtime handle tests. They link the kernel archives directly and
# carry no libcamel and no compiler; the collector is set to Count before the first value is made.
include(${PROJECT_SOURCE_DIR}/src/tools/libcamel_tool.cmake)

find_package(GTest CONFIG REQUIRED)

add_executable(camel-value-handles-test gtest_main.cpp test_handles.cpp test_region.cpp test_box.cpp)
target_libcamel_tool_options(camel-value-handles-test)
target_camel_stack_size(camel-value-handles-test)
target_link_libraries(camel-value-handles-test PRIVATE
    camel-kernel-static
    GTest::gtest
)

# camel-value-handles: the hand-written program a generated program resembles: only camel/rt.h,
# the static kernel archive, Count mode before any space is made, and the exit allocation readings.
# No Context, no module registration, no libcamel.
add_executable(camel-value-handles main.cpp)
target_libcamel_tool_options(camel-value-handles)
target_camel_stack_size(camel-value-handles)
target_compile_definitions(camel-value-handles PRIVATE CAMEL_RT_ALLOCATIONS=1)
target_link_libraries(camel-value-handles PRIVATE camel-kernel-static)