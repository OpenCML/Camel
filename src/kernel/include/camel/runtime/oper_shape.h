// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Which of the four operations a node performs, read from the operator's record.
 *
 * These are the kernel's answers. The shape is a property the operator is registered with
 * (`camel/ops/oper_shape.h`, `Record::shape`), so a kernel reader asks the record and never the
 * letters of a URI -- which is the one thing the operator table says a reader must not do (design
 * section 3.8, R10) -- and no table of names exists to drift from the registration that states it.
 *
 * `shapeOfOperation` answers *which of the four operations a node performs*: it reads the operator
 * record an OPER node names. A classification, an analysis and a plan ask this. It does not say how
 * the operands are laid out: a reader about to take a construction's template and values or a
 * member read's place out of the operands asks `fillPayloadOf` / `memberReadOf`
 * (`camel/runtime/node_operator.h`), which also say whether the call has the declared layout.
 *
 * What a back end *does* with one of the four -- the fast paths that run them and the emitted code
 * -- stays in the library (`camel/execute/shaped_operators.h`), where it has the implementations of
 * the four operators. The kernel only names the shape.
 *
 * `storedKindName` is here so the dumps do not each spell the kinds' names themselves. It names
 * the kind a record **stores** (`GCNodeKind`), which is why it keeps the word for a removed place:
 * the view answers `Data` there, and that word is the view's, not the stored kind's.
 */

#pragma once

#include <string_view>

#include "camel/core/operator_table.h"
#include "camel/ops/oper_shape.h"
#include "camel/ops/operator_record.h"
#include "camel/runtime/graph.h"

namespace camel::runtime {

using camel::ops::OperShape;

/// The shape the operator `id` states in its record, or None -- an operator that is not one of the
/// four, and one nobody declared anything about. Lock-free: the record is published once, at load
/// time and the id never moves; the table joins the id a node holds to the record's own id at
/// intern (`OperatorTable::recordOf`), so this asks nothing by URI text.
inline OperShape shapeOfOperator(camel::core::OperId id) noexcept {
    const camel::core::OperatorTable &table = camel::core::OperatorTable::instance();
    if (id == camel::core::kNoOper || id >= table.size()) {
        return OperShape::None;
    }
    const camel::ops::Record *record = table.recordOf(id);
    return record == nullptr ? OperShape::None : record->shape;
}

/// The word a dump or a refusal prints for a node kind **as the record stores it**, and the one
/// place it is written. Several dumps each kept their own copy of this table, which is one fact
/// stated several times: a reader that added a kind had to find all of them.
///
/// It is the stored kind's name and not the view's: `Dead` is a place taken out, which the view
/// answers `Data` for (`node_kind_table.h` states the correspondence), and a dump that printed
/// `DATA` for it would lose the one reading the stored kind still carries. The pairs are the ones
/// `kStoredKinds` lists; this table adds the words.
///
/// Empty for a value outside the enum. A dump that needs its own word for a kind says so itself
/// ("?" / "UNKNOWN" / "NODE"), since that word is the dump's and not the kind's.
inline std::string_view storedKindName(camel::runtime::GCNodeKind kind) noexcept {
    switch (kind) {
    case camel::runtime::GCNodeKind::Data:
        return "DATA";
    case camel::runtime::GCNodeKind::Port:
        return "PORT";
    case camel::runtime::GCNodeKind::Brch:
        return "BRCH";
    case camel::runtime::GCNodeKind::Call:
        return "CALL";
    case camel::runtime::GCNodeKind::Bind:
        return "BIND";
    case camel::runtime::GCNodeKind::Func:
        return "FUNC";
    case camel::runtime::GCNodeKind::Oper:
        return "OPER";
    case camel::runtime::GCNodeKind::Gate:
        return "GATE";
    case camel::runtime::GCNodeKind::Loop:
        return "LOOP";
    case camel::runtime::GCNodeKind::Each:
        return "EACH";
    case camel::runtime::GCNodeKind::Dead:
        return "DEAD";
    default:
        return {};
    }
}

/// The shape of the **operation** `ref` performs: the operator an OPER node names, None for every
/// other node. This is the one to ask when what a node does decides what the reader does with it
/// -- a classification, an analysis, a plan, an escape or alias verdict. It says which operation a
/// node is, not how its operands are laid out: a reader about to take a construction's template and
/// values or a member read's place out of the operands asks `fillPayloadOf` / `memberReadOf`
/// (camel/runtime/node_operator.h), which also say whether the call has the declared shape.
inline OperShape shapeOfOperation(const GCGraph &graph, gc_node_ref_t ref) noexcept {
    const GCNode *node = graph.node(ref);
    if (node == nullptr) {
        return OperShape::None;
    }
    if (node->kind != GCNodeKind::Oper || !node->hasPayload()) {
        return OperShape::None;
    }
    const auto *body = graph.nodeBodyAs<GCOperBody>(ref);
    return body == nullptr ? OperShape::None : shapeOfOperator(body->oper);
}

} // namespace camel::runtime