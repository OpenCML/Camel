include(${PROJECT_SOURCE_DIR}/cmake/camel_module.cmake)

# The rule verifier's translation layer is not a Camel module, so it is not selected with one:
# `verify/` hangs inside this module and is added here, always, before the module is defined --
# the directory hands its source list into this scope, and the list goes into the module below.
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/verify ${CMAKE_CURRENT_BINARY_DIR}/verify)

add_camel_module(
  NAME rewrite
  SOURCES
    fact.cpp
    checkreport.cpp
    module.cpp
    # The module's pass kernel table, generated from the CAMEL_PASS_KERNEL macros in this
    # directory by scripts/gen-registrations.mjs; the load entry walks it.
    pass_kernels.rewrite.generated.cpp
    proof.cpp
    rule.cpp
    ${CAMEL_VERIFY_SOURCES}
  LINK_MODULES
    graph
  EXTRA_INCLUDES
    ${CMAKE_SOURCE_DIR}/modules
  COMPILER
)

# The registration table, generated from the CAMEL_EXECUTOR_FACTORY macros in this directory
# by scripts/gen-registrations.mjs; the load entry calls it.
target_sources(rewrite_cmo_objects PRIVATE registrations.gen.cpp)
