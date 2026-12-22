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

# The module value factories (graph Handle and JSON JsonValue) link their module archives as well;
# the module values live beside the kernel values, so this is a separate binary and plan.
if(TARGET camel-module-graph-static AND TARGET camel-module-json-static)
    add_executable(camel-value-allocation-modules-test main.cpp test_module_values.cpp)
    target_libcamel_tool_options(camel-value-allocation-modules-test)
    target_camel_stack_size(camel-value-allocation-modules-test)
    target_link_libraries(camel-value-allocation-modules-test PRIVATE
        camel-module-graph-static
        camel-module-json-static
        camel-kernel-static
        GTest::gtest
    )

    # The slot contract: a slot's word against the type it is stored under, at
    # `GraphDraft::materializeStaticValue` (the `Draft` handle type is the graph module's) and at
    # `Frame::set`. Its own binary so the module-value allocation cases keep their count.
    add_executable(camel-slot-contract-test main.cpp test_slot_contract.cpp)
    target_libcamel_tool_options(camel-slot-contract-test)
    target_camel_stack_size(camel-slot-contract-test)
    target_link_libraries(camel-slot-contract-test PRIVATE
        camel-module-graph-static
        camel-kernel-static
        GTest::gtest
    )
endif()
