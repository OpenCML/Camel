# camel-codegen：从 AST 生成代码
include(${CMAKE_CURRENT_SOURCE_DIR}/../libcamel_tool.cmake)

# The generator's definition, compiled into this tool as well: `main.cpp` reads the program back
# out of the AST, and the library the tool links no longer carries the source
# (`cmake/layout-blocks.cmake`, the `tools` block, drops it; `camel-cli` compiles its own copy).
camel_add_tool_objects(camel-codegen_objects main.cpp ${CMAKE_SOURCE_DIR}/src/tools/codegen/source/generator.cpp)
add_executable(camel-codegen $<TARGET_OBJECTS:camel-codegen_objects>)
target_link_options(camel-codegen PRIVATE $<$<AND:$<CONFIG:RelWithDebInfo>,$<NOT:$<PLATFORM_ID:Windows>>>:-no-pie>)
target_link_libcamel(camel-codegen COMPILER)
