# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

include(${PROJECT_SOURCE_DIR}/cmake/camel_module.cmake)

# A module whose only purpose is one reading: it registers a protocol another module already owns,
# which ExecutorManager::registerExecutorFactory refuses in every build. It is added beside the test
# channel and not in CAMEL_ALL_MODULES, so it is not one of the language's modules and no program is
# written that imports it by accident.
add_camel_module(NAME dup_probe SOURCES module.cpp)

# The registration table, generated from the CAMEL_EXECUTOR_FACTORY macros in this directory
# by scripts/gen-registrations.mjs; the load entry calls it.
target_sources(dup_probe_cmo_objects PRIVATE registrations.gen.cpp)
