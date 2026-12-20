# camel-value-handles-test: the runtime handle tests. They link the kernel archives directly and
# carry no libcamel and no compiler; the collector is set to Count before the first value is made.
include(${PROJECT_SOURCE_DIR}/src/tools/libcamel_tool.cmake)

find_package(GTest CONFIG REQUIRED)

add_executable(camel-value-handles-test main.cpp test_handles.cpp)
target_libcamel_tool_options(camel-value-handles-test)
target_camel_stack_size(camel-value-handles-test)
target_link_libraries(camel-value-handles-test PRIVATE
    camel-kernel-static
    GTest::gtest
)