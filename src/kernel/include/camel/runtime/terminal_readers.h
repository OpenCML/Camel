// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The readers of a loop's delivered sequence. A loop hands its rounds on as an array or a stream;
 * a consumer that asks the last element, the round count, the emptiness or the first element is a
 * terminal reader, and a derivative can carry the final state through the cut instead of lifting
 * the whole sequence. The question is about what the reader does, not what it is called: a
 * body-less native operator states it on its record (`camel/core/sequence_use.h`), and a function
 * with a body gets it from its own graph as the program fact `core.sequenceUse`. Nothing is read
 * from the function's name.
 *
 * The answer is one function shared by the JVP lift and the stream refusal: a loop is terminal-read
 * when every use of every sequence component it delivers is a terminal reader (possibly behind a
 * gate or a member read that selects the component). A use that returns the sequence whole, passes
 * it to a loop or EACH, stores it, or calls a function that is not a terminal reader keeps it a
 * whole sequence.
 */

#pragma once

#include "camel/core/operator_table.h"
#include "camel/core/sequence_use.h"
#include "camel/facts/facts.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/node_operator.h"
#include "camel/runtime/program.h"
#include "camel/runtime/reachable.h"
#include "camel/runtime/stream_constructs.h"

#include <algorithm>
#include <vector>

namespace camel::runtime {

namespace terminal_readers_detail {

/// One program scope pinned for the whole question. A reader of a function's sequence-use fact
/// asks the program scope once, not once per call site; a program rooted at the entry covers every
/// function the graph reaches.
class SequenceFactReader {
  public:
    SequenceFactReader(const GCGraph *root, const Program *program, camel::facts::Store *store) {
        if (store == nullptr) {
            return;
        }
        if (root != nullptr) {
            scope_.emplace(store->beginProgramScope(*root));
        } else if (program != nullptr && program->root() != nullptr) {
            scope_.emplace(store->beginProgramScope(*program->root()));
        }
    }

    camel::core::SequenceUse of(const GCGraph &callee) const {
        if (!scope_ || !*scope_ || !scope_->covers(callee)) {
            return camel::core::SequenceUse::None;
        }
        return scope_->sequenceUseOf(callee).value_or(camel::core::SequenceUse::None);
    }

  private:
    std::optional<camel::facts::ProgramScope> scope_;
};

/// The operator or function call `ref` is, when it reads the sequence `value` as its first normal
/// input and asks one of the sequence questions. A call that passes the sequence as a default or
/// capture (a `with` input) is not such a reader: it uses the value as a value. A native reader
/// states its question on the operator record; a function with a body gets it from its graph
/// (`core.sequenceUse`). `calleeOf(graph, ref)` answers the graph a function call node names: the
/// Program's table for the reader that has one, the function value's own tables for the reader
/// that holds a value.
template <typename CalleeOf>
inline bool readsSequenceTerminallyWith(
    const GCGraph &graph, CalleeOf &&calleeOf, const SequenceFactReader &facts, gc_node_ref_t ref,
    gc_node_ref_t value) {
    const GCNode *node = graph.node(ref);
    if (node == nullptr || node->kind == GCNodeKind::Dead) {
        return false;
    }
    const auto norm = graph.normInputsOf(ref);
    if (norm.empty() || norm.front() != value) {
        return false;
    }
    for (gc_node_ref_t capture : graph.withInputsOf(ref)) {
        if (capture == value) {
            return false;
        }
    }
    if (node->kind == GCNodeKind::Oper) {
        const camel::core::OperId oper = payload_detail::operOf(graph, ref);
        return camel::core::OperatorTable::instance().sequenceUseOf(oper) !=
               camel::core::SequenceUse::None;
    }
    if (node->kind == GCNodeKind::Func) {
        const GCGraph *calleeGraph = calleeOf(graph, ref);
        return calleeGraph != nullptr && facts.of(*calleeGraph) != camel::core::SequenceUse::None;
    }
    return false;
}

inline bool readsSequenceTerminally(
    const GCGraph &graph, const Program *program, const SequenceFactReader &facts,
    gc_node_ref_t ref, gc_node_ref_t value) {
    return readsSequenceTerminallyWith(
        graph,
        [program](const GCGraph &at, gc_node_ref_t node) -> const GCGraph * {
            return program != nullptr ? program->calleeOf(program->tableForGraph(at), at, node)
                                      : nullptr;
        },
        facts,
        ref,
        value);
}

template <typename CalleeOf>
inline bool usesOfSequenceAreTerminalWith(
    const GCGraph &graph, CalleeOf &&calleeOf, const SequenceFactReader &facts, gc_node_ref_t value,
    bool &sawReader, unsigned depth) {
    if (depth > 64 || value == kInvalidNodeRef) {
        return false;
    }
    // Returning the sequence whole is a use of it, even though no node names the function's exit
    // as an input. A sequence that is also read by a terminal reader and handed back is not
    // terminal-read.
    if (valueBehindGates(graph, graph.exitNodeRef()) == value) {
        return false;
    }
    bool anyUse = false;
    for (gc_node_ref_t ref = 0; ref < graph.nodeCount(); ++ref) {
        const GCNode *node = graph.node(ref);
        if (node == nullptr || node->kind == GCNodeKind::Dead) {
            continue;
        }
        const auto norm      = graph.normInputsOf(ref);
        const auto with      = graph.withInputsOf(ref);
        const bool asNormal  = std::find(norm.begin(), norm.end(), value) != norm.end();
        const bool asCapture = std::find(with.begin(), with.end(), value) != with.end();
        if (!asNormal && !asCapture) {
            continue;
        }
        anyUse = true;
        if (asCapture) {
            return false;
        }
        if (readsSequenceTerminallyWith(graph, calleeOf, facts, ref, value)) {
            sawReader = true;
            continue;
        }
        // A gate forwards its input; a member read that selects a stream component of a tuple
        // forwards that component. Everything else (a branch, a loop or EACH input, a cast, a
        // call, a closure or an arithmetic use) consumes the sequence as a value.
        if (node->kind == GCNodeKind::Gate) {
            if (!usesOfSequenceAreTerminalWith(graph, calleeOf, facts, ref, sawReader, depth + 1)) {
                return false;
            }
            continue;
        }
        if (const auto read = memberReadOf(graph, ref);
            read.has_value() && read->kind == MemberKind::TupleIndex && read->value == value) {
            if (!usesOfSequenceAreTerminalWith(graph, calleeOf, facts, ref, sawReader, depth + 1)) {
                return false;
            }
            continue;
        }
        return false;
    }
    // No use at all is not a terminal read: a producer whose value nobody reads is still a
    // delivered stream a derivative has no rule for.
    return anyUse && sawReader;
}

inline bool usesOfSequenceAreTerminal(
    const GCGraph &graph, const Program *program, const SequenceFactReader &facts,
    gc_node_ref_t value, bool &sawReader, unsigned depth) {
    return usesOfSequenceAreTerminalWith(
        graph,
        [program](const GCGraph &at, gc_node_ref_t node) -> const GCGraph * {
            return program != nullptr ? program->calleeOf(program->tableForGraph(at), at, node)
                                      : nullptr;
        },
        facts,
        value,
        sawReader,
        depth);
}

/// Whether the loop `ref` is one whose delivered sequence is read only by terminal readers. Its
/// state components may be read freely; only the collection slots and stream components decide.
template <typename CalleeOf>
inline bool loopDeliveredSequenceIsTerminalWith(
    const GCGraph &graph, CalleeOf &&calleeOf, const SequenceFactReader &facts, gc_node_ref_t ref) {
    const GCNode *loop = graph.node(ref);
    if (loop == nullptr || loop->kind != GCNodeKind::Loop || loop->dataType() == nullptr) {
        return false;
    }
    const camel::core::type::Type *const valueType = loop->dataType();
    if (valueType->code() != camel::core::type::TypeCode::Tuple) {
        // A loop that delivers a stream has the stream as its value itself. Every use is a use of
        // the sequence; state reads after the loop are not a use of this value.
        bool sawReader = false;
        return usesOfSequenceAreTerminalWith(graph, calleeOf, facts, ref, sawReader, 0);
    }
    const auto *tuple            = static_cast<const camel::core::type::TupleType *>(valueType);
    const size_t parts           = tuple->size();
    const size_t collections     = std::min<size_t>(graph.loopCollectionCountOf(ref), parts);
    const size_t firstCollection = parts - collections;
    std::vector<size_t> sequenceComponents;
    for (size_t j = 0; j < parts; ++j) {
        const bool stream = tuple->typeAt(j) != nullptr &&
                            tuple->typeAt(j)->code() == camel::core::type::TypeCode::Stream;
        if (stream || j >= firstCollection) {
            sequenceComponents.push_back(j);
        }
    }
    if (sequenceComponents.empty()) {
        return false;
    }
    bool sawReader      = false;
    bool hasSequenceUse = false;
    for (gc_node_ref_t user = 0; user < graph.nodeCount(); ++user) {
        const GCNode *node = graph.node(user);
        if (node == nullptr || node->kind == GCNodeKind::Dead) {
            continue;
        }
        const auto norm      = graph.normInputsOf(user);
        const auto with      = graph.withInputsOf(user);
        const bool asNormal  = std::find(norm.begin(), norm.end(), ref) != norm.end();
        const bool asCapture = std::find(with.begin(), with.end(), ref) != with.end();
        if (!asNormal && !asCapture) {
            continue;
        }
        if (asCapture) {
            return false;
        }
        const auto read = memberReadOf(graph, user);
        if (!read.has_value() || read->kind != MemberKind::TupleIndex || read->value != ref ||
            read->place >= parts) {
            return false;
        }
        if (std::find(
                sequenceComponents.begin(),
                sequenceComponents.end(),
                static_cast<size_t>(read->place)) == sequenceComponents.end()) {
            // A state component's reader does not read the sequence.
            continue;
        }
        hasSequenceUse = true;
        if (!usesOfSequenceAreTerminalWith(graph, calleeOf, facts, user, sawReader, 0)) {
            return false;
        }
    }
    if (!hasSequenceUse || !sawReader) {
        return false;
    }
    return true;
}

inline bool loopDeliveredSequenceIsTerminal(
    const GCGraph &graph, const Program *program, const SequenceFactReader &facts,
    gc_node_ref_t ref) {
    return loopDeliveredSequenceIsTerminalWith(
        graph,
        [program](const GCGraph &at, gc_node_ref_t node) -> const GCGraph * {
            return program != nullptr ? program->calleeOf(program->tableForGraph(at), at, node)
                                      : nullptr;
        },
        facts,
        ref);
}

/// Whether `ref` is a stream value that comes from a loop whose delivered sequence is terminal
/// read. A gate or a member read that selects the stream component is the same value.
inline bool streamComesFromTerminalLoop(
    const GCGraph &graph, const std::vector<gc_node_ref_t> &terminalLoops, gc_node_ref_t ref,
    unsigned depth) {
    if (depth > 64 || ref == kInvalidNodeRef) {
        return false;
    }
    if (std::find(terminalLoops.begin(), terminalLoops.end(), ref) != terminalLoops.end()) {
        return true;
    }
    const GCNode *node = graph.node(ref);
    if (node == nullptr || node->kind == GCNodeKind::Dead || !holdsStreamValue(node->dataType())) {
        return false;
    }
    if (node->kind == GCNodeKind::Gate) {
        bool sawStreamSource = false;
        for (gc_node_ref_t input : graph.normInputsOf(ref)) {
            const GCNode *inputNode = graph.node(input);
            if (inputNode == nullptr || !holdsStreamValue(inputNode->dataType())) {
                continue;
            }
            sawStreamSource = true;
            if (!streamComesFromTerminalLoop(graph, terminalLoops, input, depth + 1)) {
                return false;
            }
        }
        return sawStreamSource;
    }
    if (const auto read = memberReadOf(graph, ref); read.has_value()) {
        return streamComesFromTerminalLoop(graph, terminalLoops, read->value, depth + 1);
    }
    return false;
}

} // namespace terminal_readers_detail

/// The first stream construct a derivative still cannot read, after the loops whose delivered
/// sequence is read only by terminal readers are left to the terminal-value lift. The answer has
/// the shape `firstStreamConstruct` has, so callers keep the same refusal and the same words; the
/// difference is only that a terminal-read loop is not the wall.
template <typename CalleeOf>
inline StreamConstruct firstStreamConstructForDerivativeWith(
    const GCGraph &graph, CalleeOf &&calleeOf, camel::facts::Store *store) {
    // The terminal-value lift for a stream-delivered loop is built with the terminal port the
    // stream's final state is read through. The loops below are the shared reader question; a
    // stream construct that does not come from one of them is still refused.
    constexpr bool kTerminalStreamLiftReady = true;
    if (!kTerminalStreamLiftReady) {
        return firstStreamConstruct(graph);
    }
    // The loop's graph pins the fact scope itself, so the reader needs no Program for its scope.
    terminal_readers_detail::SequenceFactReader facts(&graph, nullptr, store);
    std::vector<gc_node_ref_t> terminalLoops;
    for (gc_node_ref_t ref = 0; ref < graph.nodeCount(); ++ref) {
        const GCNode *node = graph.node(ref);
        if (node == nullptr || node->kind != GCNodeKind::Loop ||
            !holdsStreamValue(node->dataType())) {
            continue;
        }
        if (terminal_readers_detail::loopDeliveredSequenceIsTerminalWith(
                graph,
                calleeOf,
                facts,
                ref)) {
            terminalLoops.push_back(ref);
        }
    }
    StreamConstruct found;
    for (gc_node_ref_t ref = 0; ref < graph.nodeCount(); ++ref) {
        const GCNode *node = graph.node(ref);
        if (node == nullptr || node->kind == GCNodeKind::Dead ||
            !holdsStreamValue(node->dataType())) {
            continue;
        }
        if (terminal_readers_detail::streamComesFromTerminalLoop(graph, terminalLoops, ref, 0)) {
            continue;
        }
        found.node = ref;
        found.type = node->dataType();
        if (node->kind == GCNodeKind::Loop) {
            found.construct = "a stream-delivering loop";
        } else if (node->kind == GCNodeKind::Each) {
            found.construct = "a stream-delivering EACH";
        } else {
            found.construct = streamDeliveringConstruct(node->dataType());
        }
        return found;
    }
    for (gc_node_ref_t ref = 0; ref < graph.nodeCount(); ++ref) {
        const GCNode *node = graph.node(ref);
        if (node == nullptr || node->kind == GCNodeKind::Dead) {
            continue;
        }
        // A node an earlier pass skipped because its output was a stream is not an iteration
        // space or a consumer; the original check only asks nodes whose input is a stream.
        for (gc_node_ref_t input : graph.normInputsOf(ref)) {
            const GCNode *inputNode = graph.node(input);
            if (inputNode == nullptr || !holdsStreamValue(inputNode->dataType())) {
                continue;
            }
            if (terminal_readers_detail::streamComesFromTerminalLoop(
                    graph,
                    terminalLoops,
                    input,
                    0)) {
                continue;
            }
            found.node = ref;
            found.type = inputNode->dataType();
            if (node->kind == GCNodeKind::Loop) {
                found.construct = "a stream iteration space";
            } else if (node->kind == GCNodeKind::Each) {
                found.construct = "an EACH over a stream";
            } else {
                found.construct = "a stream value";
            }
            return found;
        }
    }
    return found;
}

/// The question for a function call node resolved through a Program's tables.
inline StreamConstruct firstStreamConstructForDerivative(
    const GCGraph &graph, const Program *program, camel::facts::Store *store) {
    return firstStreamConstructForDerivativeWith(
        graph,
        [program](const GCGraph &at, gc_node_ref_t node) -> const GCGraph * {
            return program != nullptr ? program->calleeOf(program->tableForGraph(at), at, node)
                                      : nullptr;
        },
        store);
}

/// The question for a function value: its call names resolve in the tables the value carries.
inline StreamConstruct firstStreamConstructForDerivative(
    const GCGraph &graph, const Function &function, camel::facts::Store *store) {
    return firstStreamConstructForDerivativeWith(
        graph,
        [&function](const GCGraph &at, gc_node_ref_t node) -> const GCGraph * {
            return camel::runtime::calleeOf(function, at, node);
        },
        store);
}

} // namespace camel::runtime