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
        {"std:op/add_i", OpCode::IADD},      {"std:op/add_l", OpCode::LADD},
        {"std:op/add_f", OpCode::FADD},      {"std:op/add_d", OpCode::DADD},

        {"std:op/sub_i", OpCode::ISUB},      {"std:op/sub_l", OpCode::LSUB},
        {"std:op/sub_f", OpCode::FSUB},      {"std:op/sub_d", OpCode::DSUB},

        {"std:op/mul_i", OpCode::IMUL},      {"std:op/mul_l", OpCode::LMUL},
        {"std:op/mul_f", OpCode::FMUL},      {"std:op/mul_d", OpCode::DMUL},

        {"std:op/div_i", OpCode::IDIV},      {"std:op/div_l", OpCode::LDIV},
        {"std:op/div_f", OpCode::FDIV},      {"std:op/div_d", OpCode::DDIV},

        {"std:op/mod_i", OpCode::IMOD},      {"std:op/mod_l", OpCode::LMOD},

        {"std:op/lt_i", OpCode::ILT},        {"std:op/lt_l", OpCode::LLT},
        {"std:op/lt_f", OpCode::FLT},        {"std:op/lt_d", OpCode::DLT},

        {"std:op/gt_i", OpCode::IGT},        {"std:op/gt_l", OpCode::LGT},
        {"std:op/gt_f", OpCode::FGT},        {"std:op/gt_d", OpCode::DGT},

        {"std:op/eq_i", OpCode::IEQ},        {"std:op/eq_l", OpCode::LEQ},
        {"std:op/eq_f", OpCode::FEQ},        {"std:op/eq_d", OpCode::DEQ},

        {"std:op/le_i", OpCode::ILE},        {"std:op/le_l", OpCode::LLE},
        {"std:op/le_f", OpCode::FLE},        {"std:op/le_d", OpCode::DLE},

        {"std:op/ge_i", OpCode::IGE},        {"std:op/ge_l", OpCode::LGE},
        {"std:op/ge_f", OpCode::FGE},        {"std:op/ge_d", OpCode::DGE},

        {"std:struct/len_arr", OpCode::LEN},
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