// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * A loop's cut: reading the loop the exit of a lifted graph is, and building the two loops that cut
 * it. This is the loop tier of `split` -- `split.cpp` keeps the straight-line and branch tiers and
 * the entry point, and asks `readLoopCut` and `cutLoopGraph` from here.
 */

#include "camel/core/operator_table.h"
#include "camel/core/tags.h"
#include "camel/core/tangent_space.h"
#include "camel/core/type/tree.h"
#include "camel/graph/graph_view.h"
#include "camel/runtime/node_operator_view.h"
#include "loop_pairs.h"
#include "refusal_readings.h"
#include "split_internal.h"
#include "transpose/signature.h"

#include "camel/core/operator_names.h"
#include "camel/runtime/program_hold.h"
#include <format>
#include <functional>

namespace camel::transforms {

bool loopsBehind(
    const rt::GCGraph *function, const rt::Program *program,
    const std::vector<gc_node_ref_t> &roots, const std::unordered_set<gc_node_ref_t> &excluded,
    std::ostream &os, std::vector<LoopCut> &loops, std::string &why, uint32_t allowedRegion);

bool planInnerLoops(
    const rt::GCGraph *function, const rt::Program *program, LoopCut &cut, std::ostream &os,
    std::string &why);

// ---------------------------------------------------------------------------------------------
// A loop's cut (design 4.2; design principles 4.3 and 12.1).
//
// The exit of a lifted loop is the LOOP node itself. A body that is not a loop answers with a tuple
// fill holding (value, tangent); a loop cannot, because its whole value *is* the state and `jvp`
// gives the loop the pair type and the body's state port the pair type -- so the value and the
// tangent leave the node together, as its two components. The cut therefore reads them off the
// node's type and makes two loops over the same rounds:
//
//   * the **forward half** runs the loop the program wrote -- the state alone -- and gives the node
//     one collection slot: one tuple per round, holding the values the backward half reads from
//     that round. The tape is the loop's value component 1, and it crosses the cut inside `lin`'s
//     closure like every other residual.
//   * the **backward half** is a loop that *iterates the tape*: one round per round the forward
//     half ran, the round's element being that round's residuals. Its state is the tangent; its
//     body is the tangent half of the lifted body with each read of a forward value replaced by the
//     tape element's member at that position. Iterating the tape is what makes the round pairing
//     right by construction -- round t consumes the element the forward half appended at round t --
//     and it needs no index operator, so `lin` stays an ordinary function of the tangents.
//
// Why this is the reverse-order reading the design asks for (4.2, 9.9, 4.3): `lin` is the
// *linearization*, so its own rounds run forward -- `dx` flows with the data. What must go
// backwards is the *transposed* walk, and the tape is what makes that possible: `transpose` walks
// `lin`'s rounds from the last to the first, reading the tape element that belongs to each round
// (4.3: 倒着走，逐轮取 `split` 留下的残差). The pairing that makes it *correct* rather than merely
// reversed is that each tape element is identified by its round number alone -- element t is the
// state and the reads of round t, and nothing else -- so the reverse walk reads residual t while
// holding the cotangent of turn t. A walk that read them in forward order would pair the cotangent
// of turn t with the state of a different turn; for a scalar state that happens to be invisible in
// the product (scalars commute), which is why the case that pins it is written over a state whose
// per-round maps do not commute, and why the number in that case is the one `grad` prints and not
// just the tangent `lin` prints.

/// The nodes of `region` that `root` reads, `root` among them, and the nodes outside the region it
/// reads. A loop's body is a region, not a data input, so the `Half` walk never reaches it -- but
/// the cut has to know what the region reads to say which values ride in the tape and which stay
/// invariants. Staying inside the region is the whole point: a node outside it is computed once,
/// before the loop, and a node inside it is computed once per round.
using JoinReader = std::function<bool(gc_node_ref_t, std::vector<gc_node_ref_t> &)>;

void regionClosure(
    const rt::GCGraph &owner, const camel::graph::GraphView &graph, uint32_t region,
    gc_node_ref_t root, std::unordered_set<gc_node_ref_t> &inside,
    std::vector<gc_node_ref_t> &outside, const JoinReader &joinReader = nullptr) {
    if (root >= graph.nodeSlotCount()) {
        return;
    }
    // A region's ports are the round's variables: they are read *inside* the round even though the
    // port node itself is recorded in the body (a port belongs to the graph, not to the region it
    // serves), so they are inside for this walk.
    const std::span<const gc_node_ref_t> ports = graph.regionParameters(region);
    const auto insideRegion                    = [&graph, region, ports](gc_node_ref_t ref) {
        return graph.regionOf(ref) == region ||
               std::find(ports.begin(), ports.end(), ref) != ports.end();
    };
    std::vector<gc_node_ref_t> stack{root};
    while (!stack.empty()) {
        const gc_node_ref_t ref = stack.back();
        stack.pop_back();
        if (!inside.insert(ref).second) {
            continue;
        }
        // A branch of the round is a leaf: its arms are regions of their own, and what crosses is
        // read from what the arms read outside themselves, not from the arms.
        std::vector<gc_node_ref_t> joinInputs;
        const bool isJoinLeaf =
            joinReader && graph.regionOf(ref) == region && joinReader(ref, joinInputs);
        // A read of a place of a tuple construction reads the member the construction lists there
        // and nothing else of it: the tangent beside a value is not read by the one who reads the
        // value.
        std::vector<gc_node_ref_t> reads;
        if (isJoinLeaf) {
            reads = joinInputs;
        } else {
            if (const auto read = memberReadOf(owner, ref);
                read.has_value() && read->kind == rt::MemberKind::TupleIndex) {
                if (const auto fill = fillPayloadOf(owner, read->value);
                    fill && fill->fillKind == rt::GCFillKind::Tuple) {
                    for (size_t i = 0; i < fill->values.size(); ++i) {
                        if (static_cast<size_t>(fill->slotOf(i)) == read->place) {
                            reads.push_back(fill->values[i]);
                        }
                    }
                }
            }
            if (reads.empty()) {
                reads = dataInputsOf(graph, ref);
            }
        }
        for (gc_node_ref_t input : reads) {
            // "the graph holds a place here" is `regionOf` answering a region: the face has no
            // separate record-or-not query, and its `regionOf` is the frozen graph's own
            // `nodeRegion` for every place the graph holds (a merge and a placeholder included), so
            // this is the same guard it was.
            if (input >= graph.nodeSlotCount() ||
                graph.regionOf(input) == camel::graph::kNoRegion) {
                continue;
            }
            if (insideRegion(input)) {
                if (!inside.contains(input)) {
                    stack.push_back(input);
                }
            } else if (std::find(outside.begin(), outside.end(), input) == outside.end()) {
                outside.push_back(input);
            }
        }
    }
}

bool readLoopStates(
    const rt::GCGraph *function, gc_node_ref_t loop, LoopCut &cut, std::string &why) {
    const camel::graph::GraphView &view = function->view();
    cut.loop                            = loop;
    const rt::GCNode *loopNode          = function->node(loop);
    cut.terminalRecord                  = loopNode != nullptr && loopNode->isTerminalRecord();
    cut.states.clear();
    cut.paired.clear();
    cut.bodyRegion                    = 0;
    cut.condRegion                    = 0;
    const camel::graph::LoopForm form = view.loopFormOf(loop);
    cut.body.kind                     = form.kind;
    cut.body.iterableForm             = form.iterableForm;
    cut.body.collectionCount          = form.collectionCount;
    cut.collected                     = 0;
    cut.collectedValue.clear();
    cut.collectedTangent.clear();
    cut.collectedValueArrayType.clear();
    cut.collectedTangentArrayType.clear();
    for (uint32_t region = 1; region < view.regionCount(); ++region) {
        const camel::graph::RegionRecord one = view.region(region);
        if (one.owner != loop) {
            continue;
        }
        if (one.kind == camel::graph::RegionKind::LoopCond) {
            cut.condRegion = region;
        } else if (one.kind == camel::graph::RegionKind::LoopBody) {
            cut.bodyRegion = region;
        }
    }
    if (cut.bodyRegion == 0) {
        why = "this loop has no body region, so there is nothing to cut";
        return false;
    }
    const bool iterates                                = camel::core::loopHasIterable(form.kind);
    const std::span<const camel::graph::NodeRef> ports = view.regionParameters(cut.bodyRegion);
    const size_t first                                 = iterates ? 1 : 0;
    if (ports.size() <= first) {
        why = "this loop carries no state";
        return false;
    }
    const size_t stateCount = ports.size() - first;
    // Whether this loop's collection slots are the values the lift collected and their tangents is
    // the loop's own answer, not the reader's guess: the lift wrote `tangent.pairs` on the loop it
    // built (`jvp`, `loop_pairs.h`), and where each value and its tangent sit is said once, there.
    // A loop without the mark is the program's own -- its slots are collections the program asked
    // for, and a cut's tape would have to be merged into one of them -- so it is left exactly as it
    // stands rather than halved: half of an even count is not a pair. The mark is what this reads;
    // the checks inside `loopPairsOf` are only that the mark and the loop agree.
    cut.collected = 0;
    if (cut.body.collectionCount != 0 && !cut.terminalRecord) {
        const std::optional<LoopPairs> pairs = loopPairsOf(
            function->nodeAttrs(loop),
            stateCount,
            view.typeOf(loop),
            cut.body.collectionCount,
            &why);
        if (!pairs.has_value()) {
            return false;
        }
        cut.collected = pairs->pairs;
    }
    std::span<const camel::graph::NodeRef> condPorts;
    if (cut.condRegion != 0) {
        condPorts = view.regionParameters(cut.condRegion);
        if (condPorts.size() != stateCount) {
            why = "the condition region does not take the loop's states one for one";
            return false;
        }
        cut.condResult = view.region(cut.condRegion).result;
        // The result may be a join (a condition that reads its machine through a branch): a node
        // the face does not report as one but the graph holds.
        if (cut.condResult == camel::graph::kNoNode || function->node(cut.condResult) == nullptr) {
            why = "the loop's condition region yields no value";
            return false;
        }
    }
    if (iterates) {
        cut.elementPort = ports[0];
        cut.elementType = view.contains(cut.elementPort)
                              ? const_cast<camel::core::type::Type *>(view.typeOf(cut.elementPort))
                              : nullptr;
        if (cut.elementType == nullptr) {
            why = "the loop's element has no type";
            return false;
        }
        // An element that is a pair (the loop walks an array and its tangents zipped): its two
        // projections are what the body reads, and the zip names the two arrays.
        const LiftedMember elementLift = liftedMemberOf(cut.elementType);
        const gc_node_ref_t zipped     = function->normInputsOf(loop).empty()
                                             ? rt::kInvalidNodeRef
                                             : function->normInputsOf(loop)[0];
        if (elementLift.value && zipped != rt::kInvalidNodeRef) {
            const rt::GCNode *zipNode = function->node(zipped);
            const auto *zipOper       = zipNode != nullptr && zipNode->kind == rt::GCNodeKind::Oper
                                            ? function->nodeBodyAs<rt::GCOperBody>(zipped)
                                            : nullptr;
            const std::span<const gc_node_ref_t> zipInputs = function->normInputsOf(zipped);
            if (zipOper == nullptr || zipOper->uri() != camel::core::uri::StructZip ||
                zipInputs.size() != 2) {
                why = "the loop's element is a pair and its array is not the zip of the values and "
                      "their tangents";
                return false;
            }
            cut.elementPaired      = true;
            cut.valueIterable      = zipInputs[0];
            cut.tangentIterable    = zipInputs[1];
            cut.elementValueType   = elementLift.forward;
            cut.elementTangentType = elementLift.tangent;
            for (const camel::graph::NodeRef ref : view.nodes()) {
                if (view.regionOf(ref) != cut.bodyRegion) {
                    continue;
                }
                const std::optional<MemberRead> read = memberReadOf(*function, ref);
                const std::span<const camel::graph::NodeRef> reads =
                    view.inputs(ref, camel::graph::PortGroup::Normal);
                if (!read.has_value() || read->kind != rt::MemberKind::TupleIndex ||
                    reads.size() != 1 || reads.front() != cut.elementPort) {
                    continue;
                }
                if (read->place == 0) {
                    cut.elementValue = ref;
                } else if (read->place == 1) {
                    cut.elementTangent = ref;
                }
            }
            if (cut.elementValue == rt::kInvalidNodeRef ||
                cut.elementTangent == rt::kInvalidNodeRef) {
                why = "the body does not read the element's two halves as projections of the "
                      "element port";
                return false;
            }
        }
    }
    const std::span<const gc_node_ref_t> inputs = function->normInputsOf(loop);
    if (inputs.size() != first + stateCount) {
        why = "the loop takes " + std::to_string(inputs.size()) + " inputs for " +
              std::to_string(stateCount) + " states";
        return false;
    }
    // What the body hands the next round: the pair of a one-state loop, the tuple of the states'
    // members otherwise, each member of a state that is a pair being the pair itself.
    // The body's result may be a gate: a statement of the body (a print among them) sits on the
    // order that hands the round's state on, and the gate forwards the value the body built. What
    // the cut reads is the value, so it looks through the gate; the statement stays where it was
    // written, in the forward half (`jvp` lifted the gate over the pair).
    const gc_node_ref_t sourceBodyResult = view.region(cut.bodyRegion).result;
    const gc_node_ref_t bodyResult = camel::runtime::valueBehindGates(*function, sourceBodyResult);
    if (bodyResult == camel::graph::kNoNode || !view.contains(bodyResult)) {
        why = "the loop's body yields no value";
        return false;
    }
    // The forward half rebuilds the gate the body waited behind, so the statement the round runs
    // stays in it (see `LoopCut::bodyGate`). A terminal record's gate also waits on the collection
    // the original loop writes, which the cut replaces with its tape: that wait names a node of
    // the function's own body, and the rebuild drops a wait whose node is not in the round's body
    // (`buildForward`) while the wait on the round's own statement is carried into the forward
    // body.
    if (sourceBodyResult != bodyResult) {
        cut.bodyGate = sourceBodyResult;
    }
    std::vector<gc_node_ref_t> members;
    if (cut.collected != 0) {
        // The loop's value is `(state, ..., values..., tangents...)` and the body yields one member
        // for each: a state's pair, then each collected value, then each collected tangent. Where
        // each of them sits is `LoopPairs`' (`loop_pairs.h`); this reads it rather than adding the
        // offsets again.
        const LoopPairs places                   = loopPairsWith(stateCount, cut.collected);
        const camel::core::type::Type *valueType = view.typeOf(loop);
        if (valueType == nullptr || valueType->code() != camel::core::type::TypeCode::Tuple ||
            camel::core::type::tree::arity(valueType).value_or(0) != places.resultSize()) {
            why = "the loop's value is not the states, the values it collects and their tangents";
            return false;
        }
        const std::vector<camel::graph::NodeRef> held = constructionValuesOf(view, bodyResult);
        if (held.size() != places.resultSize()) {
            why = "the loop's body does not yield one member for each state, each collected value "
                  "and each collected tangent";
            return false;
        }
        members.assign(held.begin(), held.begin() + static_cast<std::ptrdiff_t>(stateCount));
        for (size_t c = 0; c < cut.collected; ++c) {
            cut.collectedValue.push_back(held[places.valueIndex(c)]);
            cut.collectedTangent.push_back(held[places.tangentIndex(c)]);
            cut.collectedValueArrayType.push_back(
                const_cast<camel::core::type::Type *>(
                    camel::core::type::tree::childType(valueType, places.valueIndex(c))));
            cut.collectedTangentArrayType.push_back(
                const_cast<camel::core::type::Type *>(
                    camel::core::type::tree::childType(valueType, places.tangentIndex(c))));
        }
    } else if (cut.terminalRecord) {
        // The terminal record's loop still collects, but the record exposes only the terminal and
        // the rounds; the collection slot is the tape of the cut, so the body's collected values
        // are not read here and the state members are the leading ones. A loop that collects
        // nothing and carries one state yields that state's pair as the whole body result: the one
        // lifted state is the pair, not a tuple of members.
        if (stateCount == 1 && cut.body.collectionCount == 0) {
            members.push_back(bodyResult);
        } else {
            const std::vector<camel::graph::NodeRef> held = constructionValuesOf(view, bodyResult);
            if (held.size() != stateCount + cut.body.collectionCount) {
                why = "the loop's body does not yield one member for each of its states and "
                      "collected values";
                return false;
            }
            members.assign(held.begin(), held.begin() + static_cast<std::ptrdiff_t>(stateCount));
        }
    } else if (stateCount == 1) {
        members.push_back(bodyResult);
    } else {
        const std::vector<camel::graph::NodeRef> held = constructionValuesOf(view, bodyResult);
        if (held.size() != stateCount) {
            why = "the loop's body does not yield one member for each of its states";
            return false;
        }
        members.assign(held.begin(), held.end());
    }
    const auto projectionsOf =
        [&](uint32_t region, gc_node_ref_t port, gc_node_ref_t &value, gc_node_ref_t &tangent) {
            for (const camel::graph::NodeRef ref : view.nodes()) {
                if (view.regionOf(ref) != region) {
                    continue;
                }
                const std::optional<MemberRead> read = memberReadOf(*function, ref);
                const std::span<const camel::graph::NodeRef> reads =
                    view.inputs(ref, camel::graph::PortGroup::Normal);
                if (!read.has_value() || read->kind != rt::MemberKind::TupleIndex ||
                    reads.size() != 1 || reads.front() != port) {
                    continue;
                }
                if (read->place == 0) {
                    value = ref;
                } else if (read->place == 1) {
                    tangent = ref;
                }
            }
        };
    for (size_t j = 0; j < stateCount; ++j) {
        LoopState state;
        state.bodyPort = ports[first + j];
        state.condPort = condPorts.empty() ? rt::kInvalidNodeRef : condPorts[j];
        const camel::core::type::Type *portType =
            view.contains(state.bodyPort) ? view.typeOf(state.bodyPort) : nullptr;
        if (portType == nullptr) {
            why = "a state of the loop has no type";
            return false;
        }
        const LiftedMember lifted = liftedMemberOf(const_cast<camel::core::type::Type *>(portType));
        state.paired              = lifted.value;
        state.valueType =
            state.paired ? lifted.forward : const_cast<camel::core::type::Type *>(portType);
        state.tangentType         = state.paired ? lifted.tangent : nullptr;
        const gc_node_ref_t input = inputs[first + j];
        if (state.paired) {
            gc_node_ref_t bodyValue   = rt::kInvalidNodeRef;
            gc_node_ref_t bodyTangent = rt::kInvalidNodeRef;
            projectionsOf(cut.bodyRegion, state.bodyPort, bodyValue, bodyTangent);
            if (bodyValue == rt::kInvalidNodeRef || bodyTangent == rt::kInvalidNodeRef) {
                why = "the body does not read the state's two halves as projections of the state "
                      "port, so the cut cannot say which half is the value and which the tangent";
                return false;
            }
            state.bodyValue   = bodyValue;
            state.bodyTangent = bodyTangent;
            if (cut.condRegion != 0) {
                gc_node_ref_t condValue   = rt::kInvalidNodeRef;
                gc_node_ref_t condTangent = rt::kInvalidNodeRef;
                projectionsOf(cut.condRegion, state.condPort, condValue, condTangent);
                state.condValue = condValue;
            }
            const std::vector<gc_node_ref_t> start = constructionValuesOf(view, input);
            if (start.size() != 2) {
                why = "the loop's start for a state is not the pair `jvp` writes, so the loop is "
                      "not lifted";
                return false;
            }
            state.initialValue   = start[0];
            state.initialTangent = start[1];
            const std::vector<camel::graph::NodeRef> next = constructionValuesOf(view, members[j]);
            if (next.size() != 2) {
                why = "the loop's body does not yield the pair (next state, tangent), so the loop "
                      "is not lifted";
                return false;
            }
            state.nextValue   = next[0];
            state.nextTangent = next[1];
            cut.paired.push_back(j);
        } else {
            state.bodyValue    = state.bodyPort;
            state.condValue    = state.condPort;
            state.initialValue = input;
            state.nextValue    = members[j];
        }
        cut.states.push_back(state);
    }
    return true;
}

/// Whether the graph was lifted from a source that calls itself. The tail-recursion rewrite of such
/// a function is a loop (`tail_loop.h`) and the lift cuts that loop; its round calls the function
/// value the recursion walks (the graph's parameter), and the recursion's linear half is not the
/// cut's to carry.
bool liftedFromRecursion(const rt::GCGraph &function, const rt::Program *program) {
    if (program == nullptr || !rt::isValid(function.lineage())) {
        return false;
    }
    const rt::GCGraph *source = program->graph(function.lineage());
    if (source == nullptr) {
        return false;
    }
    for (const gc_node_ref_t ref : source->view().nodes()) {
        if (source->view().kindOf(ref) != camel::graph::NodeKind::Func) {
            continue;
        }
        if (source->calleeGraphOf(ref) == source) {
            return true;
        }
        if (const camel::core::SymId name = source->calleeNameOf(ref);
            name != camel::core::kEmptySym &&
            program->calleeOfName(program->rootTable(), name) == source) {
            return true;
        }
    }
    return false;
}

/// Reads the loop the exit is, or says at the node why this loop is not the shape the cut handles.
/// Every refusal here names what is missing rather than saying "not supported": a loop that is
/// lifted but not cut is a reading of its own (`skip=loop ... why=`), and the next cell of the cut
/// is one of these lines, not a second entry.
bool readLoopCut(
    const rt::GCGraph *function, const rt::Program *program, gc_node_ref_t loop, std::ostream &os,
    LoopCut &cut) {
    const camel::graph::GraphView &view = function->view();
    const std::string name              = std::string(view.name());
    const auto refuse                   = [&](std::string_view what) {
        cut.stop.why = std::string(what);
        os << "REINTERP split function=" << name << " skip=" << refusalCauseName(RefusalCause::Loop)
           << " (" << what << ")\n";
        noteRefusal(RefusalReading("split", name, RefusalCause::Loop));
        return false;
    };
    std::string why;
    if (!readLoopStates(function, loop, cut, why)) {
        return refuse(why);
    }
    // A terminal-record loop whose states carry no tangent at all (a counter and an integer array
    // beside a weight, or none moving) has nothing to undo: the forward half runs it for the value
    // the tangent side reads, and the backward half walks no tape. The refusal stays for a loop
    // that is not the record of the rounds -- there a tangent state is what the cut is made of.
    if (cut.paired.empty() && !cut.terminalRecord) {
        return refuse("no state of the loop carries a tangent, so the loop is not lifted");
    }
    // The ports of the round that carry a tangent: the tangent side of an arm of a branch in the
    // round reads them, and the closure of the round reads a branch through what its arms read
    // outside themselves.
    cut.tangentPorts.clear();
    cut.branchEnum.clear();
    for (size_t j : cut.paired) {
        cut.tangentPorts.insert(cut.states[j].bodyTangent);
    }
    if (cut.elementPaired) {
        cut.tangentPorts.insert(cut.elementTangent);
    }
    {
        std::string innerWhy;
        if (!planInnerLoops(function, program, cut, os, innerWhy)) {
            cut.stop.why = innerWhy;
            return false;
        }
    }
    const auto joinReaderFor = [&](bool tangentSide) -> JoinReader {
        return [&cut, function, program, tangentSide](
                   gc_node_ref_t ref,
                   std::vector<gc_node_ref_t> &inputs) -> bool {
            if (!function->view().isBranchValue(ref)) {
                return false;
            }
            BranchPlan plan;
            std::string planWhy;
            if (!planBranch(function, program, ref, plan, planWhy, &cut.tangentPorts)) {
                return false;
            }
            inputs = branchInputsOf(
                function,
                program,
                &cut.tangentPorts,
                plan,
                tangentSide && plan.shape != BranchShape::Pure);
            return true;
        };
    };
    const JoinReader valueReader   = joinReaderFor(false);
    const JoinReader tangentReader = joinReaderFor(true);
    // A loop in the round is a leaf of the round's closures, as a branch is: what crosses from its
    // cell is what its forward/backward loop hands the readers (a value projection, a tangent
    // projection seeded by its own backward loop, or its tape artifact), never a walk into its
    // body. Its guards -- the values its states start from, the array it walks, and the invariants
    // its rounds read -- are the reads the outer closure has to reach. The tangent projections are
    // leaves too: the outer round computes them from the inner tape, not from the outer forward
    // value.
    const auto innerLoopLeaf = [&](gc_node_ref_t ref, std::vector<gc_node_ref_t> &inputs) -> bool {
        if (function->nodeRegion(ref) != cut.bodyRegion) {
            return false;
        }
        const auto addGuards = [&](const InnerLoopCut &inner) {
            const auto innerInputs  = function->normInputsOf(inner.loop);
            const size_t stateStart = camel::core::loopHasIterable(inner.cut->body.kind) ? 1 : 0;
            for (size_t i = 0; i < innerInputs.size(); ++i) {
                const gc_node_ref_t input = innerInputs[i];
                if (i < stateStart) {
                    inputs.push_back(input);
                    continue;
                }
                // A state of the lifted inner loop starts from the pair the walk builds for it.
                // The outer round reads the value half of that pair; the tangent half is what the
                // inner backward loop computes for itself, and the pair as a whole is not a value
                // the outer round can carry.
                const std::vector<gc_node_ref_t> start =
                    constructionValuesOf(function->view(), input);
                inputs.push_back(start.size() == 2 ? start[0] : input);
            }
            // Both the invariants the inner rounds read and the values the inner backward half
            // takes above the inner loop: at this level those are values of the outer round, and
            // the closure has to reach what computes them.
            for (const Residual &one : inner.cut->outside) {
                inputs.push_back(one.node);
            }
        };
        for (const std::shared_ptr<InnerLoopCut> &inner : cut.innerLoops) {
            if (inner->loop == ref) {
                addGuards(*inner);
                return true;
            }
            for (const LoopProjection &one : inner->cut->projections) {
                if (one.tangent && one.node == ref) {
                    addGuards(*inner);
                    return true;
                }
            }
        }
        return false;
    };
    const JoinReader valueReaderWithLoops =
        [&valueReader,
         &innerLoopLeaf](gc_node_ref_t ref, std::vector<gc_node_ref_t> &inputs) -> bool {
        return valueReader(ref, inputs) || innerLoopLeaf(ref, inputs);
    };
    const JoinReader tangentReaderWithLoops =
        [&tangentReader,
         &innerLoopLeaf](gc_node_ref_t ref, std::vector<gc_node_ref_t> &inputs) -> bool {
        return tangentReader(ref, inputs) || innerLoopLeaf(ref, inputs);
    };
    // The loop is the exit itself only when it carries one state: its value is then the pair the
    // function answers. A loop of several states answers a tuple, and the function reads a member
    // of it through a chain above the loop (`exitValueRoot`).
    if (cut.exitValueRoot == rt::kInvalidNodeRef && cut.states.size() != 1) {
        return refuse(
            "the loop is the function's answer and carries several states, so its value is not "
            "the pair (value, tangent)");
    }
    if (cut.collected > 0 && cut.exitValueRoot == rt::kInvalidNodeRef) {
        return refuse(
            "the loop is the function's answer and collects values, so its value is not the pair "
            "(value, tangent)");
    }
    // A loop that collects hands its readers the arrays it collected, and a state of it whose
    // tangent nobody reads -- not as the loop's result, and not inside the rounds as an input of
    // something a reader needs -- is dead: its backward half does not carry it. (The state that is
    // only appended to beside the values the same rounds collect is the usual one.) What a state's
    // tangent feeds is read from the closure of the tangents that are needed, to a fixed point.
    if (cut.collected > 0) {
        std::vector<char> live(cut.states.size(), 0);
        for (const LoopProjection &one : cut.projections) {
            if (one.tangent && one.collection < 0 && one.state < live.size()) {
                live[one.state] = 1;
            }
        }
        for (bool changed = true; changed;) {
            changed = false;
            std::unordered_set<gc_node_ref_t> reached;
            std::vector<gc_node_ref_t> scratch;
            for (gc_node_ref_t collected : cut.collectedTangent) {
                regionClosure(
                    *function,
                    view,
                    cut.bodyRegion,
                    collected,
                    reached,
                    scratch,
                    tangentReader);
            }
            for (size_t j : cut.paired) {
                if (live[j] != 0) {
                    regionClosure(
                        *function,
                        view,
                        cut.bodyRegion,
                        cut.states[j].nextTangent,
                        reached,
                        scratch,
                        tangentReader);
                }
            }
            for (size_t j : cut.paired) {
                if (live[j] == 0 && reached.contains(cut.states[j].bodyTangent)) {
                    live[j] = 1;
                    changed = true;
                }
            }
        }
        std::vector<size_t> kept;
        for (size_t j : cut.paired) {
            if (live[j] != 0) {
                kept.push_back(j);
            }
        }
        cut.paired = std::move(kept);
    }
    // What crosses. The tangent side is the closure of the body's tangent; the values it reads that
    // the forward side also has -- computed in the round, or one of the round's ports -- are this
    // loop's tape, and the ones it reads from outside the loop are the invariants.
    std::unordered_set<gc_node_ref_t> valueInside;
    std::vector<gc_node_ref_t> valueOutside;
    for (const LoopState &state : cut.states) {
        regionClosure(
            *function,
            view,
            cut.bodyRegion,
            state.nextValue,
            valueInside,
            valueOutside,
            valueReaderWithLoops);
    }
    for (gc_node_ref_t collected : cut.collectedValue) {
        regionClosure(
            *function,
            view,
            cut.bodyRegion,
            collected,
            valueInside,
            valueOutside,
            valueReaderWithLoops);
    }
    std::unordered_set<gc_node_ref_t> tangentInside;
    std::vector<gc_node_ref_t> tangentOutside;
    std::vector<gc_node_ref_t> tangentRoots;
    for (size_t j : cut.paired) {
        tangentRoots.push_back(cut.states[j].nextTangent);
        regionClosure(
            *function,
            view,
            cut.bodyRegion,
            cut.states[j].nextTangent,
            tangentInside,
            tangentOutside,
            tangentReaderWithLoops);
    }
    for (gc_node_ref_t collected : cut.collectedTangent) {
        tangentRoots.push_back(collected);
        regionClosure(
            *function,
            view,
            cut.bodyRegion,
            collected,
            tangentInside,
            tangentOutside,
            tangentReaderWithLoops);
    }
    cut.tangentOutside = tangentOutside;
    std::unordered_set<gc_node_ref_t> roundValues; // the element and the state values
    if (cut.elementPaired) {
        roundValues.insert(cut.elementValue);
    } else if (cut.elementPort != rt::kInvalidNodeRef) {
        roundValues.insert(cut.elementPort);
    }
    std::unordered_set<gc_node_ref_t> skipped; // the pair ports and the tangent halves
    if (cut.elementPaired) {
        skipped.insert(cut.elementPort);
        skipped.insert(cut.elementTangent);
    }
    for (const LoopState &state : cut.states) {
        roundValues.insert(state.bodyValue);
        if (state.paired) {
            skipped.insert(state.bodyPort);
            skipped.insert(state.bodyTangent);
        }
    }
    const auto innerLoopAt = [&cut](gc_node_ref_t ref) -> const InnerLoopCut * {
        for (const std::shared_ptr<InnerLoopCut> &inner : cut.innerLoops) {
            if (inner->loop == ref) {
                return inner.get();
            }
        }
        return nullptr;
    };
    const auto isInnerTangentRead = [&cut](gc_node_ref_t ref) -> bool {
        for (const std::shared_ptr<InnerLoopCut> &inner : cut.innerLoops) {
            for (const LoopProjection &one : inner->cut->projections) {
                if (one.tangent && one.node == ref) {
                    return true;
                }
            }
        }
        return false;
    };
    std::vector<gc_node_ref_t> tape;
    for (gc_node_ref_t ref : tangentInside) {
        if (isPairMemberRead(function, ref)) {
            // A pair member of a branch is read half by half; the branch it is a member of is what
            // crosses.
            continue;
        }
        if (skipped.contains(ref)) {
            // The state's tangent is not a residual: it is what the backward half's loop carries,
            // and the pair port itself is not a value a round reads -- the round reads its halves.
            continue;
        }
        if (innerLoopAt(ref) != nullptr || isInnerTangentRead(ref)) {
            // The inner loop's cell is not a value of the round; its tape is the field this loop's
            // tape carries for it, and its tangent is what the inner backward loop computes, not
            // what the forward round produces.
            continue;
        }
        if (roundValues.contains(ref) || valueInside.contains(ref)) {
            tape.push_back(ref);
        }
    }
    // **A value a round computes from invariants alone is not taped.** `m.w`, the member of a
    // weight the loop reads, is a node of the body but the same value in every round: putting it on
    // the tape would store one copy per round, and a tensor weight turns that into rounds times its
    // size. It crosses the cut once instead, as an invariant the forward half computes before the
    // loop -- what the round reads from outside the loop already does. A node depends on the round
    // when it is one of the region's ports or reads a node that is; only the plain value nodes
    // (a member read, an operator, a construction) are hoisted, so nothing with a call or a
    // control edge changes how often it runs.
    std::unordered_map<gc_node_ref_t, bool> dependsOnTheRound;
    const std::span<const gc_node_ref_t> bodyPorts          = view.regionParameters(cut.bodyRegion);
    const std::function<bool(gc_node_ref_t)> roundDependent = [&](gc_node_ref_t ref) -> bool {
        if (ref >= view.nodeSlotCount() || view.regionOf(ref) == camel::graph::kNoRegion) {
            return false;
        }
        if (std::find(bodyPorts.begin(), bodyPorts.end(), ref) != bodyPorts.end()) {
            return true;
        }
        if (view.regionOf(ref) != cut.bodyRegion) {
            // Outside the loop (the graph's own region) is not the round; a region nested in the
            // body is, conservatively.
            return view.regionOf(ref) != 0;
        }
        if (const auto known = dependsOnTheRound.find(ref); known != dependsOnTheRound.end()) {
            return known->second;
        }
        dependsOnTheRound[ref] = true; // a cycle answers "yes" rather than recursing
        bool depends           = false;
        for (gc_node_ref_t input : dataInputsOf(view, ref)) {
            if (roundDependent(input)) {
                depends = true;
                break;
            }
        }
        dependsOnTheRound[ref] = depends;
        return depends;
    };
    std::vector<gc_node_ref_t> hoisted;
    {
        std::vector<gc_node_ref_t> kept;
        for (gc_node_ref_t ref : tape) {
            const rt::GCNode *node = function->node(ref);
            const bool plainValue  = node != nullptr && node->kind == rt::GCNodeKind::Oper;
            if (plainValue && !roundDependent(ref)) {
                hoisted.push_back(ref);
            } else {
                kept.push_back(ref);
            }
        }
        tape = std::move(kept);
    }
    std::sort(tape.begin(), tape.end());
    // A branch of the round rides in the tape as the enum the arm that ran made.
    for (gc_node_ref_t ref : tape) {
        if (!function->view().isBranchValue(ref)) {
            continue;
        }
        BranchPlan plan;
        std::string planWhy;
        if (!planBranch(function, program, ref, plan, planWhy, &cut.tangentPorts)) {
            return refuse("a branch of the round is not one the cut can carry: " + planWhy);
        }
        if (plan.shape != BranchShape::Pure) {
            cut.branchEnum[ref] = plan.residualType;
        }
    }
    cut.tape = std::move(tape);
    // A call of the round whose answer is the pair (value, tangent) and whose tangent the round's
    // tangent side reads: the backward round reads that tangent as the call of the call's own
    // linear half, `lin`. The forward round's tape carries the call's copy, which answers
    // `(result, lin)`, so the two halves agree on one field -- the call is taped like any other
    // value the forward round computes, and its linear half is `member 1` of that field.
    //
    // The loop a tail recursion was rewritten into (`tail_loop.h`) is not cut through the call of
    // the function value the recursion walks: that value is the graph's own parameter, the round
    // has no linear half of it to carry, and the second half refuses the call (`a linear half`) as
    // it does in the source. The lift's value half answers for the loop's values, not for the
    // recursion's linear half.
    const bool recursionLoop = liftedFromRecursion(*function, program);
    for (gc_node_ref_t ref : tangentInside) {
        if (recursionLoop) {
            break;
        }
        const gc_node_ref_t call = pairTangentReadOf(*function, program, ref);
        if (call == rt::kInvalidNodeRef ||
            std::find(cut.tape.begin(), cut.tape.end(), call) == cut.tape.end()) {
            continue;
        }
        if (!callAnswerIsPairForm(calleeTypeOfCall(*function, program, call))) {
            continue;
        }
        if (Type *lin = linearHalfTypeOf(*function, program, call); lin != nullptr) {
            cut.linearCalls[call] = lin;
        }
    }
    // The inner loops' tapes ride as the fields this loop's tape carries for them, after the
    // values of the round. Position decides which field a backward round reads, so this order is
    // the one the tape type and both loops are built from.
    for (const std::shared_ptr<InnerLoopCut> &inner : cut.innerLoops) {
        if (std::find(cut.tape.begin(), cut.tape.end(), inner->loop) == cut.tape.end()) {
            cut.tape.push_back(inner->loop);
        }
    }
    // The parameter a graph port is the *value* of, or `kNotAParameter`. A port at a tangent
    // position is the half's own parameter, not a value anything carries, and a port that is no
    // parameter's (a seeded value, a round port) answers `kNotAParameter` too.
    const std::span<const gc_node_ref_t> graphPorts = function->normPorts();
    const auto parameterValueOf                     = [&](gc_node_ref_t ref) -> size_t {
        const auto at = std::find(graphPorts.begin(), graphPorts.end(), ref);
        if (at == graphPorts.end()) {
            return Residual::kNotAParameter;
        }
        const std::pair<size_t, bool> which =
            parameterOfPort(function->funcType(), static_cast<size_t>(at - graphPorts.begin()));
        return which.second ? Residual::kNotAParameter : which.first;
    };
    // Which values the forward half needs: the primal closure of what its loop is built from --
    // the iterable, the initial states, the round's next values, the collected values, the tape
    // members and the condition. An invariant of the tangent side that this closure does not
    // reach is a value computed from the function's tangent parameters: the forward half has no
    // tangent parameter to compute it from, so it is not a residual at all -- the backward half
    // rebuilds it in its own graph from its tangent ports and the primal values that do cross.
    // A value parameter always crosses, used by the forward half or not: the forward half has a
    // port for it and the backward half reads that port through the residual.
    std::unordered_set<gc_node_ref_t> forwardNeeded;
    {
        std::vector<gc_node_ref_t> stack;
        if (cut.elementPort != rt::kInvalidNodeRef) {
            stack.push_back(function->normInputsOf(cut.loop)[0]);
        }
        if (cut.condResult != rt::kInvalidNodeRef) {
            stack.push_back(cut.condResult);
        }
        for (const LoopState &state : cut.states) {
            stack.push_back(state.initialValue);
            stack.push_back(state.nextValue);
        }
        for (gc_node_ref_t collected : cut.collectedValue) {
            stack.push_back(collected);
        }
        for (gc_node_ref_t taped : cut.tape) {
            stack.push_back(taped);
        }
        while (!stack.empty()) {
            const gc_node_ref_t ref = stack.back();
            stack.pop_back();
            if (ref == rt::kInvalidNodeRef || ref >= function->nodeCount() ||
                function->node(ref) == nullptr || !forwardNeeded.insert(ref).second) {
                continue;
            }
            const rt::GCNode *node = function->node(ref);
            if (node->kind == rt::GCNodeKind::Data || node->kind == rt::GCNodeKind::Port ||
                node->kind == rt::GCNodeKind::Loop) {
                continue;
            }
            if (cut.branchEnum.contains(ref)) {
                // The forward half builds a branch from its arms' value roots; what it takes from
                // the join itself is the condition the enum is made of, never the tangent arms.
                stack.push_back(function->normInputsOf(ref)[0]);
                continue;
            }
            for (gc_node_ref_t input : dataInputsOf(function->view(), ref)) {
                stack.push_back(input);
            }
        }
    }
    // Whether the backward half can compute a value in its own graph: its closure reads no port of
    // a region. The graph's own ports are the function's parameters -- a tangent the backward half
    // takes, a value one the cut hands on -- and a `with` port or a capture it declares; a port of
    // a region (a round's, an element's, a condition's) is not the backward half's, whose loop
    // walks the tape and declares none of them. A value that reads one stays a residual the
    // forward half hands on, since the backward half cannot build it from what it has.
    std::unordered_map<gc_node_ref_t, bool> rebuildable;
    const std::function<bool(gc_node_ref_t)> backwardCanRebuild = [&](gc_node_ref_t ref) -> bool {
        if (ref >= function->nodeCount() || function->node(ref) == nullptr) {
            return true;
        }
        if (const auto known = rebuildable.find(ref); known != rebuildable.end()) {
            return known->second;
        }
        rebuildable[ref]       = true; // a cycle answers "yes" rather than recursing; none exists
        const rt::GCNode *node = function->node(ref);
        bool ok                = true;
        if (node->kind == rt::GCNodeKind::Port) {
            // A parameter is the one kind of port the backward half reads: its tangent is that
            // half's own port, and its value crosses the cut as a residual (the walk below puts
            // every value parameter the backward half reads in the list). A port of a region -- a
            // round's, an element's, a condition's -- is recorded in the graph's own body but is
            // not a parameter: the backward half's loop declares its own ports and none of the
            // source's, so a value reading one cannot be built there and stays a residual.
            const auto at = std::find(graphPorts.begin(), graphPorts.end(), ref);
            ok            = at != graphPorts.end();
        } else if (node->kind != rt::GCNodeKind::Data) {
            for (gc_node_ref_t input : dataInputsOf(function->view(), ref)) {
                if (!backwardCanRebuild(input)) {
                    ok = false;
                    break;
                }
            }
        }
        rebuildable[ref] = ok;
        return ok;
    };
    std::vector<gc_node_ref_t> invariants;
    for (gc_node_ref_t ref : tangentOutside) {
        const rt::GCNode *node = function->node(ref);
        if (node == nullptr) {
            continue;
        }
        // A value the round reads that stands in a region of its own -- an arm of a branch the
        // round contains -- is not one value of the function's body but one per round: the rounds
        // of a loop over a range whose bounds are computed at run time are a machine with a branch
        // in them. The cut has no tape member for it yet, so it says so instead of carrying the
        // value across as an invariant.
        if (node->kind != rt::GCNodeKind::Data && function->nodeRegion(ref) != 0 &&
            function->nodeRegion(ref) != cut.bodyRegion) {
            return refuse(
                "the rounds of this loop contain a branch (a loop over a range whose bounds are "
                "computed at run time is one), and the cut carries no value out of an arm of it");
        }
        // A constant is written again by whichever half reads it, so it never crosses.
        if (node->kind == rt::GCNodeKind::Data) {
            continue;
        }
        if (node->kind == rt::GCNodeKind::Port) {
            const auto at = std::find(graphPorts.begin(), graphPorts.end(), ref);
            if (at != graphPorts.end() &&
                parameterOfPort(function->funcType(), static_cast<size_t>(at - graphPorts.begin()))
                    .second) {
                // The tangent of a parameter is the backward half's own port, not a residual.
                continue;
            }
        }
        if (parameterValueOf(ref) == Residual::kNotAParameter && !forwardNeeded.contains(ref) &&
            backwardCanRebuild(ref)) {
            continue;
        }
        invariants.push_back(ref);
    }
    for (gc_node_ref_t ref : hoisted) {
        if (parameterValueOf(ref) == Residual::kNotAParameter && !forwardNeeded.contains(ref) &&
            backwardCanRebuild(ref)) {
            // A tangent operand of the round that depends on invariants alone: the backward
            // half computes it in its own graph, the forward half never has a tangent to build
            // it from. A value the backward half cannot build -- it reads a port of a region --
            // or a value parameter still crosses: the backward half reads it through the
            // residual.
            continue;
        }
        invariants.push_back(ref);
    }
    // **A parameter's own value is a residual when the second half reads it.** The branch cut
    // carries every value parameter -- its arms may read any of them -- and the loop carries the
    // ones its second half actually reads, which is a fact of the walk rather than of the
    // signature: `int_escape`'s half reads `x` through `3.0*x`, the truncation and `float(...)`
    // even though the round computes none of those, and a signature cannot say so.
    //
    // The walk is the one the copy makes, with the round's own leaves removed: it descends through
    // the values the cut carries as a whole (they are on this side of the cut anyway) and stops at
    // a port whose value the round itself owns -- the state, the round's element -- because the
    // tape carries those and their inputs are not the half's. A constant is skipped for the reason
    // above.
    {
        std::unordered_set<gc_node_ref_t> visited;
        std::vector<gc_node_ref_t> stack(tangentRoots.begin(), tangentRoots.end());
        // A branch's arms are regions of their own: the closure above names what they read
        // outside themselves, and the walk that would reach a value an arm computes from a port
        // never enters the arm. The backward half copies the tape and rebuilds what was dropped,
        // so everything those values read is seeded here as well.
        for (gc_node_ref_t ref : cut.tape) {
            stack.push_back(ref);
        }
        for (gc_node_ref_t ref : hoisted) {
            stack.push_back(ref);
        }
        for (gc_node_ref_t ref : tangentOutside) {
            stack.push_back(ref);
        }
        // The tangents the loop starts from are computed in the backward half too, before its loop.
        for (size_t j : cut.paired) {
            stack.push_back(cut.states[j].initialTangent);
        }
        if (cut.exitTangentRoot != rt::kInvalidNodeRef) {
            stack.push_back(cut.exitTangentRoot);
        }
        // The tangent array the rounds walk is computed in the backward half before its loop.
        if (cut.elementPaired) {
            stack.push_back(cut.tangentIterable);
        }
        while (!stack.empty()) {
            const gc_node_ref_t ref = stack.back();
            stack.pop_back();
            if (ref >= function->nodeCount() || !visited.insert(ref).second) {
                continue;
            }
            const rt::GCNode *node = function->node(ref);
            if (node == nullptr || node->kind == rt::GCNodeKind::Data ||
                node->kind == rt::GCNodeKind::Loop) {
                continue;
            }
            if (node->kind == rt::GCNodeKind::Port) {
                const size_t parameter = parameterValueOf(ref);
                if (parameter != Residual::kNotAParameter &&
                    std::find(invariants.begin(), invariants.end(), ref) == invariants.end()) {
                    invariants.push_back(ref);
                }
                continue;
            }
            for (gc_node_ref_t input : dataInputsOf(function->view(), ref)) {
                stack.push_back(input);
            }
        }
    }
    // **The value of every parameter whose type cannot state its shape crosses the cut**, read or
    // not, as it does for a straight-line cut: the transposition builds the zero of an unread
    // parameter's cotangent, and the sum a loop carries for a weight its rounds read, from that
    // value, and finds it by its place among the parameters' values at the front of the closure.
    {
        const size_t half =
            function->funcType() != nullptr ? function->funcType()->normTypesCount() / 2 : 0;
        for (size_t k = 0; k < half && k < graphPorts.size(); ++k) {
            if (typeNeedsAShapeWitness(function->funcType()->normTypeAt(k)) &&
                std::find(invariants.begin(), invariants.end(), graphPorts[k]) ==
                    invariants.end()) {
                invariants.push_back(graphPorts[k]);
            }
        }
    }
    // Program order, the order `residualsOf` numbers for a straight-line cut: parameters by their
    // index first, then the values the forward half computes, by node.
    std::sort(
        invariants.begin(),
        invariants.end(),
        [&parameterValueOf](gc_node_ref_t a, gc_node_ref_t b) {
            const size_t pa     = parameterValueOf(a);
            const size_t pb     = parameterValueOf(b);
            const bool aIsValue = pa != Residual::kNotAParameter;
            const bool bIsValue = pb != Residual::kNotAParameter;
            if (aIsValue != bIsValue) {
                return aIsValue;
            }
            if (aIsValue) {
                return pa < pb;
            }
            return a < b;
        });
    cut.outside.clear();
    for (gc_node_ref_t ref : invariants) {
        Residual one;
        one.node      = ref;
        one.parameter = parameterValueOf(ref);
        one.type      = function->node(ref) != nullptr ? function->node(ref)->dataType() : nullptr;
        if (one.type == nullptr) {
            return refuse("a value the backward half reads from outside the loop has no type");
        }
        cut.outside.push_back(one);
    }
    // **A residual computed from the loop's own result is taken after the loop**. `jvp_idx_arr`
    // states the length of the array it reads (`pick_at(dxs, i, len(xs))`) instead of letting the
    // transposed rule read a linear operand, so the tangent side of an escape reads `len(xs)` where
    // `xs` is the loop's *value*: a node above the cell, which exists only once the forward half's
    // loop has run. Nothing before the loop can compute it, so it is not an invariant.
    //
    // What is taken is the smallest set the forward half can finish: every node above the cell that
    // reads one of the cell's value projections, and nothing below it (a node reading such a node
    // is copied on top of the residual by the half that needs it). The descent stops there, so the
    // walk never enters the cell.
    if (cut.exitTangentRoot != rt::kInvalidNodeRef) {
        std::vector<gc_node_ref_t> above;
        std::vector<gc_node_ref_t> stack{cut.exitTangentRoot};
        std::unordered_set<gc_node_ref_t> visited;
        // Whether a node computes a tangent: it is the tangent of a parameter, a tangent of this
        // loop's cell, or something computed from one (the tangent of a parameter the loop never
        // read is read above the cell all the same, and its product with the loop's value is a
        // tangent).
        std::unordered_map<gc_node_ref_t, char> taintMemo;
        // A call hands tangents when its lifted callee's label states a tangent segment; the
        // callee's own type says so (the one reading `jvpValueCountOf`), not a bit record on the
        // call.
        const auto callReadsTangents = [&](gc_node_ref_t node) -> bool {
            if (node >= function->nodeCount() || function->node(node) == nullptr) {
                return false;
            }
            const rt::GCNodeKind kind = function->node(node)->kind;
            if (kind != rt::GCNodeKind::Func && kind != rt::GCNodeKind::Call) {
                return false;
            }
            const auto *callee = calleeGraphOf(*function, program, node);
            const camel::core::type::FunctionType *type =
                callee != nullptr ? callee->funcType()
                                  : callValueSignatureOf(function->view(), node);
            if (!isLiftedCalleeType(type)) {
                return false;
            }
            const size_t ordinary =
                dataInputsOf(function->view(), node).size() - callCarriesOf(*function, node).size();
            const auto layout = liftedCallLayoutOf(type, ordinary);
            return layout.has_value() && layout->hasTangents();
        };
        const std::span<const gc_node_ref_t> sourcePorts         = function->normPorts();
        const std::function<bool(gc_node_ref_t)> carriesATangent = [&](gc_node_ref_t node) -> bool {
            if (node >= function->nodeCount()) {
                return false;
            }
            if (const auto known = taintMemo.find(node); known != taintMemo.end()) {
                return known->second != 0;
            }
            taintMemo[node]        = 0;
            const rt::GCNode *face = function->node(node);
            bool tainted           = false;
            if (face == nullptr || face->kind == rt::GCNodeKind::Data) {
                tainted = false;
            } else if (face->kind == rt::GCNodeKind::Port) {
                const auto at = std::find(sourcePorts.begin(), sourcePorts.end(), node);
                tainted =
                    at != sourcePorts.end() && parameterOfPort(
                                                   function->funcType(),
                                                   static_cast<size_t>(at - sourcePorts.begin()))
                                                   .second;
            } else {
                tainted = std::any_of(
                    cut.projections.begin(),
                    cut.projections.end(),
                    [node](const LoopProjection &one) { return one.tangent && one.node == node; });
                tainted = tainted || callReadsTangents(node);
                if (!tainted && face->kind != rt::GCNodeKind::Loop) {
                    for (gc_node_ref_t input : dataInputsOf(function->view(), node)) {
                        if (carriesATangent(input)) {
                            tainted = true;
                            break;
                        }
                    }
                }
            }
            taintMemo[node] = tainted ? 1 : 0;
            return tainted;
        };
        while (!stack.empty()) {
            const gc_node_ref_t ref = stack.back();
            stack.pop_back();
            if (ref >= function->nodeCount() || ref == cut.loop || !visited.insert(ref).second) {
                continue;
            }
            const rt::GCNode *node = function->node(ref);
            if (node == nullptr || node->kind == rt::GCNodeKind::Data) {
                continue;
            }
            const std::vector<gc_node_ref_t> reads = dataInputsOf(function->view(), ref);
            const bool readsTheCellsValue =
                std::any_of(reads.begin(), reads.end(), [&cut](gc_node_ref_t input) {
                    return std::find(
                               cut.valueProjections.begin(),
                               cut.valueProjections.end(),
                               input) != cut.valueProjections.end();
                });
            if (readsTheCellsValue) {
                // A node that reads the cell's value and also one of its tangents is a tangent
                // computation: the forward half cannot take it, and what crosses is the value it
                // reads. A node that reads values alone is the residual itself.
                // A call that is handed tangents -- of the loop, or of a parameter the loop never
                // read
                // (`sum(h * wo)` reads the tangent of `wo`) -- is a tangent computation too.
                const bool readsATangent = callReadsTangents(ref) ||
                                           std::any_of(reads.begin(), reads.end(), carriesATangent);
                if (!readsATangent) {
                    above.push_back(ref);
                    continue;
                }
                for (gc_node_ref_t input : reads) {
                    if (std::find(
                            cut.valueProjections.begin(),
                            cut.valueProjections.end(),
                            input) != cut.valueProjections.end()) {
                        above.push_back(input);
                    } else {
                        stack.push_back(input);
                    }
                }
                continue;
            }
            for (gc_node_ref_t input : reads) {
                stack.push_back(input);
            }
        }
        std::sort(above.begin(), above.end());
        above.erase(std::unique(above.begin(), above.end()), above.end());
        for (gc_node_ref_t ref : above) {
            const rt::GCNode *node = function->node(ref);
            if (node == nullptr || node->dataType() == nullptr) {
                return refuse(
                    "a value the backward half computes from the loop's result has no type");
            }
            Residual one;
            one.node      = ref;
            one.parameter = Residual::kNotAParameter;
            one.type      = node->dataType();
            one.afterLoop = true;
            cut.outside.push_back(one);
        }
    }
    return true;
}

/// The port a loop's rounds are numbered by, when the loop has one: the input of the node after its
/// body's result and its condition's (`LoopView::roundPort`). The body and the condition may read
/// it as any other value, so each half's loop seeds it with the round number of its own loop.
gc_node_ref_t sourceRoundOf(const rt::GCGraph *function, const LoopCut &cut) {
    const std::span<const gc_node_ref_t> with = function->withInputsOf(cut.loop);
    const size_t at                           = cut.condRegion != 0 ? 2 : 1;
    if (at >= with.size() || function->node(with[at]) == nullptr ||
        function->node(with[at])->kind != rt::GCNodeKind::Port) {
        return rt::kInvalidNodeRef;
    }
    return with[at];
}

/// The projections the lift wrote of a state's pair port, in every region that reads the state: a
/// branch arm inside the round reads the state through projections of its own, in the arm's region
/// rather than in the body's, and they are the same read of the same state. A half that holds the
/// value or the tangent of a state seeds every such projection with it -- the projection the half
/// has no value for is left to the seeds the arm itself makes (its variant's fields).
void seedPairProjections(
    Half &half, const rt::GCGraph *function, gc_node_ref_t port, gc_node_ref_t value,
    gc_node_ref_t tangent) {
    if (port == rt::kInvalidNodeRef) {
        return;
    }
    for (gc_node_ref_t ref = 0; ref < function->nodeCount(); ++ref) {
        if (half.copyOf[ref] != rt::kInvalidNodeRef) {
            continue;
        }
        const std::optional<MemberRead> read = memberReadOf(*function, ref);
        if (!read.has_value() || read->kind != rt::MemberKind::TupleIndex || read->value != port) {
            continue;
        }
        if (read->place == 0 && value != rt::kInvalidNodeRef) {
            half.seed(ref, value);
        } else if (read->place == 1 && tangent != rt::kInvalidNodeRef) {
            half.seed(ref, tangent);
        }
    }
}

/// The tape of one loop's cut, or nothing after saying why not.
std::optional<LoopTape>
loopTapeOf(const rt::GCGraph *function, const LoopCut &cut, std::ostream &os) {
    const auto memberTypeOf = [&](gc_node_ref_t ref) -> Type * {
        if (const auto enumAt = cut.branchEnum.find(ref); enumAt != cut.branchEnum.end()) {
            return enumAt->second;
        }
        // A call whose linear half the backward round calls: the forward round tapes the call's
        // copy, which answers `(result, lin)`, not the source call's `(result, tangent)` pair.
        if (const auto linearAt = cut.linearCalls.find(ref); linearAt != cut.linearCalls.end()) {
            const rt::GCNode *call = function->node(ref);
            if (call != nullptr && call->dataType() != nullptr &&
                call->dataType()->code() == TypeCode::Tuple) {
                const auto *pair = tt::as_ptr<TupleType>(const_cast<Type *>(call->dataType()));
                if (pair->size() == 2 && pair->typeAt(0) != nullptr) {
                    return TupleType::create(
                        std::vector<Type *>{const_cast<Type *>(pair->typeAt(0)), linearAt->second});
                }
            }
        }
        // An inner loop's field is its tape array, not the type of its cell.
        for (const std::shared_ptr<InnerLoopCut> &inner : cut.innerLoops) {
            if (inner->loop == ref) {
                return inner->tape.arrayType;
            }
        }
        const rt::GCNode *node = function->node(ref);
        return node != nullptr ? const_cast<Type *>(node->dataType()) : nullptr;
    };
    std::vector<Type *> members;
    members.reserve(cut.tape.size() + 1);
    for (gc_node_ref_t ref : cut.tape) {
        if (memberTypeOf(ref) == nullptr) {
            os << "REINTERP split function=" << function->name()
               << " skip=" << refusalCauseName(RefusalCause::Tape)
               << " (a value the backward half reads from a round has no type)\n";
            noteRefusal(RefusalReading("split", function->name(), RefusalCause::Tape));
            return std::nullopt;
        }
        members.push_back(memberTypeOf(ref));
    }
    LoopTape tape;
    tape.countingOnly = members.empty();
    if (tape.countingOnly) {
        members.push_back(Type::Int64());
    }
    tape.elementType = TupleType::create(members);
    tape.arrayType   = ArrayType::create(tape.elementType);
    return tape;
}

/// The loops behind `roots` in the order they run, each read as a loop of its own -- its states,
/// its tape, its invariants, and the nodes that read its value, which are the nodes each half seeds
/// with the loop's own components -- so that the value of the first loop is an ordinary value of
/// the forward half and its tangent an ordinary value of the backward half when the second loop is
/// built. `excluded` are loops the caller already holds: the cut's own loop, or none for outer
/// roots. `allowedRegion` is the region the loops are planned in: the graph's own region for the
/// straight body outside every loop, or a loop body's region for the loops in its round. False,
/// after saying why, when one of them is not a loop the cut can read.
bool loopsBehind(
    const rt::GCGraph *function, const rt::Program *program,
    const std::vector<gc_node_ref_t> &roots, const std::unordered_set<gc_node_ref_t> &excluded,
    std::ostream &os, std::vector<LoopCut> &loops, std::string &why, uint32_t allowedRegion) {
    const camel::graph::GraphView &view = function->view();
    std::unordered_set<gc_node_ref_t> seenNodes;
    std::unordered_set<gc_node_ref_t> seenLoops = excluded;
    bool ok = true;
    std::function<void(const std::vector<gc_node_ref_t> &)> scan;
    scan = [&](const std::vector<gc_node_ref_t> &roots) {
        std::vector<gc_node_ref_t> stack(roots.begin(), roots.end());
        while (ok && !stack.empty()) {
            const gc_node_ref_t ref = stack.back();
            stack.pop_back();
            if (ref >= function->nodeCount() || function->node(ref) == nullptr ||
                !seenNodes.insert(ref).second) {
                continue;
            }
            const rt::GCNode *node = function->node(ref);
            if (node->kind == rt::GCNodeKind::Loop) {
                if (!seenLoops.insert(ref).second) {
                    continue;
                }
                // An arm is its own region: a loop inside one is left to the branch's cut, not
                // planned as a loop of the straight body outside it. The same holds for the loops a
                // loop body contains when the caller is planning the straight body at the top.
                if (function->nodeRegion(ref) != allowedRegion) {
                    continue;
                }
                LoopCut prior;
                prior.exitValueRoot =
                    ref; // the loop is read through projections, not answered whole
                std::string statesWhy;
                if (!readLoopStates(function, ref, prior, statesWhy)) {
                    why = statesWhy;
                    os << "REINTERP split function=" << function->name()
                       << " skip=" << refusalCauseName(RefusalCause::Loop) << " (" << statesWhy
                       << ")\n";
                    noteRefusal(RefusalReading("split", function->name(), RefusalCause::Loop));
                    ok = false;
                    return;
                }
                // A terminal record exposes the state history; the cut reads every state's leading
                // member and the tangents of the paired ones. A loop carrying a state without a
                // tangent is not one this cut can plan here: leave it on the straight chain,
                // where the half walk names the loop. A terminal loop whose states are all paired
                // is cut as before.
                if (prior.terminalRecord && prior.body.collectionCount != 0 &&
                    prior.paired.size() != prior.states.size()) {
                    continue;
                }
                // The nodes that read the loop's cell, and the nodes that read those: the two
                // levels a read of one half of one state goes through.
                LoopReach reach;
                reach.loop = ref;
                for (gc_node_ref_t reader = 0; reader < function->nodeCount(); ++reader) {
                    if (function->node(reader) == nullptr || reader == ref) {
                        continue;
                    }
                    for (gc_node_ref_t input : dataInputsOf(view, reader)) {
                        if (input == ref) {
                            reach.visited.push_back(reader);
                            break;
                        }
                    }
                }
                const std::vector<gc_node_ref_t> firstLevel = reach.visited;
                for (gc_node_ref_t reader = 0; reader < function->nodeCount(); ++reader) {
                    if (function->node(reader) == nullptr || reader == ref) {
                        continue;
                    }
                    for (gc_node_ref_t input : dataInputsOf(view, reader)) {
                        if (std::find(firstLevel.begin(), firstLevel.end(), input) !=
                                firstLevel.end() &&
                            std::find(reach.visited.begin(), reach.visited.end(), reader) ==
                                reach.visited.end()) {
                            reach.visited.push_back(reader);
                            break;
                        }
                    }
                }
                if (function->node(ref)->isTerminalRecord()) {
                    // A terminal record's state pairs are one member deeper than a loop's own
                    // states: the record, then the terminal tuple, then the pair's halves. A
                    // loop with several states is read through that extra member, so the readers
                    // of a pair half are one level beyond the two the loop's own value needs.
                    const std::vector<gc_node_ref_t> secondLevel = reach.visited;
                    for (gc_node_ref_t reader = 0; reader < function->nodeCount(); ++reader) {
                        if (function->node(reader) == nullptr || reader == ref) {
                            continue;
                        }
                        for (gc_node_ref_t input : dataInputsOf(view, reader)) {
                            if (std::find(secondLevel.begin(), secondLevel.end(), input) !=
                                    secondLevel.end() &&
                                std::find(reach.visited.begin(), reach.visited.end(), reader) ==
                                    reach.visited.end()) {
                                reach.visited.push_back(reader);
                                break;
                            }
                        }
                    }
                }
                std::vector<LoopProjection> reads;
                if (!classifyLoopReads(function, reach, prior, reads)) {
                    os << "REINTERP split function=" << function->name()
                       << " skip=" << refusalCauseName(RefusalCause::Loop)
                       << " (a loop the function runs before the one it answers is read other than "
                          "by one half of one state, so the cut has no value to hand either half "
                          "for it)\n";
                    noteRefusal(RefusalReading("split", function->name(), RefusalCause::Loop));
                    ok = false;
                    return;
                }
                prior.projections = reads;
                prior.valueProjections.clear();
                // Read as a loop with the readers of its value known: which states' tangents are
                // read decides which the backward half carries.
                if (!readLoopCut(function, program, ref, os, prior)) {
                    why = prior.stop.why;
                    ok  = false;
                    return;
                }
                // What the loop itself depends on comes first.
                std::vector<gc_node_ref_t> roots2;
                for (gc_node_ref_t input : function->normInputsOf(ref)) {
                    roots2.push_back(input);
                }
                for (const Residual &outside : prior.outside) {
                    roots2.push_back(outside.node);
                }
                scan(roots2);
                if (!ok) {
                    return;
                }
                loops.push_back(std::move(prior));
                continue;
            }
            for (gc_node_ref_t input : dataInputsOf(view, ref)) {
                stack.push_back(input);
            }
        }
    };
    scan(roots);
    return ok;
}

/// Plans the loops that run in `cut`'s rounds, reading each as a loop of its own before the round's
/// closures are taken: the loops are read from the values the round's states end on (and collect),
/// in the region the round owns. Each one's tape type is fixed here and its tape becomes a field of
/// this loop's tape, so the outer tape's type is known before either half is built.
bool planInnerLoops(
    const rt::GCGraph *function, const rt::Program *program, LoopCut &cut, std::ostream &os,
    std::string &why) {
    cut.innerLoops.clear();
    std::vector<gc_node_ref_t> roots;
    for (const LoopState &state : cut.states) {
        roots.push_back(state.nextValue);
        if (state.paired) {
            roots.push_back(state.nextTangent);
        }
    }
    for (gc_node_ref_t collected : cut.collectedValue) {
        roots.push_back(collected);
    }
    for (gc_node_ref_t collected : cut.collectedTangent) {
        roots.push_back(collected);
    }
    std::vector<LoopCut> innerCuts;
    if (!loopsBehind(function, program, roots, {cut.loop}, os, innerCuts, why, cut.bodyRegion)) {
        return false;
    }
    for (LoopCut &inner : innerCuts) {
        const std::optional<LoopTape> tape = loopTapeOf(function, inner, os);
        if (!tape.has_value()) {
            why = "a loop in the round has a tape whose members have no type";
            return false;
        }
        std::shared_ptr<InnerLoopCut> one = std::make_shared<InnerLoopCut>();
        one->loop                         = inner.loop;
        one->tape                         = *tape;
        one->cut                          = std::make_shared<LoopCut>(std::move(inner));
        cut.innerLoops.push_back(std::move(one));
    }
    return true;
}

bool planArmLoops(
    const rt::GCGraph *function, const rt::Program *program, uint32_t armRegion,
    const std::vector<gc_node_ref_t> &roots, std::ostream &os,
    std::vector<std::shared_ptr<InnerLoopCut>> &loops, std::string &why) {
    loops.clear();
    std::vector<LoopCut> cuts;
    if (!loopsBehind(function, program, roots, {}, os, cuts, why, armRegion)) {
        return false;
    }
    for (LoopCut &cut : cuts) {
        const std::optional<LoopTape> tape = loopTapeOf(function, cut, os);
        if (!tape.has_value()) {
            why = "a loop in an arm has a tape whose members have no type";
            return false;
        }
        std::shared_ptr<InnerLoopCut> one = std::make_shared<InnerLoopCut>();
        one->loop                         = cut.loop;
        one->tape                         = *tape;
        one->cut                          = std::make_shared<LoopCut>(std::move(cut));
        loops.push_back(std::move(one));
    }
    return true;
}

/// The loops a loop's cut reads values from: the loops the cut's loop (its array, its first states,
/// what its rounds read from outside) depends on through the function's own body.
bool priorLoopsOf(
    const rt::GCGraph *function, const rt::Program *program, const LoopCut &cut, std::ostream &os,
    std::vector<LoopCut> &priors, std::string &why) {
    std::vector<gc_node_ref_t> roots;
    for (gc_node_ref_t input : function->normInputsOf(cut.loop)) {
        roots.push_back(input);
    }
    for (const Residual &outside : cut.outside) {
        if (!outside.afterLoop) {
            roots.push_back(outside.node);
        }
    }
    for (const LoopState &state : cut.states) {
        if (state.paired) {
            roots.push_back(state.initialValue);
            roots.push_back(state.initialTangent);
        }
    }
    if (cut.elementPaired) {
        roots.push_back(cut.valueIterable);
        roots.push_back(cut.tangentIterable);
    }
    return loopsBehind(function, program, roots, {cut.loop}, os, priors, why, 0);
}

bool loopsBehindRoots(
    const rt::GCGraph *function, const rt::Program *program,
    const std::vector<gc_node_ref_t> &roots, std::ostream &os, std::vector<LoopCut> &loops,
    std::string &why) {
    return loopsBehind(function, program, roots, {}, os, loops, why, 0);
}

/// The value a forward loop of this cut carries: the value states, the arrays collected, and the
/// tape.
Type *forwardLoopValueType(const LoopCut &cut, const LoopTape &tape) {
    std::vector<Type *> members;
    members.reserve(cut.states.size() + cut.collectedValueArrayType.size() + 1);
    for (const LoopState &state : cut.states) {
        members.push_back(state.valueType);
    }
    for (Type *collectedArray : cut.collectedValueArrayType) {
        members.push_back(collectedArray);
    }
    members.push_back(tape.arrayType);
    return TupleType::create(members);
}

/// A residual that is a loop's own value cannot keep the type the source loop had: the forward
/// half builds that loop as the primal loop, whose value is its value states and tape. The
/// backward half's capture is that forward value, so the residual is typed as the forward loop.
void retypeLoopResidual(LoopCut &cut, const LoopTape &tape) {
    Type *type = forwardLoopValueType(cut, tape);
    for (Residual &residual : cut.outside) {
        if (residual.node == cut.loop) {
            residual.type = type;
        }
    }
}

bool planOuterLoops(
    const rt::GCGraph *function, const rt::Program *program,
    const std::vector<gc_node_ref_t> &roots, std::ostream &os, OuterLoopPlan &plan,
    std::string &why) {
    if (!loopsBehindRoots(function, program, roots, os, plan.cuts, why)) {
        return false;
    }
    for (LoopCut &cut : plan.cuts) {
        const std::optional<LoopTape> tape = loopTapeOf(function, cut, os);
        if (!tape.has_value()) {
            return false;
        }
        retypeLoopResidual(cut, *tape);
        // The loop's invariants cross once, whichever loop reads them; the tape is a value of the
        // forward half that only this loop's backward loop reads, and it always crosses.
        for (const Residual &one : cut.outside) {
            if (one.node == rt::kInvalidNodeRef) {
                continue;
            }
            const bool held = std::any_of(
                plan.residuals.begin(),
                plan.residuals.end(),
                [&one](const Residual &known) { return known.node == one.node; });
            if (!held) {
                plan.residuals.push_back(one);
            }
        }
        Residual tapeResidual;
        tapeResidual.node      = rt::kInvalidNodeRef;
        tapeResidual.parameter = Residual::kNotAParameter;
        tapeResidual.type      = tape->arrayType;
        plan.tapes.push_back(*tape);
        plan.tapeResidual.push_back(plan.residuals.size());
        plan.residuals.push_back(tapeResidual);
    }
    return true;
}

void mergeLoopResiduals(
    const OuterLoopPlan &plan, std::vector<Residual> &residuals, std::vector<size_t> &tapeAt) {
    for (const Residual &one : plan.residuals) {
        if (one.node == rt::kInvalidNodeRef) {
            tapeAt.push_back(residuals.size());
            residuals.push_back(one);
            continue;
        }
        const bool held =
            std::any_of(residuals.begin(), residuals.end(), [&one](const Residual &known) {
                return known.node == one.node;
            });
        if (!held) {
            residuals.push_back(one);
        }
    }
    // A loop's value crosses as the forward loop's value, not as the source loop's: the walk
    // that named the residuals may have met the loop before it was planned, so a residual
    // already holding that node takes the type the forward half builds the loop with.
    for (size_t k = 0; k < plan.cuts.size(); ++k) {
        Type *type = forwardLoopValueType(plan.cuts[k], plan.tapes[k]);
        for (Residual &residual : residuals) {
            if (residual.node == plan.cuts[k].loop) {
                residual.type = type;
            }
        }
    }
}

bool buildOuterLoopsForward(
    const OuterLoopPlan &plan, rt::GraphDraft &draft, Half &forward, SplitGraph &built,
    const rt::GCGraph *function, std::vector<gc_node_ref_t> &tapeValues) {
    for (size_t k = 0; k < plan.cuts.size(); ++k) {
        LoopCut &cut         = const_cast<LoopCut &>(plan.cuts[k]);
        const LoopTape &tape = plan.tapes[k];
        for (const Residual &one : cut.outside) {
            if (!one.afterLoop && !forward.copyHalf(one.node, built)) {
                return false;
            }
        }
        LoopSubCut::ForwardOut out;
        if (!LoopSubCut::buildForward(draft, forward, built, function, cut, tape, out, []() {})) {
            return false;
        }
        if (forward.copyOf[cut.loop] == rt::kInvalidNodeRef) {
            forward.copyOf[cut.loop] = out.loop;
        }
        tapeValues.push_back(out.tapeValue);
        for (const LoopProjection &one : cut.projections) {
            if (one.tangent) {
                continue;
            }
            if (one.count) {
                if (out.roundsValue != rt::kInvalidNodeRef) {
                    forward.seed(one.node, out.roundsValue);
                }
                continue;
            }
            forward.seed(
                one.node,
                one.collection >= 0 ? out.collected[static_cast<size_t>(one.collection)]
                                    : out.values[one.state]);
        }
        for (const Residual &one : cut.outside) {
            if (one.afterLoop && !forward.copyHalf(one.node, built)) {
                return false;
            }
        }
    }
    return true;
}

bool buildOuterLoopsBackward(
    const OuterLoopPlan &plan, const std::vector<size_t> &tapeAt, rt::GraphDraft &draft,
    Half &backward, SplitGraph &built, const rt::GCGraph *function) {
    for (size_t k = 0; k < plan.cuts.size(); ++k) {
        LoopCut &cut    = const_cast<LoopCut &>(plan.cuts[k]);
        const size_t at = k < tapeAt.size() ? tapeAt[k] : backward.closurePorts.size();
        const gc_node_ref_t tapePort =
            at < backward.closurePorts.size() ? backward.closurePorts[at] : rt::kInvalidNodeRef;
        if (tapePort == rt::kInvalidNodeRef) {
            return false;
        }
        LoopSubCut::BackwardOut out;
        if (!LoopSubCut::buildBackward(
                draft,
                backward,
                built,
                function,
                cut,
                plan.tapes[k],
                tapePort,
                out,
                []() {})) {
            return false;
        }
        if (out.loop == rt::kInvalidNodeRef) {
            // No tangent state to answer: the backward half reads the loop's value from a
            // residual taken after the loop, not from a tangent loop.
            continue;
        }
        const std::vector<gc_node_ref_t> tangentValues =
            LoopSubCut::tangentValues(draft, function, cut, out.loop);
        for (const LoopProjection &one : cut.projections) {
            if (!one.tangent) {
                continue;
            }
            const size_t tangentAt =
                one.collection >= 0
                    ? cut.paired.size() + static_cast<size_t>(one.collection)
                    : static_cast<size_t>(
                          std::find(cut.paired.begin(), cut.paired.end(), one.state) -
                          cut.paired.begin());
            backward.seed(one.node, tangentValues[tangentAt]);
        }
    }
    return true;
}

/// The tangent type of each paired state of a loop, in the order `paired` numbers them.
std::vector<Type *> loopTangentTypes(const LoopCut &cut) {
    std::vector<Type *> types;
    for (size_t j : cut.paired) {
        types.push_back(cut.states[j].tangentType);
    }
    return types;
}

/// The inner loop this cut carries for a source loop node, or null when the node is not one.
static const InnerLoopCut *innerLoopOf(const LoopCut &cut, gc_node_ref_t loop) {
    for (const std::shared_ptr<InnerLoopCut> &inner : cut.innerLoops) {
        if (inner->loop == loop) {
            return inner.get();
        }
    }
    return nullptr;
}

/// Seeds the value projections of a loop's cell with the components its forward loop answers: the
/// state's value, or the collected array's value. The outer body then reads the projections as the
/// values the round computed, without reaching the loop cell.
void seedForwardProjections(Half &forward, const LoopCut &cut, const LoopSubCut::ForwardOut &out) {
    for (const LoopProjection &one : cut.projections) {
        if (one.tangent) {
            continue;
        }
        if (one.count) {
            if (out.roundsValue != rt::kInvalidNodeRef) {
                forward.seed(one.node, out.roundsValue);
            }
            continue;
        }
        const gc_node_ref_t value = one.collection >= 0
                                        ? out.collected[static_cast<size_t>(one.collection)]
                                        : out.values[one.state];
        forward.seed(one.node, value);
    }
}

/// Seeds the tangent projections of a loop's cell with the tangent states its tangent loop ends
/// on, in the order `paired` numbers them (the collected arrays after the states).
void seedBackwardProjections(
    rt::GraphDraft &draft, Half &backward, const rt::GCGraph *function, const LoopCut &cut,
    gc_node_ref_t backwardLoop) {
    const std::vector<gc_node_ref_t> tangentValues =
        LoopSubCut::tangentValues(draft, function, cut, backwardLoop);
    for (const LoopProjection &one : cut.projections) {
        if (!one.tangent) {
            continue;
        }
        const size_t tangentAt =
            one.collection >= 0 ? cut.paired.size() + static_cast<size_t>(one.collection)
                                : static_cast<size_t>(
                                      std::find(cut.paired.begin(), cut.paired.end(), one.state) -
                                      cut.paired.begin());
        backward.seed(one.node, tangentValues[tangentAt]);
    }
}

bool LoopSubCut::buildForward(
    rt::GraphDraft &draft, Half &forward, SplitGraph &built, const rt::GCGraph *function,
    LoopCut &cut, const LoopTape &tape, ForwardOut &out, const std::function<void()> &stop) {
    const size_t stateCount     = cut.states.size();
    Type *const tapeElementType = tape.elementType;
    Type *const tapeType        = tape.arrayType;
    const bool countingOnly     = tape.countingOnly;
    const bool iterates         = cut.elementPort != rt::kInvalidNodeRef;
    const gc_node_ref_t iterable =
        iterates ? function->normInputsOf(cut.loop)[0] : rt::kInvalidNodeRef;
    const gc_node_ref_t forwardRound =
        draft.addPortNode(Type::Int64(), draft.allocateRuntimeSlot(Type::Int64()));
    if (const gc_node_ref_t sourceRound = sourceRoundOf(function, cut);
        sourceRound != rt::kInvalidNodeRef) {
        forward.seed(sourceRound, forwardRound);
    }
    // The primal loop: the same rounds, the value states alone, and one collection slot.
    rt::GCLoopBody forwardBody  = cut.body;
    forwardBody.collectionCount = static_cast<uint32_t>(cut.collected + 1);
    Type *forwardLoopType                     = forwardLoopValueType(cut, tape);
    const gc_node_ref_t forwardLoop           = draft.addLoopNode(forwardBody, forwardLoopType);
    const camel::graph::GraphView &sourceView = function->view();
    // The regions of a loop are regions of where the loop sits: a loop built in another
    // loop's round has that round as their parent, not the function.
    // The condition of a `while`, in a region of its own: its ports are the value states,
    // and the half reads each state's value through the port.
    gc_node_ref_t condResult = rt::kInvalidNodeRef;
    if (cut.condRegion != 0) {
        const uint32_t region = draft.addRegion(
            rt::GCRegionKind::LoopCond,
            draft.nodeRegion(forwardLoop),
            forwardLoop,
            sourceView.region(cut.condRegion).index);
        draft.setInsertRegion(region);
        std::vector<gc_node_ref_t> ports;
        for (const LoopState &state : cut.states) {
            const gc_node_ref_t port =
                draft.addPortNode(state.valueType, draft.allocateRuntimeSlot(state.valueType));
            ports.push_back(port);
            if (state.condValue != rt::kInvalidNodeRef) {
                forward.seed(state.condValue, port);
            }
        }
        if (!forward.copyHalf(cut.condResult, built)) {
            draft.setInsertRegion(0);
            stop();
            return false;
        }
        condResult = forward.copyOf[cut.condResult];
        draft.setInsertRegion(0);
        draft.setRegionPorts(region, ports);
        draft.setRegionResult(region, condResult);
    }
    const uint32_t region = draft.addRegion(
        rt::GCRegionKind::LoopBody,
        draft.nodeRegion(forwardLoop),
        forwardLoop,
        sourceView.region(cut.bodyRegion).index);
    draft.setInsertRegion(region);
    std::vector<gc_node_ref_t> regionPorts;
    if (iterates) {
        // A paired element: the forward half walks the values alone, so its element is the
        // value half and the value projection is this port.
        Type *const walkedType = cut.elementPaired ? cut.elementValueType : cut.elementType;
        const gc_node_ref_t element =
            draft.addPortNode(walkedType, draft.allocateRuntimeSlot(walkedType));
        forward.seed(cut.elementPaired ? cut.elementValue : cut.elementPort, element);
        regionPorts.push_back(element);
    }
    for (const LoopState &state : cut.states) {
        const gc_node_ref_t port =
            draft.addPortNode(state.valueType, draft.allocateRuntimeSlot(state.valueType));
        // The state's value projection *is* this port: the state was a pair, and the
        // forward half's loop carries the value alone.
        forward.seed(state.bodyValue, port);
        regionPorts.push_back(port);
    }
    for (const LoopState &state : cut.states) {
        if (!state.paired) {
            continue;
        }
        seedPairProjections(
            forward,
            function,
            state.bodyPort,
            forward.copyOf[state.bodyValue],
            rt::kInvalidNodeRef);
    }
    // The loops that run in this round: each forward loop is built here, in the round's region, so
    // it runs once per outer round; its tape is held for this loop's tape to carry as one field,
    // and its value projections are the values the rest of the round reads.
    std::unordered_map<gc_node_ref_t, gc_node_ref_t> innerTapeValues;
    for (const std::shared_ptr<InnerLoopCut> &inner : cut.innerLoops) {
        LoopSubCut::ForwardOut innerOut;
        if (!LoopSubCut::buildForward(
                draft,
                forward,
                built,
                function,
                *inner->cut,
                inner->tape,
                innerOut,
                stop)) {
            draft.setInsertRegion(0);
            return false;
        }
        draft.setInsertRegion(region);
        innerTapeValues[inner->loop] = innerOut.tapeValue;
        seedForwardProjections(forward, *inner->cut, innerOut);
    }
    // A value of the round that is a branch's Join whole (the lift writes the pair a branch
    // yields as the Join itself) is read from the forward half's Join as its first member:
    // the forward Join answers (value, enum).
    const auto roundValueOf = [&](gc_node_ref_t ref, Type *type) -> gc_node_ref_t {
        if (function->view().isBranchValue(ref) && forward.branchEnum.contains(ref) &&
            !forward.branchPairs.contains(ref)) {
            const gc_node_ref_t read = draft.addMemberReadNode(type, 0);
            draft.setNormInputs(read, std::span<const gc_node_ref_t>(&forward.copyOf[ref], 1));
            return read;
        }
        return forward.copyOf[ref];
    };
    std::vector<gc_node_ref_t> nextMembers;
    for (const LoopState &state : cut.states) {
        if (!forward.copyHalf(state.nextValue, built)) {
            draft.setInsertRegion(0);
            stop();
            return false;
        }
        nextMembers.push_back(roundValueOf(state.nextValue, state.valueType));
    }
    // What each round collects: the value of each collected slot, before the tape's slot.
    for (gc_node_ref_t collected : cut.collectedValue) {
        if (!forward.copyHalf(collected, built)) {
            draft.setInsertRegion(0);
            stop();
            return false;
        }
        nextMembers.push_back(forward.copyOf[collected]);
    }
    std::vector<gc_node_ref_t> tapeMembers;
    tapeMembers.reserve(cut.tape.size() + 1);
    if (countingOnly) {
        tapeMembers.push_back(draft.materializeStaticValue(toSlot<int64_t>(1), Type::Int64()));
    } else {
        for (gc_node_ref_t ref : cut.tape) {
            if (innerLoopOf(cut, ref) != nullptr) {
                // The inner loop's tape is the field this loop carries for it, not the inner
                // loop's cell.
                const auto value = innerTapeValues.find(ref);
                if (value == innerTapeValues.end()) {
                    draft.setInsertRegion(0);
                    stop();
                    return false;
                }
                tapeMembers.push_back(value->second);
                continue;
            }
            const auto enumAt = forward.branchEnum.find(ref);
            tapeMembers.push_back(
                cut.branchEnum.contains(ref) && enumAt != forward.branchEnum.end()
                    ? enumAt->second
                    : forward.copyOf[ref]);
        }
    }
    const gc_node_ref_t tapeTuple = fillTuple(draft, tapeElementType, tapeMembers);
    nextMembers.push_back(tapeTuple);
    std::vector<Type *> bodyMembers;
    for (const LoopState &state : cut.states) {
        bodyMembers.push_back(state.valueType);
    }
    for (Type *collectedArray : cut.collectedValueArrayType) {
        bodyMembers.push_back(tt::as_ptr<ArrayType>(collectedArray)->elemType());
    }
    bodyMembers.push_back(tapeElementType);
    Type *const forwardBodyType    = TupleType::create(bodyMembers);
    const gc_node_ref_t bodyResult = fillTuple(
        draft,
        forwardBodyType,
        std::span<const gc_node_ref_t>(nextMembers.data(), nextMembers.size()));
    // The statement the round runs -- a print, a write -- is part of the forward half: the
    // lifted graph put it on the order of the gate the body's result waits behind, and the
    // gate forwards the pair. The forward half's loop hands the value half on, so the gate
    // is rebuilt here over that value with the waits carried into this body. A round that ran
    // the statement twice, or not at all, is what this keeps from happening, and the backward
    // half -- which walks the tape -- carries none of it.
    //
    // A wait that names a node this body does not hold is not the statement's: a terminal
    // record's gate waits on the collection the cut replaces with its tape, whose order would
    // put that collection's node -- a round port, an outer value -- inside the forward body,
    // and the scheduler then reads it as a node of the round. The one carried is the wait on
    // what the round runs, copied into the body region. A gate left with no wait orders
    // nothing and is not built.
    gc_node_ref_t forwardBodyResult = bodyResult;
    if (cut.bodyGate != rt::kInvalidNodeRef && waitsOnAStatement(*function, cut.bodyGate)) {
        const StatementPreds preds = statementPredsOf(*function, cut.bodyGate);
        std::vector<gc_node_ref_t> order, sync;
        const auto carry = [&](const std::vector<gc_node_ref_t> &from,
                               std::vector<gc_node_ref_t> &into) {
            for (gc_node_ref_t pred : from) {
                // A wait on a node of the function's own body -- outside the loop -- is not the
                // round's: the loop's own gate carries it (`waitsOnAStatement(*function,
                // cut.loop)` above), and a collection the cut replaces sits there. What the round
                // waits for is a statement of its own body, and only that is copied here: the copy
                // of a collection would pull that collection's own order into the forward body.
                if (pred >= function->nodeCount() || function->node(pred) == nullptr ||
                    function->nodeRegion(pred) != region ||
                    !camel::facts::nodeIsStatement(function->view(), pred)) {
                    continue;
                }
                if (!forward.copyHalf(pred, built)) {
                    return false;
                }
                if (draft.nodeRegion(forward.copyOf[pred]) != region) {
                    continue;
                }
                into.push_back(forward.copyOf[pred]);
            }
            return true;
        };
        if (!carry(preds.order, order) || !carry(preds.sync, sync)) {
            draft.setInsertRegion(0);
            stop();
            return false;
        }
        if (!order.empty() || !sync.empty()) {
            const gc_node_ref_t gate =
                draft.addGateNode(forwardBodyType, draft.allocateRuntimeSlot(forwardBodyType));
            draft.setNormInputs(gate, std::span<const gc_node_ref_t>(&bodyResult, 1));
            if (!order.empty()) {
                draft.setOrderInputs(gate, order);
            }
            if (!sync.empty()) {
                draft.setSyncInputs(gate, sync);
            }
            forwardBodyResult = gate;
        }
    }
    draft.setInsertRegion(0);
    draft.setRegionPorts(region, regionPorts);
    draft.setRegionResult(region, forwardBodyResult);
    // The loop's inputs: the array when it iterates, then the first value of each state --
    // which is the value half of the pair `jvp` made for it, not the pair.
    std::vector<gc_node_ref_t> forwardInputs;
    if (iterates) {
        const gc_node_ref_t walked = cut.elementPaired ? cut.valueIterable : iterable;
        if (!forward.copyHalf(walked, built)) {
            stop();
            return false;
        }
        forwardInputs.push_back(forward.copyOf[walked]);
    }
    for (const LoopState &state : cut.states) {
        if (!forward.copyHalf(state.initialValue, built)) {
            stop();
            return false;
        }
        forwardInputs.push_back(forward.copyOf[state.initialValue]);
    }
    draft.setNormInputs(
        forwardLoop,
        std::span<const gc_node_ref_t>(forwardInputs.data(), forwardInputs.size()));
    // The statements the loop waits for (a write of a module variable, a print written
    // before it) run in the forward half, before the loop, as they were written.
    if (waitsOnAStatement(*function, cut.loop)) {
        const StatementPreds preds = statementPredsOf(*function, cut.loop);
        std::vector<gc_node_ref_t> order, sync;
        const auto carry = [&](const std::vector<gc_node_ref_t> &from,
                               std::vector<gc_node_ref_t> &into) {
            for (gc_node_ref_t pred : from) {
                if (!forward.copyHalf(pred, built)) {
                    return false;
                }
                into.push_back(forward.copyOf[pred]);
            }
            return true;
        };
        if (!carry(preds.order, order) || !carry(preds.sync, sync)) {
            stop();
            return false;
        }
        if (!order.empty()) {
            draft.setOrderInputs(forwardLoop, order);
        }
        if (!sync.empty()) {
            draft.setSyncInputs(forwardLoop, sync);
        }
    }
    std::vector<gc_node_ref_t> forwardWith{forwardBodyResult};
    if (condResult != rt::kInvalidNodeRef) {
        forwardWith.push_back(condResult);
    }
    forwardWith.push_back(forwardRound);
    draft.setWithInputs(
        forwardLoop,
        std::span<const gc_node_ref_t>(forwardWith.data(), forwardWith.size()));
    // The components of the loop's value: the states the program sees, and the tape.
    std::vector<gc_node_ref_t> values;
    for (size_t j = 0; j < stateCount; ++j) {
        const gc_node_ref_t value =
            draft.addMemberReadNode(cut.states[j].valueType, static_cast<uint32_t>(j));
        draft.setNormInputs(value, std::span<const gc_node_ref_t>(&forwardLoop, 1));
        values.push_back(value);
    }
    std::vector<gc_node_ref_t> collectedValues;
    for (size_t c = 0; c < cut.collected; ++c) {
        const gc_node_ref_t array = draft.addMemberReadNode(
            cut.collectedValueArrayType[c],
            static_cast<uint32_t>(stateCount + c));
        draft.setNormInputs(array, std::span<const gc_node_ref_t>(&forwardLoop, 1));
        collectedValues.push_back(array);
    }
    const gc_node_ref_t tapeValue =
        draft.addMemberReadNode(tapeType, static_cast<uint32_t>(stateCount + cut.collected));
    draft.setNormInputs(tapeValue, std::span<const gc_node_ref_t>(&forwardLoop, 1));
    out.values    = values;
    out.collected = collectedValues;
    out.tapeValue = tapeValue;
    if (cut.terminalRecord) {
        // The terminal record's rounds are the length of the tape: one value per round the forward
        // loop ran, which is what the backward loop walks. The count projection of the record is
        // seeded with this after the loop.
        out.roundsValue = draft.addOperNode(Type::Int64(), nullptr, camel::core::uri::StructLenArr);
        draft.setNormInputs(out.roundsValue, std::span<const gc_node_ref_t>(&tapeValue, 1));
    }
    out.loop = forwardLoop;
    return true;
}

bool LoopSubCut::buildBackward(
    rt::GraphDraft &draft, Half &backward, SplitGraph &built, const rt::GCGraph *function,
    LoopCut &cut, const LoopTape &tape, gc_node_ref_t tapePort, BackwardOut &out,
    const std::function<void()> &stop) {
    const size_t tangentCount   = cut.paired.size();
    Type *const tapeElementType = tape.elementType;
    // A loop no state of which carries a tangent has no rounds to undo: what the tangent side
    // reads of it is its value, taken after the loop as a residual, so this half answers without
    // a loop and there is no tape to walk. The forward half still runs the loop and tapes it.
    if (tangentCount == 0 && cut.collectedTangentArrayType.empty()) {
        out.loop = rt::kInvalidNodeRef;
        return true;
    }
    // The loop over the tape is a `for` whatever the primal loop was: the backward half
    // walks one element per round the forward half taped, so it has no condition and no
    // interval.
    rt::GCLoopBody backwardBody{};
    backwardBody.kind            = camel::core::LoopKind::For;
    backwardBody.iterableForm    = camel::core::LoopIterableForm::Array;
    backwardBody.collectionCount = static_cast<uint32_t>(cut.collected);
    std::vector<Type *> tangentTypes;
    for (size_t j : cut.paired) {
        tangentTypes.push_back(cut.states[j].tangentType);
    }
    Type *backwardLoopType = tangentCount == 1
                                 ? tangentTypes.front()
                                 : static_cast<Type *>(TupleType::create(tangentTypes));
    // A loop that collects hands on a tuple: the tangent states, then the arrays of what
    // its rounds collected of the tangent (the rounds yield one element of each).
    Type *backwardResultType = backwardLoopType;
    if (cut.collected > 0) {
        std::vector<Type *> loopMembers  = tangentTypes;
        std::vector<Type *> roundMembers = tangentTypes;
        for (Type *collectedArray : cut.collectedTangentArrayType) {
            loopMembers.push_back(collectedArray);
            roundMembers.push_back(tt::as_ptr<ArrayType>(collectedArray)->elemType());
        }
        backwardLoopType   = TupleType::create(loopMembers);
        backwardResultType = TupleType::create(roundMembers);
    }
    const gc_node_ref_t backwardLoop = draft.addLoopNode(backwardBody, backwardLoopType);
    const uint32_t region            = draft.addRegion(
        rt::GCRegionKind::LoopBody,
        draft.nodeRegion(backwardLoop),
        backwardLoop,
        1);
    gc_node_ref_t backwardRoundPort =
        draft.addPortNode(Type::Int64(), draft.allocateRuntimeSlot(Type::Int64()));
    if (const gc_node_ref_t sourceRound = sourceRoundOf(function, cut);
        sourceRound != rt::kInvalidNodeRef) {
        backward.seed(sourceRound, backwardRoundPort);
    }
    draft.setInsertRegion(region);
    const gc_node_ref_t tapeElement =
        draft.addPortNode(tapeElementType, draft.allocateRuntimeSlot(tapeElementType));
    std::vector<gc_node_ref_t> regionPorts{tapeElement};
    // The round's residuals, read out of the tape's element by position, and the tangent
    // states.
    std::unordered_map<gc_node_ref_t, gc_node_ref_t> innerTapeParts;
    for (size_t i = 0; i < cut.tape.size(); ++i) {
        const gc_node_ref_t member = cut.tape[i];
        if (const InnerLoopCut *inner = innerLoopOf(cut, member)) {
            // The inner loop's tape is this field. Its tangent loop is built in this round and
            // walks the field itself; the inner loop's cell is not a value of the round.
            const gc_node_ref_t part =
                draft.addMemberReadNode(inner->tape.arrayType, static_cast<uint32_t>(i));
            draft.setNormInputs(part, std::span<const gc_node_ref_t>(&tapeElement, 1));
            innerTapeParts[member] = part;
            continue;
        }
        const auto enumAt = cut.branchEnum.find(member);
        const auto linearAt = cut.linearCalls.find(member);
        if (linearAt != cut.linearCalls.end() && enumAt == cut.branchEnum.end()) {
            // The call's copy `(result, lin)` rides in the tape: member 1 is the linear half,
            // which the backward round calls on the round's tangents wherever the round's tangent
            // side reads the call's tangent.
            const auto *elementPair =
                tapeElementType != nullptr && tapeElementType->code() == TypeCode::Tuple
                    ? tt::as_ptr<TupleType>(const_cast<Type *>(tapeElementType))
                    : nullptr;
            Type *pairType   = elementPair != nullptr && i < elementPair->size()
                                   ? const_cast<Type *>(elementPair->typeAt(i))
                                   : nullptr;
            const auto *pair = pairType != nullptr && pairType->code() == TypeCode::Tuple
                                   ? tt::as_ptr<TupleType>(const_cast<Type *>(pairType))
                                   : nullptr;
            if (pair != nullptr && pair->size() == 2 && pair->typeAt(1) != nullptr) {
                const gc_node_ref_t pairPart =
                    draft.addMemberReadNode(pairType, static_cast<uint32_t>(i));
                draft.setNormInputs(pairPart, std::span<const gc_node_ref_t>(&tapeElement, 1));
                const gc_node_ref_t lin =
                    draft.addMemberReadNode(const_cast<Type *>(pair->typeAt(1)), 1);
                draft.setNormInputs(lin, std::span<const gc_node_ref_t>(&pairPart, 1));
                backward.seed(member, lin);
                backward.linearFields.insert(member);
                continue;
            }
        }
        Type *type =
            enumAt != cut.branchEnum.end() ? enumAt->second : function->node(member)->dataType();
        const gc_node_ref_t part = draft.addMemberReadNode(type, static_cast<uint32_t>(i));
        draft.setNormInputs(part, std::span<const gc_node_ref_t>(&tapeElement, 1));
        if (enumAt != cut.branchEnum.end()) {
            backward.branchEnum[member] = part;
        } else {
            backward.seed(member, part);
        }
    }
    // A paired element: the element's tangent is the tangent array read at the round's own
    // number (`xs[round]`, which is how the transposed loop reads a sequence too), so the
    // tangent array is an input of the loop that is read inside it and the number is the
    // loop's round. Both are made outside the body.
    if (cut.elementPaired) {
        draft.setInsertRegion(0);
        if (!backward.copyHalf(cut.tangentIterable, built)) {
            stop();
            return false;
        }
        draft.setInsertRegion(region);
        // The read is `pick_at(dxs, round, rounds)`, the linear read of the rule for
        // `xs[i]`
        // (`jvp_idx_arr`), which states the length so that the reverse law reads a number
        // and not the operand the cotangent comes back through. The loop is a plain `for`,
        // so its rounds are the array's length, and the tape has one element for each.
        draft.setInsertRegion(0);
        const gc_node_ref_t rounds =
            draft.addOperNode(Type::Int64(), nullptr, camel::core::uri::StructLenArr);
        draft.setNormInputs(rounds, std::span<const gc_node_ref_t>(&tapePort, 1));
        draft.setInsertRegion(region);
        const gc_node_ref_t tangentRead =
            draft.addOperNode(cut.elementTangentType, nullptr, "tensor:pick_at");
        const std::array<gc_node_ref_t, 3> readAt{
            backward.copyOf[cut.tangentIterable],
            backwardRoundPort,
            rounds};
        draft.setNormInputs(tangentRead, readAt);
        backward.seed(cut.elementTangent, tangentRead);
    }
    std::vector<gc_node_ref_t> tangentPorts;
    for (size_t j : cut.paired) {
        const LoopState &state = cut.states[j];
        const gc_node_ref_t port =
            draft.addPortNode(state.tangentType, draft.allocateRuntimeSlot(state.tangentType));
        backward.seed(state.bodyTangent, port);
        regionPorts.push_back(port);
        tangentPorts.push_back(port);
    }
    for (size_t j : cut.paired) {
        const LoopState &state = cut.states[j];
        seedPairProjections(
            backward,
            function,
            state.bodyPort,
            backward.copyOf[state.bodyValue],
            backward.copyOf[state.bodyTangent]);
    }
    // The loops that run in this round: each tangent loop is built here from the tape field this
    // round read and the tangent states the round starts from. Its tangent projections are the
    // values the rest of the tangent body reads, so the outer tangent loop never enters the inner
    // loop's cell either.
    for (const std::shared_ptr<InnerLoopCut> &inner : cut.innerLoops) {
        const auto field = innerTapeParts.find(inner->loop);
        if (field == innerTapeParts.end()) {
            draft.setInsertRegion(0);
            stop();
            return false;
        }
        LoopSubCut::BackwardOut innerOut;
        if (!LoopSubCut::buildBackward(
                draft,
                backward,
                built,
                function,
                *inner->cut,
                inner->tape,
                field->second,
                innerOut,
                stop)) {
            draft.setInsertRegion(0);
            return false;
        }
        draft.setInsertRegion(region);
        if (innerOut.loop != rt::kInvalidNodeRef) {
            seedBackwardProjections(draft, backward, function, *inner->cut, innerOut.loop);
        }
    }
    std::vector<gc_node_ref_t> nextTangents;
    for (size_t j : cut.paired) {
        if (!backward.copyHalf(cut.states[j].nextTangent, built)) {
            draft.setInsertRegion(0);
            stop();
            return false;
        }
        nextTangents.push_back(backward.copyOf[cut.states[j].nextTangent]);
    }
    // A tangent the rules compute has the type their operators state, which can be wider
    // than the tangent space of the state (`f32[...]` for the tangent of an `f32[2, 3]`). A
    // loop carries one type per state, so a result that does not fit its state is read
    // through a one-member tuple that states the state's type -- the way a tuple fill
    // states the types of the members the lift builds.
    for (size_t t = 0; t < tangentCount; ++t) {
        const rt::DraftNodeHeader *header = draft.header(nextTangents[t]);
        Type *carried = header != nullptr ? const_cast<Type *>(header->dataType) : nullptr;
        if (tangentCount == 1 && carried != nullptr && !tangentTypes[t]->assignableFrom(carried)) {
            Type *wrapped = TupleType::create(std::vector<Type *>{tangentTypes[t]});
            const gc_node_ref_t held =
                fillTuple(draft, wrapped, std::span<const gc_node_ref_t>(&nextTangents[t], 1));
            const gc_node_ref_t read = draft.addMemberReadNode(tangentTypes[t], 0);
            draft.setNormInputs(read, std::span<const gc_node_ref_t>(&held, 1));
            nextTangents[t] = read;
        }
    }
    for (gc_node_ref_t collected : cut.collectedTangent) {
        if (!backward.copyHalf(collected, built)) {
            draft.setInsertRegion(0);
            stop();
            return false;
        }
        nextTangents.push_back(backward.copyOf[collected]);
    }
    gc_node_ref_t backwardResult = nextTangents.front();
    if (tangentCount > 1 || cut.collected > 0) {
        backwardResult = fillTuple(
            draft,
            backwardResultType,
            std::span<const gc_node_ref_t>(nextTangents.data(), nextTangents.size()));
    }
    draft.setInsertRegion(0);
    draft.setRegionPorts(region, regionPorts);
    draft.setRegionResult(region, backwardResult);
    // The loop's inputs: the tape it iterates, then the first tangent of each pair state --
    // the tangent half of the pair `jvp` made for it.
    std::vector<gc_node_ref_t> backwardInputs{tapePort};
    for (size_t t = 0; t < cut.paired.size(); ++t) {
        const size_t j = cut.paired[t];
        if (!backward.copyHalf(cut.states[j].initialTangent, built)) {
            stop();
            return false;
        }
        gc_node_ref_t initial = backward.copyOf[cut.states[j].initialTangent];
        // The tangent the lift wrote for a state's first value has the type its operators
        // state, which can be wider than the tangent space of the state (`float[...]` for
        // the zero of a `float[]` the loop appends to): the loop carries one type per
        // state, so a first value that does not fit its state is read through a one-member
        // tuple that states the state's type, as a round's result is above.
        const rt::DraftNodeHeader *header = draft.header(initial);
        Type *carried = header != nullptr ? const_cast<Type *>(header->dataType) : nullptr;
        if (carried != nullptr && tangentTypes[t] != nullptr &&
            !tangentTypes[t]->assignableFrom(carried)) {
            Type *wrapped = TupleType::create(std::vector<Type *>{tangentTypes[t]});
            const gc_node_ref_t held =
                fillTuple(draft, wrapped, std::span<const gc_node_ref_t>(&initial, 1));
            const gc_node_ref_t read = draft.addMemberReadNode(tangentTypes[t], 0);
            draft.setNormInputs(read, std::span<const gc_node_ref_t>(&held, 1));
            initial = read;
        }
        backwardInputs.push_back(initial);
    }
    draft.setNormInputs(
        backwardLoop,
        std::span<const gc_node_ref_t>(backwardInputs.data(), backwardInputs.size()));
    const gc_node_ref_t backwardRound =
        backwardRoundPort != rt::kInvalidNodeRef
            ? backwardRoundPort
            : draft.addPortNode(Type::Int64(), draft.allocateRuntimeSlot(Type::Int64()));
    const std::array<gc_node_ref_t, 2> backwardWith{backwardResult, backwardRound};
    draft.setWithInputs(
        backwardLoop,
        std::span<const gc_node_ref_t>(backwardWith.data(), backwardWith.size()));
    out.loop = backwardLoop;
    return true;
}

std::vector<gc_node_ref_t> LoopSubCut::tangentValues(
    rt::GraphDraft &draft, const rt::GCGraph *function, const LoopCut &cut,
    gc_node_ref_t backwardLoop) {
    (void)function;
    std::vector<gc_node_ref_t> values;
    const std::vector<Type *> types = loopTangentTypes(cut);
    const bool tupled               = types.size() > 1 || cut.collected > 0;
    for (size_t t = 0; t < types.size(); ++t) {
        if (!tupled) {
            values.push_back(backwardLoop);
            continue;
        }
        const gc_node_ref_t part = draft.addMemberReadNode(types[t], static_cast<uint32_t>(t));
        draft.setNormInputs(part, std::span<const gc_node_ref_t>(&backwardLoop, 1));
        values.push_back(part);
    }
    // The arrays of what the rounds collected of the tangent, after the states.
    for (size_t c = 0; c < cut.collected; ++c) {
        const gc_node_ref_t array = draft.addMemberReadNode(
            cut.collectedTangentArrayType[c],
            static_cast<uint32_t>(types.size() + c));
        draft.setNormInputs(array, std::span<const gc_node_ref_t>(&backwardLoop, 1));
        values.push_back(array);
    }
    return values;
}

/// The whole cut of a loop: the forward half runs the primal loop and tapes each round, the
/// backward half loops over that tape and hands the tangent on. Both halves keep the source's round
/// count by construction -- the tape has one element per round the forward half ran, and the
/// backward half walks the tape, so the condition of a `while` is read by the forward half alone.
SplitGraph cutLoopGraph(
    const camel::core::context::context_ptr_t &context, const rt::Program *program,
    rt::GCGraph *function, std::ostream &os, LoopCut &cut) {
    SplitGraph built;
    if (!readLoopCut(function, program, cut.loop, os, cut)) {
        built.stop.why = cut.stop.why;
        return built;
    }
    const std::span<const gc_node_ref_t> sourcePorts = function->normPorts();
    const size_t stateCount                          = cut.states.size();
    const size_t tangentCount                        = cut.paired.size();
    // The loops this one reads values from, each cut on its own beside it.
    std::vector<LoopCut> priors;
    if (!priorLoopsOf(function, program, cut, os, priors, built.stop.why)) {
        return built;
    }
    // One invariant is one closure member, whichever loop reads it: the invariants of every loop,
    // in the order of a straight-line cut (the parameters' values first, by parameter, then the
    // values the forward half computes, by node), then what is taken after the loop.
    if (!priors.empty()) {
        std::vector<Residual> merged;
        const auto add = [&merged](const Residual &one) {
            if (std::none_of(merged.begin(), merged.end(), [&one](const Residual &held) {
                    return held.node == one.node;
                })) {
                merged.push_back(one);
            }
        };
        for (const LoopCut &prior : priors) {
            for (const Residual &one : prior.outside) {
                if (!one.afterLoop) {
                    add(one);
                }
            }
        }
        std::vector<Residual> after;
        for (const Residual &one : cut.outside) {
            if (one.afterLoop) {
                after.push_back(one);
            } else {
                add(one);
            }
        }
        std::sort(merged.begin(), merged.end(), [](const Residual &a, const Residual &b) {
            const bool aIsValue = a.parameter != Residual::kNotAParameter;
            const bool bIsValue = b.parameter != Residual::kNotAParameter;
            if (aIsValue != bIsValue) {
                return aIsValue;
            }
            if (aIsValue) {
                return a.parameter < b.parameter;
            }
            return a.node < b.node;
        });
        cut.outside = std::move(merged);
        cut.outside.insert(cut.outside.end(), after.begin(), after.end());
    }
    std::vector<LoopTape> priorTapes;
    for (const LoopCut &prior : priors) {
        const std::optional<LoopTape> tape = loopTapeOf(function, prior, os);
        if (!tape) {
            return built;
        }
        priorTapes.push_back(*tape);
    }
    const std::optional<LoopTape> mainTape = loopTapeOf(function, cut, os);
    if (!mainTape) {
        return built;
    }
    retypeLoopResidual(cut, *mainTape);
    for (size_t k = 0; k < priors.size(); ++k) {
        retypeLoopResidual(priors[k], priorTapes[k]);
    }
    const bool countingOnly = mainTape->countingOnly;
    Type *tapeElementType   = mainTape->elementType;
    Type *tapeType          = mainTape->arrayType;
    // What crosses the cut: the invariants the backward half reads from outside the loop, the
    // values it reads from the loop's own result (taken after the loop, `afterLoop`), then the
    // tape. That order is the closure's: invariants, after-loop values, tape.
    std::vector<Residual> cuts = cut.outside;
    for (const LoopTape &priorTape : priorTapes) {
        Residual tape;
        tape.node      = rt::kInvalidNodeRef;
        tape.parameter = Residual::kNotAParameter;
        tape.type      = priorTape.arrayType;
        cuts.push_back(tape);
    }
    {
        Residual tape;
        tape.node      = rt::kInvalidNodeRef;
        tape.parameter = Residual::kNotAParameter;
        tape.type      = tapeType;
        cuts.push_back(tape);
    }
    std::vector<Type *> cutTypes;
    cutTypes.reserve(cuts.size());
    for (const Residual &one : cuts) {
        cutTypes.push_back(one.type);
    }
    const SplitHalves halves = splitHalvesWith(function->funcType(), TupleType::create(cutTypes));
    if (halves.forward == nullptr || halves.backward == nullptr) {
        os << "REINTERP split function=" << function->name()
           << " skip=" << refusalCauseName(RefusalCause::Signature) << " (" << halves.why << ")\n";
        noteRefusal(RefusalReading("split", function->name(), RefusalCause::Signature));
        return built;
    }
    std::unordered_map<gc_node_ref_t, size_t> residualIndexOf;
    for (size_t i = 0; i < cut.outside.size(); ++i) {
        residualIndexOf[cut.outside[i].node] = i;
    }
    // The loop's inputs, as the source writes them: the array it iterates when it iterates, then
    // the first value of each state.
    const std::span<const gc_node_ref_t> loopInputs = function->normInputsOf(cut.loop);
    const bool iterates                             = cut.elementPort != rt::kInvalidNodeRef;
    const gc_node_ref_t iterable = iterates ? loopInputs[0] : rt::kInvalidNodeRef;
    // The chain above the cell answers the half's own result: the forward half's value on the value
    // side, the backward half's tangent on the tangent side. Read off the source graph before
    // either half exists -- a chain that answers something else is not the pair this cut splits,
    // and saying so here keeps the refusal about the shape rather than about a type a copy happened
    // to reach.
    if (cut.exitValueRoot != rt::kInvalidNodeRef || cut.exitTangentRoot != rt::kInvalidNodeRef) {
        const rt::GCNode *valueTop =
            cut.exitValueRoot < function->nodeCount() ? function->node(cut.exitValueRoot) : nullptr;
        const rt::GCNode *tangentTop = cut.exitTangentRoot < function->nodeCount()
                                           ? function->node(cut.exitTangentRoot)
                                           : nullptr;
        const auto *forwardPair      = halves.forward->exitType() != nullptr &&
                                               halves.forward->exitType()->code() == TypeCode::Tuple
                                           ? tt::as_ptr<TupleType>(halves.forward->exitType())
                                           : nullptr;
        if (valueTop == nullptr || tangentTop == nullptr || forwardPair == nullptr ||
            forwardPair->size() != 2 || valueTop->dataType() != forwardPair->typeAt(0) ||
            tangentTop->dataType() != halves.backward->exitType()) {
            os << "REINTERP split function=" << function->name()
               << " skip=" << refusalCauseName(RefusalCause::Loop)
               << " (the chain the exit reads above the loop does not answer the halves' "
                  "results)\n";
            noteRefusal(RefusalReading("split", function->name(), RefusalCause::Loop));
            return built;
        }
    }
    const auto stopForward = [&]() {
        os << "REINTERP split function=" << function->name()
           << " skip=" << refusalCauseName(RefusalCause::Forward)
           << " construct=" << built.stop.construct
           << " uri=" << (built.stop.uri.empty() ? "-" : built.stop.uri)
           << " why=" << built.stop.why << '\n';
        noteRefusal(RefusalReading("split", function->name(), RefusalCause::Forward)
                        .atConstruct(built.stop.construct));
    };
    const auto stopBackward = [&]() {
        os << "REINTERP split function=" << function->name()
           << " skip=" << refusalCauseName(RefusalCause::Backward)
           << " construct=" << built.stop.construct
           << " uri=" << (built.stop.uri.empty() ? "-" : built.stop.uri)
           << " why=" << built.stop.why << '\n';
        noteRefusal(RefusalReading("split", function->name(), RefusalCause::Backward)
                        .atConstruct(built.stop.construct));
    };
    const std::string base = "split_of_" + std::string(function->name());
    rt::GraphDraftGroup group(context, program);
    const GraphId forwardId =
        group.reserve(base + "_forward", base + "_forward", function->nameComesFromSource());
    const GraphId backwardId =
        group.reserve(base + "_backward", base + "_backward", function->nameComesFromSource());
    {
        // The forward half: the value parameters in, (the loop's value, the tape) out.
        auto &draft = group.transaction(forwardId).edit();
        draft.setFuncType(halves.forward);
        Half forward(draft, function, program, false);
        std::unordered_set<gc_node_ref_t> roundTangentPorts = cut.tangentPorts;
        for (const LoopCut &prior : priors) {
            roundTangentPorts.insert(prior.tangentPorts.begin(), prior.tangentPorts.end());
        }
        forward.branchHook =
            forwardBranchHook(draft, forward, function, program, &roundTangentPorts);
        if (!addWithPorts(forward, function->view())) {
            os << "REINTERP split function=" << function->name()
               << " skip=" << refusalCauseName(RefusalCause::Forward)
               << " (a `with` parameter of the source has no type)\n";
            noteRefusal(RefusalReading("split", function->name(), RefusalCause::Forward));
            return SplitGraph{};
        }
        if (!addCapturePorts(forward, function)) {
            os << "REINTERP split function=" << function->name()
               << " skip=" << refusalCauseName(RefusalCause::Forward)
               << " (the closure of the source does not name its captured values)\n";
            noteRefusal(RefusalReading("split", function->name(), RefusalCause::Forward));
            return SplitGraph{};
        }
        const size_t valueCount = sourcePorts.size() / 2;
        for (size_t i = 0; i < valueCount; ++i) {
            Type *type               = sourceValueTypeAt(function->funcType(), i);
            const gc_node_ref_t port = draft.addPortNode(type, draft.allocateRuntimeSlot(type));
            draft.appendNormPort(port);
            forward.portOf[i] = port;
        }
        // The invariants are computed before the loop, in region 0: they are one value each, not
        // one per round.
        for (const Residual &one : cut.outside) {
            if (one.afterLoop) {
                // Computed from the loop this half is about to build, so there is nothing to copy
                // yet: it is taken below, once the loop and its projections are in place.
                continue;
            }
            if (!forward.copyHalf(one.node, built)) {
                stopForward();
                return built;
            }
        }
        // One loop's forward half: the loop the program wrote over the value states alone, with one
        // collection slot for the tape. Built for each loop the cut reads, the first loops before
        // the last, so a later loop's array and states are values of this half like any other.
        std::vector<gc_node_ref_t> priorTapeValues;
        for (size_t k = 0; k < priors.size(); ++k) {
            LoopSubCut::ForwardOut priorOut;
            if (!LoopSubCut::buildForward(
                    draft,
                    forward,
                    built,
                    function,
                    priors[k],
                    priorTapes[k],
                    priorOut,
                    [&]() { stopForward(); })) {
                return built;
            }
            for (const LoopProjection &one : priors[k].projections) {
                if (one.tangent) {
                    continue;
                }
                if (one.count) {
                    if (priorOut.roundsValue != rt::kInvalidNodeRef) {
                        forward.seed(one.node, priorOut.roundsValue);
                    }
                    continue;
                }
                forward.seed(
                    one.node,
                    one.collection >= 0 ? priorOut.collected[static_cast<size_t>(one.collection)]
                                        : priorOut.values[one.state]);
            }
            priorTapeValues.push_back(priorOut.tapeValue);
        }
        LoopSubCut::ForwardOut mainOut;
        if (!LoopSubCut::buildForward(
                draft,
                forward,
                built,
                function,
                cut,
                *mainTape,
                mainOut,
                [&]() { stopForward(); })) {
            return built;
        }
        // A statement of the function may wait for the loop (an order edge, as the print of a
        // loop's value does): it waits for the loop this half runs.
        if (forward.copyOf[cut.loop] == rt::kInvalidNodeRef) {
            forward.copyOf[cut.loop] = mainOut.loop;
        }
        const std::vector<gc_node_ref_t> &values = mainOut.values;
        const gc_node_ref_t tapeValue            = mainOut.tapeValue;
        // The exit the program wrote may read the loop's value through a chain above the cell
        // (`g(s) = (loop ...)[0]`): then the half copies that chain, with the cell's value seeded
        // at its foot, and answers with the top of it rather than with the state whole. The
        // projections are seeded for the *whole* cell's pair, so the walk never reaches the loop
        // node and no body region is copied -- what crosses from the cell into the chain is the one
        // value the half has for that component, and nothing else.
        //
        // The seeding is done here, before anything above the loop is copied and whatever the exit
        // is: a residual taken *after* the loop reads one of these projections, so its copy needs
        // them in place even when the program's own exit is the cell itself.
        for (const LoopProjection &one : cut.projections) {
            if (one.tangent) {
                continue;
            }
            if (one.count) {
                if (mainOut.roundsValue != rt::kInvalidNodeRef) {
                    forward.seed(one.node, mainOut.roundsValue);
                }
                continue;
            }
            forward.seed(
                one.node,
                one.collection >= 0 ? mainOut.collected[static_cast<size_t>(one.collection)]
                                    : values[one.state]);
        }
        // The residuals computed from the loop's result: copied once, here -- after the loop, after
        // its projections, and outside the body region, so one value for the whole loop and never
        // one per round. A residual whose read sat inside the body region could not be taken here
        // at all, and none can be: `readLoopCut` finds these on the exit chain above the cell,
        // while a read inside the region reads the round's element or the state, which the tape
        // carries.
        for (const Residual &one : cut.outside) {
            if (!one.afterLoop) {
                continue;
            }
            if (!forward.copyHalf(one.node, built)) {
                stopForward();
                return built;
            }
        }
        gc_node_ref_t answered = values.front();
        if (cut.exitValueRoot != rt::kInvalidNodeRef) {
            if (!forward.copyHalf(cut.exitValueRoot, built)) {
                stopForward();
                return built;
            }
            answered = forward.copyOf[cut.exitValueRoot];
        }
        std::vector<gc_node_ref_t> residualMembers;
        residualMembers.reserve(cuts.size());
        for (const Residual &one : cut.outside) {
            residualMembers.push_back(forward.copyOf[one.node]);
        }
        residualMembers.insert(
            residualMembers.end(),
            priorTapeValues.begin(),
            priorTapeValues.end());
        residualMembers.push_back(tapeValue);
        const gc_node_ref_t linValue = buildLinearClosure(
            draft,
            program,
            backwardId,
            halves.closure,
            halves.backward,
            std::span<const gc_node_ref_t>(residualMembers.data(), residualMembers.size()));
        const std::array<gc_node_ref_t, 2> exitHalves{answered, linValue};
        const gc_node_ref_t out = fillTuple(
            draft,
            halves.forward->exitType(),
            std::span<const gc_node_ref_t>(exitHalves.data(), exitHalves.size()));
        // The statements the function's answer waits for (a write of a module variable, a print)
        // are part of what the forward half runs: the answer here is built new, so the statements
        // are copied beside it and the answer is held by a gate that waits for them, as the cut of
        // a straight-line body keeps its own gate.
        gc_node_ref_t result = out;
        if (const gc_node_ref_t sourceExit = function->exitNodeRef();
            sourceExit < function->nodeCount() && waitsOnAStatement(*function, sourceExit)) {
            const StatementPreds preds = statementPredsOf(*function, sourceExit);
            // A statement may wait for the loop itself: it waits for this half's loop.
            if (forward.copyOf[cut.loop] == rt::kInvalidNodeRef) {
                forward.copyOf[cut.loop] = mainOut.loop;
            }
            std::vector<gc_node_ref_t> order, sync;
            const auto carry = [&](const std::vector<gc_node_ref_t> &from,
                                   std::vector<gc_node_ref_t> &into) {
                for (gc_node_ref_t pred : from) {
                    if (!forward.copyHalf(pred, built)) {
                        return false;
                    }
                    into.push_back(forward.copyOf[pred]);
                }
                return true;
            };
            if (!carry(preds.order, order) || !carry(preds.sync, sync)) {
                stopForward();
                return built;
            }
            Type *const answerType = halves.forward->exitType();
            const gc_node_ref_t gate =
                draft.addGateNode(answerType, draft.allocateRuntimeSlot(answerType));
            draft.setNormInputs(gate, std::span<const gc_node_ref_t>(&out, 1));
            if (!order.empty()) {
                draft.setOrderInputs(gate, order);
            }
            if (!sync.empty()) {
                draft.setSyncInputs(gate, sync);
            }
            result = gate;
        }
        draft.setExitNode(result);
        draft.setOutputNode(result);
        draft.setReturnNode(result, rt::GCReturnKind::Self);
    }
    {
        // The backward half: the tangents in, the tape out of the closure, and a loop over the
        // tape.
        auto &draft = group.transaction(backwardId).edit();
        draft.setFuncType(halves.backward);
        Half backward(draft, function, program, true, &cut.outside, &residualIndexOf);
        std::unordered_set<gc_node_ref_t> roundTangentPorts = cut.tangentPorts;
        for (const LoopCut &prior : priors) {
            roundTangentPorts.insert(prior.tangentPorts.begin(), prior.tangentPorts.end());
        }
        backward.branchHook = backwardBranchHook(
            draft,
            backward,
            function,
            program,
            &roundTangentPorts,
            [&backward](gc_node_ref_t join, SplitGraph &) -> gc_node_ref_t {
                const auto at = backward.branchEnum.find(join);
                return at != backward.branchEnum.end() ? at->second : rt::kInvalidNodeRef;
            });
        addResidualCaptures(draft, cuts, backward);
        // The half's closure ports are complete now: the ports are the closure it carries
        // (`GraphDraft::closureType`), the same list and the same order the value the operator
        // makes for the half has.
        // Which parameters take a port is read from the half's own type, as in every other cut
        // (`portParametersOf`): a `()` slot is an answer this half gives, a discrete slot is an
        // argument like any other.
        for (size_t parameter : portParametersOf(halves.backward)) {
            const size_t i           = sourcePorts.size() / 2 + parameter;
            Type *type               = function->funcType()->normTypeAt(i);
            const gc_node_ref_t port = draft.addPortNode(type, draft.allocateRuntimeSlot(type));
            draft.appendNormPort(port);
            backward.portOf[i] = port;
        }
        for (const Residual &one : cut.outside) {
            // An `afterLoop` residual is one of these as well, and it is read the same way --
            // `crossesCut` answers it with its closure port. But it is not walked from here: what
            // it is computed from is the loop cell, which this half cannot copy, and it sits above
            // the exit chain that reads it, so the walk that needs it takes the port. Nothing is
            // recomputed on this side of the cut, and no node is made for a value this half only
            // reads.
            if (one.afterLoop) {
                continue;
            }
            if (!backward.copyHalf(one.node, built)) {
                stopBackward();
                return built;
            }
        }
        // One loop's backward half: a loop over the loop's tape whose state is the tangent. Built
        // for each loop the cut reads, the first loops before the last, so the tangent a later
        // loop's rounds read of an earlier loop is a value of this half like any other.
        const auto tangentTypesOf = [](const LoopCut &cut) {
            std::vector<Type *> types;
            for (size_t j : cut.paired) {
                types.push_back(cut.states[j].tangentType);
            }
            return types;
        };
        // The tangent state each loop ends on, as the readers of its cell see it.
        const size_t outsideCount = cut.outside.size();
        for (size_t k = 0; k < priors.size(); ++k) {
            const gc_node_ref_t priorTapePort = outsideCount + k < backward.closurePorts.size()
                                                    ? backward.closurePorts[outsideCount + k]
                                                    : rt::kInvalidNodeRef;
            if (priorTapePort == rt::kInvalidNodeRef) {
                os << "REINTERP split function=" << function->name()
                   << " skip=" << refusalCauseName(RefusalCause::Backward)
                   << " (a tape has no closure port to be read from)\n";
                noteRefusal(RefusalReading("split", function->name(), RefusalCause::Backward));
                return built;
            }
            LoopSubCut::BackwardOut priorOut;
            if (!LoopSubCut::buildBackward(
                    draft,
                    backward,
                    built,
                    function,
                    priors[k],
                    priorTapes[k],
                    priorTapePort,
                    priorOut,
                    [&]() { stopBackward(); })) {
                return built;
            }
            if (priorOut.loop == rt::kInvalidNodeRef) {
                // A loop of the earlier rounds with no tangent state: no tangent loop, and no
                // tangent projection of its cell to seed. Its value crosses as a residual.
                continue;
            }
            const std::vector<gc_node_ref_t> tangentValues =
                LoopSubCut::tangentValues(draft, function, priors[k], priorOut.loop);
            for (const LoopProjection &one : priors[k].projections) {
                if (!one.tangent) {
                    continue;
                }
                const size_t at = one.collection >= 0 ? priors[k].paired.size() +
                                                            static_cast<size_t>(one.collection)
                                                      : static_cast<size_t>(
                                                            std::find(
                                                                priors[k].paired.begin(),
                                                                priors[k].paired.end(),
                                                                one.state) -
                                                            priors[k].paired.begin());
                backward.seed(one.node, tangentValues[at]);
            }
        }
        const gc_node_ref_t tapePort =
            backward.closurePorts.empty() ? rt::kInvalidNodeRef : backward.closurePorts.back();
        if (tapePort == rt::kInvalidNodeRef) {
            os << "REINTERP split function=" << function->name()
               << " skip=" << refusalCauseName(RefusalCause::Backward)
               << " (the tape has no closure port to be read from)\n";
            noteRefusal(RefusalReading("split", function->name(), RefusalCause::Backward));
            return built;
        }
        const std::vector<Type *> tangentTypes = tangentTypesOf(cut);
        const size_t tangentCount              = cut.paired.size();
        LoopSubCut::BackwardOut mainOut;
        if (!LoopSubCut::buildBackward(
                draft,
                backward,
                built,
                function,
                cut,
                *mainTape,
                tapePort,
                mainOut,
                [&]() { stopBackward(); })) {
            return built;
        }
        const gc_node_ref_t backwardLoop = mainOut.loop;
        // The same chain above the cell as the forward half copies, read on the tangent side: the
        // tangent state the loop ends on is seeded into the tangent projection, so what the chain
        // computes is the tangent of what the forward half's chain computed. A loop no state of
        // which carries a tangent has no tangent loop to end on: its tangent projections are none,
        // and the chain above it reads only values taken after the loop.
        gc_node_ref_t answered = backwardLoop;
        if (cut.exitTangentRoot != rt::kInvalidNodeRef) {
            if (backwardLoop != rt::kInvalidNodeRef) {
                const std::vector<gc_node_ref_t> tangentValues =
                    LoopSubCut::tangentValues(draft, function, cut, backwardLoop);
                for (const LoopProjection &one : cut.projections) {
                    if (!one.tangent) {
                        continue;
                    }
                    const size_t at =
                        one.collection >= 0
                            ? tangentCount + static_cast<size_t>(one.collection)
                            : static_cast<size_t>(
                                  std::find(cut.paired.begin(), cut.paired.end(), one.state) -
                                  cut.paired.begin());
                    backward.seed(one.node, tangentValues[at]);
                }
            }
            if (!backward.copyHalf(cut.exitTangentRoot, built)) {
                stopBackward();
                return built;
            }
            answered = backward.copyOf[cut.exitTangentRoot];
        }
        if (answered == rt::kInvalidNodeRef) {
            stopBackward();
            return built;
        }
        draft.setExitNode(answered);
        draft.setOutputNode(answered);
        draft.setReturnNode(answered, rt::GCReturnKind::Self);
    }
    group.encode();
    const auto *forwardMade  = group.encoded(forwardId);
    const auto *backwardMade = group.encoded(backwardId);
    built.residuals          = cuts.size();
    // `invariants` counts what the forward half takes *before* the loop -- the reading this cell
    // has always printed -- and `after` what it takes from the loop's result, printed only when
    // there is such a value, so that a cut that has none reads exactly as it did.
    size_t takenAfterTheLoop = 0;
    for (const Residual &one : cut.outside) {
        takenAfterTheLoop += one.afterLoop ? 1 : 0;
    }
    os << "REINTERP split function=" << function->name() << " forward=" << rt::toValue(forwardId)
       << " backward=" << rt::toValue(backwardId) << " type="
       << (forwardMade != nullptr && forwardMade->funcType() != nullptr
               ? forwardMade->funcType()->toString()
               : std::string("-"))
       << " residuals=" << built.residuals << " loop=1 tape=" << cut.tape.size()
       << " invariants=" << (cut.outside.size() - takenAfterTheLoop);
    if (takenAfterTheLoop != 0) {
        os << " after=" << takenAfterTheLoop;
    }
    if (camel::core::tag::declaresRecompute(*function)) {
        os << " recompute=1";
    }
    os << " kind=" << camel::core::loopKindName(cut.body.kind) << " states=" << stateCount
       << " tangents=" << tangentCount << '\n';
    built.program  = rt::ProgramHold(*context, group.program());
    built.forward  = const_cast<rt::GCGraph *>(forwardMade);
    built.backward = const_cast<rt::GCGraph *>(backwardMade);
    return built;
}

} // namespace camel::transforms
