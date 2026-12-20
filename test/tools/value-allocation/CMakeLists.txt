# camel-value-allocation-test: the runtime value allocation entries. It links the kernel archives
# directly and carries no libcamel and no compiler; the collector mode is selected before the first
# value is made.
include(${PROJECT_SOURCE_DIR}/src/tools/libcamel_tool.cmake)

find_package(GTest CONFIG REQUIRED)

add_executable(camel-value-allocation-test main.cpp test_allocation.cpp)
target_libcamel_tool_options(camel-value-allocation-test)
target_camel_stack_size(camel-value-allocation-test)
target_link_libraries(camel-value-allocation-test PRIVATE
    camel-kernel-static
    GTest::gtest
)