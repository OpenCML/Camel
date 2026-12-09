include(${PROJECT_SOURCE_DIR}/cmake/camel_module.cmake)
add_camel_module(NAME graph SOURCES module.cpp handle.cpp regionkind.cpp read.cpp txn.cpp facts.cpp probe.cpp)

# The registration table, generated from the CAMEL_EXECUTOR_FACTORY macros in this directory
# by scripts/gen-registrations.mjs; the load entry calls it.
target_sources(graph_cmo_objects PRIVATE registrations.gen.cpp)
