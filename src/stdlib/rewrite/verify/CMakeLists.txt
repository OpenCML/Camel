# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

# The translation layer of the rule verifier (docs/design/rewrite/plan-verification.cn.md). It is
# not a Camel module: it registers no operator and declares nothing in stdlib, so it is not a .cmo.
# It hangs inside the module that uses it and hands that module its sources: the rule verifier
# compiles translate.cpp as one of its own, so the file gets the module's include roots and the
# build has one more translation unit and no more targets. Further files beside translate.cpp (the
# floating theory, the licences as premises) belong in this list.
set(CAMEL_VERIFY_SOURCES
  ${CMAKE_CURRENT_SOURCE_DIR}/translate.cpp
  PARENT_SCOPE)