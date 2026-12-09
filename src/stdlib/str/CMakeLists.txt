include(${PROJECT_SOURCE_DIR}/cmake/camel_module.cmake)
add_camel_module(NAME str SOURCES executor.cpp module.cpp operators.cpp case.cpp case_tables.cpp)

# The registration table, generated from the CAMEL_EXECUTOR_FACTORY macros in this directory
# by scripts/gen-registrations.mjs; the load entry calls it.
target_sources(str_cmo_objects PRIVATE registrations.gen.cpp)
