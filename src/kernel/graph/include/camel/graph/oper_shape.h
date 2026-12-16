// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Which of the four operations a node performs, read from the operator's record.
 *
 * These are the kernel's answers. The shape is a property the operator is registered with
 * (`camel/core/oper_shape.h`, `Record::shape`), so a kernel reader asks the record and never the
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
 *
 * The header lives in the graph layer with the kinds and records it reads; its namespace stays
 * `camel::runtime` until a later rename (docs/technical/12_namespace_convention.md). The one
 * question that reads the graph's nodes, `shapeOfOperation`, is out of line in
 * `runtime/oper_shape.cpp`, so this header names `GCGraph` without holding its definition.
 */

#pragma once

#include <string_view>

#include "camel/core/oper_shape.h"
#include "camel/core/operator_table.h"
#include "camel/graph/node_kind.h"
#include "camel/graph/stored_kind_name.h"
#include "camel/ops/operator_record.h"

namespace camel::runtime {

class GCGraph;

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

/// The word a dump or a refusal prints for a node kind **as the record stores it**.
///
/// The ten live kinds' words are the graph layer's one definition
/// (`camel/graph/stored_kind_name.h`); this function adds the one word the stored reading has and
/// the view's does not. It is the stored kind's name and not the view's: `Dead` is a place taken
/// out, which the view answers `Data` for (`node_kind_table.h` states the correspondence), and a
/// dump that printed `DATA` for it would lose the one reading the stored kind still carries.
///
/// Empty for a value outside the live kinds -- the numbers a removed kind was given (2, 3, 4, 5,
/// 7, 12, 14) included, because a graph an older build encoded may still hold one and a refusal
/// that printed its own word for it printed the same word before this table moved. A dump that
/// needs its own word for a kind says so itself ("?" / "UNKNOWN" / "NODE"), since that word is the
/// dump's and not the kind's.
inline std::string_view storedKindName(camel::runtime::GCNodeKind kind) noexcept {
    if (kind == camel::runtime::GCNodeKind::Dead) {
        return "DEAD";
    }
    return camel::graph::liveKindName(kind);
}

/// The shape of the **operation** `ref` performs: the operator an OPER node names, None for every
/// other node. This is the one to ask when what a node does decides what the reader does with it
/// -- a classification, an analysis, a plan, an escape or alias verdict. It says which operation a
/// node is, not how its operands are laid out: a reader about to take a construction's template and
/// values or a member read's place out of the operands asks `fillPayloadOf` / `memberReadOf`
/// (camel/runtime/node_operator.h), which also say whether the call has the declared shape.
OperShape shapeOfOperation(const GCGraph &graph, gc_node_ref_t ref) noexcept;

} // namespace camel::runtime