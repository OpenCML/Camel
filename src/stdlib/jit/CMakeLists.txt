include(${PROJECT_SOURCE_DIR}/cmake/camel_module.cmake)
add_camel_module(
  NAME jit
  SOURCES src/module.cpp src/compile_pass.cpp
)