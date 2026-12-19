# camel-envtable: the environment table check (see main.cpp). It compiles a small program, reads
# the tables its load carries, and answers whether each module's functions and instances are
# where the table says, whether an import link reaches the target table, and whether a table names
# only graphs the load already built.
include(${PROJECT_SOURCE_DIR}/src/tools/libcamel_tool.cmake)

camel_add_tool_objects(camel-envtable_objects main.cpp)
add_executable(camel-envtable $<TARGET_OBJECTS:camel-envtable_objects>)
target_link_libcamel(camel-envtable COMPILER)