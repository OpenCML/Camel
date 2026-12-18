include(${PROJECT_SOURCE_DIR}/cmake/camel_module.cmake)

# `pullback.cpp` builds its reverse regions with the transforms module's own tools (the reverse
# loop, its round count, the region a reverse round reads), so the dependency is a module link and
# not only an include: a subset that drops `transforms` must refuse this module at configure.
add_camel_module(
  NAME autodiff
  SOURCES
    module.cpp
    operators.cpp
    pullback.cpp
    rules.cpp
    builtin_rules.cpp
  LINK_MODULES
    transforms
)

# The registration table, generated from the CAMEL_EXECUTOR_FACTORY macros in this directory
# by scripts/gen-registrations.mjs; the load entry calls it.
target_sources(autodiff_cmo_objects PRIVATE registrations.gen.cpp)
