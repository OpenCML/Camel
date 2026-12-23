// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "named_refusals.h"

#include "camel/core/operator_table.h"
#include "camel/core/sequence_use.h"
#include "camel/facts/facts.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/program.h"
#include "camel/runtime/stream_constructs.h"
#include "camel/runtime/terminal_readers.h"

#include <string>

namespace camel::transforms {

namespace {

using camel::runtime::EachJoin;
using camel::runtime::gc_node_ref_t;
using camel::runtime::GCGraph;
using camel::runtime::GCNode;
using camel::runtime::GCNodeKind;
using camel::runtime::Program;

/// `each arrived`: the rounds' answers are listed in the order they finish, so a position in the
/// value names no position in the iteration space and the transform cannot pair a round's answer
/// with its direction.
WalkStop eachArrived(const GCGraph &function, gc_node_ref_t ref) {
    WalkStop stop;
    stop.origin    = function.nodeOrigin(ref);
    stop.construct = "an `each arrived` comprehension";
    stop.why       = "its value lists the rounds' answers in the order they finish, not by their "
                     "positions in the iteration space, and a transform pairs a round's answer "
                     "with its direction by position; write the repetition as a positional `each` "
                     "or a `loop` first";
    return stop;
}

/// `->first`: the reader answers only the first position and stops, while a transform reads the
/// whole sequence a repetition delivers.
WalkStop firstRead(const GCGraph &function, gc_node_ref_t ref) {
    WalkStop stop;
    stop.origin    = function.nodeOrigin(ref);
    stop.construct = "a `->first` read";
    stop.why       = "the reader asks only for the first position of a sequence and stops there, "
                     "while a transform reads the whole sequence a repetition delivers; return "
                     "the sequence from the transformed function and take its first position "
                     "outside it";
    return stop;
}

/// The stream construct's own words, with the pass that removes it named: the same sentence `jvp`
/// has always printed, so a reader matching on it finds a stream refusal whatever transform asked.
WalkStop stream(
    const GCGraph &function, const camel::runtime::StreamConstruct &found,
    StreamQuestion question) {
    WalkStop stop;
    stop.origin    = function.nodeOrigin(found.node);
    stop.construct = found.construct;
    stop.why       = question == StreamQuestion::Derivative
                         ? "the stream is not fused: run the function through `opt::fuse` (or "
                           "`std::opt`) first; a derivative reads only fused streams (streams note "
                           "2.10/R7)"
                         : "the stream is not fused: run the function through `opt::fuse` (or "
                           "`std::opt`) first; a transform reads only fused streams (streams note "
                           "2.10/R7)";
    return stop;
}

/// The sequence question a call node asks, read the way the terminal-reader classification reads
/// it (`terminal_readers.h`): an operator states it on its record, a function with a body on its
/// program fact, and nothing is read from a callee's name.
camel::core::SequenceUse callSequenceUse(
    const GCGraph &function, const Program *program, camel::facts::ProgramScope *scope,
    const GCNode &node, gc_node_ref_t ref) {
    if (node.kind == GCNodeKind::Oper) {
        const auto *oper = function.nodeBodyAs<camel::runtime::GCOperBody>(ref);
        return oper != nullptr ? camel::core::OperatorTable::instance().sequenceUseOf(oper->oper)
                               : camel::core::SequenceUse::None;
    }
    if (node.kind == GCNodeKind::Func && program != nullptr && scope != nullptr && *scope) {
        const GCGraph *callee = program->calleeOf(program->tableForGraph(function), function, ref);
        if (callee != nullptr) {
            return scope->sequenceUseOf(*callee).value_or(camel::core::SequenceUse::None);
        }
    }
    return camel::core::SequenceUse::None;
}

} // namespace

std::optional<WalkStop> firstNamedRefusal(
    const GCGraph &function, const Program *program, camel::facts::Store *store,
    StreamQuestion streamQuestion) {
    // One program scope pinned for the whole scan: a `core.sequenceUse` question is a program fact
    // and is solved once, not once per call node. The scope ends before the stream question, which
    // pins its own (`firstStreamConstructForDerivative`), so the two scopes never overlap.
    {
        std::optional<camel::facts::ProgramScope> scope;
        if (store != nullptr && program != nullptr) {
            scope.emplace(store->beginProgramScope(function));
        }
        for (gc_node_ref_t ref = 0; ref < function.nodeCount(); ++ref) {
            const GCNode *node = function.node(ref);
            if (node == nullptr || node->kind == GCNodeKind::Dead) {
                continue;
            }
            if (node->kind == GCNodeKind::Each &&
                function.eachBodyOf(ref).join == EachJoin::Arrived) {
                return eachArrived(function, ref);
            }
            if (node->kind == GCNodeKind::Oper || node->kind == GCNodeKind::Func) {
                const camel::core::SequenceUse use =
                    callSequenceUse(function, program, scope ? &*scope : nullptr, *node, ref);
                if (use == camel::core::SequenceUse::First) {
                    return firstRead(function, ref);
                }
            }
        }
    }
    const camel::runtime::StreamConstruct found =
        streamQuestion == StreamQuestion::Derivative
            ? camel::runtime::firstStreamConstructForDerivative(function, program, store)
            : camel::runtime::firstStreamConstruct(function);
    if (found.found()) {
        return stream(function, found, streamQuestion);
    }
    return std::nullopt;
}

} // namespace camel::transforms