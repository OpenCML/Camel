# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

# The test-side module: the declarations in `test/passes/impl_body.cml` beside it and the C++ kernels
# in module.cpp are one module, built by the one `add_camel_module` that the library's modules use.
# TEST_ONLY keeps it off the release surface -- the module table of the top-level CMakeLists.txt and
# the `.cmo` manifest are what an install carries, and it is in neither -- and puts the `.cmo` and
# the `.cml` together in `build/test-modules`, the directory test/tools/run-tests.mjs adds to
# `CAMEL_PACKAGES` for the plans that import it.
include(${PROJECT_SOURCE_DIR}/cmake/camel_module.cmake)
add_camel_module(NAME impl_body SOURCES module.cpp TEST_ONLY)

# The registration table, generated from the CAMEL_EXECUTOR_FACTORY macro in module.cpp by
# scripts/gen-registrations.mjs; the load entry calls it.
target_sources(impl_body_cmo_objects PRIVATE registrations.gen.cpp)