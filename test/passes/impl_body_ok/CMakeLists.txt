# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

# The control of the test-side module: the declarations in `test/passes/impl_body_ok.cml` beside it and
# the C++ kernel in module.cpp are one module, built by the same `add_camel_module` as
# `test/passes/impl_body` and as every module of the library. TEST_ONLY keeps it off the release
# surface and puts the `.cmo` and the `.cml` together in `build/test-modules`, the directory
# test/tools/run-tests.mjs adds to `CAMEL_PACKAGES` for the plans that import it.
include(${PROJECT_SOURCE_DIR}/cmake/camel_module.cmake)
add_camel_module(NAME impl_body_ok SOURCES module.cpp TEST_ONLY)

# The registration table, generated from the CAMEL_EXECUTOR_FACTORY macro in module.cpp by
# scripts/gen-registrations.mjs; the load entry calls it.
target_sources(impl_body_ok_cmo_objects PRIVATE registrations.gen.cpp)