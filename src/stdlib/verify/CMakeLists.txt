# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

# The translation layer of the rule verifier (docs/design/rewrite/plan-verification.cn.md). It is
# not a Camel module: it registers no operator and declares nothing in stdlib, so it is not a .cmo.
# It hands its sources to whoever adds this directory, and says that it was added: the module that
# uses those sources adds the directory itself when a subset build (`-DCAMEL_MODULES=rewrite`)
# does not, and the mark is what keeps that second add from happening. The sources are compiled as
# part of that module, so they get its include roots. Further files beside translate.cpp (the
# floating theory, the licences as premises) belong in this list.
set(CAMEL_VERIFY_SOURCES
  ${CMAKE_CURRENT_SOURCE_DIR}/translate.cpp
  PARENT_SCOPE)
set_property(GLOBAL PROPERTY CAMEL_VERIFY_ADDED TRUE)