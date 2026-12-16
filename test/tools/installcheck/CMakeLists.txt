# camel-installcheck: the runtime's install entry, read from both sides (see main.cpp). A host
# that calls it and one that does not run the same steps; the second gets the catalogue's report
# instead of a context without a builtin module.
include(${PROJECT_SOURCE_DIR}/src/tools/libcamel_tool.cmake)

camel_add_tool_objects(camel-installcheck_objects main.cpp)
add_executable(camel-installcheck $<TARGET_OBJECTS:camel-installcheck_objects>)
target_link_libcamel(camel-installcheck COMPILER)