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

# The same engine binary is installed once more under the dotted, explicit module name
# `std.cxx.autodiff` (stdlib/std/cxx/autodiff.cmo, scripts/collect-out.js). That copy is two
# directories below stdlib/, so its runtime search path also reaches the stdlib root (where
# transforms.cmo lives) and the install's libs/; the root copy keeps its existing paths.
if(UNIX AND NOT APPLE)
  set_target_properties(autodiff_cmo PROPERTIES
    BUILD_RPATH "$ORIGIN;$ORIGIN/../libs;$ORIGIN/../..;$ORIGIN/../../../libs"
    INSTALL_RPATH "$ORIGIN;$ORIGIN/../libs;$ORIGIN/../..;$ORIGIN/../../../libs")
endif()
