# io 模块：终端（raw mode、按键读取），编译为 io.cmo
include(${PROJECT_SOURCE_DIR}/cmake/camel_module.cmake)
add_camel_module(NAME io)

# The registration table, generated from the CAMEL_EXECUTOR_FACTORY macros in this directory
# by scripts/gen-registrations.mjs; the load entry calls it.
target_sources(io_cmo_objects PRIVATE registrations.gen.cpp)
