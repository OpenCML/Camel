# camel-unitcache: the module cache's container check (see main.cpp). It writes one unit's
# record beside a source and reads it back, and answers whether the two are the same.
include(${PROJECT_SOURCE_DIR}/src/tools/libcamel_tool.cmake)

camel_add_tool_objects(camel-unitcache_objects main.cpp)
add_executable(camel-unitcache $<TARGET_OBJECTS:camel-unitcache_objects>)
target_link_libcamel(camel-unitcache COMPILER)