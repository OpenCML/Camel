# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT
include(${PROJECT_SOURCE_DIR}/cmake/camel_module.cmake)
add_camel_module(
  NAME transforms
  SOURCES
    module.cpp
    first_with_as_param_operator.cpp
    jvp.cpp
    jvp_operator.cpp
    lift.cpp
    lift_shape.cpp
    named_refusals.cpp
    node_order.cpp
    loop_to_each.cpp
    reinterp_operator.cpp
    reinterp_walk.cpp
    refusal_text.cpp
    rule_expand.cpp
    fold_loop.cpp
    split.cpp
    split_loop_cut.cpp
    split_operator.cpp
    split_reverse.cpp
    split_recursion.cpp
    tail_loop.cpp
    transpose/walk.cpp
    transpose/closure_expand.cpp
    transpose/cotangent.cpp
    transpose/entry.cpp
    transpose/reverse_rule.cpp
    transpose/rules.cpp
    transpose/signature.cpp
    transpose/walkmachinery.cpp
    transpose/members/access.cpp
    transpose/members/pick.cpp
    transpose/members/call_func.cpp
    transpose/members/cast_copy.cpp
    transpose/members/data.cpp
    transpose/members/each.cpp
    transpose/members/fill.cpp
    transpose/members/gate.cpp
    transpose/members/loop.cpp
    transpose/members/oper.cpp
    transpose/members/port.cpp
    transpose_operator.cpp
    vmap.cpp
    vmap_operator.cpp
  COMPILER
)

# The registration table, generated from the CAMEL_EXECUTOR_FACTORY macros in this directory
# by scripts/gen-registrations.mjs; the load entry calls it.
target_sources(transforms_cmo_objects PRIVATE registrations.gen.cpp)
