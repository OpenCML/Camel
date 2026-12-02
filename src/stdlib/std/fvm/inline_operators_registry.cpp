// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * This file is the fast VM's operator registry: it is the one place in the back end that spells
 * the name of an operator, and it says beside each name which instruction the bytecode runs it as.
 *
 * A compile asks `inlineOperatorsByOperId()` and decides by OperId; it never holds a name. Keeping
 * the two together here is what makes the population readable as a whole -- the instruction set on
 * one side, the names that reach it on the other -- and it is why the names are not repeated at
 * each reader of the table.
 *
 * The URI is the built-in name the operator table publishes (`:op/add_i`, `:struct/len_arr`, ...);
 * the ids are interned from it on the first call and live as long as the process does.
 */

#include "inline_operators_registry.h"

#include "camel/core/operator_table.h"

#include <string_view>

namespace camel::fvm {
namespace {

/// The table as it is written: the operator's name, and the instruction that runs it.
const std::unordered_map<std::string_view, OpCode> &inlineOperatorsByUri() {
    static const std::unordered_map<std::string_view, OpCode> byUri = {
        {":op/add_i", OpCode::IADD},      {":op/add_l", OpCode::LADD},
        {":op/add_f", OpCode::FADD},      {":op/add_d", OpCode::DADD},

        {":op/sub_i", OpCode::ISUB},      {":op/sub_l", OpCode::LSUB},
        {":op/sub_f", OpCode::FSUB},      {":op/sub_d", OpCode::DSUB},

        {":op/mul_i", OpCode::IMUL},      {":op/mul_l", OpCode::LMUL},
        {":op/mul_f", OpCode::FMUL},      {":op/mul_d", OpCode::DMUL},

        {":op/div_i", OpCode::IDIV},      {":op/div_l", OpCode::LDIV},
        {":op/div_f", OpCode::FDIV},      {":op/div_d", OpCode::DDIV},

        {":op/mod_i", OpCode::IMOD},      {":op/mod_l", OpCode::LMOD},

        {":op/lt_i", OpCode::ILT},        {":op/lt_l", OpCode::LLT},
        {":op/lt_f", OpCode::FLT},        {":op/lt_d", OpCode::DLT},

        {":op/gt_i", OpCode::IGT},        {":op/gt_l", OpCode::LGT},
        {":op/gt_f", OpCode::FGT},        {":op/gt_d", OpCode::DGT},

        {":op/eq_i", OpCode::IEQ},        {":op/eq_l", OpCode::LEQ},
        {":op/eq_f", OpCode::FEQ},        {":op/eq_d", OpCode::DEQ},

        {":op/le_i", OpCode::ILE},        {":op/le_l", OpCode::LLE},
        {":op/le_f", OpCode::FLE},        {":op/le_d", OpCode::DLE},

        {":op/ge_i", OpCode::IGE},        {":op/ge_l", OpCode::LGE},
        {":op/ge_f", OpCode::FGE},        {":op/ge_d", OpCode::DGE},

        {":struct/len_arr", OpCode::LEN},
    };
    return byUri;
}

} // namespace

const std::unordered_map<camel::core::OperId, OpCode> &inlineOperatorsByOperId() {
    static const std::unordered_map<camel::core::OperId, OpCode> byId = [] {
        std::unordered_map<camel::core::OperId, OpCode> ids;
        ids.reserve(inlineOperatorsByUri().size());
        for (const auto &[uri, code] : inlineOperatorsByUri()) {
            ids.emplace(camel::core::OperatorTable::instance().intern(uri), code);
        }
        return ids;
    }();
    return byId;
}

} // namespace camel::fvm