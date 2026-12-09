include(${PROJECT_SOURCE_DIR}/cmake/camel_module.cmake)
add_camel_module(
  NAME nn
  SOURCES
    executor.cpp
    layers.cpp
    losses.cpp
    module.cpp
    optim.cpp
    state.cpp
    tensor_ops.cpp
  LINK_MODULES
    tensor
)

# The registration table, generated from the CAMEL_EXECUTOR_FACTORY macros in this directory
# by scripts/gen-registrations.mjs; the load entry calls it.
target_sources(nn_cmo_objects PRIVATE registrations.gen.cpp)
