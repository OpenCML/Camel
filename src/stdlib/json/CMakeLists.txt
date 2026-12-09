include(${PROJECT_SOURCE_DIR}/cmake/camel_module.cmake)
add_camel_module(
  NAME json
  SOURCES
    executor.cpp
    module.cpp
    operators.cpp
    value.cpp
  EXTRA_LIBS
    nlohmann_json::nlohmann_json
)

# The registration table, generated from the CAMEL_EXECUTOR_FACTORY macros in this directory
# by scripts/gen-registrations.mjs; the load entry calls it.
target_sources(json_cmo_objects PRIVATE registrations.gen.cpp)
