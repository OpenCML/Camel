// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The lift pairs: an operator whose value is a function, and the operator that lifts it.
 *
 * The lift of `transpose(v)`, `first_with_as_param(v)` and `split_transpose(v)` is not the operator
 * applied to the lift of `v`: it reads the code the function value was made from (nested-transforms
 * 2.4, 2.5). The pass that writes the lift reads the lifted operator of the primal in front of it,
 * and the cut that reads lifted code reads the primal of the lifted operator in front of it. Both
 * ask this one table -- one pair per primal and lift, both directions -- and both ask by the id the
 * operator table gave the operator, the id the `OPER` node carries, never by comparing URI text
 * (`docs/design/operators/record.cn.md` 3: a pass reads the operator the node records, not its
 * name), so the two directions cannot drift apart. The ids are interned on first use, the same
 * interning a node of either operator makes; operator ids live for the process, as the table's
 * entries do.
 */

#pragma once

#include "camel/core/oper_id.h"
#include "camel/core/operator_table.h"

#include <optional>
#include <string_view>
#include <vector>

namespace camel::transforms {

/// Which operator of the module a pair names: the transpose lift carries the transposed code, the
/// other two lift the code they are handed (and the cut reads them back the same way).
enum class LiftedOperatorKind {
    Transpose,
    FirstWithAsParam,
    SplitTranspose,
};

struct LiftedOperatorPair {
    camel::core::OperId primal = camel::core::kNoOper;
    camel::core::OperId lifted = camel::core::kNoOper;
    LiftedOperatorKind kind    = LiftedOperatorKind::Transpose;
};

/// The table: each primal operator beside the operator that lifts it, with the kind of pair.
inline const std::vector<LiftedOperatorPair> &liftedOperatorPairs() {
    static const std::vector<LiftedOperatorPair> pairs = [] {
        auto &table     = camel::core::OperatorTable::instance();
        const auto idOf = [&table](std::string_view uri) { return table.intern(uri); };
        return std::vector<LiftedOperatorPair>{
            {idOf("transforms:transpose"),
             idOf("transforms:lift_transpose"),
             LiftedOperatorKind::Transpose},
            {idOf("transforms:first_with_as_param"),
             idOf("transforms:lift_first_with_as_param"),
             LiftedOperatorKind::FirstWithAsParam},
            {idOf("transforms:split_transpose"),
             idOf("transforms:lift_split_transpose"),
             LiftedOperatorKind::SplitTranspose},
        };
    }();
    return pairs;
}

/// The pair of a kind: the primal and the operator that lifts it.
inline LiftedOperatorPair liftedOperatorPair(LiftedOperatorKind kind) {
    for (const LiftedOperatorPair &pair : liftedOperatorPairs()) {
        if (pair.kind == kind) {
            return pair;
        }
    }
    return LiftedOperatorPair{};
}

/// The primal operator of one kind of pair (`transpose`, `first_with_as_param`, `split_transpose`).
inline camel::core::OperId primalOperator(LiftedOperatorKind kind) {
    return liftedOperatorPair(kind).primal;
}

/// The pair whose primal is `oper`: the operator is a primal whose lift is a different operator.
/// Empty for a lift, for an operator outside the table, and for `kNoOper` -- a lifted operator is
/// never a primal to lift again.
inline std::optional<LiftedOperatorPair> liftPairOfPrimal(camel::core::OperId oper) {
    if (oper == camel::core::kNoOper) {
        return std::nullopt;
    }
    for (const LiftedOperatorPair &pair : liftedOperatorPairs()) {
        if (pair.primal == oper) {
            return pair;
        }
    }
    return std::nullopt;
}

/// The pair whose lift is `oper`: the operator is the lift of a primal. Empty for a primal, for an
/// operator outside the table, and for `kNoOper`.
inline std::optional<LiftedOperatorPair> liftPairOfLifted(camel::core::OperId oper) {
    if (oper == camel::core::kNoOper) {
        return std::nullopt;
    }
    for (const LiftedOperatorPair &pair : liftedOperatorPairs()) {
        if (pair.lifted == oper) {
            return pair;
        }
    }
    return std::nullopt;
}

} // namespace camel::transforms
