// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * What a call of a closure transposes as: the closure's **code with its captures as leading
 * parameters** (design doc `skeleton.cn.md` 6.1, 2.5).
 *
 * A closure value carries two things the graph model keeps apart: the code graph, and the captured
 * values its closure tuple holds. Calling the value -- directly (`let h = f; h(x)`), through a
 * function value handed as a `with` argument (`map(f')`), or by calling the code with its captures
 * as extra arguments -- is one rule: the call is a call of the code with the captures as *extra
 * leading arguments*, and the code's own parameters follow them. This header answers, for the two
 * shapes a transposition meets (a `Bind` value the call takes as its callee, and a `Bind` value
 * the call hands a by-name callee as an argument), the graph that call is a call of: a copy of the
 * code with one additional leading ordinary parameter per capture, in capture order, and with the
 * captures' ports removed from the closure / trailing `with` list. There is one rule and it is
 * written once here; every call site reads the graph it answers.
 *
 * The graph is built in a group of its own, over the program the walk is reading: the transposed
 * member of that graph is a member of the walk's own group (built where every callee's member is
 * built, `buildTransposeMember`), and this graph is only the source it is built from. A source
 * whose reading is not the ordinary one (a lifted graph, `lineage`) is refused by name: the lift
 * law's reading of its parameters is a different signature, and a copy that dropped the record
 * would transpose a different function than the one the caller wrote (`rule 12.1`, refuse by name
 * rather than a wrong derivative).
 */

#pragma once

#include "walk.h"

#include <memory>
#include <string>

namespace camel::transforms {

/// The expanded graph of one closure code, owned by the cache the transpose state carries so that
/// the probe rounds and the member that follows read the same graph (and the requirements entry
/// that names it is one entry).
struct ClosureExpansion {
    /// The expanded graph: the code with the captures as its leading ordinary parameters.
    rt::GCGraph *graph = nullptr;
    /// The program that holds `graph`; the walk reads the code's names there (`state.program`).
    const rt::Program *program = nullptr;
    /// The types of the leading capture parameters, in capture order.
    std::vector<Type *> captures;
    /// The group the graph was encoded in: it owns `graph` and `program`.
    std::unique_ptr<rt::GraphDraftGroup> group;
};

/// The graphs one transpose expanded, shared by its probes (`TransposeState::expansions`).
struct ExpansionCache;
std::shared_ptr<ExpansionCache> makeExpansionCache();

/// The expanded graph of the closure code `code` with `captures` captured values. The capture
/// ports are the code's closure ports when it has that many, and otherwise the ports past its
/// declared `with` parameters (a code that was parameterized by a direct call, whose captures
/// travel as trailing `with` arguments). Answers nullptr and sets `why` to the refusal's reason
/// word when the code cannot be expanded (a lifted code, a code whose captures are not named by any
/// port, or a code that calls itself -- a recursive call names the code, not its expansion).
const ClosureExpansion *expandedClosureCode(
    TransposeState &state, const rt::GCGraph *code, size_t captures, std::string &why);

/// The expanded graph of a by-name callee one of whose parameters is the `Bind` value `bind`: the
/// callee with a leading ordinary parameter per capture of `bind`'s code, and its `with` parameter
/// at `slot` (`atWith`) or its ordinary parameter at `slot` (otherwise) replaced by a `Bind` of the
/// code over the new capture ports. Every node that read the replaced port now reads that `Bind`,
/// and the signature drops the parameter the `Bind` stood for.
const ClosureExpansion *expandedCalleeOverBind(
    TransposeState &state, const rt::GCGraph *callee, bool atWith, size_t slot,
    const rt::GCGraph *code, size_t captures, std::string &why);

} // namespace camel::transforms
