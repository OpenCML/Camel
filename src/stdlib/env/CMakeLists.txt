include(${PROJECT_SOURCE_DIR}/cmake/camel_module.cmake)
add_camel_module(NAME env EXTRA_DEFINITIONS _CRT_SECURE_NO_WARNINGS)

# The registration table, generated from the CAMEL_EXECUTOR_FACTORY macros in this directory
# by scripts/gen-registrations.mjs; the load entry calls it.
target_sources(env_cmo_objects PRIVATE registrations.gen.cpp)
