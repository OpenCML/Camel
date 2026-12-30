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
 * The answer is one function shared by the JVP lift, the stream refusal and the reverse pass's
 * seed: a loop is terminal-read when every use of every sequence component it delivers is a
 * terminal reader (possibly behind a gate or a member read that selects the component). A use
 * that returns the sequence whole, passes it to a loop or EACH, stores it, or calls a function
 * that is not a terminal reader keeps it a whole sequence.
 *
 * The walk is over a graph reader, not `GCGraph` alone: it asks for `node`, `nodeCount`,
 * `normInputsOf`, `withInputsOf`, the graph's exit (`exitNodeRef`), the collection slots of a
 * loop's value (`loopCollectionCountOf`), the static area (`staticSlots`) and a node's payload
 * (through `payload_detail` in node_operator.h). A frozen graph answers all of them and a draft
 * answers them too (`DraftGateReader`, draft.h), so the question is asked in the graph the loop
 * and its readers are in -- for a pass that works on a draft, that is the draft, not the graph
 * the draft was decoded from.
 *
 * The same question is asked with a narrower set of reader questions by a pass that carries the
 * final state: the reverse pass seeds a loop's state at the run's last round, where `last` and
 * `last_or` put the cotangent and the round count puts none. A `First` reader is a terminal reader
 * (its answer is one round, not the rounds whole) but that round is the first, which a seed at the
 * last round does not read, so it is left out (`loopDeliveredSequenceAsksLastOrCount`). A delivered
 * sequence nobody reads carries nothing, so it is in for that pass and not for the JVP lift, which
 * needs a reader to hang the terminal value on.
 */

#pragma once

#include "camel/core/operator_table.h"
#include "camel/core/sequence_use.h"
#include "camel/facts/facts.h"
#include "camel/runtime/each_body.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/node_operator.h"
#include "camel/runtime/program.h"
#include "camel/runtime/reachable.h"
#include "camel/runtime/stream_constructs.h"

#include <algorithm>
#include <functional>
#include <type_traits>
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

    /// A reader whose answers come from the caller's function table rather than from a program
    /// scope: the execution plan holds the sequence use of every callee its walk reaches
    /// (`CalleeSequenceUseOf`, exec_plan.h), so the plan asks it without a program in hand.
    explicit SequenceFactReader(std::function<camel::core::SequenceUse(const GCGraph &)> calleeUse)
        : calleeUse_(std::move(calleeUse)) {}

    camel::core::SequenceUse of(const GCGraph &callee) const {
        if (calleeUse_) {
            return calleeUse_(callee);
        }
        if (!scope_ || !*scope_ || !scope_->covers(callee)) {
            return camel::core::SequenceUse::None;
        }
        return scope_->sequenceUseOf(callee).value_or(camel::core::SequenceUse::None);
    }

  private:
    std::optional<camel::facts::ProgramScope> scope_;
    std::function<camel::core::SequenceUse(const GCGraph &)> calleeUse_;
};

/// Whether the walk was given a table to answer `calleeOf` with. A walk that has none (the test
/// helper rebuilding the tables of a graph it holds alone) cannot look inside a call: the call is
/// no reader it can name, rather than a call through an empty function.
template <typename CalleeOf> inline bool calleeTablePresent(const CalleeOf &calleeOf) {
    if constexpr (
        std::is_constructible_v<bool, std::remove_cv_t<std::remove_reference_t<CalleeOf>>>) {
        return static_cast<bool>(calleeOf);
    } else {
        static_cast<void>(calleeOf);
        return true;
    }
}

/// The operator or function call `ref` is, when it reads the sequence `value` as its first normal
/// input and asks one of the sequence questions. A call that passes the sequence as a default or
/// capture (a `with` input) is not such a reader: it uses the value as a value. A native reader
/// states its question on the operator record; a function with a body gets it from its graph
/// (`core.sequenceUse`). `calleeOf(graph, ref)` answers the graph a function call node names: the
/// Program's table for the reader that has one, the function value's own tables for the reader
/// that holds a value. `graph` is any graph reader the walk answers for (a frozen graph or a
/// draft; see the file comment). A walk without a callee table (`calleeTablePresent`) reads no
/// function call as a terminal reader.
template <typename Graph, typename CalleeOf>
inline camel::core::SequenceUse sequenceQuestionWith(
    const Graph &graph, CalleeOf &&calleeOf, const SequenceFactReader &facts, gc_node_ref_t ref,
    gc_node_ref_t value) {
    const auto *node = graph.node(ref);
    if (node == nullptr || payload_detail::kindOf(node) == GCNodeKind::Dead) {
        return camel::core::SequenceUse::None;
    }
    const auto norm = graph.normInputsOf(ref);
    if (norm.empty() || norm.front() != value) {
        return camel::core::SequenceUse::None;
    }
    for (gc_node_ref_t capture : graph.withInputsOf(ref)) {
        if (capture == value) {
            return camel::core::SequenceUse::None;
        }
    }
    if (payload_detail::kindOf(node) == GCNodeKind::Oper) {
        const camel::core::OperId oper = payload_detail::operOf(graph, ref);
        return camel::core::OperatorTable::instance().sequenceUseOf(oper);
    }
    if (payload_detail::kindOf(node) == GCNodeKind::Func) {
        // A walk without a callee table (the test helper rebuilding the tables of a graph alone)
        // has no answer for a call: it is not read as a terminal reader.
        const GCGraph *calleeGraph = calleeTablePresent(calleeOf) ? calleeOf(graph, ref) : nullptr;
        return calleeGraph != nullptr ? facts.of(*calleeGraph) : camel::core::SequenceUse::None;
    }
    return camel::core::SequenceUse::None;
}

template <typename Graph, typename CalleeOf>
inline bool readsSequenceTerminallyWith(
    const Graph &graph, CalleeOf &&calleeOf, const SequenceFactReader &facts, gc_node_ref_t ref,
    gc_node_ref_t value) {
    return sequenceQuestionWith(graph, calleeOf, facts, ref, value) !=
           camel::core::SequenceUse::None;
}

inline bool readsSequenceTerminally(
    const GCGraph &graph, const Program *program, const SequenceFactReader &facts,
    gc_node_ref_t ref, gc_node_ref_t value) {
    return readsSequenceTerminallyWith(
        graph,
        [program](const GCGraph &at, gc_node_ref_t node) -> const GCGraph * {
            return program != nullptr ? program->calleeOf(program->enclosingTable(at), at, node)
                                      : nullptr;
        },
        facts,
        ref,
        value);
}

/// A set of sequence questions: one bit per `SequenceUse`, as `1 << use`. A pass that needs a
/// reader to carry the sequence asks for every question (`kEverySequenceQuestion`); one that
/// carries the final state asks for the questions whose answer the final state can give
/// (`kLastRoundOrCountQuestions`): the last round (`last`, `last_or`) and the round count (the
/// emptiness is recorded as a count). A reader of the first round answers a round before the
/// final state, so a pass that seeds at the last round leaves it out.
inline constexpr std::uint8_t sequenceQuestion(camel::core::SequenceUse use) {
    return static_cast<std::uint8_t>(1u << static_cast<unsigned>(use));
}
inline constexpr std::uint8_t kEverySequenceQuestion =
    sequenceQuestion(camel::core::SequenceUse::Last) |
    sequenceQuestion(camel::core::SequenceUse::LastOr) |
    sequenceQuestion(camel::core::SequenceUse::Count) |
    sequenceQuestion(camel::core::SequenceUse::First);
inline constexpr std::uint8_t kLastRoundOrCountQuestions =
    sequenceQuestion(camel::core::SequenceUse::Last) |
    sequenceQuestion(camel::core::SequenceUse::LastOr) |
    sequenceQuestion(camel::core::SequenceUse::Count);
inline constexpr std::uint8_t kLastRoundQuestions =
    sequenceQuestion(camel::core::SequenceUse::Last) |
    sequenceQuestion(camel::core::SequenceUse::LastOr);

/// Whether every use of the sequence `value` is a terminal reader asking one of the questions in
/// `questions` (a bit per `SequenceUse`), through gates and member reads that forward a
/// component. `sawReader` says whether such a reader was seen; a value nobody reads passes with
/// `sawReader` false, so the caller says whether a delivered sequence without a reader counts.
/// `asked`, when given, collects the questions of the readers seen: the bool answer is "every
/// reader asks one of these", and `asked` answers "which questions were asked at all".
template <typename Graph, typename CalleeOf>
inline bool usesOfSequenceAreInWith(
    const Graph &graph, CalleeOf &&calleeOf, const SequenceFactReader &facts, gc_node_ref_t value,
    std::uint8_t questions, bool &sawReader, unsigned depth, std::uint8_t *asked = nullptr) {
    if (depth > 64 || value == kInvalidNodeRef) {
        return false;
    }
    // Returning the sequence whole is a use of it, even though no node names the function's exit
    // as an input. A sequence that is also read by a terminal reader and handed back is not
    // terminal-read.
    if (valueBehindGates(graph, graph.exitNodeRef()) == value) {
        return false;
    }
    for (gc_node_ref_t ref = 0; ref < graph.nodeCount(); ++ref) {
        const auto *node = graph.node(ref);
        if (node == nullptr || payload_detail::kindOf(node) == GCNodeKind::Dead) {
            continue;
        }
        const auto norm      = graph.normInputsOf(ref);
        const auto with      = graph.withInputsOf(ref);
        const bool asNormal  = std::find(norm.begin(), norm.end(), value) != norm.end();
        const bool asCapture = std::find(with.begin(), with.end(), value) != with.end();
        if (!asNormal && !asCapture) {
            continue;
        }
        if (asCapture) {
            return false;
        }
        const camel::core::SequenceUse question =
            sequenceQuestionWith(graph, calleeOf, facts, ref, value);
        if (question != camel::core::SequenceUse::None &&
            (sequenceQuestion(question) & questions) != 0) {
            sawReader = true;
            if (asked != nullptr) {
                *asked |= sequenceQuestion(question);
            }
            continue;
        }
        // A gate forwards its input; a member read that selects a stream component of a tuple
        // forwards that component. Everything else (a branch, a loop or EACH input, a cast, a
        // call, a closure or an arithmetic use) consumes the sequence as a value.
        if (payload_detail::kindOf(node) == GCNodeKind::Gate) {
            if (!usesOfSequenceAreInWith(
                    graph,
                    calleeOf,
                    facts,
                    ref,
                    questions,
                    sawReader,
                    depth + 1,
                    asked)) {
                return false;
            }
            continue;
        }
        if (const auto read = memberReadOf(graph, ref);
            read.has_value() && read->kind == MemberKind::TupleIndex && read->value == value) {
            if (!usesOfSequenceAreInWith(
                    graph,
                    calleeOf,
                    facts,
                    ref,
                    questions,
                    sawReader,
                    depth + 1,
                    asked)) {
                return false;
            }
            continue;
        }
        return false;
    }
    return true;
}

/// Every use of `value` is a terminal reader, and at least one is: no use at all is not a
/// terminal read (a producer whose value nobody reads is still a delivered stream a derivative
/// has no rule for).
template <typename Graph, typename CalleeOf>
inline bool usesOfSequenceAreTerminalWith(
    const Graph &graph, CalleeOf &&calleeOf, const SequenceFactReader &facts, gc_node_ref_t value,
    bool &sawReader, unsigned depth) {
    return usesOfSequenceAreInWith(
               graph,
               calleeOf,
               facts,
               value,
               kEverySequenceQuestion,
               sawReader,
               depth) &&
           sawReader;
}

inline bool usesOfSequenceAreTerminal(
    const GCGraph &graph, const Program *program, const SequenceFactReader &facts,
    gc_node_ref_t value, bool &sawReader, unsigned depth) {
    return usesOfSequenceAreTerminalWith(
        graph,
        [program](const GCGraph &at, gc_node_ref_t node) -> const GCGraph * {
            return program != nullptr ? program->calleeOf(program->enclosingTable(at), at, node)
                                      : nullptr;
        },
        facts,
        value,
        sawReader,
        depth);
}

/// Whether the loop `ref` is one whose delivered sequence is read only by terminal readers asking
/// one of the questions in `questions`. Its state components may be read freely; only the
/// collection slots and stream components decide. `requireReader` says whether a delivered
/// sequence nobody reads counts as terminal-read: for a pass that needs a reader it is not, for
/// one that carries nothing it is.
template <typename Graph, typename CalleeOf>
inline bool loopDeliveredSequenceIsReadWith(
    const Graph &graph, CalleeOf &&calleeOf, const SequenceFactReader &facts, gc_node_ref_t ref,
    std::uint8_t questions, bool requireReader, std::uint8_t *asked = nullptr) {
    const auto *loop = graph.node(ref);
    if (loop == nullptr || payload_detail::kindOf(loop) != GCNodeKind::Loop ||
        payload_detail::dataTypeOf(loop) == nullptr) {
        return false;
    }
    const camel::core::type::Type *const valueType = payload_detail::dataTypeOf(loop);
    if (valueType->code() != camel::core::type::TypeCode::Tuple) {
        // A loop that delivers a stream has the stream as its value itself. Every use is a use of
        // the sequence; state reads after the loop are not a use of this value.
        bool sawReader = false;
        return usesOfSequenceAreInWith(
                   graph,
                   calleeOf,
                   facts,
                   ref,
                   questions,
                   sawReader,
                   0,
                   asked) &&
               (!requireReader || sawReader);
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
        const auto *node = graph.node(user);
        if (node == nullptr || payload_detail::kindOf(node) == GCNodeKind::Dead) {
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
        if (!usesOfSequenceAreInWith(
                graph,
                calleeOf,
                facts,
                user,
                questions,
                sawReader,
                0,
                asked)) {
            return false;
        }
    }
    if (requireReader && (!hasSequenceUse || !sawReader)) {
        return false;
    }
    return true;
}

/// Whether the loop `ref` is one whose delivered sequence is read only by terminal readers. Its
/// state components may be read freely; only the collection slots and stream components decide.
template <typename Graph, typename CalleeOf>
inline bool loopDeliveredSequenceIsTerminalWith(
    const Graph &graph, CalleeOf &&calleeOf, const SequenceFactReader &facts, gc_node_ref_t ref) {
    return loopDeliveredSequenceIsReadWith(
        graph,
        calleeOf,
        facts,
        ref,
        kEverySequenceQuestion,
        true);
}

inline bool loopDeliveredSequenceIsTerminal(
    const GCGraph &graph, const Program *program, const SequenceFactReader &facts,
    gc_node_ref_t ref) {
    return loopDeliveredSequenceIsTerminalWith(
        graph,
        [program](const GCGraph &at, gc_node_ref_t node) -> const GCGraph * {
            return program != nullptr ? program->calleeOf(program->enclosingTable(at), at, node)
                                      : nullptr;
        },
        facts,
        ref);
}

/// Whether every reader of the loop `ref`'s delivered sequence asks the last round or the round
/// count (`kLastRoundOrCountQuestions`): the questions a pass that seeds the final state from the
/// run's last round can carry, since `last` and `last_or` put the cotangent at the last round and
/// the count has none to place. A `First` reader is a terminal reader too, but its cotangent
/// belongs at the first round, which the seed at the last round does not read: it is not one of
/// these questions, so a loop a reader of the first round reads is not last-round-read. A
/// delivered sequence nobody reads asks nothing and is last-round-read: there is nothing to carry.
template <typename Graph, typename CalleeOf>
inline bool loopDeliveredSequenceAsksLastOrCountWith(
    const Graph &graph, CalleeOf &&calleeOf, const SequenceFactReader &facts, gc_node_ref_t ref) {
    return loopDeliveredSequenceIsReadWith(
        graph,
        calleeOf,
        facts,
        ref,
        kLastRoundOrCountQuestions,
        false);
}

inline bool loopDeliveredSequenceAsksLastOrCount(
    const GCGraph &graph, const Program *program, const SequenceFactReader &facts,
    gc_node_ref_t ref) {
    return loopDeliveredSequenceAsksLastOrCountWith(
        graph,
        [program](const GCGraph &at, gc_node_ref_t node) -> const GCGraph * {
            return program != nullptr ? program->calleeOf(program->enclosingTable(at), at, node)
                                      : nullptr;
        },
        facts,
        ref);
}

/// Whether any reader of the loop `ref`'s delivered sequence reads its last round (`last`,
/// `last_or`): the question a pass that seeds a state from the run's last round asks before it
/// takes the last round's cotangent. The other readers' questions are the caller's own
/// (`loopDeliveredSequenceAsksLastOrCount`): a count reader answers from the round count and
/// places no cotangent on the rounds, and a sequence nobody reads has none either, so neither
/// gives the seed a last round to read -- taking one anyway would read the last element of a run
/// of no rounds, and fault for a gradient nobody asked for. The answer is whether a reader asks
/// a last-round question; a reader that asks something else still answers none.
template <typename Graph, typename CalleeOf>
inline bool loopDeliveredSequenceIsReadAtLastWith(
    const Graph &graph, CalleeOf &&calleeOf, const SequenceFactReader &facts, gc_node_ref_t ref) {
    std::uint8_t asked  = 0;
    const bool terminal = loopDeliveredSequenceIsReadWith(
        graph,
        calleeOf,
        facts,
        ref,
        kLastRoundOrCountQuestions,
        false,
        &asked);
    return terminal && (asked & kLastRoundQuestions) != 0;
}

inline bool loopDeliveredSequenceIsReadAtLast(
    const GCGraph &graph, const Program *program, const SequenceFactReader &facts,
    gc_node_ref_t ref) {
    return loopDeliveredSequenceIsReadAtLastWith(
        graph,
        [program](const GCGraph &at, gc_node_ref_t node) -> const GCGraph * {
            return program != nullptr ? program->calleeOf(program->enclosingTable(at), at, node)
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
///
/// `loopsAreReadable` says the caller's derivative carries a delivered loop's sequence itself (a
/// run of the states after each round), so a loop that delivers a stream is not a wall for it even
/// when the consumer is not a terminal reader: `last`, `collect` and `fold` read the sequence, not
/// only its terminal. The reverse walk then decides which consumers it has a rule for and refuses
/// the rest at the call. Callers that do not carry the run leave this false.
template <typename CalleeOf>
inline StreamConstruct firstStreamConstructForDerivativeWith(
    const GCGraph &graph, CalleeOf &&calleeOf, camel::facts::Store *store,
    bool loopsAreReadable = false) {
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
    // A caller that carries the delivered sequence itself (the VJP run) also reads a loop whose
    // stream is handed to a function call (a sequence reader such as `fold`, or a reader this
    // derivative refuses at the call by name). It still does not read a stream that is itself the
    // iteration space of a loop or EACH in this graph: those stay the fusion wall, and are refused
    // as before (`grad_through_stream`).
    if (loopsAreReadable) {
        for (gc_node_ref_t ref = 0; ref < graph.nodeCount(); ++ref) {
            const GCNode *node = graph.node(ref);
            if (node == nullptr || node->kind != GCNodeKind::Loop ||
                !holdsStreamValue(node->dataType()) ||
                std::find(terminalLoops.begin(), terminalLoops.end(), ref) != terminalLoops.end()) {
                continue;
            }
            const std::vector<gc_node_ref_t> only{ref};
            bool iterationSpace = false;
            for (gc_node_ref_t user = 0; user < graph.nodeCount() && !iterationSpace; ++user) {
                const GCNode *userNode = graph.node(user);
                if (userNode == nullptr || userNode->kind == GCNodeKind::Dead ||
                    (userNode->kind != GCNodeKind::Loop && userNode->kind != GCNodeKind::Each)) {
                    continue;
                }
                for (gc_node_ref_t input : graph.normInputsOf(user)) {
                    const GCNode *inputNode = graph.node(input);
                    if (inputNode != nullptr && holdsStreamValue(inputNode->dataType()) &&
                        terminal_readers_detail::streamComesFromTerminalLoop(
                            graph,
                            only,
                            input,
                            0)) {
                        iterationSpace = true;
                        break;
                    }
                }
            }
            if (!iterationSpace) {
                terminalLoops.push_back(ref);
            }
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
    const GCGraph &graph, const Program *program, camel::facts::Store *store,
    bool loopsAreReadable = false) {
    return firstStreamConstructForDerivativeWith(
        graph,
        [program](const GCGraph &at, gc_node_ref_t node) -> const GCGraph * {
            return program != nullptr ? program->calleeOf(program->enclosingTable(at), at, node)
                                      : nullptr;
        },
        store,
        loopsAreReadable);
}

/// The question for a function value: its call names resolve in the tables the value carries, with
/// the program its graph belongs to named by `owner` where the caller knows it (a call that names a
/// graph id is answered from it, and a graph the value's table does not reach falls back to it).
inline StreamConstruct firstStreamConstructForDerivative(
    const GCGraph &graph, const Function &function, const Program *owner,
    camel::facts::Store *store, bool loopsAreReadable = false) {
    return firstStreamConstructForDerivativeWith(
        graph,
        [&function, owner](const GCGraph &at, gc_node_ref_t node) -> const GCGraph * {
            return camel::runtime::calleeOf(function, owner, at, node);
        },
        store,
        loopsAreReadable);
}

} // namespace camel::runtime