# pyplot 模块：基于 matplotlib 绘图，import pyplot 加载
include(${PROJECT_SOURCE_DIR}/cmake/camel_module.cmake)

# `module.cpp` includes the Python module's embedding entry (`src/stdlib/python/embed.h`) and
# attaches to the interpreter that module creates, so the two are one runtime and pyplot names the
# module it shares: a build with no `python` module has nothing for pyplot to attach to.
add_camel_module(NAME pyplot USE_PYTHON LINK_MODULES python)

# The registration table, generated from the CAMEL_EXECUTOR_FACTORY macros in this directory
# by scripts/gen-registrations.mjs; the load entry calls it.
target_sources(pyplot_cmo_objects PRIVATE registrations.gen.cpp)
