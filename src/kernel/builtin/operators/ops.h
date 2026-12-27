// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/core/operator.h"
#include "camel/core/rtdata/equality.h"
#include "camel/core/type.h"

slot_t __builtin__assn__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);

template <typename T>
slot_t __builtin__lt__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx) {
    T lhs = norm.get<T>(0);
    T rhs = norm.get<T>(1);
    return toSlot(Bool(lhs < rhs));
}

template <typename T>
slot_t __builtin__le__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx) {
    T lhs = norm.get<T>(0);
    T rhs = norm.get<T>(1);
    return toSlot(Bool(lhs <= rhs));
}

template <typename T>
slot_t __builtin__gt__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx) {
    T lhs = norm.get<T>(0);
    T rhs = norm.get<T>(1);
    return toSlot(Bool(lhs > rhs));
}

template <typename T>
slot_t __builtin__ge__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx) {
    T lhs = norm.get<T>(0);
    T rhs = norm.get<T>(1);
    return toSlot(Bool(lhs >= rhs));
}

slot_t __builtin__lt_s__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __builtin__le_s__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __builtin__gt_s__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __builtin__ge_s__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);

slot_t __builtin__eq__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __builtin__ne__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);

slot_t __builtin__and__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __builtin__or__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);

slot_t __builtin__add_ii__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __builtin__add_ll__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __builtin__add_int__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __builtin__add_ff__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __builtin__add_dd__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __builtin__add_ss__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __builtin__add_cc__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __builtin__add_zz__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);

slot_t __builtin__sub_ii__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __builtin__sub_ll__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __builtin__sub_int__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __builtin__sub_ff__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __builtin__sub_dd__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __builtin__sub_cc__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __builtin__sub_zz__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);

slot_t __builtin__mul_cc__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __builtin__mul_zz__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __builtin__div_cc__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __builtin__div_zz__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __builtin__neg_c__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __builtin__neg_z__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);

slot_t __builtin__pow_c__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __builtin__pow_z__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);

slot_t __builtin__mul__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);

slot_t __builtin__div_f__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __builtin__div_d__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __builtin__div__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);

slot_t __builtin__mod__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);

slot_t __builtin__pow__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);

slot_t __builtin__idx__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);

slot_t __builtin__not__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __builtin__neg__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __builtin__inv__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
