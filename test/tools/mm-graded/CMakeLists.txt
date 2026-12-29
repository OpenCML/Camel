# camel-value-space-test: the graded count value space and the data block space. It links the
# kernel archives directly and carries no libcamel and no compiler; Count mode is selected before
# the first value is made.
include(${PROJECT_SOURCE_DIR}/src/tools/libcamel_tool.cmake)

find_package(GTest CONFIG REQUIRED)

add_executable(camel-value-space-test main.cpp test_graded.cpp)
target_libcamel_tool_options(camel-value-space-test)
target_camel_stack_size(camel-value-space-test)
target_link_libraries(camel-value-space-test PRIVATE
    camel-kernel-static
    GTest::gtest
)
