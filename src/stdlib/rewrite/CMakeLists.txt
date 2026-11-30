include(${PROJECT_SOURCE_DIR}/cmake/camel_module.cmake)

# The rule verifier's translation layer is not a Camel module, so a subset build
# (`-DCAMEL_MODULES=rewrite`) never adds its directory: it is not in the selected set and a module
# is what selects. The module that uses those sources asks for them here -- the directory hands its
# source list into this scope, and the mark it leaves keeps this from adding it twice.
get_property(_camel_verify_added GLOBAL PROPERTY CAMEL_VERIFY_ADDED)
if (NOT _camel_verify_added)
  add_subdirectory(${CMAKE_SOURCE_DIR}/src/stdlib/verify ${CMAKE_CURRENT_BINARY_DIR}/verify)
endif()

add_camel_module(
  NAME rewrite
  SOURCES
    fact.cpp
    checkreport.cpp
    module.cpp
    proof.cpp
    rule.cpp
    ${CAMEL_VERIFY_SOURCES}
  LINK_MODULES
    graph
  EXTRA_INCLUDES
    ${CMAKE_SOURCE_DIR}/modules
)