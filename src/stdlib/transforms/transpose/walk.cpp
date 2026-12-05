// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "transpose.h"

#include "camel/runtime/branch_draft.h"
#include "camel/runtime/graph.h"
#include "graph/gc_graph_view.h"
#include "jvp.h"
#include "lift.h"
#include "node_operator.h"
#include "node_order.h"
#include "rule_expand.h"
#include "split.h"
#include "transpose/cotangent.h"
#include "transpose/rules.h"
#include "transpose/signature.h"
#include "transpose/walk.h"

// Where the two readings of a reverse loop's round count are stated side by side
// (`ReverseRoundCount`, `reverseFirstRound`, `buildReverseCondRegion`); a loop's transpose is the
// second writer of that count and states it in the same words.
#include "../reverse_loop.h"
// The one spelling of the reverse transform's operator, and the id the table gave it: the nodes
// this walk writes name the operator by id (`transpose_operator.h`).
#include "../transpose_operator.h"

#include "camel/core/derivative.h"
#include "camel/core/forward.h"
#include "camel/core/loop_kind.h"
#include "camel/core/mm.h"
#include "camel/core/operator_table.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/struct.h"
#include "camel/core/tangent_space.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/text.h"
#include "camel/core/type/tree.h"
#include "camel/runtime/draft.h"
#include "camel/runtime/draft_session.h"
#include "camel/utils/assert.h"
#include "graph/graph_view.h"

#include <algorithm>
#include <cstring>
#include <functional>
#include <limits>
#include <queue>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace camel::transforms {

using camel::runtime::gateWaitsOf;
using camel::runtime::valueBehindGates;

namespace mm = camel::core::mm;
namespace rt = camel::runtime;
using camel::core::type::ArrayType;
using camel::core::type::FunctionType;
using camel::core::type::Type;
using camel::runtime::gc_node_ref_t;
using camel::runtime::GraphId;

/// The log's spelling of a cause. Nothing else in this file writes the word: a refusal site records
/// the cause and this spells it, so the log and the caller read one value twice instead of one
/// string being built in eighteen places and parsed back in a nineteenth.
const char *transposeRefusalWord(TransposeRefusalCause cause) {
    switch (cause) {
    case TransposeRefusalCause::None:
        return nullptr;
    case TransposeRefusalCause::Signature:
        return "signature";
    case TransposeRefusalCause::Exit:
        return "exit";
    case TransposeRefusalCause::Output:
        return "output";
    case TransposeRefusalCause::Component:
        return "component";
    case TransposeRefusalCause::Join:
        return "join";
    case TransposeRefusalCause::Condition:
        return "condition";
    case TransposeRefusalCause::ArmTangents:
        return "arm-tangents";
    case TransposeRefusalCause::Arm:
        return "arm";
    case TransposeRefusalCause::Rule:
        return "rule";
    case TransposeRefusalCause::RuleShape:
        return "rule-shape";
    case TransposeRefusalCause::RuleRanks:
        return "rule-ranks";
    case TransposeRefusalCause::Kind:
        return "kind";
    case TransposeRefusalCause::ParameterShape:
        return "parameter-shape";
    case TransposeRefusalCause::LawReadsAValue:
        return "law-reads-a-value";
    case TransposeRefusalCause::ParameterValueNotPromised:
        return "parameter-value-not-promised";
    case TransposeRefusalCause::CotangentOnAPair:
        return "cotangent-on-a-pair";
    case TransposeRefusalCause::State:
        return "state";
    case TransposeRefusalCause::Range:
        return "range";
    case TransposeRefusalCause::CallNoTranspose:
        return "call-no-transpose";
    case TransposeRefusalCause::CallValueMissing:
        return "call-value-missing";
    case TransposeRefusalCause::CallValueComputedByTheBody:
        return "call-value-computed-by-the-body";
    case TransposeRefusalCause::UnreadParameter:
        return "unread-parameter";
    case TransposeRefusalCause::NeedsAValueOutsideTheClosure:
        return "needs-a-value-outside-the-closure";
    case TransposeRefusalCause::NoCotangentArithmetic:
        return "no-cotangent-arithmetic";
    case TransposeRefusalCause::CotangentPortMismatch:
        return "cotangent-port-mismatch";
    case TransposeRefusalCause::LawAnswerShape:
        return "law-answer-shape";
    case TransposeRefusalCause::CalleeBuiltFromAParameter:
        return "callee-built-from-a-parameter";
    }
    return nullptr;
}

/// The order the backward walk visits a graph's nodes in: a node after every node that reads it, so
/// that the cotangent it answers has been handed over before the node is asked.
///
/// The node ids, descending, would rest on the promise that ids are
/// creation order, so a node only reads ids below its own. That promise holds for the graph the
/// front end built and does *not* survive a rewrite: `GraphDraft::addNode` numbers by position and
/// a frozen graph keeps the ids of the version it came from (`GCNodeKind::Dead` is the record a
/// removed node leaves), so a pass that replaces a node with a rule's right side appends the nodes
/// it makes *after* the ones already reading them. Swept by descending id, such a graph visits the
/// new node before the node that feeds it, the cotangent is not there yet, and the walk drops it
/// without a word: `(x * 2.0 + x * 3.0) * 4.0` folded to `(x * 5.0) * 4.0` by `std::cxx::algebra`
/// made `transpose` of it answer 0.0 where the unoptimized program answers 20.0
/// (`test/cases/compile/transforms/transpose_after_algebra.cml`).
///
/// The order itself is `node_order.h#reverseDependencyOrderOf` -- the one answer in the tree to
/// "what order does this graph's own edges impose", shared with the copy walks that read a body
/// forwards (`vmap.cpp`, `modules/transforms/node_order.h`). Keeping a second Kahn walk here, with
/// a tie rule of its own, was a way for the two readings to drift apart for no reason; a walk that
/// needs a node before its readers needs the forward order reversed, and that is what it asks for.
/// On a graph the front end built the two agree id for id (the forward order is the id order, so
/// reversing it is the descending sweep).
std::vector<gc_node_ref_t> cotangentWalkOrder(const camel::runtime::GCGraph *function) {
    return camel::transforms::reverseDependencyOrderOf(*function);
}

/// Transposes a call of a callee that answers the pair (value, tangent) **by the content of that
/// callee**, at whichever path the call stands on -- the straight-line body and an arm both call
/// this, so the two cannot drift apart, and nothing here reads a record of where the callee came
/// from (a record of the graph a lift was taken from is the
/// counter-example -- a transformation's result must depend on the content of its input graph, and
/// on nothing else).
///
/// The rule: the callee is cut (`buildSplitGraph`), the **second half** is transposed, and the call
/// is turned into a call of that transposition. The second half is linear in the tangents, which is
/// what makes this the transposition of the call: the cotangent of the pair's tangent is what its
/// transposition takes, and the cotangents it answers for the tangents are where the call's tangent
/// arguments' cotangents go.
///
/// The second half reads the values the forward half computed, and it reads them **out of its
/// closure** -- so the call site does not assemble a residual argument list: it closes the second
/// half's own graph over the values it stands on (`buildLinearClosure`, the writer the cut itself
/// uses) and calls the transposed member through that closure value. The values are found by
/// identity, not by position: a residual that is a parameter is that parameter's argument, and a
/// residual that is a `with` port is that `with` argument. A residual neither of those is a value
/// the callee computes inside itself, which this call does not stand on -- saying that is a refusal
/// by name, never a guess at a nearby argument.
///
/// `forward` places a source value on the transposed side of the cut (the two paths spell that
/// differently); `deliver` hands a cotangent to a source argument.
bool transposePairCall(
    TransposeState &state, rt::GraphDraft &draft, const PairCall &call,
    const std::function<gc_node_ref_t(gc_node_ref_t)> &forward,
    const std::function<void(gc_node_ref_t, gc_node_ref_t)> &deliver, std::ostream &os,
    std::string &why);

bool buildTransposeMember(
    TransposeState &state, camel::runtime::GCGraph *function, const GraphId member,
    std::ostream &os, const std::vector<bool> &participates, std::vector<size_t> *needs) {
    camel::runtime::GraphDraftGroup &group = state.group;
    if (state.program == nullptr || function == nullptr) {
        return false;
    }
    // One place says why, and it says it as a value: the cause is recorded for the caller, and the
    // log's line is rendered from the same cause. A site adds the *where* -- the node, the uri, the
    // callee -- because that is not the cause and no caller decides anything from it; a site that
    // wanted a sentence of its own would add an enumerator instead of writing one here.
    //
    // The graph is part of the where and is recorded here rather than at the sites, because every
    // refusal is met inside a graph and the lambda is the one place that has it: the sentence keeps
    // saying "this function" only because the name never left the log before.
    WalkContext walkCtx{state, function, os};
    walkCtx.member    = member;
    const auto refuse = [&](TransposeRefusalCause cause,
                            std::optional<size_t> param = std::nullopt) -> void {
        refuseMember(walkCtx, cause, param);
    };
    // The spelling a `ParameterShape` sentence hands a reader: the parameter's place, the name its
    // signature gives it, and the declared type whose extents are missing. Written in one place and
    // asked for by both entrances to that cause -- the law-choice path (`unstatedArrayBehind`
    // below) and the rule-expansion path that met the same fact through `vjp`/`split` -- so the two
    // cannot name different parameters or spell the same declaration two ways.
    const auto noteUnstatedParameter = [&](size_t param) -> void {
        noteUnstatedParameterOf(walkCtx, param);
    };
    // A function that declares `#vjp(rule)`, called with tangents, is its rule: the body is not
    // what is transposed (`reverse_rule.cpp`).
    if (!participates.empty() && function->declaredRule("vjp").has_value()) {
        return buildReverseRuleMember(state, function, member, os, participates);
    }
    // What this member needs is discovered by asking: the body decides which parameters it reads by
    // asking for their values, and nothing in the type says which. The ask is itself a build, so it
    // runs in a draft of its own -- a scratch group, destroyed with the members reserved in it --
    // because the real member's id was reserved before this call and cannot be taken back: what
    // must not be written into it is exactly what a failed attempt would leave behind. The probe's
    // log is an `ostringstream` too: a member that succeeds must not print the requests of its own
    // trial.
    if (!state.inProbe) {
        // One attempt answers only the asks it reaches before the first value it is not handed, and
        // that attempt stops where the port would be: the port has to exist before the walk that
        // reads it. So the probe is repeated while its answer grows -- each round is built with the
        // ports the rounds before it found, and the walk of that round reaches the steps behind
        // them. A body that reads two parameters' values needs two rounds; the bound is only there
        // so a state that kept asking for something new cannot spin.
        std::vector<size_t> found;
        for (size_t round = 0; round < 8; ++round) {
            const size_t known = found.size();
            camel::runtime::GraphDraftGroup scratch(state.context, state.program);
            TransposeState probe{scratch, state.program, {}, state.context, true};
            probe.calleeNeeds[{function, participates}] = found;
            std::ostringstream probeLog;
            const GraphId probeMember = scratch.reserve("transpose_probe", "transpose_probe");
            std::vector<size_t> asked;
            (void)
                buildTransposeMember(probe, function, probeMember, probeLog, participates, &asked);
            for (const size_t at : asked) {
                if (std::find(found.begin(), found.end(), at) == found.end()) {
                    found.push_back(at);
                }
            }
            // The ask is the probe's, so the fact it was a parameter's *shape* is the probe's too:
            // the member being built here answers those parameters from the ports `found` names and
            // never reaches the ask, so a fact recorded only there would be lost with the probe's
            // state. Read here for the same reason `found` is: one discovery, not two.
            if (probe.shapeWanted && !state.shapeWanted) {
                state.shapeWanted = true;
                state.shapeParam  = probe.shapeParam;
                state.shapeName   = probe.shapeName;
                state.shapeType   = probe.shapeType;
            }
            if (found.size() == known) {
                break;
            }
        }
        // `found` is what this half needs and is recorded on the state; nothing prints it. A
        // probe line here would make every reading carry a line no cause asked for.
        state.calleeNeeds[{function, participates}] = found;
    }
    // The graph being built takes the ports the walk fills, so it asks for the shape its ports can
    // honour: the plain one. A closed half answers `(ct) => (cotangents)` at the call site (the
    // resolver, which sees only the type) and this graph still takes the tangents, which is what
    // `same=no` reports until the graph side learns where their cotangents land.
    // The values the body asked for are capture ports of the member, and a port is a parameter of
    // the type the member is called with -- so the set has to be in hand before the signature is
    // written, not after the build that reads it. The probe above is the one that found it, and its
    // answer is read here rather than decided a second time.
    const std::vector<size_t> &capturesOf = state.calleeNeeds[{function, participates}];
    // Which of the law's two readings this signature takes: a fact about the graph, not about the
    // type (`lift.h#liftedParametersOf` says why the two shapes cannot be told apart from a type).
    // `lineage` is the record a forward transform writes on every graph it lifts, so it is the
    // one place this file asks that question; the ports, the participating places and the answer
    // all come from the single reading below.
    const bool liftedSignature = function->lineage() != rt::kInvalidGraphId;
    FunctionType *signature    = transposeSignature(
        function->funcType(),
        participates,
        nullptr,
        &capturesOf,
        liftedSignature);
    if (signature == nullptr) {
        refuse(TransposeRefusalCause::Signature);
        os << '\n';
        return false;
    }
    const size_t nodeCount  = function->nodeCount();
    const size_t paramCount = function->funcType()->normTypesCount();
    // Which places a cotangent is answered for, and which are values the caller fills: this file's
    // reading of the signature (`transposedPlacesOf`, which starts from the lift law's answer in
    // `lift.h#liftedParametersOf`), read once and the same reading `transposeSignature` above took.
    // A set that is not empty belongs to a call site and its flags are read as written; with no
    // set, that reading decides -- the ordinary transposition answers for every parameter, a
    // parameter whose type holds no cotangent stays a value, and a signature that is itself a
    // `Lift` answers for its tangent half and fills the value half, *unless* the function it was
    // lifted from eats only tangents: then the lift is linear in both halves and is read the
    // ordinary way, so it has no value half to fill.
    const LiftedParameters places = transposedPlacesOf(function->funcType(), liftedSignature);
    // Whether any place is outside the answer. When none is, every cotangent that lands on a
    // parameter port is one the answer holds; when some is, a cotangent that lands there is a
    // value's, not an answer's, and `portOfParameter` says which place a port belongs to.
    const bool partial = !participates.empty() || (places.isLift && places.hasValues());
    // Which places the answer is about, and the two readings that decide it, are on
    // `participatesInTheAnswer` in `transpose/walk.h`: the call site's set when it has one and the
    // lift law's reading otherwise. What stays here is the spelling the rest of this file reads.
    walkCtx.partial           = partial;
    walkCtx.participates      = &participates;
    walkCtx.places            = &places;
    const auto participatesOf = [&](size_t at) { return participatesInTheAnswer(walkCtx, at); };
    std::vector<std::string> usedRules;
    walkCtx.book.usedRules = &usedRules;
    // The calls the walk writes through a function value it receives (`transpose(v)` applied to a
    // cotangent). What such a value reaches is only as known as its type says, so the calls are
    // written in one order -- the order the walk meets them in -- and a later one waits for the one
    // before it.
    gc_node_ref_t lastValueCall = rt::kInvalidNodeRef;
    std::vector<uint32_t> armRegionsBuilt;
    // Which parameter a normal port of this function stands for, and which port a parameter asks
    // for.
    // **One walk, and every reader below asks it**, and the walk itself asks the one function that
    // owns the rule (`signature.h#portParametersOf`): `normPorts()` position `i` is
    // `portParameter[i]`, and a parameter asks `portOfParameter[at]`. A `()` place is an answer and
    // not a parameter, so it is the one thing with no port; every other parameter has one -- a
    // plain function, whose every parameter is an argument, degenerates to the identity, and a
    // half's graph declares a port for a parameter by the same list (`buildSplitGraph` reads it
    // too: "a () slot is an answer this half gives, never an argument it takes").
    //
    // A discrete place is an argument like any other: its type is its own tangent space (design
    // principles 9.9), so the half declares it as `int` and the caller passes the zero of that
    // type. Reading it as "no port" -- the older rule -- made a port's position and its parameter's
    // position differ by one wherever a discrete place stood before a parameter with a port:
    // `f(n: int, xs: float[])`'s backward half is `(int, float[])` with ports `dn` and `dxs`, which
    // are parameters 0 and 1, and the walk read `dn`'s cotangent into `dxs`'s member.
    const std::vector<size_t> portParameter = portParametersOf(function->funcType());
    std::vector<size_t> portOfParameter(paramCount, paramCount);
    for (size_t port = 0; port < portParameter.size(); ++port) {
        portOfParameter[portParameter[port]] = port;
    }
    // A value a law reads and no operand of the step hands it: when that value **is** one of this
    // function's own parameters, the member carries it. The parameter becomes a port of the
    // transposed function, standing before the cotangent, filled by the caller with the value it
    // passed to the function (design principles 9.9: "a value the transposition reads has a port";
    // a parameter no rule reads keeps its old shape, so a call site changes only when it has to).
    // The alias `src/stdlib/types.cml#Transpose` is `(ct) => (..Tangent<ParamsOf<F>>)` and cannot
    // spell that port yet -- the type-bundle splice loses multiplicity -- so a member built this
    // way takes one port more than the operator's type promises, and `buildTransposeGraph` counts
    // the two and refuses by name (`entry.cpp`, `ParameterValueNotPromised`).
    //
    // `needs` is the list such a parameter is recorded in; it is the probe's answer, the set the
    // signature is written from (`transposeSignature` writes one parameter per entry) and the list
    // the ports below are built from, so the three cannot disagree about how many ports the member
    // takes. A value that is not a parameter's own -- a product the body computed, a tangent -- is
    // still refused by name: no port can be filled with it.
    const auto parameterOwnValue = [&](gc_node_ref_t value) -> std::optional<size_t> {
        const auto ports = function->normPorts();
        for (size_t port = 0; port < ports.size(); ++port) {
            if (ports[port] != value) {
                continue;
            }
            const size_t at = port < portParameter.size() ? portParameter[port] : paramCount;
            return at < paramCount ? std::optional<size_t>(at) : std::nullopt;
        }
        return std::nullopt;
    };
    // True when this attempt learned something new and has to be made again with one more port.
    const auto askForParameterValue = [&](gc_node_ref_t value) -> bool {
        if (needs == nullptr) {
            return false;
        }
        const std::optional<size_t> at = parameterOwnValue(value);
        if (!at.has_value() || std::find(needs->begin(), needs->end(), *at) != needs->end()) {
            return false;
        }
        needs->push_back(*at);
        return true;
    };
    gc_node_ref_t result = rt::kInvalidNodeRef;
    std::function<gc_node_ref_t(gc_node_ref_t)> knownValue;
    {
        auto &draft = group.transaction(member).edit();
        // The draft exists from here, and not where the context is made: what the zero builders
        // write into is this graph.
        walkCtx.draft = &draft;
        draft.setFuncType(signature);
        // Three shapes reach this, and the type says which one it is: a function of one float, a
        // split half (the residuals as one tuple, the tangents after it), and a plain function of
        // several floats. The first is the single-value pullback; the second and third differ in
        // where the values the graph reads come from -- a residual tuple or the parameters
        // themselves.
        //
        // A fourth shape is the one `split` hands out now: the linear
        // half is the backward graph, closed over the residuals the cut carried, so its parameters
        // are the tangents and the values it cannot compute are **capture ports** of its own graph
        // (`function->closureNodes()`, one per residual, in slot order -- the same list the kernel
        // read when it built the function value). Those values are ports of the transposed graph in
        // turn: the transposed function is handed them when it is called, exactly as it is handed
        // the cotangent, and nothing in any type states how many there are.
        const auto closureOf        = function->closureNodes();
        const bool carriesClosure   = !closureOf.empty();
        const bool bundlesResiduals = !carriesClosure && paramCount > 1 &&
                                      dynamic_cast<const camel::core::type::TupleType *>(
                                          function->funcType()->normTypeAt(0)) != nullptr;
        std::vector<gc_node_ref_t> paramPorts;
        // A parameter a cotangent is answered for is **not** a port of the new graph **by
        // default**: it is what the answer is about, and the caller has no value for it to pass.
        // The exception is the one this walk asks for: a parameter whose value a law's right side
        // really reads is also a port (the loop after this one, from `capturesOf`), because the
        // caller does have that value -- it passed it to the function. What the transposed graph
        // cannot get from the caller it gets from the closure the transposed function carries --
        // the values the cut captured -- and a body that needs a fixed value *not* read as a
        // parameter is written with that value captured, which is the caller's spelling and no
        // business of this port list. So the parameters of an ordinary transposition take no ports,
        // and the cotangent is the only port below; a body that reads a parameter's own value takes
        // that one port as well.
        //
        // That reading rests on the participating flag meaning "this place appears **only as a
        // tangent**": the shape a rule kernel has, and the shape a cut's backward half has, where
        // the values its body reads travel in the closure. A graph whose signature is itself a
        // `Lift` is not that shape: the law writes it as a value half and a tangent half, so its
        // first half is a place the caller fills with a value and only the second half is a place
        // the answer is about. Nothing here decides which half is which -- `places` is the law's
        // answer and `participatesOf` reads it -- so a value place takes its port and a tangent
        // place takes none, in both shapes and by one test.
        std::vector<gc_node_ref_t> portOfParam(paramCount, rt::kInvalidNodeRef);
        {
            for (size_t i = 0; i < paramCount; ++i) {
                if (participatesOf(i)) {
                    continue;
                }
                Type *const portType = function->funcType()->normTypeAt(i);
                if (isUnitType(portType)) {
                    // `()` is a member of the answer and not a parameter: nobody can pass a value
                    // where there is none, so it takes no port.
                    continue;
                }
                // A **discrete** place is the same shape, and the signature says so: its answer
                // member is the zero of its own type ("a space with no reader is still a space"),
                // and the value its body reads rides in the residual -- a discrete parameter's
                // value rides in the residual, so the member does not capture it. Handing it a port
                // here made the transposed member one parameter longer than the operator promised
                // (`ports=2 promised=1`), and the call site had nothing to fill that port with.
                if (participates.empty() && camel::core::isTypedZeroSlot(portType)) {
                    continue;
                }
                const gc_node_ref_t port =
                    draft.addPortNode(portType, draft.allocateRuntimeSlot(portType));
                draft.appendNormPort(port);
                paramPorts.push_back(port);
                portOfParam[i] = port;
            }
        }
        // The values the body asked for and no port gives it are capture ports of the member: one
        // per parameter, of the parameter's own type, in the order the set names them -- which is
        // the order the signature wrote them in, after the value parameters and before the
        // cotangent. A parameter that already stands among the value ports is reused rather than
        // added a second time ("the port is one per parameter"), so the graph's ports and the
        // type's parameters stay one list and a call site fills them by position.
        std::unordered_map<size_t, gc_node_ref_t> capturePortOf;
        for (const size_t at : capturesOf) {
            if (at >= paramCount) {
                continue;
            }
            Type *const portType  = function->funcType()->normTypeAt(at);
            gc_node_ref_t capture = portOfParam[at];
            if (capture == rt::kInvalidNodeRef) {
                capture = draft.addPortNode(portType, draft.allocateRuntimeSlot(portType));
                draft.appendNormPort(capture);
                paramPorts.push_back(capture);
                portOfParam[at] = capture;
            }
            capturePortOf[at] = capture;
        }
        // The cotangent input is the cotangent of the result, in the result's own tangent space --
        // the same answer the signature promises (`transpose/cotangent.cpp#resultCotangentType`),
        // so the port and the parameter cannot drift apart. The residuals, as capture ports of the
        // transposed graph: one port per capture the linear half declares, of the capture's own
        // type, in the closure's order, and the closure tuple the new graph carries is the one the
        // old graph carried -- so the value a caller copies into `transpose(lin)`'s closure lands
        // in the slot that graph reads. Nothing about their number crosses the signature: the count
        // is read here, from the graph.
        std::vector<gc_node_ref_t> closurePorts;
        std::unordered_map<gc_node_ref_t, gc_node_ref_t> closurePortOf;
        walkCtx.book.closurePortOf = &closurePortOf;
        for (const gc_node_ref_t ref : closureOf) {
            const camel::runtime::GCNode *node = function->node(ref);
            const Type *declared               = node != nullptr ? node->dataType() : nullptr;
            if (declared == nullptr) {
                // The capture port takes the residual's own declared type: a port typed `float` for
                // a residual that is not one hands the value to a slot of another width, and a
                // residual with no type at all is a graph whose closure cannot be declared. The
                // node's declaration is the only source of that type, so the walk refuses instead
                // of inventing a `float`.
                refuse(TransposeRefusalCause::Signature);
                os << " closure=" << ref << '\n';
                return false;
            }
            Type *const type         = const_cast<Type *>(declared);
            const gc_node_ref_t port = draft.addPortNode(type, draft.allocateRuntimeSlot(type));
            draft.appendClosureNode(port);
            closurePorts.push_back(port);
            closurePortOf[ref] = port;
        }
        // The witness of a parameter's shape: the closure port that stands for the parameter's
        // own forward value, or invalid. The cut puts a parameter's value in the closure's prefix,
        // in parameter order, ahead of every value the forward half computed, and it always puts
        // there the value of a parameter whose type cannot state its shape. So the witness of
        // parameter `at` is found by position among the closure entries of its own type: the one
        // that stands j-th, where j counts the earlier parameters of that same type (all of which
        // carry a witness, because the type does). A computed value of the same type stands after
        // the prefix and is never reached. The type is compared before the witness is used, so a
        // graph whose closure is not that shape yields none instead of a neighbour's length.
        const auto shapeWitnessOfParameter = [&](size_t at) -> gc_node_ref_t {
            const Type *const portType = at < function->funcType()->normTypesCount()
                                             ? function->funcType()->normTypeAt(at)
                                             : nullptr;
            if (portType == nullptr) {
                return rt::kInvalidNodeRef;
            }
            const std::string wanted = portType->toString();
            size_t earlier           = 0;
            for (size_t q = 0; q < at; ++q) {
                const Type *const other = function->funcType()->normTypeAt(q);
                if (other != nullptr && other->toString() == wanted) {
                    ++earlier;
                }
            }
            size_t seen = 0;
            for (const gc_node_ref_t witness : closureOf) {
                const camel::runtime::GCNode *const witnessNode = function->node(witness);
                const Type *const witnessType =
                    witnessNode != nullptr ? witnessNode->dataType() : nullptr;
                if (witnessType == nullptr || witnessType->toString() != wanted) {
                    continue;
                }
                if (seen++ != earlier) {
                    continue;
                }
                const auto witnessPort = closurePortOf.find(witness);
                return witnessPort != closurePortOf.end() ? witnessPort->second
                                                          : rt::kInvalidNodeRef;
            }
            return rt::kInvalidNodeRef;
        };
        // The source's `with` parameters, as `with` ports of this graph: the value a call supplies,
        // read where the body read it. No cotangent is answered for one -- it is a constant of the
        // differentiation -- so these ports are reads only, and the answer tuple has no member for
        // them.
        std::unordered_map<gc_node_ref_t, gc_node_ref_t> withPortOf;
        walkCtx.book.withPortOf = &withPortOf;
        {
            const size_t withCount =
                function->funcType() != nullptr ? function->funcType()->withTypesCount() : 0;
            const std::span<const gc_node_ref_t> sourceWith = function->withPorts();
            for (size_t i = 0; i < withCount && i < sourceWith.size(); ++i) {
                camel::core::type::Type *withType = function->funcType()->withTypeAt(i);
                if (withType == nullptr) {
                    continue;
                }
                if (function->funcType()->withIsVarAt(i)) {
                    if (camel::core::type::Type *value = camel::core::type::valueTypeOf(withType)) {
                        withType = value;
                    }
                }
                const gc_node_ref_t port =
                    draft.addPortNode(withType, draft.allocateRuntimeSlot(withType));
                draft.appendWithPort(port);
                withPortOf[sourceWith[i]] = port;
            }
        }
        if (carriesClosure && function->closureType() != nullptr) {
            draft.setClosureType(
                const_cast<camel::core::type::TupleType *>(function->closureType()));
        }
        // A closure member is forwarded to the member the transposed graph carries, and nothing
        // about where it came from is asked. A member the cut wrote and
        // a member a caller closed by hand are the same shape -- a port the function is handed --
        // so both answer the same way, and a transposition does not need to know which parameter a
        // member was the value of.
        // The cotangent input's type is the result's own cotangent space, and a function whose
        // result has one is the only function a member is built for (`transposeSignature`'s gate
        // admits exactly those). A null here is a caller that asked for a member of a function the
        // gate refuses: refused by name, never typed `float`.
        Type *const cotangentType = resultCotangentType(function->funcType());
        if (cotangentType == nullptr) {
            refuse(TransposeRefusalCause::Exit);
            os << " exit="
               << (function->funcType() != nullptr && function->funcType()->exitType() != nullptr
                       ? function->funcType()->exitType()->toString()
                       : std::string("?"))
               << '\n';
            return false;
        }
        const gc_node_ref_t cotangentIn =
            draft.addPortNode(cotangentType, draft.allocateRuntimeSlot(cotangentType));
        draft.appendNormPort(cotangentIn);

        // A value the cotangent path does not carry but the transposed graph must reproduce: a
        // branch's condition is computed from the parameters, and the arm that ran is decided by
        // it. These nodes are copied forward, not transposed. Declared here because the zero of a
        // cotangent space reads a value's shape from it (`zeroOf`).
        std::vector<gc_node_ref_t> forwardOf(nodeCount, rt::kInvalidNodeRef);
        walkCtx.forwardOf = &forwardOf;
        // A model with a discrete member that is read member by member: the zero of a member nobody
        // read needs the shape of that member of the model's own forward value, which the cut
        // carried for it (`typeNeedsAShapeWitness` asks it of an aggregate holding an array of
        // unstated extent). The port is the place `memberJoinOf` looks that value up.
        {
            const std::span<const gc_node_ref_t> sourcePorts = function->normPorts();
            for (size_t at = 0;
                 at < sourcePorts.size() && at < function->funcType()->normTypesCount();
                 ++at) {
                const Type *const portType = function->funcType()->normTypeAt(at);
                if ((camel::core::hasPartialTangent(portType) ||
                     portType->code() == camel::core::type::TypeCode::Struct ||
                     portType->code() == camel::core::type::TypeCode::Tuple ||
                     portType->code() == camel::core::type::TypeCode::Array) &&
                    sourcePorts[at] < nodeCount) {
                    forwardOf[sourcePorts[at]] = shapeWitnessOfParameter(at);
                }
            }
        }
        // An aggregate of these values, as a node of the new graph. The rule -- the Fill the
        // builder writes for a tuple literal and for a struct literal, the type's own member order,
        // the identity slots -- is on `aggregateOfMembers` in `transpose/walk.h` and is applied in
        // `transpose/walkmachinery.cpp`.
        const auto aggregateOf = [&walkCtx](
                                     Type *aggregateType,
                                     const std::vector<gc_node_ref_t> &parts) -> gc_node_ref_t {
            return aggregateOfMembers(walkCtx, aggregateType, parts);
        };

        // One member of an aggregate cotangent: a struct's place is named, a tuple's is numbered,
        // the two forms the builder writes for `q.0` and `qq.a`. Read by the sum alone, so it
        // stayed private to `transpose/walkmachinery.cpp` rather than becoming a name here.

        // Every cotangent accumulation in this file goes through this one name, and the rule behind
        // it -- the space's own addition, the aggregate whose sum is its members' sum, the unit
        // place that is handed through, and the space with no addition that is recorded rather than
        // guessed at
        // -- is on `sumOfCotangents` in `transpose/walk.h`, applied in
        // `transpose/walkmachinery.cpp`. What stays here is the spelling the call sites already
        // read.
        const auto accumulate =
            [&walkCtx](Type *space, gc_node_ref_t into, gc_node_ref_t node) -> gc_node_ref_t {
            return sumOfCotangents(walkCtx, space, into, node);
        };
        // A type and its zero, four questions this file asks and does not answer: the cotangent
        // space of a type, the cotangent space of a value, the zero a type states, and the zero of
        // a value. What each one answers, and why it answers no fallback, is on its declaration in
        // `transpose/walk.h`; the rule itself is in `transpose/walkmachinery.cpp`. What stays here
        // is the name the rest of this file already reads, so that a call site asks for a cotangent
        // space instead of carrying a second spelling of one.
        const auto zeroOfType = [&walkCtx](const Type *primal, Type *tangentType) -> gc_node_ref_t {
            return zeroOfCotangentType(walkCtx, primal, tangentType);
        };
        const auto zeroOf = [&walkCtx](gc_node_ref_t valueRef) -> gc_node_ref_t {
            return zeroOfValue(walkCtx, valueRef);
        };
        const auto cotangentSpaceOf = [&walkCtx](const Type *type) -> Type * {
            return cotangentSpaceOfType(walkCtx, type);
        };
        const auto cotangentTypeOf = [&walkCtx](gc_node_ref_t ref) -> Type * {
            return cotangentTypeOfValue(walkCtx, ref);
        };
        // A tuple of these values, as a node of the new graph, and the type that names it: the Fill
        // the builder writes for a state tuple (`builder_control.cpp`, `gir.loop.split`), so a loop
        // that carries more than one value is the shape every consumer of a loop already reads. The
        // rule, and why the types travel with the values, is on `tupleOfValues` in
        // `transpose/walk.h` and applied in `transpose/walkmachinery.cpp`; what stays here is the
        // spelling the rest of this file reads.
        const auto tupleOf = [&](const std::vector<gc_node_ref_t> &parts,
                                 const std::vector<Type *> &partTypes) {
            return tupleOfValues(walkCtx, parts, partTypes);
        };
        // The cotangent of a value in the original graph, as a node of the new one: `k summed
        // cotangents` when the value was used k times, which is the transpose of using it k times.
        std::vector<gc_node_ref_t> cotangent(nodeCount, rt::kInvalidNodeRef);
        std::vector<bool> hasCotangent(nodeCount, false);
        // A constant operand carries no cotangent, but its *value* is what a rule needs (`ct * c`).
        std::vector<gc_node_ref_t> constantOf(nodeCount, rt::kInvalidNodeRef);
        // The node tables are the walk's, and from here on the reading of them is
        // `transpose/walkmachinery.cpp`'s: "is this node a constant", "what is the constant's
        // value", "which space does this value sum in" are asked by more than one node family, so
        // they left the walk with the tables they read (`WalkBookkeeping` in `transpose/walk.h`).
        walkCtx.book.nodeCount    = nodeCount;
        walkCtx.book.cotangent    = &cotangent;
        walkCtx.book.hasCotangent = &hasCotangent;
        walkCtx.book.constantOf   = &constantOf;

        const auto isConstant    = [&](gc_node_ref_t ref) { return isConstantNode(walkCtx, ref); };
        const auto constantValue = [&](gc_node_ref_t ref) -> gc_node_ref_t {
            return constantValueOf(walkCtx, ref);
        };
        // A round's cotangent can land on a value the round only read: that cotangent has to
        // leave the loop, and this is where it is caught. `allowEscapes` is on while a LOOP's
        // body runs -- a branch arm has nowhere to put a capture, so there an outside target is
        // still a refusal. One escaped cotangent is `Escape` (`transpose/walk.h`): the product it
        // is and the value it landed on, both named, because the refusal has to say which node
        // escaped.
        bool allowEscapes = false;
        std::unordered_map<gc_node_ref_t, Escape> escapes;
        // An aggregate value's cotangent, member by member. A member read puts its cotangent in
        // that member's place and leaves the rest empty; the value that holds the aggregate -- a
        // tuple literal, or the **parameter the body reads one member at a time** -- turns the
        // empty places into zeros when the walk reaches it. Keyed by the value, not by the read,
        // because two reads of one aggregate are two places of one cotangent, not two cotangents. A
        // struct's place is its field's index in the declaration and not the symbol the read names
        // it by: the answer is assembled in declaration order (design principles 9.9), so the read
        // is resolved to that index at the `Accs` case below.
        std::unordered_map<gc_node_ref_t, std::vector<gc_node_ref_t>> memberCotangents;
        walkCtx.book.memberCotangents = &memberCotangents;
        // How many places a value of aggregate type has, and whether a value can hold a cotangent
        // at all. Both are questions about one node's type, both are asked by more than one node
        // family, and both are answered in `transpose/walkmachinery.cpp`: `aggregateSlotCount` -- a
        // Fill knows its components, anything else is asked `tree::arity` -- and `holdsACotangent`,
        // which is `tangentSpaceOf` asked of one node's `dataType` and **not** a reading of which
        // half of a signature a place is (that is `participatesOf`'s question, and `lift.h`'s law).
        const auto aggregateSlots = [&](gc_node_ref_t ref) {
            return aggregateSlotCount(walkCtx, ref);
        };
        const auto hasTangentSpace = [&](gc_node_ref_t ref) {
            return holdsACotangent(walkCtx, ref);
        };
        // One line per value whose cotangent is zero because the value cannot hold one: the list is
        // the context's (`book.zeroedValues`), so every reader of a zero contributes to one list.
        const auto noteZero = [&](gc_node_ref_t target, gc_node_ref_t from) {
            noteZeroContribution(walkCtx, target, from);
        };
        // Whether a cotangent landing on `target` is one the answer holds: a closure member's is
        // not and a `with` port's is not -- both are constants of this differentiation -- while an
        // ordinary transposition holds every value's and a partial one only its participating
        // places'. The rule is on `wantsCotangentAt` in `transpose/walk.h`.
        const auto wantsCotangent = [&](gc_node_ref_t target) {
            return wantsCotangentAt(walkCtx, target);
        };
        // Whether a value can receive a cotangent this member *holds*: it is a parameter the answer
        // is given for (`wantsCotangent`), or a value computed from one. A value computed only from
        // parameters the transposition answers nothing about is a number the graph reads, and the
        // answer has no member for it -- so grinding a law there asks the law for the value of a
        // *participating* operand, which is the one thing this graph does not have.
        //
        // The question is asked of every transposition, and not only of a partial one. A plain
        // transposition answers for every parameter that has a tangent space, so a value computed
        // from one of them is reachable -- but a value computed from **nothing but a closure member
        // and constants** is not: `exp(x) * dx` in a cut's second half reads `exp(x)` out of the
        // closure, and the cotangent of `exp(x)` is an answer no parameter holds. Asking the
        // product's law for it asks for `dx`'s value, the one value a transposition never has --
        // which is where `exp`/`sigmoid`/`tanh`/`relu` and both array-product readings stopped
        // (`skip=parameter-shape uri=tensor:multiply`: the operand is a tangent whose shape the
        // declaration leaves open). Reading the reach only
        // under a participating set was the reason the closure-borne operand looked answerable.
        //
        // `grad_of_a_division` is the shape that needs it: `div_tangent`'s body divides a linear
        // numerator by the kernel's own denominator, and the law's answer for the denominator is
        // written in the numerator's -- the tangent's -- value.
        std::vector<int8_t> participantReach(nodeCount, -1);
        std::function<bool(gc_node_ref_t)> reachesAParticipant = [&](gc_node_ref_t target) -> bool {
            if (target >= nodeCount) {
                return true;
            }
            if (participantReach[target] >= 0) {
                return participantReach[target] != 0;
            }
            // A cycle answers "no" rather than recursing: a graph is a DAG and a value that reaches
            // itself is not one this walk can read.
            participantReach[target]           = 0;
            bool reach                         = false;
            const camel::runtime::GCNode *node = function->node(target);
            if (node != nullptr) {
                if (node->kind == rt::GCNodeKind::Port) {
                    reach = wantsCotangent(target);
                } else if (node->kind != rt::GCNodeKind::Data) {
                    // Both input lists, because a value is computed from both: a tuple's components
                    // are the `<>` inputs of the `Fill` that builds it (its only normal input is
                    // the static template of the shape), so reading the normal list alone answered
                    // "this tuple reaches no parameter" for `let t = (x, 2x)` and dropped the
                    // cotangent both of its components needed (`transpose_tuple_component`).
                    // `forward` copies the two lists for the same reason.
                    for (const gc_node_ref_t input : function->normInputsOf(target)) {
                        if (reachesAParticipant(input)) {
                            reach = true;
                            break;
                        }
                    }
                    if (!reach) {
                        for (const gc_node_ref_t input : function->withInputsOf(target)) {
                            if (reachesAParticipant(input)) {
                                reach = true;
                                break;
                            }
                        }
                    }
                }
            }
            participantReach[target] = reach ? 1 : 0;
            return reach;
        };
        // Filing one cotangent on a value, summed with what the place already holds through the
        // space's own addition. The rules -- a cotangent no parameter asks for is not collected, a
        // value with no tangent space records its zero instead, and a space with no addition is
        // recorded rather than guessed at -- are on `addCotangentTo` in `transpose/walk.h` and
        // applied in `transpose/walkmachinery.cpp`; what stays here is the spelling the call sites
        // read.
        const auto addCotangent = [&](gc_node_ref_t ref, gc_node_ref_t node) {
            addCotangentTo(walkCtx, ref, node);
        };
        // The `int[]` of extents one step is handed beside its operands, when the law that answers
        // it asks for one (`sum_from_type_t` and its neighbours read the extents instead of the
        // operand, so that no array stands in for a value the transposition does not have). Set by
        // the `Oper` case for the duration of its answer and cleared after it, so a law of any
        // other step -- an arm's, a call's -- is handed nothing it did not ask for.
        gc_node_ref_t extentsValue = rt::kInvalidNodeRef;
        walkCtx.book.extentsValue  = &extentsValue;
        // One position's cotangent: the rule the index filed for this operator, its right side
        // expanded where the operator stood -- `mul_cotangent(c, ct)`, `neg_cotangent(ct)` -- so no
        // law is written here a second time, and the numbers are the library's (design principles
        // 5.5: one writing). What the expansion is handed, the two shapes it is guarded against,
        // and the extents a step may ask for are on `ruleCotangentOf` in `transpose/walk.h` and
        // applied in `transpose/walkmachinery.cpp`.
        //
        // What stays here is the spelling the call sites read, and `knownValue` -- the walk's own
        // lookup of an operand's value, which the expansion asks for and this file is the one that
        // can answer.
        const auto ruleCotangent = [&](const std::string &ruleName,
                                       std::span<const gc_node_ref_t>
                                           inputs,
                                       size_t position,
                                       gc_node_ref_t ct,
                                       Type *ctType,
                                       std::string &why,
                                       bool &noInstance,
                                       bool &refusedAtTheLaw,
                                       std::optional<size_t> &unboundSlot) -> gc_node_ref_t {
            return ruleCotangentOf(
                walkCtx,
                knownValue,
                ruleName,
                inputs,
                position,
                ct,
                ctType,
                why,
                noInstance,
                refusedAtTheLaw,
                unboundSlot);
        };
        // The rules this member's answer used, once each, in first-use order. The list is the
        // context's (`book.usedRules`); the operator it was asked about travels with it, because
        // the record written beside the list names the step as well as the law.
        const auto noteRule = [&](const std::string &name, std::string_view uri) {
            noteRuleUsed(walkCtx, name, uri);
        };
        // The condition of a branch, copied: the transposed graph decides its arms with the same
        // predicate the forward graph did, at the same values -- which is why the parameters of `f`
        // are parameters of the transposed function too.
        bool complete = true;
        // Whether the last `forward` attempt stopped at a node kind it cannot copy -- the owner of
        // a region, a loop or a branch. That is the whole difference between the two shapes a call
        // site can fail on, so it is recorded where the walk stops rather than guessed at the call.
        bool stoppedAtARegion = false;
        std::function<gc_node_ref_t(gc_node_ref_t)> forward;
        std::function<gc_node_ref_t(gc_node_ref_t)> forwardCore;
        // A value of the source is copied into the region of the new graph that stands for the
        // region it was computed in: a branch's arm that reads a value of its round must not be the
        // place the value is written, because the other arm reads it too. The map is filled while a
        // branch is reversed (source region -> new region).
        std::unordered_map<uint32_t, uint32_t> forwardRegionOf;
        // What the arms of a reversed branch landed on a value that stands in the region the branch
        // stands in (or outside it) and that is no stop: the branch answers it beside the stops'
        // cotangents, and its caller -- the walk of that region -- takes it as a cotangent of the
        // value, right after the call. (value, cotangent), in the order the branch answered them.
        std::vector<std::pair<gc_node_ref_t, gc_node_ref_t>> pendingHome;
        forward = [&](gc_node_ref_t ref) -> gc_node_ref_t {
            if (ref >= nodeCount) {
                return rt::kInvalidNodeRef;
            }
            if (forwardOf[ref] != rt::kInvalidNodeRef) {
                return forwardOf[ref];
            }
            const auto where = forwardRegionOf.find(executingRegionOf(*function, ref));
            if (where == forwardRegionOf.end()) {
                return forwardCore(ref);
            }
            const uint32_t saved = draft.insertRegion();
            draft.setInsertRegion(where->second);
            const gc_node_ref_t made = forwardCore(ref);
            draft.setInsertRegion(saved);
            return made;
        };
        walkCtx.forwardValue = forward;
        forwardCore = [&](gc_node_ref_t ref) -> gc_node_ref_t {
            if (ref >= nodeCount) {
                return rt::kInvalidNodeRef;
            }
            if (forwardOf[ref] != rt::kInvalidNodeRef) {
                return forwardOf[ref];
            }
            // A value the transposed graph carries in its closure is a port of the transposed
            // function, whatever kind of node wrote it: the caller fills the closure, and the graph
            // reads the value there. Which member it is, is the closure's own order -- not a
            // parameter's position and not the node's kind -- so a value captured by a lambda
            // written by hand (`(dx) => 2.0 * x * dx`, `transpose_hand_closed_lambda`) reaches its
            // answer the same way the cut's residual does.
            if (const auto carried = closurePortOf.find(ref); carried != closurePortOf.end()) {
                forwardOf[ref] = carried->second;
                return forwardOf[ref];
            }
            const camel::runtime::GCNode *node = function->node(ref);
            if (node == nullptr) {
                return rt::kInvalidNodeRef;
            }
            if (node->kind == rt::GCNodeKind::Data) {
                forwardOf[ref] = constantValue(ref);
                return forwardOf[ref];
            }
            if (node->kind == rt::GCNodeKind::Port) {
                // A `with` parameter of the source: the transposed graph declares the same port,
                // and that is where the value comes from. It is not a residual the cut carries and
                // not a cotangent this transform answers for.
                if (const auto with = withPortOf.find(ref); with != withPortOf.end()) {
                    forwardOf[ref] = with->second;
                    return forwardOf[ref];
                }
                // A capture the linear half declared is a closure member, which the lookup above
                // answers for whatever kind of node carries it, so nothing is asked of it here.
                const auto &ports = function->normPorts();
                for (size_t i = 0; i < ports.size(); ++i) {
                    if (ports[i] != ref) {
                        continue;
                    }
                    // The port at position `i` of the original graph is the parameter
                    // `portParameter[i]`, asked of the one walk above -- `i` for a plain graph, and
                    // the `i`-th parameter with a tangent space for a half's graph, whose `()`
                    // places take no port. Everything below indexes the *parameter*: `portOfParam`,
                    // `capturePortOf` and `transposeSignature`'s capture list are all keyed that
                    // way, the last one through `funcType()->normTypeAt(at)`, so a port index read
                    // as a parameter index names a different place whenever a parameter without a
                    // tangent space stands before one with a tangent space.
                    const size_t at = i < portParameter.size() ? portParameter[i] : paramCount;
                    // A value the body asked for and the caller hands in as a capture port: the
                    // port stands where the parameter stands, so the member reads the value from
                    // it and nothing is asked of the caller's closure.
                    if (const auto capture = capturePortOf.find(at);
                        capture != capturePortOf.end()) {
                        forwardOf[ref] = capture->second;
                        return capture->second;
                    }
                    if (!bundlesResiduals) {
                        // A parameter that is not answered for stands as the port the caller fills.
                        // A participating one has no port at all -- it is what the answer is a
                        // cotangent of -- and nothing here invents a value for it: what a rule
                        // needs beside the cotangent arrives as an operand of the call it is
                        // expanding
                        // (`pick_at(dxs, [i, len(xs)])` states the length), so the value is a slot
                        // of that call rather than a member of this closure picked by position.
                        // The one exception is a parameter whose place the law reads as a value --
                        // the value half of a `Lift` signature (`lift.h#liftedParametersOf`, and
                        // `#portOfParam`'s note says why): that place takes a port, and the port
                        // stands for the argument the call made -- so a body that reads such a
                        // parameter's value is answered with the value the caller passed, not with
                        // a number this walk made up.
                        forwardOf[ref] =
                            at < portOfParam.size() ? portOfParam[at] : rt::kInvalidNodeRef;
                        if (forwardOf[ref] == rt::kInvalidNodeRef && i < paramCount) {
                            // Neither a port nor a closure slot hands this parameter in. **Nothing
                            // is written here on the parameter's behalf**: a zero array of
                            // the parameter's type must not stand in for its value, which would
                            // answer a law that reads an operand's value with a number that is not
                            // the argument (`#shapeCarrierOf`'s note). What a
                            // law reads off the type alone -- a shape -- is answered where the law
                            // is expanded
                            // (`rule_expand.cpp#answerTheShapeOf`), and what it needs as a value
                            // now arrives as an operand of the node itself (`jvp_linear` /
                            // `jvp_erf` write the `*_stated` twins), so no port of this signature
                            // is asked for it.
                            //
                            // What is recorded here is only the fact the shape repair is about: a
                            // declaration that states no extents, and the parameter whose extents
                            // the walk wanted. The law-choice path refuses on it
                            // (`ParameterShape`), and so does the rule-expansion path when it
                            // cannot do better.
                            Type *const askType = function->funcType()->normTypeAt(at);
                            if (askType != nullptr &&
                                askType->code() == camel::core::type::TypeCode::Array &&
                                // A declaration that states every extent has done its part and is
                                // no shape repair: `float[1, 1, 6, 6]` states its shape, and saying
                                // otherwise is a reading that contradicts itself (`param-type=`
                                // prints the extents the sentence denies). What such a law still
                                // wants is the **value**, and that is the ask below -- a port of
                                // the member, refused by name when the operator cannot promise it
                                // (`ParameterValueNotPromised`). The reading is
                                // `unstatedParameterBehind`'s (`transpose/signature.cpp`), which
                                // asks `statedExtentsOf` the same question and refuses only when
                                // the declaration leaves an extent open, so the two paths name the
                                // same repair.
                                !camel::core::type::statedExtentsOf(askType).has_value()) {
                                // The type states no extent, so nothing can be answered from it:
                                // the walk asks for the value below, as it does for every value a
                                // law reads, and the *build* decides whether that ask fits the type
                                // the operator promised (`buildTransposeGraph`). Refusing here
                                // would be wrong for a call site inside a body, where the caller
                                // carries the value and the member's type is written with it: the
                                // adjoint is then a function of `ct` and of a known value, which
                                // the rule allows. What is recorded is the fact the repair is about
                                // -- which parameter, and the declaration that should state its
                                // shape.
                                if (!state.shapeWanted) {
                                    state.shapeWanted                       = true;
                                    state.shapeParam                        = at;
                                    state.shapeType                         = askType->toString();
                                    const FunctionType *const signatureType = function->funcType();
                                    if (signatureType->hasArgNames()) {
                                        const size_t named = signatureType->withTypesCount() + at;
                                        if (named < signatureType->argNamesCount()) {
                                            state.shapeName =
                                                std::string(signatureType->argNameAt(named));
                                        }
                                    }
                                }
                            }
                        }
                        return forwardOf[ref];
                    }
                    if (paramPorts.empty()) {
                        complete = false;
                        return rt::kInvalidNodeRef;
                    }
                    if (i == 0) {
                        // The residuals themselves: a value the backward half is handed.
                        forwardOf[ref] = paramPorts.front();
                        return forwardOf[ref];
                    }
                    // A tangent's own value is the (i-1)-th residual: that is the whole point of
                    // the residuals -- the value the pullback needs, carried to where it is needed.
                    const auto *bundle = static_cast<const camel::core::type::TupleType *>(
                        function->funcType()->normTypeAt(0));
                    const gc_node_ref_t part = draft.addMemberReadNode(
                        bundle->typeAt(i - 1),
                        static_cast<uint32_t>(i - 1));
                    draft.setNormInputs(
                        part,
                        std::span<const gc_node_ref_t>(&paramPorts.front(), 1));
                    forwardOf[ref] = part;
                    return forwardOf[ref];
                }
                complete = false;
                return rt::kInvalidNodeRef;
            }
            if (nodeOperatorOf(*function, ref) == NodeOperator::Access) {
                const std::optional<MemberRead> read = memberReadOf(*function, ref);
                if (!read.has_value()) {
                    complete = false;
                    return rt::kInvalidNodeRef;
                }
                const gc_node_ref_t tuple = forward(read->value);
                if (tuple == rt::kInvalidNodeRef) {
                    return rt::kInvalidNodeRef;
                }
                const gc_node_ref_t part =
                    read->kind == rt::MemberKind::StructKey
                        ? draft.addMemberReadNode(node->dataType(), read->key)
                        : draft.addMemberReadNode(node->dataType(), read->place);
                draft.setNormInputs(part, std::span<const gc_node_ref_t>(&tuple, 1));
                forwardOf[ref] = part;
                return part;
            }
            if (nodeOperatorOf(*function, ref) == NodeOperator::Fill) {
                const auto fill = fillPayloadOf(*function, ref);
                if (!fill) {
                    complete = false;
                    return rt::kInvalidNodeRef;
                }
                // The copy states the construction again: the template, the copied values
                // and the slot each fills. A construction is a value, so it takes a slot of
                // its own.
                const gc_node_ref_t copiedTemplate = forward(fill->tmpl);
                if (copiedTemplate == rt::kInvalidNodeRef) {
                    return rt::kInvalidNodeRef;
                }
                std::vector<gc_node_ref_t> copiedValues;
                for (gc_node_ref_t input : fill->values) {
                    const gc_node_ref_t copied = forward(input);
                    if (copied == rt::kInvalidNodeRef) {
                        return rt::kInvalidNodeRef;
                    }
                    copiedValues.push_back(copied);
                }
                const gc_node_ref_t made = draft.addConstruction(
                    node->dataType(),
                    copiedTemplate,
                    copiedValues,
                    fill->slots,
                    draft.allocateRuntimeSlot(node->dataType()));
                forwardOf[ref] = made;
                return made;
            }
            if (node->kind == rt::GCNodeKind::Bind) {
                const GraphId target = function->calleeIdOf(ref);
                if (!rt::isValid(target)) {
                    complete = false;
                    return rt::kInvalidNodeRef;
                }
                std::vector<gc_node_ref_t> captures;
                for (gc_node_ref_t input : function->withInputsOf(ref)) {
                    const gc_node_ref_t copied = forward(input);
                    if (copied == rt::kInvalidNodeRef) {
                        return rt::kInvalidNodeRef;
                    }
                    captures.push_back(copied);
                }
                const gc_node_ref_t made = draft.addBindNode(
                    target,
                    node->dataType(),
                    captures,
                    draft.allocateRuntimeSlot(node->dataType()));
                draft.addDependency(target);
                forwardOf[ref] = made;
                return made;
            }
            if (node->kind == rt::GCNodeKind::Func) {
                // A call the cotangent path also needs as a *value* -- a tangent feeds the next
                // tangent, so the second rule needs the first rule's number -- is computed forward
                // as it stands: the same callee graph, its arguments computed forward. It is
                // transposed as well, where its own cotangent arrives; this is only the number.
                const GraphId calleeId = function->calleeIdOf(ref);
                if (!rt::isValid(calleeId)) {
                    complete = false;
                    return rt::kInvalidNodeRef;
                }
                std::vector<gc_node_ref_t> copied;
                for (gc_node_ref_t input : function->normInputsOf(ref)) {
                    const gc_node_ref_t argument = forward(input);
                    if (argument == rt::kInvalidNodeRef) {
                        return rt::kInvalidNodeRef;
                    }
                    copied.push_back(argument);
                }
                const gc_node_ref_t made = draft.addFuncNode(calleeId, node->dataType());
                if (!copied.empty()) {
                    draft.setNormInputs(made, std::span<const gc_node_ref_t>(copied));
                }
                draft.addDependency(calleeId);
                forwardOf[ref] = made;
                return made;
            }
            if (node->kind == rt::GCNodeKind::Gate) {
                // A gate hands on the value it forwards, and what it waits on is a statement, not a
                // value a rule reads: an inlined body ends in one, so the value a rule asks for
                // beside the cotangent can stand behind it. Recomputed from the value alone -- the
                // transposed graph runs no statement.
                const gc_node_ref_t behind = valueBehindGates(*function, ref);
                if (behind == rt::kInvalidNodeRef || behind == ref) {
                    stoppedAtARegion = true;
                    complete         = false;
                    return rt::kInvalidNodeRef;
                }
                const gc_node_ref_t carried = forward(behind);
                if (carried != rt::kInvalidNodeRef) {
                    forwardOf[ref] = carried;
                }
                return carried;
            }
            if (node->kind != rt::GCNodeKind::Oper) {
                // A kind `forward` cannot copy: a loop's rounds, a branch's arms -- a value that
                // comes out of a **region**. Recorded here rather than guessed from the kind of the
                // node a caller happens to have in hand, because the caller's node may be a
                // projection *of* such a value (`Accs` over a loop's cell): the walk stops at the
                // region, and the caller sees only that its projection would not forward.
                stoppedAtARegion = true;
                complete         = false;
                return rt::kInvalidNodeRef;
            }
            const auto *body = function->nodeBodyAs<camel::runtime::GCOperBody>(ref);
            std::vector<gc_node_ref_t> inputs;
            for (gc_node_ref_t input : function->normInputsOf(ref)) {
                const gc_node_ref_t copied = forward(input);
                if (copied == rt::kInvalidNodeRef) {
                    return rt::kInvalidNodeRef;
                }
                inputs.push_back(copied);
            }
            const gc_node_ref_t made = draft.addOperNode(node->dataType(), nullptr, body->uri());
            if (!inputs.empty()) {
                draft.setNormInputs(made, std::span<const gc_node_ref_t>(inputs));
            }
            // The operator's `<>` arguments are ports of the same node, after the normal ones
            // (`OpDef::params` written `withAfterNorm`), and a recomputed value has to be the same
            // operator: a `softmax<1>(x)` rebuilt without its axis is `softmax(x)`, which reads the
            // last axis instead of axis 1. They are recomputed forward like the rest, because the
            // value the pullback reads must carry what the forward call carried.
            std::vector<gc_node_ref_t> with;
            for (gc_node_ref_t input : function->withInputsOf(ref)) {
                const gc_node_ref_t copied = forward(input);
                if (copied == rt::kInvalidNodeRef) {
                    return rt::kInvalidNodeRef;
                }
                with.push_back(copied);
            }
            if (!with.empty()) {
                draft.setWithInputs(made, std::span<const gc_node_ref_t>(with));
            }
            forwardOf[ref] = made;
            return made;
        };

        // The value a rule needs beside the cotangent: a constant read straight, anything else
        // through the residuals -- that is what the residuals were handed over for.
        knownValue = [&](gc_node_ref_t ref) -> gc_node_ref_t {
            if (ref >= nodeCount) {
                return rt::kInvalidNodeRef;
            }
            if (isConstant(ref)) {
                return constantValue(ref);
            }
            return forward(ref);
        };
        // The exit's cotangent is the caller's: `transpose(f)(x, 1.0)` asks what `1.0` pulls back
        // to. It is seeded before the walk, because the walk starts there and goes backwards.
        const gc_node_ref_t oldExit = function->exitNodeRef();
        if (oldExit >= nodeCount) {
            refuse(TransposeRefusalCause::Exit);
            os << '\n';
            return false;
        }
        addCotangent(oldExit, cotangentIn);

        // One arm of a branch, or one round of a loop body: the region, the values inside it whose
        // cotangents are already known, and the ports where the chain stops -- the parameter for an
        // arm, the loop's own state ports for a round. Returns the cotangent each stop received.
        // A single seed and a single stop is the branch's case; a loop body that carries several
        // states hands out one cotangent per state and collects one per state, so the shape has to
        // be a list on both ends.
        bool armsOk = true;
        // What an arm hands back to the residual tuple. A value an arm reads out of the residuals
        // has no forward source inside the arm, so its cotangent has exactly one place to go: the
        // slot it was read from. That is a different statement from a zero inside the arm -- a zero
        // would say the value does not affect the answer, and it does (`x` is what `2x` is computed
        // from). The channel is kept per slot and printed when a cotangent is handed over, because
        // the transposed function does not answer with it: the residuals are the values the cut
        // carried, not parameters a caller differentiates, so this is a second-order quantity.
        // Printing it is what keeps the accounting visible instead of silent.
        std::unordered_map<uint32_t, gc_node_ref_t> residualBack;
        // The order both sweeps below walk the graph in -- the graph's, not the ids'
        // (`cotangentWalkOrder`) -- computed once for this member and shared with every arm.
        const std::vector<gc_node_ref_t> walkOrder = cotangentWalkOrder(function);
        // A branch is transposed the same way in a region as at the top of the graph, so the arm
        // that meets one calls the one place that reverses it. `std::function` and not `auto`
        // because the writer of that place is defined after this arm -- the same seam
        // `forwardInArm` uses, and for the same reason.
        std::function<
            gc_node_ref_t(gc_node_ref_t, gc_node_ref_t, const std::vector<gc_node_ref_t> &)>
            transposeBranchInRegion;
        // When a branch answers the cotangents of several tangent ports (a function of several
        // tangents with a cotangent space), the places in `stops` whose cotangent each arm answers,
        // in the order of the tuple the arm yields; empty when an arm answers one cotangent.
        std::vector<size_t> armStopAnswers;
        const auto runSeeded =
            [&](uint32_t oldRegion,
                const std::vector<ArmSeed> &seeds,
                const std::vector<gc_node_ref_t> &stops) -> std::vector<gc_node_ref_t> {
            std::vector<gc_node_ref_t> local(nodeCount, rt::kInvalidNodeRef);
            std::vector<bool> hasLocal(nodeCount, false);
            std::vector<gc_node_ref_t> portCotangents(stops.size(), rt::kInvalidNodeRef);
            // What the arm does with the cotangents it meets, and the arm's own state: one
            // accumulator per value inside the region, one per stop, the slots a residual goes back
            // into, and the escapes it caught. The rules are on `ArmWalk`, `addLocalCotangent` and
            // `deliverCotangent` in `transpose/walk.h`, applied in `transpose/walkmachinery.cpp`;
            // what stays here is the spelling the arm's walk reads.
            ArmWalk arm;
            arm.oldRegion       = oldRegion;
            arm.stops           = &stops;
            arm.local           = &local;
            arm.hasLocal        = &hasLocal;
            arm.portCotangents  = &portCotangents;
            arm.residualBack    = &residualBack;
            arm.escapes         = &escapes;
            arm.armsOk          = &armsOk;
            arm.allowEscapes    = allowEscapes;
            const auto addLocal = [&](gc_node_ref_t ref, gc_node_ref_t node) {
                addLocalCotangent(walkCtx, arm, ref, node);
            };
            const auto deliver = [&](gc_node_ref_t target, gc_node_ref_t node, gc_node_ref_t from) {
                deliverCotangent(walkCtx, arm, target, node, from);
            };
            // Whether a cotangent landing on `target` is one this arm can pass on: the value is a
            // stop of the arm, or is computed from one, or from a value outside the arm's region
            // that the member answers for. A port of the arm's own region that is no stop is a
            // value of the round -- the iterated element, a taped residual's carrier -- and a
            // value computed from those and constants alone is a number the arm reads, so a law
            // that answers it would ask for the operand beside it that only a tangent has (the
            // same question `reachesAParticipant` answers for the top of the graph, where the
            // receivers are the parameters instead of the stops). Ports of an enclosing region are
            // left as the walk has always read them: reached.
            std::vector<int8_t> receiverReach(nodeCount, -1);
            std::function<bool(gc_node_ref_t)> reachesAReceiver =
                [&](gc_node_ref_t target) -> bool {
                if (target >= nodeCount) {
                    return true;
                }
                if (receiverReach[target] >= 0) {
                    return receiverReach[target] != 0;
                }
                receiverReach[target]              = 0;
                bool reach                         = false;
                const camel::runtime::GCNode *node = function->node(target);
                if (node != nullptr) {
                    if (node->kind == rt::GCNodeKind::Port) {
                        if (std::find(stops.begin(), stops.end(), target) != stops.end()) {
                            reach = true;
                        } else if ([&]() {
                                       // A port of the arm's own region, or of a region the arm
                                       // stands in (the round of the loop it is an arm of), is a
                                       // value of the round.
                                       for (uint32_t at = oldRegion; at != 0;
                                            at          = function->region(at)->parent) {
                                           const auto own = function->regionPorts(at);
                                           if (std::find(own.begin(), own.end(), target) !=
                                               own.end()) {
                                               return true;
                                           }
                                       }
                                       return false;
                                   }()) {
                            reach = false;
                        } else {
                            reach = wantsCotangent(target);
                        }
                    } else if (node->kind != rt::GCNodeKind::Data) {
                        for (const gc_node_ref_t input : function->normInputsOf(target)) {
                            if (reachesAReceiver(input)) {
                                reach = true;
                                break;
                            }
                        }
                        if (!reach) {
                            for (const gc_node_ref_t input : function->withInputsOf(target)) {
                                if (reachesAReceiver(input)) {
                                    reach = true;
                                    break;
                                }
                            }
                        }
                    }
                }
                receiverReach[target] = reach ? 1 : 0;
                return reach;
            };
            for (const ArmSeed &seed : seeds) {
                if (seed.at != rt::kInvalidNodeRef) {
                    addLocal(seed.at, seed.cotangent);
                }
            }
            for (const gc_node_ref_t ref : walkOrder) {
                if (executingRegionOf(*function, ref) != oldRegion || !hasLocal[ref]) {
                    continue;
                }
                const camel::runtime::GCNode *node = function->node(ref);
                if (node == nullptr) {
                    continue;
                }
                if (nodeOperatorOf(*function, ref) == NodeOperator::Fill) {
                    // The `Fill` that built a tuple or a struct: the cotangent that arrived at the
                    // construction is the **whole** aggregate's, and each member's is that member
                    // of it -- the transpose of a construction is the member-wise projection
                    // (design principles 9.9), the rule the main walk applies at `NodeCase::Fill`.
                    // A loop's states are exactly this shape: the body answers the tuple its
                    // `Fill` built, so the round's whole cotangent lands here and leaves by the
                    // members. Without this case the arm stops at the `Fill` with a tuple where a
                    // scalar belongs, which is what `arm-stop region=4 node=29 kind=4` said.
                    const auto fill       = fillPayloadOf(*function, ref);
                    Type *const wholeType = const_cast<Type *>(node->dataType());
                    const std::optional<size_t> wholeArity =
                        wholeType != nullptr ? camel::core::type::tree::arity(wholeType)
                                             : std::nullopt;
                    if (fill && wholeArity.has_value() && *wholeArity > fill->values.size() &&
                        fill->fillKind != rt::GCFillKind::Array) {
                        // A construction written with some members only (the rest come from its
                        // template, and are constants nothing flows back to): the k-th value fills
                        // the slot the construction names for it, and a struct member is read by
                        // its name.
                        for (size_t i = 0; i < fill->values.size(); ++i) {
                            const size_t place = fill->slotOf(i);
                            Type *const memberType =
                                camel::core::type::tree::childType(wholeType, place);
                            if (memberType == nullptr || place >= *wholeArity) {
                                os << "TRANSPOSE function=" << function->name()
                                   << " arm-stop region=" << oldRegion << " node=" << ref
                                   << " kind=fill why=a-member-could-not-be-read\n";
                                armsOk = false;
                                return {};
                            }
                            const gc_node_ref_t part =
                                wholeType->code() == camel::core::type::TypeCode::Struct
                                    ? draft.addMemberReadNode(
                                          memberType,
                                          std::string(
                                              tt::as_ptr<camel::core::type::StructType>(wholeType)
                                                  ->fieldName(place)))
                                    : draft.addMemberReadNode(
                                          memberType,
                                          static_cast<uint32_t>(place));
                            draft.setNormInputs(
                                part,
                                std::span<const gc_node_ref_t>(&local[ref], 1));
                            deliver(fill->values[i], part, ref);
                        }
                        continue;
                    }
                    if (fill && wholeArity.has_value() && *wholeArity == fill->values.size()) {
                        std::vector<Type *> memberTypes;
                        memberTypes.reserve(fill->values.size());
                        for (size_t i = 0; i < fill->values.size(); ++i) {
                            memberTypes.push_back(camel::core::type::tree::childType(wholeType, i));
                        }
                        for (size_t i = 0; i < fill->values.size(); ++i) {
                            const gc_node_ref_t part = componentReadOf(
                                walkCtx,
                                memberTypes,
                                local[ref],
                                static_cast<uint32_t>(i));
                            if (part == rt::kInvalidNodeRef) {
                                os << "TRANSPOSE function=" << function->name()
                                   << " arm-stop region=" << oldRegion << " node=" << ref
                                   << " kind=fill why=a-member-could-not-be-read\n";
                                armsOk = false;
                                return {};
                            }
                            deliver(fill->values[i], part, ref);
                        }
                        continue;
                    }
                }
                if (node->kind == rt::GCNodeKind::Port) {
                    for (size_t i = 0; i < stops.size(); ++i) {
                        if (stops[i] == ref) {
                            portCotangents[i] = local[ref];
                            break;
                        }
                    }
                    continue;
                }
                if (node->kind == rt::GCNodeKind::Func ||
                    (node->kind == rt::GCNodeKind::Call && !function->withInputsOf(ref).empty() &&
                     local[ref] != rt::kInvalidNodeRef)) {
                    // A call inside an arm. **The callee is transposed, not the call rewritten**:
                    // the other way -- having `split` leave the un-lifted call in the arm -- would
                    // change what the cut produces (the tangents are what the lifted call computes,
                    // and the cut's whole point is that the tangent half still calls the lift),
                    // while transposing here is the same move the main walk already makes at a
                    // call, so `transpose` stays the only place that knows how to transpose a call.
                    // The callee gets its own transposed member (once per callee, the same map the
                    // main walk fills), and the call site passes what that member takes: the
                    // arguments as the arm has them, then this node's cotangent.
                    const GraphId calleeId = function->calleeIdOf(ref);
                    auto *callee = rt::isValid(calleeId) ? state.program->graph(calleeId) : nullptr;
                    if (callee == nullptr && node->kind != rt::GCNodeKind::Call) {
                        os << "TRANSPOSE function=" << function->name()
                           << " arm-stop region=" << oldRegion << " node=" << ref
                           << " kind=call callee=none\n";
                        armsOk = false;
                        return {};
                    }
                    // A **rule kernel** call -- `mul_tangent(x, w, dx, dw)` -- is linear in its
                    // tangents, so its transposition answers for the tangents only and takes the
                    // values as ports. Which arguments are tangents is **the rule's** fact,
                    // recorded on this node when `reinterp` expanded the rule that produced it
                    // (`GCNode::tangentArgs`, `addFuncNode`'s last argument), one bit per argument
                    // position: the values are the captures the rule bound, the tangents are the
                    // lambda's own parameters, and the rule writes a tangent wherever its right
                    // side writes it. The rule is the one source; nothing here re-derives the
                    // split, and there is no second table to keep in step when a rule is added.
                    const uint16_t tangentArgs = function->callTangentArgsOf(ref);
                    // The values a call inside an arm takes: a parameter (a stop), a residual
                    // projection, a constant, or a value the arm computes from those -- the shapes
                    // a cut half's arm has. A shape none of them covers still stops the arm by
                    // name. `std::function` rather than `auto`: a value the arm computes is
                    // forwarded by rebuilding the operation from what its own inputs forward to, so
                    // the lambda answers itself -- the same shape `forward` has, and for the same
                    // reason.
                    std::function<gc_node_ref_t(gc_node_ref_t)> forwardInArm;
                    forwardInArm = [&](gc_node_ref_t value) -> gc_node_ref_t {
                        const camel::runtime::GCNode *sourced = function->node(value);
                        if (sourced == nullptr) {
                            return rt::kInvalidNodeRef;
                        }
                        if (sourced->kind == rt::GCNodeKind::Port) {
                            // A capture the linear half declared is a port as well, and the graph
                            // being built already stands a port where it stands: `closurePortOf`,
                            // read first here for the same reason `forward()` reads it first. An
                            // arm of a cut half reads the values the cut carried -- `(x) => x*x`'s
                            // `x` is a residual, not a parameter -- so without this entry the arm's
                            // walk stops on the first parameter a callee's rule needs a value for:
                            // `arm-call region=1 callee=autodiff::mul_tangent<float>`, then
                            // `arm-stop ... arg=0`, then `skip=arm arm=0`.
                            if (const auto capture = closurePortOf.find(value);
                                capture != closurePortOf.end()) {
                                return capture->second;
                            }
                            // The port at position `i` of the original graph **is** parameter `i`,
                            // the same rule `forward()` reads: a graph has one port per parameter,
                            // in the order the parameters stand. The list to read it through is
                            // `portOfParam`, indexed by parameter; `paramPorts` holds one entry per
                            // *value* parameter only, so position `i` in it named the wrong
                            // parameter as soon as a value parameter stood before an answered one.
                            const auto ports = function->normPorts();
                            for (size_t i = 0; i < ports.size(); ++i) {
                                if (ports[i] != value) {
                                    continue;
                                }
                                if (const gc_node_ref_t port = i < portOfParam.size()
                                                                   ? portOfParam[i]
                                                                   : rt::kInvalidNodeRef;
                                    port != rt::kInvalidNodeRef) {
                                    return port;
                                }
                                break;
                            }
                            // Not a parameter: a closure port of the half (a value the cut carried,
                            // the primal a rule reads) is a capture port of this member, and
                            // `forward` is the one entry that knows it.
                            return forward(value);
                        }
                        if (sourced->kind == rt::GCNodeKind::Data) {
                            return constantValue(value);
                        }
                        if (nodeOperatorOf(*function, value) == NodeOperator::Access) {
                            // A residual read: the forward copy answers it -- a member of the tape
                            // element, or of the tuple a parameter carries -- which is where a
                            // `split` half's per-round values are read from. Nothing else is read
                            // here: an `Accs` the forward walk cannot copy is a value this member
                            // has no other way to reach, and the arm stops by name (answering it
                            // from `paramPorts` would name a parameter as the holder of a value
                            // nobody had established it held).
                            return forward(value);
                        }
                        if (sourced->kind == rt::GCNodeKind::Oper) {
                            // A value the arm *computes* and hands to a call: `merged(x) = 2x + 5x`
                            // lifts to a sum whose rule binds the two summands, so the arm's
                            // `add_tangent(2x, 5x, dx, dc)` is passed two numbers that are not
                            // parameters -- and `add_tangent`'s transposed half still takes them as
                            // ports, because they are parameters it answers nothing for. The same
                            // move `forward()` makes for an operator answers it: the operation is
                            // rebuilt in the graph being built from the values its own inputs
                            // forward to, recursively, and nothing is invented -- an input the arm
                            // cannot forward stops the rebuild where it stops.
                            const auto *oper = function->nodeBodyAs<rt::GCOperBody>(value);
                            if (oper != nullptr) {
                                std::vector<gc_node_ref_t> operands;
                                bool allForwarded = true;
                                for (gc_node_ref_t input : function->normInputsOf(value)) {
                                    const gc_node_ref_t copied = forwardInArm(input);
                                    if (copied == rt::kInvalidNodeRef) {
                                        allForwarded = false;
                                        break;
                                    }
                                    operands.push_back(copied);
                                }
                                // The operator's `<>` arguments are ports of the same node, after
                                // the ordinary ones, and a rebuild that dropped them would build a
                                // *different* operator: `softmax(x)` for `softmax<1>(x)`, a member
                                // read with no member. The forward walk copies them for exactly
                                // this reason, and an arm reads the same operators.
                                std::vector<gc_node_ref_t> context;
                                for (gc_node_ref_t input : function->withInputsOf(value)) {
                                    const gc_node_ref_t copied = forwardInArm(input);
                                    if (copied == rt::kInvalidNodeRef) {
                                        allForwarded = false;
                                        break;
                                    }
                                    context.push_back(copied);
                                }
                                if (allForwarded) {
                                    const gc_node_ref_t rebuilt = draft.addOperNode(
                                        sourced->dataType(),
                                        nullptr,
                                        oper->uri());
                                    if (!operands.empty()) {
                                        draft.setNormInputs(
                                            rebuilt,
                                            std::span<const gc_node_ref_t>(operands));
                                    }
                                    if (!context.empty()) {
                                        draft.setWithInputs(rebuilt, context);
                                    }
                                    return rebuilt;
                                }
                            }
                        }
                        return rt::kInvalidNodeRef;
                    };
                    if (node->kind == rt::GCNodeKind::Call) {
                        // A call of a function **value** inside an arm -- the linear half an arm of
                        // the forward half carried in its variant of the residual enum -- is the
                        // same move the main walk makes: the call of `v` becomes the call of
                        // `transpose(v)` on the cotangent, and what it answers goes to the
                        // arguments.
                        const gc_node_ref_t carrier   = function->withInputsOf(ref).front();
                        const gc_node_ref_t forwarded = forwardInArm(carrier);
                        const auto *carrierNode       = function->node(carrier);
                        const auto *linearType = carrierNode != nullptr
                                                     ? tt::as_ptr<FunctionType>(const_cast<Type *>(
                                                           carrierNode->dataType()))
                                                     : nullptr;
                        FunctionType *transposedType =
                            linearType != nullptr
                                ? transposeOperatorType(const_cast<FunctionType *>(linearType))
                                : nullptr;
                        const auto callArguments = function->normInputsOf(ref);
                        const auto *transposedFunction =
                            transposedType != nullptr
                                ? tt::as_ptr<FunctionType>(transposedType->exitType())
                                : nullptr;
                        if (forwarded == rt::kInvalidNodeRef || transposedFunction == nullptr ||
                            transposedFunction->exitType() == nullptr ||
                            callArguments.size() != linearType->normTypesCount()) {
                            os << "TRANSPOSE function=" << function->name()
                               << " arm-stop region=" << oldRegion << " node=" << ref
                               << " kind=call-of-value\n";
                            armsOk = false;
                            return {};
                        }
                        const gc_node_ref_t operand =
                            draft.addOperNode(transposedType, nullptr, transposeOperator());
                        draft.setNormInputs(operand, std::span<const gc_node_ref_t>(&forwarded, 1));
                        Type *const answerType             = transposedFunction->exitType();
                        const gc_node_ref_t transposedCall = draft.addCallNode(answerType);
                        draft.setNormInputs(
                            transposedCall,
                            std::span<const gc_node_ref_t>(&local[ref], size_t(1)));
                        draft.setWithInputs(
                            transposedCall,
                            std::span<const gc_node_ref_t>(&operand, 1));
                        const auto *answerTuple =
                            answerType != nullptr &&
                                    answerType->code() == camel::core::type::TypeCode::Tuple
                                ? tt::as_ptr<camel::core::type::TupleType>(answerType)
                                : nullptr;
                        const size_t answers = answerTuple != nullptr ? answerTuple->size() : 1;
                        if (answers != callArguments.size()) {
                            os << "TRANSPOSE function=" << function->name()
                               << " arm-stop region=" << oldRegion << " node=" << ref
                               << " kind=call-of-value answers=" << answers
                               << " args=" << callArguments.size() << '\n';
                            armsOk = false;
                            return {};
                        }
                        for (size_t k = 0; k < callArguments.size(); ++k) {
                            if (isConstant(callArguments[k])) {
                                continue;
                            }
                            if (answerTuple == nullptr) {
                                deliver(callArguments[k], transposedCall, ref);
                                break;
                            }
                            const gc_node_ref_t part = draft.addMemberReadNode(
                                answerTuple->typeAt(k),
                                static_cast<uint32_t>(k));
                            draft.setNormInputs(
                                part,
                                std::span<const gc_node_ref_t>(&transposedCall, 1));
                            deliver(callArguments[k], part, ref);
                        }
                        continue;
                    }
                    const auto callInputs = function->normInputsOf(ref);
                    // The graph whose transposition this call calls. A kernel and a plain call are
                    // transposed as themselves; a callee that answers the pair is transposed
                    // through its second half, and that branch answers and moves on before this is
                    // read.
                    auto *calleeToTranspose = callee;
                    // The parameters the transposition answers for. Empty = every parameter, which
                    // is what a plain call needs; a kernel answers for its tangents.
                    std::vector<bool> participates;
                    const size_t calleeParams = callee->funcType()->normTypesCount();
                    size_t valueCount         = calleeParams;
                    size_t answerCount        = calleeParams;
                    // Which argument each member of the callee's answer is the cotangent of, as a
                    // position among the call's normal inputs; and which arguments are values the
                    // member reads. Both follow from the same predicate the member's signature was
                    // built from: an answered parameter is passed no
                    // value and answers one cotangent, and the two lists are the parameters'
                    // places.
                    std::vector<size_t> answerAt;
                    std::vector<size_t> valueAt;
                    if (tangentArgs != 0) {
                        size_t tangentCount = 0;
                        for (size_t i = 0; i < calleeParams; ++i) {
                            if (function->isTangentArgument(ref, i)) {
                                ++tangentCount;
                            }
                        }
                        os << "TRANSPOSE function=" << function->name()
                           << " arm-call region=" << oldRegion << " node=" << ref
                           << " callee=" << callee->name() << " args=" << callInputs.size()
                           << " tangent-args=" << tangentCount << '\n';
                        // A mark past the call's last argument says the record and the call do not
                        // belong together: the rule's right side put a tangent somewhere this call
                        // has no argument, and reading the rest of the marks would answer a shape
                        // the call cannot fill.
                        bool markedPastTheCall = false;
                        for (size_t i = calleeParams; i < rt::kTangentArgumentBits; ++i) {
                            markedPastTheCall =
                                markedPastTheCall || function->isTangentArgument(ref, i);
                        }
                        if (markedPastTheCall) {
                            os << "TRANSPOSE function=" << function->name()
                               << " arm-stop region=" << oldRegion << " node=" << ref
                               << " tangent-args=" << tangentCount << " params=" << calleeParams
                               << '\n';
                            armsOk = false;
                            return {};
                        }
                        // Every mark is the position of a tangent, wherever the rule wrote it: the
                        // answered parameters are the marked positions and the values are the rest.
                        participates.assign(calleeParams, false);
                        for (size_t i = 0; i < calleeParams; ++i) {
                            if (function->isTangentArgument(ref, i)) {
                                participates[i] = true;
                                answerAt.push_back(i);
                            } else {
                                valueAt.push_back(i);
                            }
                        }
                        valueCount  = valueAt.size();
                        answerCount = answerAt.size();
                    } else if (answersAPair(callee)) {
                        // A callee that answers the pair (value, tangent). Transposed **by its
                        // content**: the cut is made, its second half is transposed, and this call
                        // becomes a call of that transposition, closed over the values it stands
                        // on. The straight-line body applies the same rule through the same
                        // function
                        // (`transposePairCall`), so the two paths cannot answer differently;
                        // nothing here reads a record of where the callee came from. A hand-written
                        // graph of the same content is the same function and is answered the same
                        // way -- that is the point, not an accident.
                        PairCall pairCall;
                        pairCall.callee    = callee;
                        pairCall.ref       = ref;
                        pairCall.cotangent = local[ref];
                        for (const gc_node_ref_t argument : callInputs) {
                            pairCall.arguments.push_back(argument);
                        }
                        for (const gc_node_ref_t with : function->withInputsOf(ref)) {
                            pairCall.withArguments.push_back(with);
                        }
                        const std::function<void(gc_node_ref_t, gc_node_ref_t)> handOver =
                            [&](gc_node_ref_t target, gc_node_ref_t value) {
                                if (isConstant(target)) {
                                    return;
                                }
                                deliver(target, value, ref);
                            };
                        std::string whyPair;
                        if (!transposePairCall(
                                state,
                                draft,
                                pairCall,
                                forwardInArm,
                                handOver,
                                os,
                                whyPair)) {
                            os << "TRANSPOSE function=" << function->name()
                               << " arm-stop region=" << oldRegion << " node=" << ref
                               << " pair=1 why=" << whyPair << '\n';
                            armsOk = false;
                            return {};
                        }
                        // A rule's own tangent call is taken by the branch above, which reads the
                        // positions its expansion recorded (`isTangentArgument`): the two answer
                        // different questions -- which arguments are tangents, and whether the
                        // callee answers the pair -- so neither contradicts the other.
                        continue;
                    } else {
                        // An ordinary call: which places the transposition answers for and which
                        // are values the member reads is this file's reading of the callee's
                        // signature
                        // (`transposedPlacesOf`, which starts from the lift law's answer in
                        // `lift.h#liftedParametersOf`), the same entry the member's own signature
                        // and its arguments are written from -- with the callee graph's fact about
                        // which of the law's two readings its signature takes. The list is the
                        // parameters' places, so an answered parameter standing before a value is
                        // written correctly.
                        answerCount                         = 0;
                        const LiftedParameters calleePlaces = transposedPlacesOf(
                            callee->funcType(),
                            callee->lineage() != rt::kInvalidGraphId);
                        for (size_t i = 0; i < calleeParams; ++i) {
                            if (calleePlaces.answers(i)) {
                                answerAt.push_back(i);
                                ++answerCount;
                            } else {
                                valueAt.push_back(i);
                            }
                        }
                    }
                    std::vector<gc_node_ref_t> arguments;
                    arguments.reserve(valueAt.size());
                    for (const size_t at : valueAt) {
                        if (at >= callInputs.size()) {
                            os << "TRANSPOSE function=" << function->name()
                               << " arm-stop region=" << oldRegion << " node=" << ref
                               << " arg=" << at << " callee=" << callee->name() << '\n';
                            armsOk = false;
                            return {};
                        }
                        const gc_node_ref_t argument = forwardInArm(callInputs[at]);
                        if (argument == rt::kInvalidNodeRef) {
                            os << "TRANSPOSE function=" << function->name()
                               << " arm-stop region=" << oldRegion << " node=" << ref
                               << " arg=" << callInputs[at] << " callee=" << callee->name() << '\n';
                            armsOk = false;
                            return {};
                        }
                        arguments.push_back(argument);
                    }
                    if (callInputs.size() != calleeParams) {
                        os << "TRANSPOSE function=" << function->name()
                           << " arm-stop region=" << oldRegion << " node=" << ref
                           << " args=" << callInputs.size() << " values=" << valueCount << '\n';
                        armsOk = false;
                        return {};
                    }
                    GraphId transposed   = rt::kInvalidGraphId;
                    const auto knownCall = state.callees.find({calleeToTranspose, participates});
                    if (knownCall == state.callees.end()) {
                        transposed = group.reserve(
                            "transpose_of_" + std::string(calleeToTranspose->name()),
                            "transpose_of_" + std::string(calleeToTranspose->name()));
                        state.callees.emplace(
                            TransposeState::MemberKey{calleeToTranspose, participates},
                            transposed);
                        if (!buildTransposeMember(
                                state,
                                calleeToTranspose,
                                transposed,
                                os,
                                participates)) {
                            os << "TRANSPOSE function=" << function->name()
                               << " arm-stop region=" << oldRegion << " node=" << ref
                               << " callee=" << calleeToTranspose->name() << '\n';
                            armsOk = false;
                            return {};
                        }
                    } else {
                        transposed = knownCall->second;
                    }
                    // The values the member asked for and its own parameters cannot give it: this
                    // arm's call has them among its arguments, one per index of the set, in the
                    // set's order -- the order the member's capture ports stand in -- and they are
                    // arguments of the member, not identities of the callee, so they join
                    // `arguments` and not `callArgs`. A value the arm cannot forward stops the arm
                    // exactly as one of the callee's values would: no partial capture.
                    for (const size_t idx : state.calleeNeeds[{calleeToTranspose, participates}]) {
                        if (idx >= callInputs.size()) {
                            os << "TRANSPOSE function=" << function->name()
                               << " arm-stop region=" << oldRegion << " node=" << ref
                               << " arg=" << idx << " callee=" << calleeToTranspose->name() << '\n';
                            armsOk = false;
                            return {};
                        }
                        const gc_node_ref_t captured = forwardInArm(callInputs[idx]);
                        if (captured == rt::kInvalidNodeRef) {
                            os << "TRANSPOSE function=" << function->name()
                               << " arm-stop region=" << oldRegion << " node=" << ref
                               << " arg=" << callInputs[idx]
                               << " callee=" << calleeToTranspose->name() << '\n';
                            armsOk = false;
                            return {};
                        }
                        arguments.push_back(captured);
                    }
                    // The callee's answers are cotangents, and the types they live in are the ones
                    // its transposed signature answers with -- the tuple `transposeSignature`
                    // built. Read from the function rather than restated as `float`: a callee that
                    // answers an array cotangent must not be read back as a number.
                    //
                    // Both facts the two former fallbacks stood for are refusals, not a missing
                    // source: `transposeSignature` answering nothing means **this callee has no
                    // transpose**, and an answer tuple whose arity is not the count this call site
                    // answers for means the signature and the marks do not belong together. A tuple
                    // of `answerCount` `float`s written in that place is a type nobody computed: it
                    // would hand the caller an `f32` cotangent to read as a `float`.
                    //
                    // GUARD for the arity above, so that the mismatch is not read as a case nobody
                    // tried: the answer tuple is built by `transposeSignature` out of the same
                    // `participates` vector this site counts -- one member per parameter it answers
                    // for -- and `answerCount` is `answerAt.size()`, the set entries of that one
                    // vector. The two numbers are one list read twice, in this function, and the
                    // callee is the graph `participates` was written for (`calleeToTranspose`,
                    // chosen above from the call's own callee). A mismatch therefore means the
                    // callee's signature was built by something other than this walk's count.
                    FunctionType *const calleeSignature = transposeSignature(
                        calleeToTranspose->funcType(),
                        participates,
                        nullptr,
                        &state.calleeNeeds[{calleeToTranspose, participates}],
                        calleeToTranspose->lineage() != rt::kInvalidGraphId);
                    Type *const calleeExit =
                        calleeSignature != nullptr ? calleeSignature->exitType() : nullptr;
                    if (calleeExit == nullptr) {
                        os << "TRANSPOSE function=" << function->name()
                           << " arm-stop region=" << oldRegion << " node=" << ref
                           << " callee=" << calleeToTranspose->name() << " signature\n";
                        armsOk = false;
                        return {};
                    }
                    const auto *calleeAnswerMembers =
                        dynamic_cast<const camel::core::type::TupleType *>(calleeExit);
                    std::vector<Type *> answerComponentTypesStorage;
                    if (calleeAnswerMembers != nullptr &&
                        calleeAnswerMembers->size() == answerCount) {
                        answerComponentTypesStorage.assign(
                            calleeAnswerMembers->types().begin(),
                            calleeAnswerMembers->types().end());
                    }
                    if (answerCount > 1 && answerComponentTypesStorage.size() != answerCount) {
                        // The member answers one cotangent per parameter it answers for, and this
                        // call site delivers one per marked argument: a mismatch is a record that
                        // does not describe this call, and no tuple invented here would describe it
                        // either.
                        os << "TRANSPOSE function=" << function->name()
                           << " arm-stop region=" << oldRegion << " node=" << ref
                           << " callee=" << calleeToTranspose->name() << " answers=" << answerCount
                           << " signature-members=" << answerComponentTypesStorage.size() << '\n';
                        armsOk = false;
                        return {};
                    }
                    Type *const answerType              = calleeExit;
                    const gc_node_ref_t made            = draft.addFuncNode(transposed, answerType);
                    std::vector<gc_node_ref_t> callArgs = arguments;
                    callArgs.push_back(local[ref]);
                    draft.setNormInputs(made, std::span<const gc_node_ref_t>(callArgs));
                    for (size_t i = 0; i < answerCount; ++i) {
                        // The primal's cotangent of value i is the cotangent of the tangent that
                        // carries it; for a plain call (no lift) it is the cotangent of the
                        // argument the i-th answer belongs to, which `answerAt` states: a rule may
                        // write a tangent before a value, so the position is read and not counted.
                        const gc_node_ref_t targetAt = callInputs[answerAt[i]];
                        if (isConstant(targetAt)) {
                            // A constant argument is a known value: it has no cotangent to hand,
                            // the same way the operator rules skip a constant operand (`mul_t`
                            // does).
                            continue;
                        }
                        if (answerCount == 1) {
                            // The member answers a tuple of its one cotangent, as it does for
                            // every count (`transposeSignature`), so the cotangent is its first
                            // member and not the tuple.
                            gc_node_ref_t cotangent = made;
                            if (answerComponentTypesStorage.size() == 1) {
                                cotangent =
                                    draft.addMemberReadNode(answerComponentTypesStorage[0], 0);
                                draft.setNormInputs(
                                    cotangent,
                                    std::span<const gc_node_ref_t>(&made, 1));
                            }
                            deliver(targetAt, cotangent, ref);
                            break;
                        }
                        // The component's type is the one the signature answered for it: the
                        // two counts were compared above, so this read is the member's own type and
                        // not a `float` standing in for a member nobody looked at.
                        const gc_node_ref_t part = draft.addMemberReadNode(
                            answerComponentTypesStorage[i],
                            static_cast<uint32_t>(i));
                        draft.setNormInputs(part, std::span<const gc_node_ref_t>(&made, 1));
                        deliver(targetAt, part, ref);
                    }
                    continue;
                }
                if (nodeOperatorOf(*function, ref) == NodeOperator::Access) {
                    // Reading one member of an aggregate -- a struct weight's `m.w` -- is a
                    // projection, and its adjoint puts the cotangent in that member's place of the
                    // aggregate's own and zero in every other (the main walk's `Accs` case, one
                    // read at a time): the whole is delivered to the value read, so a holder
                    // outside the region leaves through the escape channel as a struct, a holder
                    // inside it takes the sum, and two reads of different members add member by
                    // member.
                    const std::optional<MemberRead> read = memberReadOf(*function, ref);
                    if (!read.has_value()) {
                        os << "TRANSPOSE function=" << function->name()
                           << " arm-stop region=" << oldRegion << " node=" << ref
                           << " kind=accs why=not-a-member-read\n";
                        armsOk = false;
                        return {};
                    }
                    const std::optional<size_t> place = memberPlaceOf(walkCtx, ref, *read);
                    if (!place.has_value()) {
                        armsOk = false;
                        return {};
                    }
                    std::vector<gc_node_ref_t> slots(
                        aggregateSlots(read->value),
                        rt::kInvalidNodeRef);
                    if (*place >= slots.size()) {
                        os << "TRANSPOSE function=" << function->name()
                           << " arm-stop region=" << oldRegion << " node=" << ref
                           << " kind=accs why=the-place-is-past-the-aggregate\n";
                        armsOk = false;
                        return {};
                    }
                    slots[*place]             = local[ref];
                    const gc_node_ref_t whole = memberJoinOf(walkCtx, read->value, slots);
                    if (whole == rt::kInvalidNodeRef) {
                        armsOk = false;
                        return {};
                    }
                    deliver(read->value, whole, ref);
                    continue;
                }
                if (const NodeOperator family = nodeOperatorOf(*function, ref);
                    family == NodeOperator::Cast || family == NodeOperator::Copy) {
                    // A conversion passes a cotangent along when both sides can hold one. A cast
                    // *to* an integer (`int(3x)`) ends the chain by its own type: the value it
                    // produces is a step function, and the cotangent of a step function's output is
                    // zero with respect to its input. A cast *from* one (`float(n)`) hands its
                    // cotangent to the integer, and the delivery above drops it.
                    const auto castInputs = function->normInputsOf(ref);
                    if (!hasTangentSpace(ref)) {
                        noteZero(ref, ref);
                        continue;
                    }
                    // A constant takes no cotangent (an arm that yields a constant yields a copy of
                    // it).
                    if (!castInputs.empty() && !isConstant(castInputs.front())) {
                        deliver(castInputs.front(), local[ref], ref);
                    }
                    continue;
                }
                if (function->view().isBranchValue(ref)) {
                    // A control node inside the region: the cotangent of a join is the cotangent of
                    // the chain downstream of it, and which arm produced the value decides which
                    // arm's chain receives it. The reversal the top of the graph uses is called
                    // here, so a region and the top of the graph reverse a branch one way. It
                    // answers one cotangent per stop of this region, so each part goes to its own
                    // stop -- a state's cotangent to the state's stop and the round's to the
                    // round's -- which is why the parts are read by index rather than handed over
                    // whole.
                    // A cotangent that is an aggregate the machine carries -- a loop's state tuple
                    // -- has no space of its own, but its members do: the tuple is `(int.., bool,
                    // float)`, and the `float` is the state's own cotangent. Design principles 9.9
                    // puts the members that need a gradient inside the machine's aggregates and
                    // leaves the rest out, so the branch is reversed once per differentiable member
                    // and the arms' answers meet at the stops, which is how `sumOfCotangents` adds
                    // them there.
                    if (local[ref] != rt::kInvalidNodeRef && cotangentTypeOf(ref) == nullptr) {
                        Type *const wholeType = const_cast<Type *>(node->dataType());
                        const std::optional<size_t> wholeArity =
                            wholeType != nullptr ? camel::core::type::tree::arity(wholeType)
                                                 : std::nullopt;
                        std::vector<Type *> memberTypes;
                        bool anyMember = false;
                        if (wholeArity.has_value()) {
                            memberTypes.reserve(*wholeArity);
                            for (size_t i = 0; i < *wholeArity; ++i) {
                                memberTypes.push_back(
                                    camel::core::type::tree::childType(wholeType, i));
                                if (cotangentSpaceOf(memberTypes.back()) != nullptr) {
                                    anyMember = true;
                                }
                            }
                        }
                        if (!wholeArity.has_value() || !anyMember) {
                            noteZero(ref, ref);
                            continue;
                        }
                        for (size_t i = 0; i < memberTypes.size(); ++i) {
                            if (cotangentSpaceOf(memberTypes[i]) == nullptr) {
                                continue;
                            }
                            const gc_node_ref_t part = componentReadOf(
                                walkCtx,
                                memberTypes,
                                local[ref],
                                static_cast<uint32_t>(i));
                            if (part == rt::kInvalidNodeRef) {
                                os << "TRANSPOSE function=" << function->name()
                                   << " arm-stop region=" << oldRegion << " node=" << ref
                                   << " kind=join why=a-member-of-the-state-could-not-be-read\n";
                                armsOk = false;
                                return {};
                            }
                            const gc_node_ref_t partCotangent =
                                transposeBranchInRegion(ref, part, stops);
                            for (const auto &landed : pendingHome) {
                                deliver(landed.first, landed.second, ref);
                            }
                            pendingHome.clear();
                            if (!armsOk || partCotangent == rt::kInvalidNodeRef) {
                                return {};
                            }
                        }
                        continue;
                    }
                    const gc_node_ref_t branchCotangent =
                        transposeBranchInRegion(ref, local[ref], stops);
                    for (const auto &landed : pendingHome) {
                        deliver(landed.first, landed.second, ref);
                    }
                    pendingHome.clear();
                    if (!armsOk || branchCotangent == rt::kInvalidNodeRef) {
                        return {};
                    }
                    // The stops the branch answers: every one, or the ones the enclosing branch
                    // answers as a tuple (`armStopAnswers`) -- a branch nested in an arm answers
                    // the same tuple its arm does, so a stop with no cotangent space is no part of
                    // it.
                    std::vector<size_t> answered;
                    if (armStopAnswers.empty()) {
                        for (size_t i = 0; i < stops.size(); ++i) {
                            answered.push_back(i);
                        }
                    } else {
                        answered = armStopAnswers;
                    }
                    std::vector<Type *> stopTypes;
                    stopTypes.reserve(answered.size());
                    for (const size_t at : answered) {
                        stopTypes.push_back(cotangentTypeOf(stops[at]));
                    }
                    // A branch that answers a different number of parts than the region places is
                    // the walk's own defect, and it is named rather than placed by guess: a part
                    // written at a stop it does not belong to is one state's cotangent read as
                    // another's.
                    if (answered.size() > 1) {
                        const std::optional<size_t> producedArity =
                            camel::core::type::tree::arity(draft.header(branchCotangent)->dataType);
                        if (!producedArity.has_value() || *producedArity != answered.size()) {
                            os << "TRANSPOSE function=" << function->name()
                               << " arm-stop region=" << oldRegion << " node=" << ref
                               << " kind=join why=a-branch-answers-a-different-number-of-parts-"
                                  "than-this-region-places\n";
                            armsOk = false;
                            return {};
                        }
                    }
                    for (size_t i = 0; i < answered.size(); ++i) {
                        // One stop is answered by the arms whole; several are answered as a tuple.
                        const gc_node_ref_t part = answered.size() == 1
                                                       ? branchCotangent
                                                       : componentReadOf(
                                                             walkCtx,
                                                             stopTypes,
                                                             branchCotangent,
                                                             static_cast<uint32_t>(i));
                        if (part == rt::kInvalidNodeRef) {
                            os << "TRANSPOSE function=" << function->name()
                               << " arm-stop region=" << oldRegion << " node=" << ref
                               << " kind=join stop=" << answered[i]
                               << " why=a-part-of-a-branch-has-no-type-here\n";
                            armsOk = false;
                            return {};
                        }
                        const gc_node_ref_t summed = sumOfCotangents(
                            walkCtx,
                            stopTypes[i],
                            portCotangents[answered[i]],
                            part);
                        if (summed == rt::kInvalidNodeRef) {
                            os << "TRANSPOSE function=" << function->name()
                               << " arm-stop region=" << oldRegion << " node=" << ref
                               << " kind=join stop=" << answered[i]
                               << " why=no-addition-for-a-stop\n";
                            armsOk = false;
                            return {};
                        }
                        portCotangents[answered[i]] = summed;
                    }
                    continue;
                }
                if (node->kind != rt::GCNodeKind::Oper) {
                    // Named, not silent: an arm whose body holds something other than an operator
                    // with a transpose rule stops here, and the line says which node and which
                    // kind, so the next reader sees what shape the arm has (a lifted call is a
                    // FUNC) rather than only that the arm failed.
                    os << "TRANSPOSE function=" << function->name()
                       << " arm-stop region=" << oldRegion << " node=" << ref
                       << " kind=" << static_cast<int>(node->kind) << '\n';
                    armsOk = false;
                    return {};
                }
                // The same rule as the caller's walk: a cotangent with nowhere to go stops at the
                // type. Inside a loop body the shape it stops is `s + float(n)` -- `float(n)` has
                // one operand and it is an integer, so the round's cotangent does not reach it, and
                // the loop needs no accumulator for it.
                {
                    if (!hasTangentSpace(ref)) {
                        noteZero(ref, ref);
                        continue;
                    }
                    bool anyReceiver = false;
                    for (const gc_node_ref_t operand : function->normInputsOf(ref)) {
                        if (!isConstant(operand) && hasTangentSpace(operand) &&
                            reachesAReceiver(operand)) {
                            anyReceiver = true;
                            break;
                        }
                    }
                    if (!anyReceiver) {
                        for (const gc_node_ref_t operand : function->normInputsOf(ref)) {
                            if (!isConstant(operand)) {
                                noteZero(operand, ref);
                            }
                        }
                        continue;
                    }
                }
                const auto inputs = function->normInputsOf(ref);
                const auto *body  = function->nodeBodyAs<camel::runtime::GCOperBody>(ref);
                // The step's cotangent space, asked once: the law is chosen at it and the rule's
                // right side is expanded at it. `hasTangentSpace` above is what makes this non-null
                // -- a value with no cotangent space never reaches the law -- so a null here is the
                // walk's own defect and not the program's.
                Type *const armCotangentType = cotangentTypeOf(ref);
                if (armCotangentType == nullptr) {
                    os << "TRANSPOSE function=" << function->name()
                       << " arm-stop region=" << oldRegion << " node=" << ref
                       << " no-cotangent-space\n";
                    armsOk = false;
                    return {};
                }
                std::string chosenRule;
                std::string ruleWhy;
                // The `<>` value the node carries at each of its ports, so a law whose left side
                // spells its own configuration is asked about the node's: `constantOf` reads the
                // static slot a DATA node names and answers nothing for a port the node passes as a
                // value.
                const std::function<std::optional<slot_t>(gc_node_ref_t)> valueOf =
                    [&](gc_node_ref_t node) -> std::optional<slot_t> {
                    const slot_t *value =
                        ::camel::transforms::payload_detail::constantOf(*function, node);
                    return value != nullptr ? std::optional<slot_t>(*value) : std::nullopt;
                };
                const RuleChoice armChoice = chooseTransposedRule(
                    *state.context,
                    body->uri(),
                    inputs,
                    inputs.size(),
                    [&](gc_node_ref_t node) -> const Type * {
                        const camel::runtime::GCNode *at = function->node(node);
                        return at != nullptr ? at->dataType() : nullptr;
                    },
                    armCotangentType,
                    nullptr,
                    nullptr,
                    nullptr,
                    &valueOf);
                if (armChoice.rule.name.empty()) {
                    armsOk = false;
                    refuse(TransposeRefusalCause::Rule);
                    os << " uri=" << body->uri() << " reason=" << armChoice.why << '\n';
                    return {};
                }
                chosenRule = armChoice.rule.name;
                noteRule(chosenRule, body->uri());
                for (size_t i = 0; i < inputs.size(); ++i) {
                    if (isConstant(inputs[i])) {
                        continue;
                    }
                    if (!hasTangentSpace(inputs[i])) {
                        // An operand that cannot hold a cotangent is not a position the law has to
                        // answer for: `pick_at(dxs, at)` states the length in an `int[]`, and the
                        // law's right side answers the array alone. Asking it for the position of
                        // the length is a question with no answer, and answering it "the rule's
                        // right side answers one name" is not what the reader did. Recorded as the
                        // zero it is, the same way the caller's walk treats such an operand.
                        noteZero(inputs[i], ref);
                        continue;
                    }
                    if (!reachesAReceiver(inputs[i])) {
                        // A known value of the round: nothing flows back to it.
                        continue;
                    }
                    std::string why;
                    bool noInstance      = false;
                    bool refusedAtTheLaw = false;
                    std::optional<size_t> unboundSlot;
                    const gc_node_ref_t answer = ruleCotangent(
                        chosenRule,
                        inputs,
                        i,
                        local[ref],
                        armCotangentType,
                        why,
                        noInstance,
                        refusedAtTheLaw,
                        unboundSlot);
                    if (answer == rt::kInvalidNodeRef) {
                        armsOk = false;
                        if (refusedAtTheLaw) {
                            // The walk recorded and printed the refusal where the law met the step
                            // (`ruleCotangent`): the value handed to its cotangent port would not
                            // enter it, or the shape it answered is not its operand's. A cause
                            // written here would overwrite one about a value it did reach.
                            return {};
                        }
                        // Two facts, and the expansion names which one it met: `noInstance` means
                        // the law was named and would not instantiate at these operand types -- for
                        // a body written once per rank, the ranks outside the set it serves -- and
                        // a reader acts on that by writing the missing shape's law. Every other
                        // failure is the walk failing to reach a value, which is a different edit.
                        // Naming the first as the second is how the builder's "no matching
                        // function" sentence reached a reader as though the transform had nothing
                        // to say.
                        std::optional<size_t> unstated;
                        if (!noInstance && unboundSlot.has_value() &&
                            *unboundSlot < inputs.size()) {
                            // The operand the law read, walked back to a parameter of this
                            // function. When one is behind it, the value was a **shape** the
                            // declaration does not write down, so the refusal is the shape's and
                            // not a lost value's: the same cause, the same sentence and the same
                            // repair as the law-choice path, which is the whole point of one class
                            // having one word. The reader takes the function's face, not the
                            // function: the walk-back asks a node's type, kind, ports and inputs.
                            const camel::graph::FrozenGraphAdapter face(*function);
                            unstated = unstatedParameterBehind(
                                &face,
                                inputs[*unboundSlot],
                                portParameter,
                                paramCount,
                                nodeCount);
                        }
                        // A law that takes the extents of the operands' type as its last port has
                        // no instance for an array whose type states none: the declaration is the
                        // repair, not the law (`unstatedParameterForExtentsLaw`).
                        if (!unstated.has_value() && noInstance) {
                            unstated = unstatedParameterForExtentsLaw(
                                walkCtx,
                                body->uri(),
                                inputs,
                                portParameter);
                        }
                        if (unstated.has_value()) {
                            refuse(TransposeRefusalCause::ParameterShape, *unstated);
                            noteUnstatedParameter(*unstated);
                            os << " uri=" << body->uri() << " node=" << ref << " position=" << i
                               << " param=" << *unstated
                               << " param-type=" << state.refusal.paramType << '\n';
                            return {};
                        }
                        if (!noInstance) {
                            // The value the law read is a parameter's own: the member carries it as
                            // a port (`#askForParameterValue`), so this attempt stops and the probe
                            // asks for the member again with the port in hand.
                            if (unboundSlot.has_value() && *unboundSlot < inputs.size() &&
                                askForParameterValue(inputs[*unboundSlot])) {
                                return {};
                            }
                            refuse(TransposeRefusalCause::LawReadsAValue);
                            // The operands, because the two answers to this refusal are told apart
                            // by them and a reader has nothing else: an operand whose declaration
                            // writes its extents is a shape to write down (and this cause's
                            // neighbour, `ParameterShape`, says so when one is behind it), while a
                            // pair whose types state no extents is a value to carry. The list is
                            // the node's normal inputs in order, the ct not among them.
                            os << " uri=" << body->uri() << " position=" << i << " unbound-operand="
                               << (unboundSlot.has_value() ? std::to_string(*unboundSlot) : "-")
                               << " operand-types=";
                            for (size_t operand = 0; operand < inputs.size(); ++operand) {
                                const camel::runtime::GCNode *const inputNode =
                                    function->node(inputs[operand]);
                                os << (operand == 0 ? "" : ",")
                                   << (inputNode != nullptr
                                           ? camel::core::type::typeToString(inputNode->dataType())
                                           : std::string("?"));
                            }
                            os << " reason=" << why << '\n';
                            return {};
                        }
                        refuse(TransposeRefusalCause::RuleRanks);
                        state.refusal.node = ref;
                        state.refusal.uri  = std::string(body->uri());
                        state.refusal.rule = chosenRule;
                        {
                            const camel::graph::FrozenGraphAdapter face(*function);
                            state.refusal.ranks = operandRanksText(&face, inputs);
                        }
                        state.refusal.expansion = why;
                        os << " uri=" << body->uri() << " rule=" << chosenRule << " position=" << i
                           << " ranks=" << state.refusal.ranks << " operands=" << inputs.size()
                           << " reason=" << why << '\n';
                        return {};
                    }
                    deliver(inputs[i], answer, ref);
                }
                continue;
            }
            return portCotangents;
        };
        // A single seed and a single stop: the branch's case, which is what every arm of a branch
        // is. A loop body is the same walk with one seed and one stop per state it carries. The arm
        // itself is `armCotangentOf` in `transpose/walk.h`: the walk seeded once and stopped at the
        // arm's own region.
        const auto runArm = [&](uint32_t oldRegion,
                                gc_node_ref_t armResult,
                                gc_node_ref_t armCotangent,
                                const std::vector<gc_node_ref_t> &stops) -> gc_node_ref_t {
            return armCotangentOf(walkCtx, runSeeded, oldRegion, armResult, armCotangent, stops);
        };

        // The adjoint of reading a value **member by member** (`q.0` by place, `qq.a` by name) is
        // that value's own cotangent, assembled member by member -- `Tangent<(float, float)>` is
        // the tuple of the members' tangents and `Tangent<Point>` the struct of them, in the
        // declaration's order (design principles 9.9). Such a value never receives a whole
        // cotangent from anywhere else: the `Accs` case below files each member's cotangent in
        // `book.memberCotangents` and marks the value answered, and this is the join that turns
        // those places back into the value the answer, or a call's cotangent port, needs.
        //
        // Two readers ask it, so it is written once: a **parameter** the body read that way
        // (`Port`'s case), and a **call's answer** the body read that way -- the member of that
        // call is handed the whole cotangent of what the call answered, and a component's cotangent
        // is not that whole. The join and the refusals it makes are on `joinMemberReadOf` in
        // `transpose/walk.h` and applied in `transpose/walkmachinery.cpp`.
        const auto joinMemberRead = [&](gc_node_ref_t ref,
                                        const std::vector<gc_node_ref_t> &slots) -> bool {
            return joinMemberReadOf(walkCtx, ref, slots);
        };

        // The walk runs the graph backwards in the graph's own order: every node after the nodes
        // that read it (`cotangentWalkOrder`), which is the order the ids give for a graph the
        // front end built and is not what the ids give for a graph a rewrite has changed. A
        // branch's arms are regions, not ids, so they are walked by `runArm` when the branch is
        // reached.
        // A branch is transposed the same way wherever it sits. The cotangent of a join is the
        // cotangent of the chain downstream of it; which arm produced the value decides which
        // arm's chain receives it. Both arms are built, each in its own region, and the join
        // picks one -- so the two arms' cotangents are joined, not added: only one of them ran.
        // Where an arm's chain stops is a parameter and not a fact read here, because it is a
        // fact about the caller's graph: the top level stops at the tangents the answer is asked
        // for, and a region stops at its own ports.
        // What the arms of the branch being reversed answer: the cotangent of the stop they end
        // at. It is the join's own cotangent type when the join yields one value, and the stop's
        // when the join yields a tuple of tangents of which each arm answers one stop.
        Type *branchAnswerType  = nullptr;
        transposeBranchInRegion = [&](gc_node_ref_t joinRef,
                                      gc_node_ref_t ctIn,
                                      const std::vector<gc_node_ref_t> &stops) -> gc_node_ref_t {
            Type *joinType =
                branchAnswerType != nullptr ? branchAnswerType : cotangentTypeOf(joinRef);
            if (joinType == nullptr) {
                Type *const arrived = cotangentTypeOf(ctIn);
                if (arrived != nullptr) {
                    joinType = arrived;
                }
            }
            const auto arms       = function->view().armResultsOf(joinRef);
            const auto normBranch = function->normInputsOf(joinRef);
            if (joinType == nullptr || arms.size() < 2 || normBranch.empty()) {
                // A join this walk cannot reverse used to answer `invalid` with nothing said, and a
                // silent invalid is the failure this walk is worst at: the caller of this place
                // only sees "no cotangent for the stop", which reads like a chain that simply
                // ended. The three values are printed together rather than three separate refusals,
                // because which of them is empty is the whole question a reader has.
                os << "TRANSPOSE function=" << function->name()
                   << " arm-join-entry region=" << executingRegionOf(*function, joinRef)
                   << " ref=" << joinRef << " joinType=" << (joinType == nullptr ? "null" : "ok")
                   << " arms=" << arms.size() << " norm=" << normBranch.size() << '\n';
                return rt::kInvalidNodeRef;
            }
            // The join carries whichever arm's cotangent came back, so its value type is the
            // cotangent of the value it joins -- read from the source node. A join created as
            // `float` and then fed one `f32` arm and one `f32` arm breaks the graph's own edge
            // invariant ("arm 0 yields a f32, the merge is a float"), which is a graph the run
            // cannot carry.
            //
            // The branch's own norm input is the condition this arm was chosen by, and it is
            // wired at the close with the arm count and the join's type: the pair is one branch,
            // written in three steps (`camel/runtime/branch_draft.h`).
            // The branch stands where the draft is writing: the function's body, or a round of a
            // loop.
            const uint32_t home         = draft.insertRegion();
            const uint32_t joinRegion   = executingRegionOf(*function, joinRef);
            const auto savedHome        = forwardRegionOf.find(joinRegion);
            const bool hadHome          = savedHome != forwardRegionOf.end();
            const uint32_t previousHome = hadHome ? savedHome->second : 0;
            forwardRegionOf[joinRegion] = home;
            struct RestoreHome {
                std::unordered_map<uint32_t, uint32_t> &map;
                uint32_t key;
                bool had;
                uint32_t previous;
                ~RestoreHome() {
                    if (had) {
                        map[key] = previous;
                    } else {
                        map.erase(key);
                    }
                }
            } restoreHome{forwardRegionOf, joinRegion, hadHome, previousHome};
            rt::BranchScope<decltype(draft)> branch(draft);
            // The selector is the branch's first normal input; the others are the arms' values.
            const auto conditionInputs = normBranch;
            if (conditionInputs.empty()) {
                refuse(TransposeRefusalCause::Condition);
                os << '\n';
                branch.discard();
                return rt::kInvalidNodeRef;
            }
            const gc_node_ref_t condition = forward(conditionInputs.front());
            if (!complete || condition == rt::kInvalidNodeRef) {
                refuse(TransposeRefusalCause::Condition);
                os << '\n';
                branch.discard();
                return rt::kInvalidNodeRef;
            }
            // A condition is a choice, not a magnitude: the branch that ran is decided by it, and
            // the transposed graph copies it forward rather than differentiating it. So the
            // cotangent never reaches it, and the reading would say nothing about a value that is
            // in the middle of the graph unless it is said here -- a bool contributes zero because
            // it has no tangent space, and that is a fact about the derivative, not an omission.
            if (!hasTangentSpace(conditionInputs.front())) {
                noteZero(conditionInputs.front(), joinRef);
            }
            // In a round of a loop, an arm may land a cotangent on a value the round only read;
            // that cotangent leaves the loop through the escapes, and a node of an arm is not a
            // node the rest of the round can read. So each arm keeps its own escapes, and the
            // branch answers them beside the stops' cotangents: an arm that did not reach a value
            // answers its zero.
            const bool inLoop       = allowEscapes;
            const bool carryEscapes = true;
            struct RestoreAllow {
                bool &flag;
                bool previous;
                ~RestoreAllow() { flag = previous; }
            } restoreAllow{allowEscapes, allowEscapes};
            allowEscapes = true;
            std::vector<std::vector<std::pair<gc_node_ref_t, Escape>>> armEscapes(arms.size());
            std::vector<uint32_t> builtRegions;
            std::vector<gc_node_ref_t> answers;
            for (size_t k = 0; k < arms.size(); ++k) {
                const uint32_t oldRegion = executingRegionOf(*function, arms[k]);
                const uint32_t newRegion = branch.addArm(home);
                draft.setInsertRegion(newRegion);
                std::unordered_map<gc_node_ref_t, Escape> outerEscapes;
                if (carryEscapes) {
                    outerEscapes = std::move(escapes);
                    escapes.clear();
                }
                gc_node_ref_t armCotangent = rt::kInvalidNodeRef;
                if (armStopAnswers.empty()) {
                    armCotangent = runArm(oldRegion, arms[k], ctIn, stops);
                } else {
                    // The arm answers a tuple: the cotangent of each tangent port that has a space,
                    // the zero of its own space for a port the arm did not reach.
                    const std::vector<gc_node_ref_t> back =
                        runSeeded(oldRegion, {ArmSeed{arms[k], ctIn}}, stops);
                    std::vector<gc_node_ref_t> parts;
                    std::vector<Type *> partTypes;
                    bool complete = !back.empty();
                    for (const size_t at : armStopAnswers) {
                        Type *const space = cotangentTypeOf(stops[at]);
                        gc_node_ref_t got = at < back.size() ? back[at] : rt::kInvalidNodeRef;
                        if (got == rt::kInvalidNodeRef && space != nullptr) {
                            got = zeroOf(stops[at]);
                        }
                        complete = complete && got != rt::kInvalidNodeRef && space != nullptr;
                        parts.push_back(got);
                        partTypes.push_back(space);
                    }
                    if (complete && armsOk) {
                        armCotangent = tupleOf(parts, partTypes).first;
                    }
                }
                if (carryEscapes) {
                    armEscapes[k].assign(escapes.begin(), escapes.end());
                    escapes = std::move(outerEscapes);
                }
                if (!armsOk || armCotangent == rt::kInvalidNodeRef) {
                    refuse(TransposeRefusalCause::Arm);
                    os << " arm=" << k << '\n';
                    branch.discard();
                    return rt::kInvalidNodeRef;
                }
                builtRegions.push_back(newRegion);
                answers.push_back(armCotangent);
                draft.setInsertRegion(home);
                armRegionsBuilt.push_back(newRegion);
            }
            // The values the arms landed a cotangent on, in node order.
            std::vector<gc_node_ref_t> escaped;
            for (const auto &one : armEscapes) {
                for (const auto &entry : one) {
                    if (std::find(escaped.begin(), escaped.end(), entry.first) == escaped.end()) {
                        escaped.push_back(entry.first);
                    }
                }
            }
            std::sort(escaped.begin(), escaped.end());
            std::vector<Type *> escapedTypes;
            for (gc_node_ref_t target : escaped) {
                Type *const space = cotangentTypeOf(target);
                if (space == nullptr) {
                    os << "TRANSPOSE function=" << function->name()
                       << " arm-escape target=" << target << " no-cotangent-space\n";
                    refuse(TransposeRefusalCause::Arm);
                    os << '\n';
                    branch.discard();
                    return rt::kInvalidNodeRef;
                }
                escapedTypes.push_back(space);
            }
            Type *answerType = joinType;
            if (!escaped.empty()) {
                std::vector<Type *> memberTypes{joinType};
                memberTypes.insert(memberTypes.end(), escapedTypes.begin(), escapedTypes.end());
                answerType = camel::core::type::TupleType::create(memberTypes);
            }
            for (size_t k = 0; k < builtRegions.size(); ++k) {
                gc_node_ref_t yielded = answers[k];
                if (!escaped.empty()) {
                    draft.setInsertRegion(builtRegions[k]);
                    std::vector<gc_node_ref_t> parts{answers[k]};
                    for (gc_node_ref_t target : escaped) {
                        const auto at = std::find_if(
                            armEscapes[k].begin(),
                            armEscapes[k].end(),
                            [target](const auto &entry) { return entry.first == target; });
                        parts.push_back(
                            at != armEscapes[k].end() ? at->second.cotangent : zeroOf(target));
                    }
                    std::vector<Type *> partTypes{joinType};
                    partTypes.insert(partTypes.end(), escapedTypes.begin(), escapedTypes.end());
                    yielded = tupleOf(parts, partTypes).first;
                    draft.setInsertRegion(home);
                }
                branch.setArmResult(builtRegions[k], yielded);
            }
            const gc_node_ref_t closed = branch.finishBranch(answerType, condition);
            draft.setInsertRegion(home);
            if (escaped.empty() || closed == rt::kInvalidNodeRef) {
                return closed;
            }
            // What the arms landed on a value the round read joins the round's own escapes, which
            // sum it over the rounds; the branch answers the stops' cotangents as before.
            std::vector<Type *> readTypes{joinType};
            readTypes.insert(readTypes.end(), escapedTypes.begin(), escapedTypes.end());
            for (size_t u = 0; u < escaped.size(); ++u) {
                const gc_node_ref_t member =
                    componentReadOf(walkCtx, readTypes, closed, static_cast<uint32_t>(1 + u));
                if (!inLoop || executingRegionOf(*function, escaped[u]) == joinRegion) {
                    pendingHome.emplace_back(escaped[u], member);
                    continue;
                }
                auto &slot = escapes[escaped[u]];
                if (slot.cotangent == rt::kInvalidNodeRef) {
                    gc_node_ref_t from = rt::kInvalidNodeRef;
                    for (const auto &one : armEscapes) {
                        for (const auto &entry : one) {
                            if (entry.first == escaped[u]) {
                                from = entry.second.from;
                            }
                        }
                    }
                    slot = Escape{member, from};
                } else {
                    slot.cotangent =
                        sumOfCotangents(walkCtx, escapedTypes[u], slot.cotangent, member);
                }
            }
            return componentReadOf(walkCtx, readTypes, closed, 0);
        };
        for (const gc_node_ref_t ref : walkOrder) {
            const camel::runtime::GCNode *node = function->node(ref);
            if (node == nullptr || !hasCotangent[ref]) {
                continue;
            }
            if (executingRegionOf(*function, ref) != 0) {
                // An arm's nodes are the arm's business; walking them here would run both arms.
                continue;
            }
            // The four families read as ordinary operators are cases by operator; every other
            // kind is a case by its kind (`node_operator.h`). The case is
            // kept in a variable because a body shared by two labels (`Call`/`Func`) reads which
            // of its two it is.
            const NodeCase nodeCase = nodeCaseOf(*function, ref);
            switch (nodeCase) {
            case NodeCase::Port: {
                // The answer is assembled below, one member per parameter the transposition answers
                // for. A parameter's cotangent is a member of that tuple and never the exit itself
                // -- so even a function of one parameter answers a one-long tuple, which is the
                // shape the law states for every arity.
                //
                // A parameter the body reads **one member at a time** (`q.0` by place, `qq.a` by
                // name) never gets a cotangent of its own anywhere else: the `Accs` case below
                // files each member's cotangent in the `memberCotangents` table and marks this port
                // answered, and nothing joined those places back into the value the answer needs.
                // So this case is that join (`joinMemberRead`, above the walk), asked here for a
                // parameter and there for a call's answer.
                const auto slots = memberCotangents.find(ref);
                if (slots == memberCotangents.end()) {
                    break;
                }
                if (!joinMemberRead(ref, slots->second)) {
                    return false;
                }
                break;
            }
            case NodeCase::Data:
                break;
            case NodeCase::Access: {
                // Reading one member of a tuple or of a struct. The cotangent of the aggregate is a
                // value of the same shape: this place is what arrived here, and the other places
                // are zero. Filling them is the whole point -- dropping the
                // cotangent, on the reading that a member of the residuals is a known value, would
                // leave a tuple with no cotangent at all and every function returning one refused.
                //
                // **Which place.** A tuple read by place names its member by number
                // (`MemberKind::TupleIndex`); a struct read by name names it by the field's symbol
                // (`MemberKind::StructKey`), and a symbol is not an index. The place is the field's
                // own index in the declaration, because that -- not the order the body happened to
                // read the fields in -- is the order the parameter's cotangent is assembled in
                // (design principles 9.9). Resolving the name here is the one place the mapping
                // lives: this is the only node that says which member was read, so it is the only
                // place that can turn a name into the place the answer has for it.
                const std::optional<MemberRead> read = memberReadOf(*function, ref);
                if (!read.has_value() || executingRegionOf(*function, read->value) != 0) {
                    break;
                }
                const gc_node_ref_t holder        = read->value;
                const std::optional<size_t> place = memberPlaceOf(walkCtx, ref, *read);
                if (!place.has_value()) {
                    return false;
                }
                const size_t member = *place;
                // A tuple inside a tuple: the read this node takes a component of is itself read a
                // component at a time, so its cotangent is a tuple, not a number, and it belongs to
                // the value the slot holds rather than to a slot of the holder's own cotangent. A
                // tuple put where a component cotangent belongs is not a cotangent at all, and the
                // walk cannot see it: it answered a silent zero. So the sub-tuple's slots are
                // handed over to the component the slot names -- `t.0.1` gives the second slot of
                // `t.0`'s cotangent to `t.0`'s own value, which is a tuple written out in the body.
                const auto nested = memberCotangents.find(ref);
                if (nested != memberCotangents.end() && !fillPayloadOf(*function, holder)) {
                    // The holder is a value the body *received* and read a member of (`m.l` of a
                    // struct parameter), not one it built: there is no member value to hand the
                    // sub-slots to, so this member's cotangent is joined from them, here, and
                    // placed in the holder's slot like any member read whole -- the join the
                    // parameter's own port makes, one level down.
                    // The value the cut carried for the holder is the witness of every shape inside
                    // it: this member of it is the witness of this member's own shape, which is
                    // what the join below makes the zero of an unread member from.
                    if (forwardOf[ref] == rt::kInvalidNodeRef &&
                        forwardOf[holder] != rt::kInvalidNodeRef &&
                        function->node(ref)->dataType() != nullptr) {
                        const Type *const holderType = function->node(holder)->dataType();
                        const gc_node_ref_t memberWitness =
                            holderType != nullptr &&
                                    holderType->code() == camel::core::type::TypeCode::Struct
                                ? draft.addMemberReadNode(
                                      const_cast<Type *>(function->node(ref)->dataType()),
                                      std::string(
                                          tt::as_ptr<camel::core::type::StructType>(
                                              const_cast<Type *>(holderType))
                                              ->fieldName(member)))
                                : draft.addMemberReadNode(
                                      const_cast<Type *>(function->node(ref)->dataType()),
                                      static_cast<uint32_t>(member));
                        const gc_node_ref_t holderWitness = forwardOf[holder];
                        draft.setNormInputs(
                            memberWitness,
                            std::span<const gc_node_ref_t>(&holderWitness, 1));
                        forwardOf[ref] = memberWitness;
                    }
                    if (!joinMemberRead(ref, nested->second)) {
                        return false;
                    }
                } else if (nested != memberCotangents.end()) {
                    const auto *held      = function->node(holder);
                    const auto holderFill = fillPayloadOf(*function, holder);
                    if (held == nullptr || !holderFill || member >= holderFill->values.size()) {
                        refuse(TransposeRefusalCause::Component);
                        os << " node=" << ref << " holder=" << holder << '\n';
                        return false;
                    }
                    const std::vector<gc_node_ref_t> &parts2 = holderFill->values;
                    std::vector<gc_node_ref_t> &into         = memberCotangents[parts2[member]];
                    for (size_t j = 0; j < nested->second.size(); ++j) {
                        const gc_node_ref_t part = nested->second[j];
                        if (part == rt::kInvalidNodeRef) {
                            continue;
                        }
                        if (into.size() <= j) {
                            into.resize(j + 1, rt::kInvalidNodeRef);
                        }
                        into[j] = accumulate(cotangentTypeOf(parts2[member]), into[j], part);
                    }
                    hasCotangent[parts2[member]] = true;
                    break;
                }
                std::vector<gc_node_ref_t> &slots = memberCotangents[holder];
                const size_t count                = aggregateSlots(holder);
                if (slots.size() < count) {
                    slots.resize(count, rt::kInvalidNodeRef);
                }
                if (member >= slots.size()) {
                    break;
                }
                // The slot holds a **member's** cotangent, so the sum is the member's space and not
                // the aggregate's: an aggregate space has no addition, and asking the holder would
                // refuse a sum that is a `float`'s or an `f32`'s own. The member is the value the
                // holder was filled with at this place when the holder is a Fill, and the aggregate
                // type's member when it is a value of aggregate type the body received rather than
                // built -- a struct parameter is the second, which is why the member's type is read
                // by `tree::childType` and not from a tuple type alone.
                const camel::runtime::GCNode *holderNode = function->node(holder);
                const auto holderFill                    = fillPayloadOf(*function, holder);
                Type *slotSpace                          = nullptr;
                if (holderNode != nullptr && holderFill && member < holderFill->values.size()) {
                    slotSpace = cotangentTypeOf(holderFill->values[member]);
                } else if (
                    const Type *const holderType =
                        holderNode != nullptr ? holderNode->dataType() : nullptr;
                    holderType != nullptr &&
                    (holderType->code() == camel::core::type::TypeCode::Tuple ||
                     holderType->code() == camel::core::type::TypeCode::Struct) &&
                    member < camel::core::type::tree::arity(holderType).value()) {
                    slotSpace =
                        cotangentSpaceOf(camel::core::type::tree::childType(holderType, member));
                }
                if (slotSpace == nullptr) {
                    refuse(TransposeRefusalCause::Component);
                    os << " node=" << ref << " holder=" << holder << " slot=" << member << '\n';
                    return false;
                }
                gc_node_ref_t &slot  = slots[member];
                slot                 = accumulate(slotSpace, slot, cotangent[ref]);
                hasCotangent[holder] = true;
                break;
            }
            case NodeCase::Fill: {
                // The value that holds a tuple hands each slot to the component it belongs to. The
                // slots nobody read are zeros, not holes: a component that is not asked for pulls
                // back nothing, and saying so with a zero is the same statement a parameter no
                // cotangent reached makes below.
                const auto found = memberCotangents.find(ref);
                if (found == memberCotangents.end()) {
                    // The cotangent arrived **at the construction itself**, and the transpose of a
                    // tuple construction is the member-wise projection: member `i` of the cotangent
                    // goes to operand `i` (design principles 9.9).
                    // Before this, the whole-cotangent case `break`ed and the contribution was
                    // dropped -- the answer stayed at the zero its slot was initialised with, which
                    // is indistinguishable from a lawful zero.
                    //
                    // The fallback below still stands for anything this projection cannot place: a
                    // kind that reaches here with a cotangent and has no transpose is refused by
                    // name, never dropped.
                    //
                    // **How many members, and how one of them is read back.** A tuple or a struct
                    // states both in its type: the count is `tree::arity`'s and member `i` is
                    // `tree::childType(wholeType, i)`, taken at a place by an `Accs`
                    // (`MemberKind::TupleIndex`/`StructKey`). An array states neither that way --
                    // `tree::arity` answers nothing for it, and would answer a count read out of
                    // another object's bytes (`f32[3]` as 131961841501032) -- so its count is the
                    // extent the type states (`statedExtentsOf`, rank one) and its member is the
                    // element the array's own index operator,
                    // `:op/idx_arr`, takes. **A member by place and an element by index are two
                    // different reads and not one spelled twice**: the `Accs` names a slot of an
                    // aggregate's layout and the array has no such slot
                    // (`walk.cpp#buildTransposeMember` projects an array state with
                    // `:op/idx_arr` for the same reason). A type that states neither count is still
                    // refused here, by name.
                    // The members, whichever form the source wrote the construction in: a FILL
                    // node's with-inputs, or a `fill` call's operands after the template
                    // (`fillPayloadOf`).
                    const auto fillPayload = fillPayloadOf(*function, ref);
                    if (!fillPayload) {
                        refuse(TransposeRefusalCause::Kind);
                        os << " node=" << ref << " kind=fill no-payload\n";
                        return false;
                    }
                    const std::vector<gc_node_ref_t> &parts = fillPayload->values;
                    const gc_node_ref_t whole               = cotangent[ref];
                    // A tuple that holds a number beside a differentiable value has no cotangent
                    // space as a whole and a gradient type of its own all the same: its members are
                    // read back at that type's places.
                    Type *wholeType = cotangentTypeOf(ref);
                    if (wholeType == nullptr && function->node(ref) != nullptr &&
                        function->node(ref)->dataType() != nullptr &&
                        camel::core::hasPartialTangent(function->node(ref)->dataType())) {
                        wholeType = camel::core::gradientTypeOf(function->node(ref)->dataType());
                    }
                    // **The arity rule lands here**: one name answers the count,
                    // and a type the question does not apply to gets no answer rather than a number
                    // read out of its bytes. "No member count" is not "zero members" -- the branch
                    // below asks the type what extent it states instead, and a type that states
                    // neither is refused by name below.
                    const std::optional<size_t> memberCountByLayout =
                        camel::core::type::tree::arity(wholeType);
                    size_t memberCount  = memberCountByLayout.value_or(0);
                    bool membersByIndex = false;
                    if (!memberCountByLayout && wholeType != nullptr) {
                        const std::optional<std::vector<int64_t>> extents =
                            camel::core::type::statedExtentsOf(wholeType);
                        if (extents.has_value() && !extents->empty()) {
                            // Every element of an array whose extents the type states, whatever
                            // its rank: a fill lists the elements the source computed, each at its
                            // flat position in the value (`slots`), and the others are the
                            // template's constants.
                            memberCount = 1;
                            for (const int64_t extent : *extents) {
                                memberCount *= static_cast<size_t>(extent);
                            }
                            membersByIndex = true;
                        } else if (
                            !extents.has_value() &&
                            wholeType->code() == camel::core::type::TypeCode::Array &&
                            tt::as_ptr<camel::core::type::ArrayType>(wholeType)->elemType() !=
                                nullptr &&
                            tt::as_ptr<camel::core::type::ArrayType>(wholeType)->rank() == 1) {
                            // An array of one dimension whose length the type leaves open
                            // (`float[]`): the construction's operands are its members -- an array
                            // literal has exactly as many elements as it was written with -- so the
                            // count is the operands', and each member is still read back by index.
                            // A type that states a length has to agree with it (the branch above).
                            memberCount    = parts.size();
                            membersByIndex = true;
                        }
                    }
                    // The count has to be **known** as well as matched: a type that states neither
                    // a tuple's arity nor an array's extents is the refusal, even where it hands
                    // out no operand at all (an empty construction of an unstated shape would
                    // otherwise pass a `0 == 0` and place nothing, silently). A fill lists the
                    // members it computes and takes the rest from its template (constants), each
                    // value at the slot the payload names; so the operands are at most the members,
                    // and a slot past the last member is no member.
                    bool slotsFit =
                        parts.size() <= memberCount && fillPayload->slots.size() >= parts.size();
                    for (size_t i = 0; slotsFit && i < parts.size(); ++i) {
                        slotsFit = static_cast<size_t>(fillPayload->slotOf(i)) < memberCount;
                    }
                    if (whole == rt::kInvalidNodeRef || wholeType == nullptr ||
                        !(memberCountByLayout.has_value() || membersByIndex) || !slotsFit) {
                        refuse(TransposeRefusalCause::Kind);
                        // The two numbers the guard compared, so the line says *which* fact failed:
                        // `members=-` is a type that states no member count at all (the repair is a
                        // declaration), and a number that is not `parts=` is a construction whose
                        // operands are not its members. A line without them says only that some
                        // count disagreed, which is not a reading.
                        os << " node=" << ref << " kind=fill whole-cotangent node=" << ref
                           << " type="
                           << (wholeType != nullptr ? wholeType->toString() : std::string("?"))
                           << " members=";
                        if (memberCountByLayout || membersByIndex) {
                            os << memberCount;
                        } else {
                            os << '-';
                        }
                        os << " parts=" << parts.size() << '\n';
                        return false;
                    }
                    Type *const indexedElement =
                        membersByIndex
                            ? tt::as_ptr<camel::core::type::ArrayType>(wholeType)->elemType()
                            : nullptr;
                    bool placedEveryMember = true;
                    for (size_t i = 0; i < parts.size(); ++i) {
                        if (isConstant(parts[i])) {
                            continue;
                        }
                        gc_node_ref_t member = rt::kInvalidNodeRef;
                        if (membersByIndex) {
                            if (indexedElement == nullptr) {
                                placedEveryMember = false;
                                break;
                            }
                            // The element the position names, taken from the array by the index
                            // the operand's own place states. Two operands: the array and the
                            // position; the axis word stays the declaration's default, the first
                            // dimension, which is the only one a rank-one value has.
                            const gc_node_ref_t at = draft.materializeStaticValue(
                                camel::core::rtdata::toSlot<camel::core::rtdata::Int64>(
                                    static_cast<int64_t>(fillPayload->slotOf(i))),
                                Type::Int64(),
                                rt::kGCNodeFlagConstant);
                            const std::array<gc_node_ref_t, 2> indexed{whole, at};
                            member = draft.addOperNode(indexedElement, nullptr, ":op/idx_arr");
                            draft.setNormInputs(
                                member,
                                std::span<const gc_node_ref_t>(indexed.data(), indexed.size()));
                        } else {
                            // The k-th value fills the slot the construction names for it, which is
                            // its own place unless the construction lists some members only.
                            const size_t place = fillPayload->slotOf(i);
                            Type *const memberType =
                                camel::core::type::tree::childType(wholeType, place);
                            if (memberType == nullptr) {
                                placedEveryMember = false;
                                break;
                            }
                            member =
                                wholeType->code() == camel::core::type::TypeCode::Struct
                                    ? draft.addMemberReadNode(
                                          memberType,
                                          std::string(
                                              tt::as_ptr<camel::core::type::StructType>(wholeType)
                                                  ->fieldName(place)))
                                    : draft.addMemberReadNode(
                                          memberType,
                                          static_cast<uint32_t>(place));
                            draft.setNormInputs(member, std::span<const gc_node_ref_t>(&whole, 1));
                        }
                        if (member == rt::kInvalidNodeRef) {
                            placedEveryMember = false;
                            break;
                        }
                        addCotangent(parts[i], member);
                    }
                    if (!placedEveryMember) {
                        refuse(TransposeRefusalCause::Kind);
                        os << " node=" << ref << " kind=fill member-type node=" << ref << '\n';
                        return false;
                    }
                    break;
                }
                const auto memberFill = fillPayloadOf(*function, ref);
                if (!memberFill) {
                    refuse(TransposeRefusalCause::Kind);
                    os << " node=" << ref << " kind=fill no-payload\n";
                    return false;
                }
                const std::vector<gc_node_ref_t> &parts = memberFill->values;
                for (size_t i = 0; i < parts.size(); ++i) {
                    if (isConstant(parts[i])) {
                        continue;
                    }
                    const gc_node_ref_t part =
                        i < found->second.size() ? found->second[i] : rt::kInvalidNodeRef;
                    if (part != rt::kInvalidNodeRef) {
                        addCotangent(parts[i], part);
                        continue;
                    }
                    // The zero of a slot nobody read is the zero of that component's own cotangent
                    // space, read from the component's type (`Tangent<f32>` is `f32`) and built by
                    // that space's own zero (`zeroOfSpaceOf`): a component with no cotangent space
                    // has no zero to write, so the slot is refused rather than handed a `float`.
                    Type *const componentType = cotangentTypeOf(parts[i]);
                    const gc_node_ref_t zero  = zeroOfSpaceOf(
                        draft,
                        componentType,
                        parts[i] < forwardOf.size() ? forwardOf[parts[i]] : rt::kInvalidNodeRef);
                    if (componentType == nullptr || zero == rt::kInvalidNodeRef) {
                        os << "TRANSPOSE function=" << function->name()
                           << " component-zero node=" << parts[i] << " slot=" << i
                           << " no-cotangent-zero\n";
                        complete = false;
                        break;
                    }
                    addCotangent(parts[i], zero);
                }
                break;
            }
            case NodeCase::Cast:
            case NodeCase::Copy: {
                const auto norm = function->normInputsOf(ref);
                if (!norm.empty()) {
                    addCotangent(norm.front(), cotangent[ref]);
                }
                break;
            }
            case NodeCase::Gate: {
                // The gate forwards its first input and waits on the rest: the
                // cotangent goes to the value, never to a statement the gate waits on.
                const gc_node_ref_t forwarded = valueBehindGates(*function, ref);
                if (forwarded != rt::kInvalidNodeRef) {
                    addCotangent(forwarded, cotangent[ref]);
                }
                break;
            }
            case NodeCase::Brch: {
                // The cotangent of a join is the cotangent of the chain downstream of it; which arm
                // produced the value decides which arm's chain receives it. Both arms are built,
                // each in its own region, and the join picks one -- so the two arms' cotangents are
                // joined, not added: only one of them ran.
                // A join whose tuple was read member by member (a branch that yields the tangents
                // of several members) is answered by the members' cotangents, joined as the other
                // aggregates are.
                if (const auto memberSlots = memberCotangents.find(ref);
                    memberSlots != memberCotangents.end() &&
                    cotangent[ref] == rt::kInvalidNodeRef) {
                    if (!joinMemberRead(ref, memberSlots->second)) {
                        return false;
                    }
                }
                const gc_node_ref_t ctJoin = cotangent[ref];
                const auto arms            = function->view().armResultsOf(ref);
                const gc_node_ref_t branch = function->view().branchOf(ref);
                if (arms.size() < 2 || branch == rt::kInvalidNodeRef) {
                    refuse(TransposeRefusalCause::Join);
                    os << " arms=" << arms.size() << '\n';
                    return false;
                }
                // The join carries whichever arm's cotangent came back, so its value type is the
                // cotangent of the value it joins -- read from the source node, which is the value
                // both arms are cotangents of. A join created as `float` and then fed one `f32` arm
                // and one `f32` arm breaks the graph's own edge invariant ("arm 0 yields a f32, the
                // merge is a float"), which is a graph the run cannot carry.
                Type *const joinType = cotangentTypeOf(ref);
                if (joinType == nullptr) {
                    refuse(TransposeRefusalCause::Join);
                    os << " node=" << ref << " no-cotangent-space\n";
                    return false;
                }
                // Where an arm's chain stops. The answer of the transposed function is the
                // cotangent of the *tangents* the backward half is given, so an arm of a
                // residual-bundle half stops at its first tangent port -- not at the bundle, whose
                // cotangent is a second-order quantity (a value the cut carried, not a parameter a
                // caller differentiates). The bundle is still a stop, so a cotangent that lands on
                // it is placed rather than unplaced: it is collected and dropped, which is the
                // statement that it contributes nothing to the answer. A function that is not a
                // residual bundle keeps the single stop it had.
                const auto &stopPorts = function->normPorts();
                std::vector<gc_node_ref_t> stops;
                if (carriesClosure) {
                    // The chain stops at the tangent the arm answers and at the captures it read:
                    // the captures are values the cut carried, not parameters a caller
                    // differentiates, so a cotangent that lands on one is collected and dropped --
                    // the statement that it contributes nothing to the answer. One tangent is what
                    // an arm answers today, as for the residual bundle; more than one would have to
                    // answer a tuple per arm.
                    // A tangent port of a value with no cotangent space (an integer parameter's
                    // slot) is not an answer: the chain stops there like at any port, and the
                    // arm answers the one tangent that has a space.
                    size_t spaceful = 0;
                    for (const gc_node_ref_t port : stopPorts) {
                        spaceful += cotangentTypeOf(port) != nullptr ? 1 : 0;
                    }
                    // The arm answers the first of its stops, so the one tangent that has a space
                    // stands first: a port with none (an integer's slot, a struct of discrete
                    // fields) is a stop the chain ends at, after it.
                    if (spaceful == 1) {
                        for (const gc_node_ref_t port : stopPorts) {
                            if (cotangentTypeOf(port) != nullptr) {
                                stops.push_back(port);
                            }
                        }
                    }
                    for (const gc_node_ref_t port : stopPorts) {
                        if (spaceful != 1 || cotangentTypeOf(port) == nullptr) {
                            stops.push_back(port);
                        }
                    }
                    for (const gc_node_ref_t port : closurePorts) {
                        stops.push_back(port);
                    }
                } else if (bundlesResiduals && !stopPorts.empty()) {
                    if (stopPorts.size() > 2) {
                        // One tangent is what an arm of a cut half answers today; more than one
                        // would have to answer a tuple per arm, and nothing builds that yet.
                        refuse(TransposeRefusalCause::ArmTangents);
                        os << " ports=" << stopPorts.size() << '\n';
                        return false;
                    }
                    stops.push_back(stopPorts[1]);
                    stops.push_back(stopPorts.front());
                } else {
                    stops.push_back(stopPorts.front());
                }
                // A branch in the middle of the body is not the answer: the cotangent it hands to
                // the tangent the arms read is one more contribution to that tangent's own, added
                // to what the rest of the body hands it. (A branch that is the answer is the whole
                // of it.)
                if (ref != valueBehindGates(*function, function->exitNodeRef())) {
                    // The tangent ports that have a cotangent space are the places the arms answer:
                    // one is a single cotangent, several are a tuple of them (the same rule as a
                    // branch that is the answer). A port with no space (an integer's slot) is a
                    // stop the chain ends at and answers nothing.
                    std::vector<size_t> answeredStops;
                    std::vector<Type *> answeredTypes;
                    if (carriesClosure) {
                        for (size_t i = 0; i < stopPorts.size(); ++i) {
                            if (cotangentTypeOf(stopPorts[i]) != nullptr) {
                                answeredStops.push_back(i);
                                answeredTypes.push_back(cotangentTypeOf(stopPorts[i]));
                            }
                        }
                    } else if (stopPorts.size() == 1) {
                        answeredStops.push_back(0);
                        answeredTypes.push_back(cotangentTypeOf(stopPorts.front()));
                    }
                    if (answeredStops.empty() || answeredTypes.front() == nullptr) {
                        refuse(TransposeRefusalCause::ArmTangents);
                        os << " ports=" << stopPorts.size()
                           << " why=a-branch-inside-the-body-of-a-"
                              "function-of-several-tangents\n";
                        return false;
                    }
                    if (answeredStops.size() > 1) {
                        armStopAnswers   = answeredStops;
                        branchAnswerType = camel::core::type::TupleType::create(answeredTypes);
                    } else {
                        branchAnswerType = answeredTypes.front();
                    }
                    const gc_node_ref_t placed = transposeBranchInRegion(ref, ctJoin, stops);
                    branchAnswerType           = nullptr;
                    armStopAnswers.clear();
                    if (placed == rt::kInvalidNodeRef) {
                        return false;
                    }
                    for (const auto &landed : pendingHome) {
                        addCotangent(landed.first, landed.second);
                    }
                    pendingHome.clear();
                    if (answeredStops.size() > 1) {
                        for (size_t k = 0; k < answeredStops.size(); ++k) {
                            const gc_node_ref_t member =
                                draft.addMemberReadNode(answeredTypes[k], k);
                            draft.setNormInputs(member, std::span<const gc_node_ref_t>(&placed, 1));
                            addCotangent(stopPorts[answeredStops[k]], member);
                        }
                    } else {
                        addCotangent(stopPorts[answeredStops.front()], placed);
                    }
                    break;
                }
                std::vector<size_t> answeredStops;
                std::vector<Type *> answeredTypes;
                if (carriesClosure) {
                    for (size_t i = 0; i < stopPorts.size(); ++i) {
                        if (cotangentTypeOf(stopPorts[i]) != nullptr) {
                            answeredStops.push_back(i);
                            answeredTypes.push_back(cotangentTypeOf(stopPorts[i]));
                        }
                    }
                }
                if (answeredStops.size() > 1) {
                    // Each arm answers one cotangent per tangent port that has a space, as a tuple;
                    // the join is theirs to merge, and each port takes its member of it.
                    armStopAnswers   = answeredStops;
                    branchAnswerType = camel::core::type::TupleType::create(answeredTypes);
                    const gc_node_ref_t tupleJoin = transposeBranchInRegion(ref, ctJoin, stops);
                    armStopAnswers.clear();
                    branchAnswerType = nullptr;
                    if (tupleJoin == rt::kInvalidNodeRef) {
                        return false;
                    }
                    for (const auto &landed : pendingHome) {
                        addCotangent(landed.first, landed.second);
                    }
                    pendingHome.clear();
                    for (size_t k = 0; k < answeredStops.size(); ++k) {
                        const gc_node_ref_t member = draft.addMemberReadNode(answeredTypes[k], k);
                        draft.setNormInputs(member, std::span<const gc_node_ref_t>(&tupleJoin, 1));
                        addCotangent(stopPorts[answeredStops[k]], member);
                    }
                    break;
                }
                const gc_node_ref_t join = transposeBranchInRegion(ref, ctJoin, stops);
                if (join == rt::kInvalidNodeRef) {
                    return false;
                }
                for (const auto &landed : pendingHome) {
                    addCotangent(landed.first, landed.second);
                }
                pendingHome.clear();
                // The arms answer one cotangent each, and the join is theirs to merge. The
                // transposed function's answer is one cotangent per parameter the transposition
                // answers for, so the join's single value is wrapped in the one-slot tuple the
                // signature promises -- the shape every arity has. The
                // member type is the one the join was typed with above: asking the source graph for
                // it by a *draft* ref would read whatever source node sits at that index, which is
                // a different value.
                if (carriesClosure && stopPorts.size() > 1) {
                    // The answer has a member per tangent port: the one with a cotangent space is
                    // the join, and the others answer the zero of their own (discrete) space, which
                    // the assembly of the exit writes for a port nothing landed on.
                    for (const gc_node_ref_t port : stopPorts) {
                        if (cotangentTypeOf(port) != nullptr) {
                            addCotangent(port, join);
                            break;
                        }
                    }
                    break;
                }
                result = tupleOf({join}, {joinType}).first;
                break;
            }
            case NodeCase::Oper: {
                // An operator whose answer is an aggregate the body read member by member (the
                // record `pick_at` reads out of an array): its cotangent is the aggregate the
                // members' cotangents join into, as it is for a call's answer, and the law is
                // handed that.
                if (const auto memberSlots = memberCotangents.find(ref);
                    memberSlots != memberCotangents.end() &&
                    cotangent[ref] == rt::kInvalidNodeRef) {
                    if (!joinMemberRead(ref, memberSlots->second)) {
                        return false;
                    }
                }
                // Where this rule's cotangent could go. A value whose type has no tangent space
                // cannot receive one, and an output with none has no cotangent to hand out. A step
                // like that is not passed over here with the zero of its own type: the family is
                // asked for a rule first (below), and a step that answers with a value holding no
                // cotangent *and* has no rule is refused by name. Handing back the zero instead
                // answers a derivative the program asked for and did not get -- a device value
                // holds the same numbers as the host value it was made from, so the cotangent at
                // such a step is one that exists somewhere, and a zero is a wrong number rather
                // than a missing one (design principles 9.9).
                {
                    bool anyReceiver = false;
                    for (const gc_node_ref_t operand : function->normInputsOf(ref)) {
                        if (!isConstant(operand) && hasTangentSpace(operand)) {
                            anyReceiver = true;
                            break;
                        }
                    }
                    if (!anyReceiver) {
                        for (const gc_node_ref_t operand : function->normInputsOf(ref)) {
                            if (!isConstant(operand)) {
                                noteZero(operand, ref);
                            }
                        }
                        break;
                    }
                }
                const auto *body           = function->nodeBodyAs<camel::runtime::GCOperBody>(ref);
                const std::string_view uri = body->uri();
                // The step's own operands, read here because the law's key depends on how many
                // there are: an operator can file one key at one count and another at another
                // (`:op/idx_arr` is `index_into(x, i)` at two operands and `index_into_axis(x, i,
                // at)` at three), and the count asked is the node's, not the law's ports -- a law
                // may be handed more ports than the node has operands (the extents this walk
                // appends below), and those are not operands.
                const auto normOperands   = function->normInputsOf(ref);
                const size_t operandCount = normOperands.size();
                // A law that takes the extents of an operand's type as its last port (`idx_arr_t`:
                // the read of one element, `xs[i]`, scatters into zeros of the extents the type of
                // `xs` states) has no instance for an array whose type states none, and the
                // declaration is the repair, so the refusal says so instead of counting type
                // parameters.
                if (const auto unstated =
                        unstatedParameterForExtentsLaw(walkCtx, uri, normOperands, portParameter);
                    unstated.has_value()) {
                    refuse(TransposeRefusalCause::ParameterShape, *unstated);
                    noteUnstatedParameter(*unstated);
                    os << " uri=" << uri << " node=" << ref << " param=" << *unstated
                       << " param-type="
                       << (state.refusal.paramType.empty() ? std::string("?")
                                                           : state.refusal.paramType)
                       << '\n';
                    return false;
                }
                const auto candidates =
                    camel::core::transposeRulesOf(std::string(uri), operandCount);
                if (candidates.empty()) {
                    // A step whose own value holds no cotangent is refused here rather than passed
                    // over: the family was asked first, so a rule this walk could use has already
                    // been taken, and what is left is a value no law answers and no space can hold.
                    // Answering its zero would hand the program a number where it asked for a
                    // derivative (design principles 9.9), which is the reading this site exists to
                    // make impossible -- so the word says which of the two facts stopped it, and
                    // the sentence names the operator and the place.
                    const bool holdsCotangent = hasTangentSpace(ref);
                    const auto rule = camel::core::transposeRuleOf(std::string(uri), operandCount);
                    const char *reason = !holdsCotangent     ? "no-tangent-space"
                                         : !rule.has_value() ? "unbound"
                                         : rule->status == camel::core::RuleLookup::NoSuchFamily
                                             ? "no-such-family"
                                             : "no-rule";
                    refuse(TransposeRefusalCause::Rule);
                    // The where of this refusal, recorded for the sentence as well as the log: the
                    // step is this node, its operator is this uri, and the lookup answered this
                    // word. The site has all three -- the log has printed them since the walk
                    // existed -- and the sentence a reader is handed
                    // says which step had no rule.
                    state.refusal.node   = ref;
                    state.refusal.uri    = std::string(uri);
                    state.refusal.lookup = reason;
                    os << " uri=" << uri << " reason=" << reason << '\n';
                    return false;
                }
                // An operator is walked at whatever operands it has, and the *law* says which of
                // them are positions a cotangent is answered for: `mean_axis(xs, axis, keepdims)`
                // has three ports, the law names all three, and the last two answer nothing because
                // `int` and `bool` have no tangent space (`tangentSpace.h`). A count check such as
                // `normOperands.size() != 2 && != 1` would refuse every three-operand step before
                // the law is looked up, and refuse a shape the law already describes.
                //
                // What it was protecting against is a law whose right side reads a **forward value
                // the call site cannot hand it** -- an intermediate node's, or a parameter's whose
                // type states no shape. That is now answered where it happens and refused by name
                // there
                // (`parameter-shape`, and the port-count guard in `buildTransposeGraph`), so the
                // count is gone rather than merely loosened: a count is not the fact, and a reader
                // told "arity" learns nothing about what to change. The list the rule's parameters
                // line up with is the node's *port* list: the normal operands, then the `<>` ones
                // (`OpDef::params` written `withAfterNorm`). A rule for an operator that takes its
                // axis or its target shape in `<>` position declares that argument beside the value
                // it differentiates, so the cotangent is asked for over the same list -- and the
                // context positions answer no cotangent (they are constants with no tangent space),
                // which the loop below already says of them.
                std::vector<gc_node_ref_t> inputs(normOperands.begin(), normOperands.end());
                for (gc_node_ref_t input : function->withInputsOf(ref)) {
                    inputs.push_back(input);
                }
                // The rule the operands chose was written for a shape, and the index does not read
                // shapes: the operand types say whether this node is that shape before the right
                // side is expanded at a type tuple it was not written for. The list of positions
                // the walk will answer -- a constant, a value with no tangent space -- goes with
                // the question (`chooseRuleAmong`'s `answered`), because a position the law is
                // never handed cannot make the law wrong.
                const gc_node_ref_t ct = cotangent[ref];
                // The step's cotangent space, asked once and asked of the node's own type: the law
                // is chosen at it and the right side is expanded at it. A node that holds a
                // cotangent has a tangent space (`addCotangent` asked), so a null here is the
                // walk's own defect and not the program's -- refused rather than answered with a
                // `float` the law would then be instantiated at.
                Type *const stepCotangentType = cotangentTypeOf(ref);
                if (stepCotangentType == nullptr) {
                    os << "TRANSPOSE function=" << function->name() << " node=" << ref
                       << " no-cotangent-space\n";
                    refuse(TransposeRefusalCause::Signature);
                    return false;
                }
                std::vector<Type *> operandTypes;
                std::vector<bool> answered;
                operandTypes.reserve(inputs.size());
                answered.reserve(inputs.size());
                for (const gc_node_ref_t input : inputs) {
                    const camel::runtime::GCNode *inputNode = function->node(input);
                    operandTypes.push_back(
                        inputNode != nullptr ? const_cast<Type *>(inputNode->dataType()) : nullptr);
                    answered.push_back(
                        !isConstant(input) && wantsCotangent(input) && hasTangentSpace(input));
                }
                bool fits = false;
                // The `<>` value the node carries at each of its ports, so a law whose left side
                // spells its own configuration -- `log_softmax_t`'s `log_softmax<0>`, `conv2d_t`'s
                // `conv2d<1, 0>` -- is asked about the node's configuration and no other's.
                const std::function<std::optional<slot_t>(gc_node_ref_t)> valueOf =
                    [&](gc_node_ref_t node) -> std::optional<slot_t> {
                    const slot_t *value =
                        ::camel::transforms::payload_detail::constantOf(*function, node);
                    return value != nullptr ? std::optional<slot_t>(*value) : std::nullopt;
                };
                RuleChoice choice = chooseTransposedRule(
                    *state.context,
                    uri,
                    inputs,
                    normOperands.size(),
                    [&](gc_node_ref_t node) -> const Type * {
                        const camel::runtime::GCNode *at = function->node(node);
                        return at != nullptr ? at->dataType() : nullptr;
                    },
                    stepCotangentType,
                    &answered,
                    nullptr,
                    &fits,
                    &valueOf);
                // A law that has no extents in hand names one port more than its operator has and
                // is handed them: the extents of the first operand whose type writes them down,
                // read by `extent_of`'s rule and no value of the program. It is *offered* second,
                // so every law that answers a node without them answers exactly as it did -- the
                // widening can only reach a step the laws left unanswered before it.
                Type *extentsOf           = nullptr;
                bool offeredExtents       = false;
                gc_node_ref_t extentsNode = rt::kInvalidNodeRef;
                if (!fits) {
                    for (const gc_node_ref_t input : inputs) {
                        const camel::runtime::GCNode *inputNode = function->node(input);
                        Type *const type = inputNode != nullptr
                                               ? const_cast<Type *>(inputNode->dataType())
                                               : nullptr;
                        if (camel::core::type::statedExtentsOf(type).has_value()) {
                            extentsOf = type;
                            break;
                        }
                    }
                    if (extentsOf != nullptr) {
                        std::vector<Type *> widened = operandTypes;
                        widened.push_back(intArrayTypeOf());
                        bool widenedFits       = false;
                        RuleChoice withExtents = chooseTransposedRule(
                            *state.context,
                            uri,
                            inputs,
                            normOperands.size(),
                            [&](gc_node_ref_t node) -> const Type * {
                                const camel::runtime::GCNode *at = function->node(node);
                                return at != nullptr ? at->dataType() : nullptr;
                            },
                            stepCotangentType,
                            &answered,
                            &widened,
                            &widenedFits,
                            &valueOf);
                        if (widenedFits) {
                            choice         = withExtents;
                            operandTypes   = widened;
                            offeredExtents = true;
                            fits           = true;
                            extentsNode    = statedExtentsNodeOf(draft, extentsOf);
                        }
                    }
                }
                if (!fits) {
                    // A law of the reduction family wants an operand's extents, and no operand of
                    // this step states one: the operand is a value that came from a parameter whose
                    // type does not write its shape down (`float[..]`), and the extents the law
                    // needs are exactly the part of that type that is missing. The repair is a
                    // declaration, so the refusal names it (`parameter-shape`) instead of the step
                    // that noticed.
                    //
                    // Only a step with no law that fits is recorded this way, and only when an
                    // operand's own type is an array that states no shape: a step whose law
                    // answered is not asked for anything here.
                    if (extentsOf == nullptr) {
                        const auto unstatedArrayBehind = [&]() -> std::optional<size_t> {
                            // One walk-back, shared with the rule-expansion path below: the same
                            // question ("which declaration leaves this operand's shape open?") has
                            // one answer, or the two entrances name different parameters. The
                            // walk-back is `unstatedParameterOfAnyInput` in `transpose/walk.h`.
                            return unstatedParameterOfAnyInput(walkCtx, inputs, portParameter);
                        };
                        if (const auto unstated = unstatedArrayBehind(); unstated.has_value()) {
                            refuse(TransposeRefusalCause::ParameterShape, *unstated);
                            // The sentence a reader is handed names the declaration to edit, so the
                            // name and the type travel with the refusal rather than only the
                            // number; one writer fills both, and the rule-expansion entrance below
                            // asks it.
                            noteUnstatedParameter(*unstated);
                            os << " uri=" << uri << " node=" << ref << " param=" << *unstated
                               << " param-type="
                               << (state.refusal.paramType.empty() ? std::string("?")
                                                                   : state.refusal.paramType)
                               << '\n';
                            return false;
                        }
                    }
                }
                if (choice.rule.name.empty()) {
                    // The key has a law and the law was written for another shape: not `Rule`. That
                    // sentence ("the rule table has no rule for a step of this body") describes a
                    // lookup that found nothing, and this lookup found a law that says this step is
                    // not what it takes. The class comes from the choice (`RuleRefusal::Shape`),
                    // not from reading the sentence back: a family that had no word for the
                    // difference wrote one class for both, and the case that pins it
                    // (`showcase_s2`, `matmul_t.vector_operand_is_refused_by_shape`) exists because
                    // the difference tells a reader which layer owes the fix. The three facts a
                    // reader needs -- which node, which operator, and what the two type lists are
                    // -- go into the record the sentence is rendered from, and the log says them
                    // here so the reading above can be grepped to the same node.
                    if (!choice.rule.name.empty()) {
                        // The name is the one `chooseTransposedRule` synthesized for a law no
                        // instance of which could be made: the expansion reports `rule-ranks` from
                        // the real instance count, so the walk leaves this step to it.
                    } else if (choice.refusal == RuleRefusal::Shape) {
                        // The sentence this family has always written for the class: "the rule"
                        // (the index entry a reader can go and look up), the law's own parameter
                        // list, and the operands it was offered. Built here and not inherited from
                        // `choice.why`, whose wording is the shared one ("the law takes ...") and
                        // whose tail counts the data operands -- a count that belongs to the choice
                        // and not to this refusal.
                        const std::string shape = "the rule takes " + typeTextOf(choice.lawPorts) +
                                                  ", and the operator has " +
                                                  typeTextOf(choice.operandTypes);
                        refuse(TransposeRefusalCause::RuleShape);
                        state.refusal.node  = ref;
                        state.refusal.uri   = uri;
                        state.refusal.shape = shape;
                        os << " uri=" << uri << " node=" << ref
                           << " operands=" << normOperands.size() << " reason=" << shape << '\n';
                        return false;
                    } else {
                        refuse(TransposeRefusalCause::Rule);
                        os << " uri=" << uri << " reason=" << choice.why << '\n';
                        return false;
                    }
                }
                noteRule(choice.rule.name, uri);
                const std::string &chosenRule = choice.rule.name;
                // The choice refused nothing; this asks the same question at the types the
                // expansion will really build the right side from -- the choice decides *which*
                // law answers, at the instance it is chosen at, and this says whether the law it
                // picked is the shape the node is at the types the node has. Same predicate,
                // second instantiation: one criterion, not two classifications.
                {
                    std::string whyNot;
                    // The second ask is skipped when the extents were offered: the choice already
                    // asked this same predicate at the widened tuple (`chooseRuleAmong`, one
                    // criterion), and this one is made at the operands' own tuple, which the law
                    // that names the extents does not fit by construction -- asking it again would
                    // refuse the law for naming the port it was written for.
                    if (!offeredExtents && state.context != nullptr &&
                        !ruleTakesOperands(
                            *state.context,
                            chosenRule,
                            operandTypes,
                            answered,
                            whyNot)) {
                        refuse(TransposeRefusalCause::RuleShape);
                        state.refusal.node  = ref;
                        state.refusal.uri   = uri;
                        state.refusal.shape = whyNot;
                        os << " uri=" << uri << " node=" << ref
                           << " operands=" << normOperands.size() << " reason=" << whyNot << '\n';
                        return false;
                    }
                }
                // The extents this step's law is handed, for the answer below and for nothing else.
                extentsValue = extentsNode;
                for (size_t i = 0; i < inputs.size(); ++i) {
                    if (isConstant(inputs[i]) || !wantsCotangent(inputs[i])) {
                        // A value parameter of a partial transposition takes no cotangent, and
                        // computing one would need the value of a participating parameter -- the
                        // one thing this graph does not have.
                        continue;
                    }
                    if (!reachesAParticipant(inputs[i])) {
                        // No cotangent this answer holds lands there (see `reachesAParticipant`):
                        // the value is a number the graph reads, so asking the law for its answer
                        // would ask for a participating operand's value beside the cotangent.
                        continue;
                    }
                    if (!hasTangentSpace(inputs[i])) {
                        // An operand whose type has no tangent space is not a position a cotangent
                        // goes to: there is nothing for one to be. The rule's right side is written
                        // for the positions that answer one -- `xs[i]`'s right side answers `xs`'s
                        // cotangent alone, because the `i` is an `int` -- so asking it for this
                        // position is not a gap in the rule but a question with no answer, and it
                        // is recorded the way a cotangent landing on such a value always is rather
                        // than refused. Same query as `transposeSignature`: the type answers.
                        noteZero(inputs[i], ref);
                        continue;
                    }
                    std::string why;
                    bool noInstance      = false;
                    bool refusedAtTheLaw = false;
                    std::optional<size_t> unboundSlot;
                    const gc_node_ref_t answer = ruleCotangent(
                        chosenRule,
                        inputs,
                        i,
                        ct,
                        stepCotangentType,
                        why,
                        noInstance,
                        refusedAtTheLaw,
                        unboundSlot);
                    if (answer == rt::kInvalidNodeRef) {
                        if (refusedAtTheLaw) {
                            // Recorded and printed where the law met the step (`ruleCotangent`):
                            // the value was in hand and the law's cotangent port would not read it,
                            // or the answer it gave is not its operand's shape. Neither is the two
                            // facts below, and a cause written here would replace the recorded one.
                            return false;
                        }
                        // The same two facts as the arm walk above, told apart the same way: the
                        // law would not instantiate at these operand types, or the walk could not
                        // reach a value the answer reads. The rank is printed for the first because
                        // it is the fact a reader edits, and the law's name because it is the
                        // function to edit.
                        std::optional<size_t> unstated;
                        if (!noInstance && unboundSlot.has_value() &&
                            *unboundSlot < inputs.size()) {
                            // Same question as the arm walk, same answer: the operand the law read
                            // is a shape the declaration does not write down, so the refusal is the
                            // declaration's and says so with the one word that class has.
                            const camel::graph::FrozenGraphAdapter face(*function);
                            unstated = unstatedParameterBehind(
                                &face,
                                inputs[*unboundSlot],
                                portParameter,
                                paramCount,
                                nodeCount);
                        }
                        if (unstated.has_value()) {
                            refuse(TransposeRefusalCause::ParameterShape, *unstated);
                            noteUnstatedParameter(*unstated);
                            os << " uri=" << uri << " node=" << ref << " position=" << i
                               << " param=" << *unstated
                               << " param-type=" << state.refusal.paramType << '\n';
                            return false;
                        }
                        if (!noInstance) {
                            // The same ask as the straight-line walk above, for the same reason and
                            // with the same answer: a parameter's own value becomes a port of the
                            // member, and this attempt stops so the probe can be made again with
                            // it.
                            if (unboundSlot.has_value() && *unboundSlot < inputs.size() &&
                                askForParameterValue(inputs[*unboundSlot])) {
                                return false;
                            }
                            refuse(TransposeRefusalCause::LawReadsAValue);
                            // The operands' own types, because the two answers to this refusal are
                            // told apart by them and a reader has nothing else: an operand whose
                            // declaration writes its extents is a shape to write down (the
                            // neighbour cause `ParameterShape` says so when one is behind it),
                            // while a pair whose types state no extents is a value to carry. This
                            // is the same field the arm walk prints; `operands=` at the rank
                            // refusal above is a count and not a list.
                            os << " uri=" << uri << " position=" << i << " unbound-operand="
                               << (unboundSlot.has_value() ? std::to_string(*unboundSlot) : "-")
                               << " operand-types=";
                            for (size_t operand = 0; operand < inputs.size(); ++operand) {
                                const camel::runtime::GCNode *const inputNode =
                                    function->node(inputs[operand]);
                                os << (operand == 0 ? "" : ",")
                                   << (inputNode != nullptr
                                           ? camel::core::type::typeToString(inputNode->dataType())
                                           : std::string("?"));
                            }
                            os << " reason=" << why << '\n';
                            return false;
                        }
                        refuse(TransposeRefusalCause::RuleRanks);
                        state.refusal.node = ref;
                        state.refusal.uri  = uri;
                        state.refusal.rule = chosenRule;
                        {
                            const camel::graph::FrozenGraphAdapter face(*function);
                            state.refusal.ranks = operandRanksText(&face, inputs);
                        }
                        state.refusal.expansion = why;
                        os << " uri=" << uri << " rule=" << chosenRule << " node=" << ref
                           << " position=" << i << " ranks=" << state.refusal.ranks
                           << " operands=" << inputs.size() << " reason=" << why << '\n';
                        return false;
                    }
                    // A law answers in its own element type and rank (`T[...]`, `sum_to`'s
                    // rank-zero array for a scalar operand): the cotangent of a number is a number
                    // of the number's own width, so the answer enters the operand's place converted
                    // where it enters, the way a loop state takes its answer (`enterStateType`).
                    // Filed as it stood, a rank-zero array of another width sat in an `f32`
                    // parameter's slot and was read at that width.
                    gc_node_ref_t entering = answer;
                    {
                        const rt::GCNode *const target = function->node(inputs[i]);
                        const camel::runtime::DraftNodeHeader *const answered =
                            draft.header(answer);
                        if (target != nullptr && target->dataType() != nullptr &&
                            answered != nullptr && answered->dataType != nullptr &&
                            camel::core::type::isFloatingScalar(target->dataType()->code()) &&
                            answered->dataType->code() == camel::core::type::TypeCode::Array) {
                            Type *const scalar = const_cast<Type *>(target->dataType());
                            entering           = draft.addOperNode(
                                scalar,
                                nullptr,
                                camel::core::constructedOperators().cast);
                            draft.setNormInputs(
                                entering,
                                std::span<const gc_node_ref_t>(&answer, 1));
                        }
                    }
                    addCotangent(inputs[i], entering);
                }
                // The extents belong to this step: the next one asks its own law.
                extentsValue = rt::kInvalidNodeRef;
                break;
            }
            case NodeCase::Loop: {
                // A loop is rounds of a region, and the state it carries is the port the loop
                // hands its own body -- so the k-th round's value has no name in the graph, and
                // the round count is a value (the loop's first norm input), not a constant. The
                // transpose therefore runs a loop of the same rounds: what the reverse needs is
                // the same chain, applied from the far end. That is enough when the body's rules
                // only use constants -- the product of the round's multipliers does not depend on
                // the order -- and it is not enough when a rule needs the round's own state, which
                // is refused by name rather than answered with a cotangent from nowhere.
                const gc_node_ref_t ctLoop = cotangent[ref];
                // The origin a refusal names is the region's: it is where the round was written.
                const uint32_t regionOrigin =
                    static_cast<uint32_t>(function->region(function->nodeRegion(ref))->origin);
                const gc_node_ref_t bodyRegionOld = [&]() -> uint32_t {
                    for (uint32_t r = 1; r < function->regionCount(); ++r) {
                        const rt::GCRegion *part = function->region(r);
                        if (part != nullptr && part->owner == ref &&
                            part->kind == rt::GCRegionKind::LoopBody) {
                            return r;
                        }
                    }
                    return 0;
                }();
                const auto regionPorts = bodyRegionOld != 0 ? function->regionPorts(bodyRegionOld)
                                                            : std::span<const gc_node_ref_t>{};
                if (bodyRegionOld == 0 || regionPorts.empty()) {
                    refuse(TransposeRefusalCause::State);
                    os << " node=" << ref << " origin=" << regionOrigin << '\n';
                    return false;
                }
                const gc_node_ref_t oldBodyResult = function->region(bodyRegionOld)->result;
                // How many states the loop already carried. When there is one, its cotangent is a
                // float; when there are more, it is a tuple and the cotangent arrives slot by slot
                // from the component reads.
                const bool iterates = camel::core::loopHasIterable(function->loopKindOf(ref));
                // How many values the loop collects each round. A loop that collects hands its
                // reader the states and then one array per collected value, and the reverse loop
                // takes the cotangent of each array at the round's own position as a seed for the
                // value that round collected; it collects nothing itself.
                const uint32_t collections = rt::loopBodyOf(*function, ref).collectionCount;
                // The round a loop the front end built is a machine of its own: the stream it pulls
                // from, the flag that says that stream is over, and then the states the program
                // wrote, one port each (`src/compile/src/gir/builder_control.cpp`,
                // `buildStreamLoop`: `machineTypes{stream, Type::Bool()}`, then the states).
                // Neither machine value is a state a rule can ask a cotangent of -- no rule
                // differentiates a stream or a flag -- so neither is carried by the reverse loop.
                // A loop that iterates a sequence carries the element first and its states after
                // it, and has no machine of its own.
                //
                // The ports are the loop's state list as the runtime reads it (`runtime/loop.cpp`,
                // `LoopView::stateCount_`: the norm inputs, less the one the sequence takes when
                // the loop iterates; the sibling walk in `jvp.cpp` reads a body region's ports the
                // same way). A `while` loop has no stream to pull, so its ports are its states and
                // nothing else: subtracting the two machine values a stream loop has would answer
                // one state for a loop that carries three.
                const size_t stateCount = iterates ? regionPorts.size() - 1 : regionPorts.size();
                if (regionPorts.size() > 0 &&
                    regionPorts.size() < (iterates ? (collections > 0 ? 1u : 2u) : 3u)) {
                    refuse(TransposeRefusalCause::State);
                    os << " node=" << ref << " origin=" << regionOrigin
                       << " why=the-loop-carries-no-state\n";
                    return false;
                }
                // The state's initial values are the loop's norm inputs after the range; the
                // escapes are compared with them below, so they are read once here.
                const auto oldNorm = function->normInputsOf(ref);
                // **The rounds are undone from the last to the first** (design 4.2, 4.3). Copying
                // the sequence into the reverse loop and iterating it -- what this case did --
                // walks the rounds in the order they were written, so a per-round map that does not
                // commute comes back as the product in the wrong order:
                // `vjp_loop.rounds_are_undone_in_reverse` reads (1.0, 10.0) that way and (1.0, 1.0)
                // this way. The reverse loop therefore iterates `range(n - 1, -1, -1)` -- the round
                // *numbers*, the last one first -- and a round reads its own element out of the
                // sequence with `:op/idx_arr`, the operator `xs[i]` is built from (`index_into` in
                // `src/core/forward.cpp`); the reverse pass in `modules/autodiff/pullback.cpp`
                // reads its tape the same way. The element is not a value the two loops
                // share: it is a function of the round number, which is what makes the pairing
                // right rather than merely reversed.
                // Where the round takes its element from: the sequence itself (an array) or the two
                // bounds of an interval, from which the round takes `a + round`
                // (`LoopIterableForm`, include/camel/core/loop_kind.h). Both are read outside the
                // loop, so the reverse loop's own body only carries the round number.
                gc_node_ref_t sequence       = rt::kInvalidNodeRef;
                gc_node_ref_t roundsOfLoop   = rt::kInvalidNodeRef;
                gc_node_ref_t intervalLower  = rt::kInvalidNodeRef;
                gc_node_ref_t backwardsRange = rt::kInvalidNodeRef;
                bool intervalForm            = false;
                if (iterates) {
                    sequence = oldNorm.empty() ? rt::kInvalidNodeRef : forward(oldNorm.front());
                    if (sequence == rt::kInvalidNodeRef) {
                        refuse(TransposeRefusalCause::Range);
                        os << " node=" << ref << '\n';
                        return false;
                    }
                    intervalForm           = function->loopIterableFormOf(ref) ==
                                             camel::core::LoopIterableForm::Interval;
                    const auto intConstant = [&](int64_t value) {
                        return intConstantNode(walkCtx, value);
                    };
                    // How many rounds the loop runs: the sequence's length, or `b - a` for an
                    // interval. An empty sequence makes an empty range, and the loop then runs no
                    // round -- which is the same number of rounds the forward loop ran.
                    gc_node_ref_t roundCount = rt::kInvalidNodeRef;
                    if (intervalForm) {
                        const std::array<gc_node_ref_t, 1> pair{sequence};
                        intervalLower = draft.addMemberReadNode(Type::Int64(), 0);
                        draft.setNormInputs(
                            intervalLower,
                            std::span<const gc_node_ref_t>(pair.data(), pair.size()));
                        const gc_node_ref_t upper = draft.addMemberReadNode(Type::Int64(), 1);
                        draft.setNormInputs(
                            upper,
                            std::span<const gc_node_ref_t>(pair.data(), pair.size()));
                        const std::array<gc_node_ref_t, 2> span{upper, intervalLower};
                        roundCount = draft.addOperNode(Type::Int64(), nullptr, ":op/sub_l");
                        draft.setNormInputs(
                            roundCount,
                            std::span<const gc_node_ref_t>(span.data(), span.size()));
                    } else {
                        const std::array<gc_node_ref_t, 1> only{sequence};
                        roundCount = draft.addOperNode(Type::Int64(), nullptr, ":struct/len_arr");
                        draft.setNormInputs(
                            roundCount,
                            std::span<const gc_node_ref_t>(only.data(), only.size()));
                    }
                    roundsOfLoop = roundCount;
                    const std::array<gc_node_ref_t, 2> lastRound{roundCount, intConstant(1)};
                    const gc_node_ref_t lastIndex =
                        draft.addOperNode(Type::Int64(), nullptr, ":op/sub_l");
                    draft.setNormInputs(
                        lastIndex,
                        std::span<const gc_node_ref_t>(lastRound.data(), lastRound.size()));
                    const std::array<gc_node_ref_t, 3> steps{
                        lastIndex,
                        intConstant(-1),
                        intConstant(-1)};
                    Type *const rangeType = ArrayType::create(Type::Int64());
                    backwardsRange        = draft.addOperNode(rangeType, nullptr, ":struct/range");
                    draft.setNormInputs(
                        backwardsRange,
                        std::span<const gc_node_ref_t>(steps.data(), steps.size()));
                }
                // ---- how many rounds the loop runs -----------------------------------------
                // A loop the front end built is the machine's: one pull per round, and the round
                // after the last is the one whose pull answers null. How many rounds there were is
                // therefore known only after the control ran, and a transpose has no tape to read
                // -- a loop that came through `split` iterates one, which is the `iterates` form
                // above and whose count is that array's length. So the control is run again, in a
                // loop of its own: pull the same stream, count the pulls. `ReverseRoundCount` is
                // where the two readings of that number stand side by side
                // (`reverse_loop.h`): the pullback reads the residuals it recorded
                // (`Source::TapeLength`), and this is the recomputation (`Source::Recomputed`).
                const auto transaction   = rt::GraphTransaction::borrow(draft);
                gc_node_ref_t firstRound = rt::kInvalidNodeRef;
                if (!iterates) {
                    // What the count depends on is what the condition reads. The counting loop
                    // re-runs the pull and nothing else, so a condition that reads any other value
                    // of the loop's state decides its rounds on values this recomputation does not
                    // hold: recomputing those rounds means replaying the body, which this version
                    // does not do. Such a loop is refused by name rather than answered with a count
                    // that is not its own. A condition that reads only its own control -- the flag
                    // the pull sets -- is exactly the control the loop above re-runs, and its
                    // rounds are the pulls.
                    uint32_t condRegionOld = 0;
                    for (uint32_t r = 1; r < function->regionCount(); ++r) {
                        const rt::GCRegion *part = function->region(r);
                        if (part != nullptr && part->owner == ref &&
                            part->kind == rt::GCRegionKind::LoopCond) {
                            condRegionOld = r;
                            break;
                        }
                    }
                    if (condRegionOld != 0) {
                        const auto condPorts = function->regionPorts(condRegionOld);
                        bool readsAState     = false;
                        for (const gc_node_ref_t inside : walkOrder) {
                            if (executingRegionOf(*function, inside) != condRegionOld) {
                                continue;
                            }
                            const auto norm = function->normInputsOf(inside);
                            const auto with = function->withInputsOf(inside);
                            for (size_t at = 0; at < condPorts.size() && !readsAState; ++at) {
                                if (at == 1) {
                                    continue;
                                }
                                const gc_node_ref_t port = condPorts[at];
                                readsAState =
                                    std::find(norm.begin(), norm.end(), port) != norm.end() ||
                                    std::find(with.begin(), with.end(), port) != with.end();
                            }
                            if (readsAState) {
                                break;
                            }
                        }
                        if (readsAState) {
                            refuse(TransposeRefusalCause::State);
                            os << " node=" << ref << " origin=" << regionOrigin
                               << " why=this-version-does-not-yet-recompute-the-rounds-of-a-loop-"
                                  "whose-condition-reads-a-state\n";
                            return false;
                        }
                    }
                    const gc_node_ref_t streamValue =
                        oldNorm.empty() ? rt::kInvalidNodeRef : forward(oldNorm.front());
                    if (streamValue == rt::kInvalidNodeRef) {
                        refuse(TransposeRefusalCause::Range);
                        os << " node=" << ref << '\n';
                        return false;
                    }
                    // The pull is the control's own call and it stands in the round, so the type it
                    // answers with -- and the body that says what that call *is* -- are read from
                    // the loop's body rather than spelled again here from a stream signature: this
                    // is the same control, not a control like it. A call node that carries the
                    // right type and no body of the control's answers a value of that type and
                    // nothing more, so a pull built that way never answers null: it is a graph that
                    // type-checks and does not iterate. The body has to come from the source call.
                    Type *pullType           = nullptr;
                    gc_node_ref_t sourcePull = rt::kInvalidNodeRef;
                    for (const gc_node_ref_t candidate : walkOrder) {
                        const camel::runtime::GCNode *const node = function->node(candidate);
                        if (node == nullptr ||
                            executingRegionOf(*function, candidate) != bodyRegionOld ||
                            node->kind != camel::runtime::GCNodeKind::Call) {
                            continue;
                        }
                        pullType   = const_cast<Type *>(node->dataType());
                        sourcePull = candidate;
                        break;
                    }
                    // The pull answers an optional pair (`(T, S)?`): null says the stream is
                    // over, and a pair says what the round read and what is left to read.
                    const std::optional<size_t> pullArity =
                        pullType != nullptr ? camel::core::type::tree::arity(pullType)
                                            : std::nullopt;
                    Type *const pairType =
                        pullType != nullptr && pullArity.has_value() && *pullArity == 1
                            ? camel::core::type::tree::childType(pullType, 0)
                            : nullptr;
                    const std::optional<size_t> pairArity =
                        pairType != nullptr ? camel::core::type::tree::arity(pairType)
                                            : std::nullopt;
                    if (!pairArity.has_value() || *pairArity != 2) {
                        refuse(TransposeRefusalCause::State);
                        os << " node=" << ref << " origin=" << regionOrigin
                           << " why=this-version-counts-the-rounds-of-a-loop-by-pulling-its-"
                              "control\n";
                        return false;
                    }
                    Type *const streamStateType =
                        const_cast<Type *>(function->node(regionPorts.front())->dataType());
                    const uint32_t countCondRegion = draft.addRegion(rt::GCRegionKind::LoopCond, 0);
                    const uint32_t countBodyRegion = draft.addRegion(rt::GCRegionKind::LoopBody, 0);
                    const gc_node_ref_t notOver    = draft.materializeStaticValue(
                        camel::core::rtdata::toSlot<bool>(false),
                        Type::Bool(),
                        rt::kGCNodeFlagConstant);
                    // The condition: one more round while the stream is not over. The flag is the
                    // counting loop's own, so the test is `over == false` and no rule is asked for
                    // a cotangent of it.
                    std::vector<gc_node_ref_t> countPorts;
                    draft.setInsertRegion(countCondRegion);
                    for (Type *const type : {streamStateType, Type::Bool(), Type::Int64()}) {
                        countPorts.push_back(
                            draft.addPortNode(type, draft.allocateRuntimeSlot(type)));
                    }
                    draft.setRegionPorts(countCondRegion, countPorts);
                    const std::array<gc_node_ref_t, 2> stillRunning{countPorts[1], notOver};
                    const gc_node_ref_t condition =
                        draft.addOperNode(Type::Bool(), nullptr, ":op/eq_b");
                    draft.setNormInputs(
                        condition,
                        std::span<const gc_node_ref_t>(stillRunning.data(), stillRunning.size()));
                    draft.setRegionResult(countCondRegion, condition);
                    // The round is the control's own judgement, not an arithmetic step. The
                    // pull answers an optional pair, so a round whose pull answered null has no
                    // rest of the stream, and the forward loop keeps its stream and sets its flag
                    // on exactly that round (`builder_control.cpp`, the two arms of
                    // `buildStreamLoop`). So the round here is that branch -- over: keep the
                    // stream; not over: take the rest out of the pair -- and either way it counts.
                    // That is why this loop pulls once more than it has elements: the round that
                    // reads null is a round, and the count is what the reverse pass starts from
                    // once that one is taken off.
                    std::vector<gc_node_ref_t> countBodyPorts;
                    draft.setInsertRegion(countBodyRegion);
                    for (Type *const type : {streamStateType, Type::Bool(), Type::Int64()}) {
                        countBodyPorts.push_back(
                            draft.addPortNode(type, draft.allocateRuntimeSlot(type)));
                    }
                    draft.setRegionPorts(countBodyRegion, countBodyPorts);
                    const std::vector<Type *> machineTypes{
                        streamStateType,
                        Type::Bool(),
                        Type::Int64()};
                    Type *const countMachineType =
                        camel::core::type::TupleType::create(machineTypes);
                    // A round of the control reads the stream it was handed and nothing else, so
                    // a source pull that is called with values is a control this walk cannot hand
                    // over, and the count would be of another loop. Anything else is copied with
                    // the body: the call's own kind and permissions are the control's, not this
                    // version's to invent.
                    const auto sourcePullArgs = function->normInputsOf(sourcePull);
                    const auto *const sourcePullBody =
                        function->nodeBodyAs<camel::runtime::GCCallBody>(sourcePull);
                    if (sourcePullBody == nullptr || !sourcePullArgs.empty()) {
                        refuse(TransposeRefusalCause::State);
                        os << " node=" << ref << " origin=" << regionOrigin
                           << " args=" << sourcePullArgs.size()
                           << " why=this-version-counts-the-rounds-of-a-loop-by-pulling-a-control-"
                              "that-is-called-with-values\n";
                        return false;
                    }
                    const gc_node_ref_t pull            = draft.addCallNode(pullType);
                    camel::runtime::GCCallBody pullBody = *sourcePullBody;
                    std::vector<std::byte> pullBytes(sizeof(pullBody));
                    std::memcpy(pullBytes.data(), &pullBody, sizeof(pullBody));
                    const camel::runtime::DraftNodeHeader *const pullHeader = draft.header(pull);
                    camel::runtime::DraftNodeInit pullInit;
                    pullInit.dataIndex    = pullHeader->dataIndex;
                    pullInit.dataType     = pullHeader->dataType;
                    pullInit.kind         = pullHeader->kind;
                    pullInit.runtimeFlags = pullHeader->runtimeFlags;
                    pullInit.origin       = pullHeader->origin;
                    pullInit.permissions  = pullHeader->permissions;
                    pullInit.attrs        = pullHeader->attrs;
                    pullInit.region       = pullHeader->region;
                    pullInit.name         = pullHeader->name;
                    pullInit.payload      = std::span<const std::byte>(pullBytes);
                    pullInit.withInputs   = std::span<const gc_node_ref_t>(&countBodyPorts[0], 1);
                    draft.rewriteNode(pull, pullInit);
                    const gc_node_ref_t over =
                        draft.addOperNode(Type::Bool(), nullptr, ":op/tag_is_null");
                    draft.setNormInputs(over, std::span<const gc_node_ref_t>(&pull, 1));
                    const std::array<gc_node_ref_t, 2> oneMorePull{
                        countBodyPorts[2],
                        intConstantNode(walkCtx, 1)};
                    const gc_node_ref_t nextCount =
                        draft.addOperNode(Type::Int64(), nullptr, ":op/add_l");
                    draft.setNormInputs(
                        nextCount,
                        std::span<const gc_node_ref_t>(oneMorePull.data(), oneMorePull.size()));
                    // One branch, written in three steps (`camel/runtime/branch_draft.h`): the pair
                    // exists from the beginning, each arm hands back what it yields, and the close
                    // writes the arm count, the condition and the join's type together.
                    rt::BranchScope<decltype(draft)> countBranch(draft);
                    // The round the stream is over: nothing more to read, so the stream stays as it
                    // is and the flag says the stream is finished.
                    const uint32_t overArm = countBranch.addArm(countBodyRegion);
                    draft.setInsertRegion(overArm);
                    const gc_node_ref_t keptStream =
                        tupleOf({countBodyPorts[0], over, nextCount}, machineTypes).first;
                    countBranch.setArmResult(overArm, keptStream);
                    // The round it is not: the pair holds the element -- which this loop has no use
                    // for, since counting needs no values -- and the rest of the stream, which the
                    // next round pulls from.
                    const uint32_t movingArm = countBranch.addArm(countBodyRegion);
                    draft.setInsertRegion(movingArm);
                    const gc_node_ref_t answered =
                        draft.addOperNode(pairType, nullptr, ":op/tag_unwrap");
                    draft.setNormInputs(answered, std::span<const gc_node_ref_t>(&pull, 1));
                    const gc_node_ref_t restOfStream = draft.addMemberReadNode(streamStateType, 1);
                    draft.setNormInputs(restOfStream, std::span<const gc_node_ref_t>(&answered, 1));
                    const gc_node_ref_t movedOn =
                        tupleOf({restOfStream, notOver, nextCount}, machineTypes).first;
                    countBranch.setArmResult(movingArm, movedOn);
                    draft.setInsertRegion(0);
                    const gc_node_ref_t countJoin =
                        countBranch.finishBranch(countMachineType, over);
                    draft.setRegionResult(countBodyRegion, countJoin);
                    const gc_node_ref_t countLoop = draft.addLoopNode(
                        rt::GCLoopBody{.kind = camel::core::LoopKind::While, .collectionCount = 0},
                        countMachineType);
                    const std::array<gc_node_ref_t, 3> countNorm{
                        streamValue,
                        notOver,
                        intConstantNode(walkCtx, 0)};
                    draft.setNormInputs(countLoop, std::span<const gc_node_ref_t>(countNorm));
                    const gc_node_ref_t countRound =
                        draft.addPortNode(Type::Int64(), draft.allocateRuntimeSlot(Type::Int64()));
                    const std::array<gc_node_ref_t, 3> countWith{countJoin, condition, countRound};
                    draft.setWithInputs(countLoop, std::span<const gc_node_ref_t>(countWith));
                    draft.setRegionOwner(countCondRegion, countLoop, 0);
                    draft.setRegionOwner(countBodyRegion, countLoop, 1);
                    // The rounds the forward loop ran: the pulls minus the one that answered null.
                    // A loop that ran no round pulls once, so this is zero and its reverse loop
                    // runs no round either.
                    const gc_node_ref_t counted = draft.addMemberReadNode(Type::Int64(), 2);
                    draft.setNormInputs(counted, std::span<const gc_node_ref_t>(&countLoop, 1));
                    const std::array<gc_node_ref_t, 2> withoutNull{
                        counted,
                        intConstantNode(walkCtx, 1)};
                    const gc_node_ref_t rounds =
                        draft.addOperNode(Type::Int64(), nullptr, ":op/sub_l");
                    draft.setNormInputs(
                        rounds,
                        std::span<const gc_node_ref_t>(withoutNull.data(), withoutNull.size()));
                    firstRound = camel::transforms::reverseFirstRound(
                        *transaction,
                        camel::transforms::ReverseRoundCount{
                            .source = camel::transforms::ReverseRoundCount::Source::Recomputed,
                            .value  = rounds});
                }
                const uint32_t newRegion = draft.addRegion(rt::GCRegionKind::LoopBody, 0);
                draft.setInsertRegion(newRegion);
                // The body takes the round number first and the states after it; each state becomes
                // one cotangent, so the region grows one port per state and, later, one per escaped
                // value. The number is not differentiated (it comes from the range), so it keeps
                // its type and goes unused by the rules.
                std::vector<gc_node_ref_t> newPorts;
                // The body's first port is the round number in both forms: the index the reverse
                // loop counts down from. A loop that iterates a sequence reads its element at that
                // number; a loop the front end built has no element to read, and the number is the
                // whole of what the body gets from outside its states.
                Type *const roundType = Type::Int64();
                const gc_node_ref_t roundPort =
                    draft.addPortNode(roundType, draft.allocateRuntimeSlot(roundType));
                newPorts.push_back(roundPort);
                // The round's element, read at the round's own number: `xs[round]` for an array and
                // `a + round` for an interval. Both stand inside the body region, so the number
                // they read is this round's. A rule that needs the round's own state still refuses
                // (`skip=state`): the state has no per-round value in the reverse walk.
                if (iterates) {
                    const gc_node_ref_t elementOfRound = [&]() -> gc_node_ref_t {
                        if (intervalForm) {
                            const std::array<gc_node_ref_t, 2> at{intervalLower, roundPort};
                            const gc_node_ref_t sum =
                                draft.addOperNode(Type::Int64(), nullptr, ":op/add_l");
                            draft.setNormInputs(
                                sum,
                                std::span<const gc_node_ref_t>(at.data(), at.size()));
                            return sum;
                        }
                        const std::array<gc_node_ref_t, 2> at{sequence, roundPort};
                        const gc_node_ref_t read = draft.addOperNode(
                            function->node(regionPorts.front())->dataType(),
                            nullptr,
                            ":op/idx_arr");
                        draft.setNormInputs(
                            read,
                            std::span<const gc_node_ref_t>(at.data(), at.size()));
                        return read;
                    }();
                    forwardOf[regionPorts.front()] = elementOfRound;
                }
                // The loop's own round number, which a body may read (the element tangent of a
                // lifted loop is the tangent array at the round): the number the reverse loop
                // counts is that value, round for round.
                // The runtime reads it after the body's result and the condition's, when there is
                // one
                // (`LoopView::roundPort`); what follows it is what the body reads from outside.
                if (const auto oldWith = function->withInputsOf(ref);
                    oldWith.size() >=
                    (camel::core::loopHasCondition(function->loopKindOf(ref)) ? 3u : 2u)) {
                    const gc_node_ref_t roundSource =
                        oldWith[camel::core::loopHasCondition(function->loopKindOf(ref)) ? 2 : 1];
                    const camel::runtime::GCNode *const roundNode = function->node(roundSource);
                    if (roundNode != nullptr && roundNode->kind == rt::GCNodeKind::Port &&
                        roundSource < forwardOf.size() &&
                        forwardOf[roundSource] == rt::kInvalidNodeRef) {
                        forwardOf[roundSource] = roundPort;
                    }
                }
                // A state's cotangent port lives in the state's own tangent space: a loop that
                // carries a `float[]` state pulls back an array, and a port typed `float` would
                // hand that array to a number -- the same read that took the process down when two
                // elements of one array were summed (design principles 9.9).
                // The place a state that carries no cotangent has in the component list.
                constexpr size_t kNoComponent = static_cast<size_t>(-1);
                std::vector<gc_node_ref_t> ctPorts;
                std::vector<Type *> stateCotangentTypes;
                // Which state a carried component is, and in what order the components stand: a
                // state with no cotangent space (the lowered iterator `int..`, the done flag
                // `bool`) takes no place in the reverse loop, exactly as `jvp` leaves it unpaired
                // (`jvp.cpp`, "a state with no tangent space is carried by the loop the way it
                // always was"). The place a state keeps is the one in this list.
                std::vector<size_t> carriedStates;
                std::vector<size_t> stateComponent(stateCount, kNoComponent);
                stateCotangentTypes.reserve(stateCount);
                carriedStates.reserve(stateCount);
                for (size_t i = 0; i < stateCount; ++i) {
                    const size_t portIndex = (iterates ? 1 : 0) + i;
                    // A state port this loop does not have is a count that disagrees with the
                    // region's ports -- the walk's own defect, not the program's -- so it refuses
                    // rather than reading a space off nothing.
                    if (portIndex >= regionPorts.size()) {
                        os << "TRANSPOSE function=" << function->name() << " node=" << ref
                           << " state=" << i << " no-state-port\n";
                        refuse(TransposeRefusalCause::State);
                        return false;
                    }
                    // The state's cotangent space, read from the state's own port. A state whose
                    // type has none -- the loop's machine slots, which no rule can differentiate --
                    // is carried by the loop unchanged and asks nothing back: it is not a refusal,
                    // because the forward law already treats it that way and the round it belongs
                    // to is still a round the reverse pass walks.
                    Type *const type = cotangentTypeOf(regionPorts[portIndex]);
                    if (type == nullptr) {
                        stateCotangentTypes.push_back(nullptr);
                        continue;
                    }
                    stateComponent[i] = carriedStates.size();
                    carriedStates.push_back(i);
                    stateCotangentTypes.push_back(type);
                    ctPorts.push_back(draft.addPortNode(type, draft.allocateRuntimeSlot(type)));
                    newPorts.push_back(ctPorts.back());
                }
                const size_t carriedCount = carriedStates.size();
                draft.setRegionPorts(newRegion, std::span<const gc_node_ref_t>(newPorts));
                escapes.clear();
                allowEscapes = true;
                // One seed per state: the cotangent of that state's next value. For one state that
                // is the body's whole result; for several it is the component of the result that
                // the state is, which is why the components are read out here rather than the
                // tuple node being walked as one value.
                std::vector<ArmSeed> seeds;
                if (collections > 0) {
                    // The body answers (the next state of each state, the value of each collected
                    // slot): a carried state's seed is its cotangent port, and a collected value's
                    // seed is the element of the collected array's cotangent at this round.
                    const auto resultFill = fillPayloadOf(*function, oldBodyResult);
                    if (!resultFill.has_value() ||
                        resultFill->values.size() != stateCount + collections) {
                        refuse(TransposeRefusalCause::State);
                        os << " node=" << ref << " origin=" << regionOrigin
                           << " why=the-body-of-a-loop-that-collects-does-not-answer-its-states-"
                              "and-"
                              "its-collected-values\n";
                        return false;
                    }
                    for (size_t i = 0; i < stateCount; ++i) {
                        if (stateComponent[i] == kNoComponent) {
                            continue;
                        }
                        seeds.push_back(ArmSeed{resultFill->values[i], ctPorts[stateComponent[i]]});
                    }
                    const auto collectedSlots = memberCotangents.find(ref);
                    for (size_t c = 0; c < collections; ++c) {
                        const gc_node_ref_t member = resultFill->values[stateCount + c];
                        const gc_node_ref_t array =
                            collectedSlots != memberCotangents.end() &&
                                    stateCount + c < collectedSlots->second.size()
                                ? collectedSlots->second[stateCount + c]
                                : rt::kInvalidNodeRef;
                        if (array == rt::kInvalidNodeRef || isConstant(member) ||
                            cotangentTypeOf(member) == nullptr) {
                            continue;
                        }
                        const gc_node_ref_t element =
                            draft.addOperNode(cotangentTypeOf(member), nullptr, ":op/idx_arr");
                        const std::array<gc_node_ref_t, 2> at{array, roundPort};
                        draft.setNormInputs(
                            element,
                            std::span<const gc_node_ref_t>(at.data(), at.size()));
                        seeds.push_back(ArmSeed{member, element});
                    }
                } else if (stateCount == 1 && carriedCount == 1) {
                    // The round answers one value, and for an array state that value is a FILL of
                    // its members -- `[x[1], x[0] + x[1] * k]` is a FILL of two numbers, which is
                    // also what the lifted body answers, element by element. Its cotangent is the
                    // cotangent of the whole array, so the body is entered at the *members*, each
                    // with slot i read off it (`:op/idx_arr`, the operator `xs[i]` is built from).
                    //
                    // Not at the fill, handing each member its slot as the walk passes: the walk is
                    // one sweep from the highest node down, so a member it reached before the fill
                    // would be delivered to after it was passed, and the cotangent would stop
                    // there. A member is a node the fill was built from, so it always comes first.
                    const camel::runtime::GCNode *const resultNode = function->node(oldBodyResult);
                    // The family is asked inside `fillPayloadOf`, which answers both forms: the raw
                    // bytes of an OPER node read as a FILL are some other number
                    // (`node_operator.h`).
                    const auto resultFill = resultNode != nullptr
                                                ? fillPayloadOf(*function, oldBodyResult)
                                                : std::optional<FillPayload>{};
                    const bool builtByAFill =
                        resultFill.has_value() && resultFill->fillKind == rt::GCFillKind::Array;
                    if (builtByAFill) {
                        const std::vector<gc_node_ref_t> &members = resultFill->values;
                        for (size_t i = 0; i < members.size(); ++i) {
                            const camel::runtime::GCNode *member = function->node(members[i]);
                            if (member == nullptr || isConstant(members[i])) {
                                continue;
                            }
                            const gc_node_ref_t slot = draft.addOperNode(
                                cotangentTypeOf(members[i]),
                                nullptr,
                                ":op/idx_arr");
                            const std::array<gc_node_ref_t, 2> at{
                                ctPorts.front(),
                                draft.materializeStaticValue(
                                    camel::core::rtdata::toSlot<camel::core::rtdata::Int64>(
                                        static_cast<int64_t>(i)),
                                    Type::Int64(),
                                    rt::kGCNodeFlagConstant)};
                            draft.setNormInputs(
                                slot,
                                std::span<const gc_node_ref_t>(at.data(), at.size()));
                            seeds.push_back(ArmSeed{members[i], slot});
                        }
                    } else {
                        seeds.push_back(ArmSeed{oldBodyResult, ctPorts.front()});
                    }
                } else {
                    const auto holdsTheStates = fillPayloadOf(*function, oldBodyResult);
                    std::vector<gc_node_ref_t> results;
                    if (holdsTheStates) {
                        results = holdsTheStates->values;
                    } else {
                        // The body's value is a branch: one result per arm.
                        const auto arms = function->view().armResultsOf(oldBodyResult);
                        results.assign(arms.begin(), arms.end());
                    }
                    // A round answers the tuple of its states, and the body answers it through
                    // the arms of a branch: one entry of `results` per arm, each of them the whole
                    // tuple (`(int.., bool, float)` for `thrice`). That tuple has no cotangent of
                    // its own -- `aggregateAnswer` (`kernel/core/tangent_space.cpp`) gives an
                    // aggregate no space as soon as one member has none, and a loop's states
                    // include the round's `int..` index and its `bool` flag -- so the seed a state
                    // takes is the **member** the state is, read off the construction inside the
                    // arm that answers it (`fillPayloadOf`, matched by the state's own cotangent
                    // type: the tuple holds members that are not states at all, so a state's place
                    // among the states is not its place among the members). A state with no space
                    // is carried through untouched, takes no member and no port, exactly as `jvp`
                    // leaves it unpaired.
                    bool seededTheStates = false;
                    if (!results.empty()) {
                        for (const gc_node_ref_t product : results) {
                            if (product == rt::kInvalidNodeRef) {
                                continue;
                            }
                            const uint32_t productRegion = executingRegionOf(*function, product);
                            const camel::runtime::GCNode *const productNode =
                                function->node(product);
                            Type *const productType =
                                productNode != nullptr ? const_cast<Type *>(productNode->dataType())
                                                       : nullptr;
                            const std::optional<size_t> productArity =
                                productType != nullptr ? camel::core::type::tree::arity(productType)
                                                       : std::nullopt;
                            if (!productArity.has_value()) {
                                continue;
                            }
                            const auto productFill = fillPayloadOf(*function, product);
                            std::optional<FillPayload> construction;
                            if (productFill.has_value() &&
                                productFill->values.size() == *productArity) {
                                construction = productFill;
                            } else {
                                for (const gc_node_ref_t candidateRef : walkOrder) {
                                    if (executingRegionOf(*function, candidateRef) !=
                                            productRegion ||
                                        nodeOperatorOf(*function, candidateRef) !=
                                            NodeOperator::Fill) {
                                        continue;
                                    }
                                    const auto candidate = fillPayloadOf(*function, candidateRef);
                                    if (candidate.has_value() &&
                                        candidate->values.size() == *productArity) {
                                        construction = candidate;
                                        break;
                                    }
                                }
                            }
                            if (!construction.has_value()) {
                                continue;
                            }
                            std::vector<bool> memberUsed(construction->values.size(), false);
                            for (size_t i = 0; i < stateCount; ++i) {
                                if (stateComponent[i] == kNoComponent ||
                                    stateCotangentTypes[i] == nullptr) {
                                    continue;
                                }
                                const std::string wanted = stateCotangentTypes[i]->toString();
                                size_t chosen            = construction->values.size();
                                for (size_t j = 0; j < construction->values.size(); ++j) {
                                    if (memberUsed[j]) {
                                        continue;
                                    }
                                    const camel::runtime::GCNode *const memberNode =
                                        function->node(construction->values[j]);
                                    if (memberNode == nullptr ||
                                        memberNode->dataType() == nullptr ||
                                        memberNode->dataType()->toString() != wanted) {
                                        continue;
                                    }
                                    chosen = j;
                                    break;
                                }
                                if (chosen >= construction->values.size()) {
                                    continue;
                                }
                                memberUsed[chosen]         = true;
                                const gc_node_ref_t member = construction->values[chosen];
                                if (member == rt::kInvalidNodeRef ||
                                    executingRegionOf(*function, member) != productRegion) {
                                    continue;
                                }
                                seeds.push_back(ArmSeed{member, ctPorts[stateComponent[i]]});
                                seededTheStates = true;
                            }
                        }
                    }
                    if (!seededTheStates) {
                        // Nothing was found to seed at a member: the per-state seeds are what is
                        // left, and the arm's walk says by name where it stops.
                        for (size_t i = 0; i < stateCount; ++i) {
                            if (stateComponent[i] == kNoComponent) {
                                continue;
                            }
                            seeds.push_back(
                                ArmSeed{
                                    i < results.size() ? results[i] : rt::kInvalidNodeRef,
                                    ctPorts[stateComponent[i]]});
                        }
                    }
                }
                std::vector<gc_node_ref_t> statePorts(
                    regionPorts.begin() + (iterates ? 1 : 0),
                    regionPorts.end());
                // The seeds can stand in more than one region: a round's states are answered by
                // the arms of a branch, and an arm is a region of its own, so the member a state
                // takes its cotangent from is a node of the arm's region. The sweep that walks a
                // region only takes nodes of *that* region (`runSeeded`), so each region is walked
                // with its own seeds and the answers are summed per stop -- the arms answer the
                // same stops, and an arm the condition did not choose contributes nothing.
                std::vector<gc_node_ref_t> back(statePorts.size(), rt::kInvalidNodeRef);
                {
                    std::vector<std::pair<uint32_t, std::vector<ArmSeed>>> byRegion;
                    for (const ArmSeed &seed : seeds) {
                        if (seed.at == rt::kInvalidNodeRef) {
                            continue;
                        }
                        const uint32_t seedRegion = executingRegionOf(*function, seed.at);
                        auto slot                 = byRegion.begin();
                        while (slot != byRegion.end() && slot->first != seedRegion) {
                            ++slot;
                        }
                        if (slot == byRegion.end()) {
                            byRegion.push_back({seedRegion, {seed}});
                        } else {
                            slot->second.push_back(seed);
                        }
                    }
                    for (const auto &[seedRegion, group] : byRegion) {
                        const std::vector<gc_node_ref_t> answer =
                            runSeeded(seedRegion, group, statePorts);
                        if (!armsOk) {
                            break;
                        }
                        for (size_t i = 0; i < statePorts.size() && i < answer.size(); ++i) {
                            if (answer[i] == rt::kInvalidNodeRef) {
                                continue;
                            }
                            Type *const space = cotangentTypeOf(statePorts[i]);
                            const gc_node_ref_t summed =
                                sumOfCotangents(walkCtx, space, back[i], answer[i]);
                            if (summed == rt::kInvalidNodeRef) {
                                os << "TRANSPOSE function=" << function->name()
                                   << " arm-stop region=" << seedRegion
                                   << " why=no-addition-for-a-stop stop=" << i << '\n';
                                armsOk = false;
                                break;
                            }
                            back[i] = summed;
                        }
                        if (!armsOk) {
                            break;
                        }
                    }
                }
                const gc_node_ref_t bodyCotangent =
                    carriedStates.empty() || carriedStates.front() >= back.size()
                        ? rt::kInvalidNodeRef
                        : back[carriedStates.front()];
                allowEscapes = false;
                // The escapes in target order: the accumulators, the components and the reading all
                // follow the graph rather than the map's iteration order.
                std::vector<std::pair<gc_node_ref_t, Escape>> caught(
                    escapes.begin(),
                    escapes.end());
                std::sort(caught.begin(), caught.end(), [](const auto &left, const auto &right) {
                    return left.first < right.first;
                });
                // The value each state starts from: its cotangent is the state's own, and it is
                // also a value the body may have read -- an escape can land on one of them.
                std::vector<gc_node_ref_t> stateInitials;
                for (size_t i = 0; i < stateCount; ++i) {
                    const size_t at = (iterates ? 1 : 0) + i;
                    stateInitials.push_back(
                        at < oldNorm.size() ? oldNorm[at] : rt::kInvalidNodeRef);
                }
                const auto isStateInitial = [&](gc_node_ref_t what) {
                    return isStateInitialValue(stateInitials, what);
                };
                // One accumulator per escaped value, beside one cotangent per state: the loop stays
                // one loop -- not one loop per escape -- and grows a state for each value that
                // escaped, because each of them has a cotangent of its own to hand out and all of
                // them advance by the same rounds.
                const bool carries = !caught.empty();
                // Two different readings hide behind a count. One value read by several products is
                // one sum -- `answer=summed` -- and a single escape onto a value the loop's state
                // starts from is the same thing, since that state's cotangent and the sum are
                // cotangents of one value then. Several escaped values are `answer=per-target`: one
                // cotangent each, and only the ones that are a state's own value also take that
                // state's cotangent.
                const bool answerSummed =
                    caught.size() == 1 && isStateInitial(caught.front().first);
                // A loop that collects may carry no state at all (the states nobody reads are not
                // carried by its backward half): what it hands back is then what its rounds sum.
                const bool noStateCarried = collections > 0 && carriedStates.empty();
                if (armsOk && (bodyCotangent != rt::kInvalidNodeRef || noStateCarried) &&
                    !caught.empty()) {
                    // What escaped, read the same way whether or not it can be handed back: the
                    // count, and one line per escape -- which value the round only read (`target`),
                    // which of the body's products handed the cotangent out (`from`, the node the
                    // rule ran on), and the loop's own two input lists, norm and with, which are
                    // what the accumulators are added to.
                    // `skip=state` said the loop refused because its one state had nowhere to put
                    // what escaped. When the channel is built nothing is skipped, so the same line
                    // says how many escapes the loop now carries and keeps every other field: the
                    // reading survives the fix, which is what makes a refusal and an answer
                    // comparable. The `norm` and `with` lists in the ESCAPE lines stay the loop's
                    // own -- they are what the states are added to, not what the escape was.
                    if (carries) {
                        os << "TRANSPOSE function=" << function->name()
                           << " carried=" << caught.size() << " node=" << ref
                           << " origin=" << regionOrigin << " captures=" << caught.size()
                           << " answer=" << (answerSummed ? "summed" : "per-target") << '\n';
                    } else {
                        // The refusal's own line, character for character: the A/B of this change
                        // reads it as it stood before the accumulators existed.
                        refuse(TransposeRefusalCause::State);
                        os << " node=" << ref << " origin=" << regionOrigin
                           << " captures=" << caught.size() << '\n';
                    }
                    for (const auto &entry : caught) {
                        const camel::runtime::GCNode *carrier = function->node(entry.first);
                        const camel::runtime::GCNode *source  = function->node(entry.second.from);
                        os << "ESCAPE target=" << entry.first << " from=" << entry.second.from
                           << " kindOfFrom="
                           << (source != nullptr ? static_cast<int>(source->kind) : -1)
                           << " kindOfTarget="
                           << (carrier != nullptr ? static_cast<int>(carrier->kind) : -1)
                           << " typeOfTarget="
                           << (carrier != nullptr && carrier->dataType() != nullptr
                                   ? carrier->dataType()->toString()
                                   : std::string("-"))
                           << " norm=[";
                        for (const gc_node_ref_t input : function->normInputsOf(ref)) {
                            os << input << ',';
                        }
                        os << "] with=[";
                        for (const gc_node_ref_t input : function->withInputsOf(ref)) {
                            os << input << ',';
                        }
                        // What the loop's first `with` input is made of. That input is the body
                        // region's result, and the value a round's cotangent escaped to is *inside*
                        // it, not equal to it, whenever the body answers a tuple -- which is what a
                        // machine loop's body does (`{stream, flag, state}`), and its members are
                        // built in the body's arms as much as in the body itself. A reading that
                        // only listed the `with` input could not say where the value went, and the
                        // only way to keep the claim exact is to list the nodes the input can be
                        // made of -- the region's own and those of every region inside it: a pin
                        // then asks "is the product that handed the cotangent out among them", with
                        // the identity (`from` IS a `with` input) as the shape where the body's
                        // result is the state itself. Ascending, so the same graph reads the same.
                        // The list is bounded; a `...` says it was cut, and no pin's number list
                        // matches that.
                        os << "] inside=[";
                        const auto withInputs = function->withInputsOf(ref);
                        if (!withInputs.empty()) {
                            const uint32_t bodyRegion =
                                executingRegionOf(*function, withInputs.front());
                            size_t listed = 0;
                            for (gc_node_ref_t member = 0; member < function->nodeCount();
                                 ++member) {
                                if (!function->isAncestorOf(
                                        bodyRegion,
                                        executingRegionOf(*function, member))) {
                                    continue;
                                }
                                if (listed == 24) {
                                    os << "...";
                                    break;
                                }
                                os << member << ',';
                                ++listed;
                            }
                        }
                        os << "]\n";
                    }
                    if (!carries) {
                        return false;
                    }
                }
                if (!armsOk && state.refusal.cause != TransposeRefusalCause::None) {
                    // The body's own walk stopped and said why (a step with no law, a value whose
                    // shape the type does not state): that is the loop's reason too. Naming the
                    // loop's state instead would send the reader to a shape that is not the
                    // problem.
                    os << "TRANSPOSE function=" << function->name() << " node=" << ref
                       << " origin=" << regionOrigin << " why=the-body-of-the-loop-stopped\n";
                    return false;
                }
                if (!armsOk || (bodyCotangent == rt::kInvalidNodeRef && !noStateCarried)) {
                    refuse(TransposeRefusalCause::State);
                    os << " node=" << ref << " origin=" << regionOrigin;
                    // The cause is **linearity**, and the line says so. A loop that decides its own
                    // rounds -- one whose form carries a condition, so the round is judged on the
                    // loop's values before it runs -- is a function of its state and not a fixed
                    // number of rounds: the number of rounds then depends on values the function
                    // computes, which makes the function not linear in its parameters, and a
                    // transposition is the adjoint of a *linear* map. When the value the condition
                    // reads is the one being transposed, the round count itself moves with that
                    // parameter: the same program is a different number of maps at different
                    // points, and no single linear map is its adjoint. This is a statement about
                    // the function, not about the loop's form: a loop of a fixed number of rounds
                    // over constants (the shape `for r in 0 .. n` with `n` a literal) is linear and
                    // has a transpose. The word the log files the skip under stays `state` -- that
                    // is the class, not the reason.
                    if (camel::core::loopHasCondition(rt::loopBodyOf(*function, ref).kind)) {
                        os << " why=a-condition-or-body-that-reads-a-linear-value-leaves-no-"
                              "transpose";
                    }
                    os << '\n';
                    return false;
                }
                // The region hands back one cotangent per state, then one sum per escaped value.
                // With one state and no escape that is a single value, which is what the region
                // returned before there were accumulators at all; with more, it is the tuple the
                // loop carries. The port list is written again rather than kept from above, because
                // how many states there are is known only after the body ran -- the same way a
                // branch's arm grows its ports when its own walk learns what it reads.
                // A cotangent a law answered, as a value of the state's own cotangent type. A
                // law's answer is typed by the law (`T[...]`, no extents) where the state states
                // them (`float[2, 3]`), and a loop's states and its body's results must be of one
                // type exactly. The conversion checks the extents where the answer enters the
                // state, which is the check a stated type owes.
                const auto enterStateType = [&](gc_node_ref_t value, Type *stateType) {
                    const camel::runtime::DraftNodeHeader *const answered = draft.header(value);
                    if (stateType == nullptr || answered == nullptr ||
                        answered->dataType == nullptr || answered->dataType->equals(stateType)) {
                        return value;
                    }
                    const gc_node_ref_t converted = draft.addOperNode(
                        stateType,
                        nullptr,
                        camel::core::constructedOperators().cast);
                    draft.setNormInputs(converted, std::span<const gc_node_ref_t>(&value, 1));
                    return converted;
                };
                std::vector<gc_node_ref_t> regionParts;
                std::vector<Type *> componentTypes;
                for (size_t i = 0; i < stateCount; ++i) {
                    // A state the loop carries unchanged contributes no component: nothing was
                    // asked back for it, so there is no place for an answer.
                    if (stateComponent[i] == kNoComponent) {
                        continue;
                    }
                    // A state no rule reached pulls nothing back: the zero of the state's own space
                    // says so, rather than a hole in the tuple -- `0.0` for a number, an array of
                    // zeros for an array.
                    gc_node_ref_t part = i < back.size() ? back[i] : rt::kInvalidNodeRef;
                    if (part != rt::kInvalidNodeRef) {
                        part = enterStateType(part, stateCotangentTypes[i]);
                    }
                    regionParts.push_back(
                        part == rt::kInvalidNodeRef && (iterates ? 1 : 0) + i < regionPorts.size()
                            ? zeroOf(regionPorts[(iterates ? 1 : 0) + i])
                            : part);
                    componentTypes.push_back(stateCotangentTypes[i]);
                }
                for (const auto &entry : caught) {
                    // The accumulator is the escaped value's own cotangent, so its port is typed by
                    // that value's tangent space -- the same answer the state ports above ask. A
                    // `float` port holding an array was this site's lie: `:op/add_d` on an array
                    // reads it as a number.
                    Type *const accType = cotangentTypeOf(entry.first);
                    if (accType == nullptr) {
                        os << "TRANSPOSE function=" << function->name() << " node=" << ref
                           << " escape=" << entry.first << " no-cotangent-space\n";
                        refuse(TransposeRefusalCause::State);
                        return false;
                    }
                    const gc_node_ref_t accPort =
                        draft.addPortNode(accType, draft.allocateRuntimeSlot(accType));
                    newPorts.push_back(accPort);
                    // The round adds what escaped to the sum the round before handed on. One
                    // accumulator per value, not per product: the products that call one value
                    // add into the same sum when they are delivered (the collection above). The sum
                    // is the type's own: `:tangent/add_arr` for an array, the scalar's own addition
                    // for a number.
                    regionParts.push_back(accumulate(
                        accType,
                        accPort,
                        enterStateType(entry.second.cotangent, accType)));
                    componentTypes.push_back(accType);
                }
                // The reverse loop counts its rounds in its own state, first, because that is the
                // state its condition tests (`buildReverseCondRegion`): one more round while it is
                // not negative. A loop that iterates a sequence already carries the round number as
                // the element the sequence hands it, so it takes none of its own.
                const size_t roundComponent = iterates ? 0 : 1;
                if (!iterates) {
                    const std::array<gc_node_ref_t, 2> step{roundPort, intConstantNode(walkCtx, 1)};
                    const gc_node_ref_t previous =
                        draft.addOperNode(Type::Int64(), nullptr, ":op/sub_l");
                    draft.setNormInputs(
                        previous,
                        std::span<const gc_node_ref_t>(step.data(), step.size()));
                    regionParts.insert(regionParts.begin(), previous);
                    componentTypes.insert(componentTypes.begin(), Type::Int64());
                }
                if (regionParts.empty()) {
                    refuse(TransposeRefusalCause::State);
                    os << " node=" << ref << " origin=" << regionOrigin
                       << " why=the-loop-carries-nothing-back\n";
                    return false;
                }
                gc_node_ref_t regionResult = regionParts.front();
                Type *loopType             = componentTypes.front();
                if (regionParts.size() > 1) {
                    draft.setRegionPorts(newRegion, std::span<const gc_node_ref_t>(newPorts));
                    const auto pair = tupleOf(regionParts, componentTypes);
                    regionResult    = pair.first;
                    loopType        = pair.second;
                }
                draft.setRegionResult(newRegion, regionResult);
                draft.setInsertRegion(0);
                const gc_node_ref_t loopNode = draft.addLoopNode(
                    [&] {
                        rt::GCLoopBody payload = rt::loopBodyOf(*function, ref);
                        // The reverse loop collects nothing: what the forward loop collected is
                        // read back as a seed of each round.
                        payload.collectionCount = 0;
                        if (iterates) {
                            // The reverse loop iterates the round numbers, which is an array
                            // whatever the old loop's sequence was: an interval loop's pair is read
                            // by the body through `a + round`, and the numbers come from an array.
                            payload.iterableForm = camel::core::LoopIterableForm::Array;
                        }
                        return payload;
                    }(),
                    loopType);
                draft.setRegionOwner(newRegion, loopNode, function->region(bodyRegionOld)->index);
                // The reverse loop states its own condition (`buildReverseCondRegion`, shared with
                // the pullback): one more round while the round index -- the first of its states --
                // is not negative. A loop that iterates a sequence asks nothing: its form carries
                // no condition, and its rounds are the elements the sequence handed it.
                uint32_t condRegion = 0;
                if (!iterates) {
                    condRegion = draft.addRegion(rt::GCRegionKind::LoopCond, 0);
                    // The condition reads the loop's own states, in the order the loop passes them:
                    // the round first (`regionParts` was opened with `round - 1`), then one value
                    // per component. So its ports are exactly the types of those states -- the
                    // round is already the first of them, and is not added again here.
                    std::vector<Type *> reverseStateTypes(
                        componentTypes.begin(),
                        componentTypes.end());
                    camel::transforms::buildReverseCondRegion(
                        *transaction,
                        condRegion,
                        reverseStateTypes);
                    draft.setRegionOwner(condRegion, loopNode, 0);
                }
                draft.setNodeOrigin(
                    loopNode,
                    static_cast<uint32_t>(function->region(bodyRegionOld)->origin));
                std::vector<gc_node_ref_t> loopNorm;
                // What the loop iterates is `range(n - 1, -1, -1)`: the reverse walk of the rounds,
                // not the sequence in the order it was written. Everything before the states in the
                // old norm list is that sequence, and it is now a value the *body* reads at the
                // round number instead, so it is not a norm input of this loop at all.
                if (iterates) {
                    loopNorm.push_back(backwardsRange);
                } else {
                    // Where the reverse pass starts: the last round the forward loop ran, counted
                    // again by the loop above (`rounds - 1`, said once in `reverseFirstRound`).
                    loopNorm.push_back(firstRound);
                }
                // One seed per state: the cotangent the loop's value carried for that state. With
                // one state that is the whole cotangent of the loop's value; with several it is the
                // slot of the tuple that the component reads filled in.
                for (size_t i = 0; i < stateCount; ++i) {
                    // A state carried by the loop unchanged asks nothing back, so the reverse loop
                    // has no component for it and takes no seed.
                    if (stateComponent[i] == kNoComponent) {
                        continue;
                    }
                    if (stateCount == 1 && collections == 0) {
                        loopNorm.push_back(enterStateType(ctLoop, stateCotangentTypes[i]));
                        continue;
                    }
                    const auto slots = memberCotangents.find(ref);
                    const gc_node_ref_t slot =
                        slots != memberCotangents.end() && i < slots->second.size()
                            ? slots->second[i]
                            : rt::kInvalidNodeRef;
                    // A slot nobody read is zero: that state's value pulls nothing back into it.
                    // The zero is the zero of the state's own cotangent space, which is the type
                    // the port above was made at -- an `f32` state's seed is an `f32` zero, built
                    // by that space's own zero and not by a `float` constant. A space whose zero is
                    // built from a value's shape has no shape here (there is no carrier to supply
                    // one), so the type writes the zero the declaration itself
                    // states.
                    gc_node_ref_t seed =
                        slot == rt::kInvalidNodeRef
                            ? zeroOfSpaceOf(draft, stateCotangentTypes[i], rt::kInvalidNodeRef)
                            : slot;
                    if (slot == rt::kInvalidNodeRef && seed == rt::kInvalidNodeRef &&
                        stateCotangentTypes[i] != nullptr) {
                        seed = zeroOfType(stateCotangentTypes[i], stateCotangentTypes[i]);
                        if (seed == rt::kInvalidNodeRef) {
                            seed = zeroOfOpenRankSum(draft, stateCotangentTypes[i]);
                        }
                    }
                    // A seed the walk cannot build is a refusal and not a hole in the list: pushing
                    // the empty reference here left the encoder to find it, and the encoder's own
                    // sentence says whose fault a hole is ("read the pass that built the graph"),
                    // so the pass answers here and names the entry it would have written and the
                    // type whose zero no name could build.
                    if (seed == rt::kInvalidNodeRef) {
                        refuse(TransposeRefusalCause::State);
                        os << " node=" << ref << " at=" << loopNorm.size() << " loop-state=" << i
                           << " type="
                           << (stateCotangentTypes[i] != nullptr
                                   ? stateCotangentTypes[i]->toString()
                                   : std::string("none"))
                           << " why=the-walk-has-no-zero-for-this-states-cotangent\n";
                        return false;
                    }
                    loopNorm.push_back(enterStateType(seed, stateCotangentTypes[i]));
                }
                for (size_t i = 0; i < caught.size(); ++i) {
                    // Every sum starts at zero: a value a round never reaches adds nothing. The sum
                    // is a component of the loop's value like any other, so its zero is the zero of
                    // that component's own cotangent space (`componentTypes`, which the answer's
                    // components were typed from).
                    const size_t componentAt = roundComponent + carriedCount + i;
                    Type *const componentType =
                        componentAt < componentTypes.size() ? componentTypes[componentAt] : nullptr;
                    // A sum carried for a parameter starts at a zero of that parameter's own
                    // shape, built from the witness the cut carries -- so a loop that ran no round
                    // answers the shape the parameter has.
                    gc_node_ref_t componentZero = rt::kInvalidNodeRef;
                    if (const std::optional<size_t> escapedParameter =
                            parameterOwnValue(caught[i].first);
                        escapedParameter.has_value()) {
                        if (const gc_node_ref_t witness =
                                shapeWitnessOfParameter(*escapedParameter);
                            witness != rt::kInvalidNodeRef) {
                            componentZero = zeroOfSpaceOf(draft, componentType, witness);
                        }
                    }
                    if (componentZero == rt::kInvalidNodeRef) {
                        componentZero = zeroOfSpaceOf(draft, componentType, rt::kInvalidNodeRef);
                    }
                    if (componentZero == rt::kInvalidNodeRef &&
                        roundsOfLoop != rt::kInvalidNodeRef && componentType != nullptr &&
                        componentType->code() == camel::core::type::TypeCode::Array) {
                        // A sum over an array one element of which each round reads (the tangent
                        // array a lifted loop walks): it has the rounds' length, so the zero takes
                        // its shape from the numbers of the rounds.
                        const auto *arrayOfSum = tt::as_ptr<ArrayType>(componentType);
                        const camel::core::TangentSpace *element =
                            camel::core::DerivativeRegistry::instance().findTangentSpace(
                                arrayOfSum->elemType());
                        if (element != nullptr && element->zero.has_value()) {
                            // `full([rounds], 0)`: the shape is the one-element list `[rounds]`,
                            // which is `range(rounds, rounds + 1, 1)`.
                            const gc_node_ref_t next =
                                draft.addOperNode(Type::Int64(), nullptr, ":op/add_l");
                            const std::array<gc_node_ref_t, 2> plusOne{
                                roundsOfLoop,
                                intConstantNode(walkCtx, 1)};
                            draft.setNormInputs(next, plusOne);
                            const std::array<gc_node_ref_t, 3> countUp{
                                roundsOfLoop,
                                next,
                                intConstantNode(walkCtx, 1)};
                            const gc_node_ref_t shape = draft.addOperNode(
                                ArrayType::create(Type::Int64()),
                                nullptr,
                                ":struct/range");
                            draft.setNormInputs(shape, countUp);
                            const gc_node_ref_t zeroElement = draft.materializeStaticValue(
                                *element->zero,
                                arrayOfSum->elemType(),
                                rt::kGCNodeFlagConstant);
                            componentZero =
                                draft.addOperNode(componentType, nullptr, "tensor:full");
                            const std::array<gc_node_ref_t, 2> fullOf{shape, zeroElement};
                            draft.setNormInputs(componentZero, fullOf);
                        }
                    }
                    if (componentZero == rt::kInvalidNodeRef &&
                        roundsOfLoop != rt::kInvalidNodeRef && componentType != nullptr &&
                        componentType->code() == camel::core::type::TypeCode::Array) {
                        // A sum over an array of records (or tuples) of numbers: `rounds` copies
                        // of the element's zero, which is the aggregate of its members' zeros.
                        Type *const elementOfSum = tt::as_ptr<ArrayType>(componentType)->elemType();
                        const std::function<gc_node_ref_t(Type *)> zeroOfElement =
                            [&](Type *elementType) -> gc_node_ref_t {
                            if (elementType == nullptr) {
                                return rt::kInvalidNodeRef;
                            }
                            if (elementType->code() == camel::core::type::TypeCode::Struct ||
                                elementType->code() == camel::core::type::TypeCode::Tuple) {
                                const std::optional<size_t> members =
                                    camel::core::type::tree::arity(elementType);
                                if (!members.has_value()) {
                                    return rt::kInvalidNodeRef;
                                }
                                std::vector<gc_node_ref_t> zeros;
                                for (size_t member = 0; member < *members; ++member) {
                                    const gc_node_ref_t zero = zeroOfElement(
                                        camel::core::type::tree::childType(elementType, member));
                                    if (zero == rt::kInvalidNodeRef) {
                                        return rt::kInvalidNodeRef;
                                    }
                                    zeros.push_back(zero);
                                }
                                return aggregateOf(elementType, zeros);
                            }
                            const std::optional<slot_t> constant =
                                camel::core::zeroTangentConstantOf(elementType);
                            if (constant.has_value()) {
                                return draft.materializeStaticValue(
                                    *constant,
                                    elementType,
                                    rt::kGCNodeFlagConstant);
                            }
                            // A member whose type states its shape (`f32[4, 4]`) writes its own
                            // zero.
                            return zeroOfType(elementType, elementType);
                        };
                        if (const gc_node_ref_t zeroElement = zeroOfElement(elementOfSum);
                            zeroElement != rt::kInvalidNodeRef &&
                            elementOfSum->code() != camel::core::type::TypeCode::Float64 &&
                            elementOfSum->code() != camel::core::type::TypeCode::Float32) {
                            componentZero =
                                draft.addOperNode(componentType, nullptr, ":tangent/zeros_n");
                            const std::array<gc_node_ref_t, 2> zerosOf{zeroElement, roundsOfLoop};
                            draft.setNormInputs(componentZero, zerosOf);
                        }
                    }
                    if (componentZero == rt::kInvalidNodeRef && componentType != nullptr) {
                        componentZero = zeroOfType(componentType, componentType);
                        if (componentZero == rt::kInvalidNodeRef) {
                            // A sum carried across the rounds starts at the rank-zero zero when
                            // the type states no rank: its shape is what the rounds contribute.
                            componentZero = zeroOfOpenRankSum(draft, componentType);
                        }
                    }
                    // The same answer as above for the sums: a component whose zero the walk cannot
                    // build is named here, where the entry would have been written, and not left to
                    // the encoder to find as an empty reference.
                    if (componentZero == rt::kInvalidNodeRef) {
                        refuse(TransposeRefusalCause::State);
                        os << " node=" << ref << " at=" << loopNorm.size() << " loop-caught=" << i
                           << " type="
                           << (componentType != nullptr ? componentType->toString()
                                                        : std::string("none"))
                           << " why=the-walk-has-no-zero-for-this-escaped-sums-component\n";
                        return false;
                    }
                    loopNorm.push_back(componentZero);
                }
                draft.setNormInputs(loopNode, std::span<const gc_node_ref_t>(loopNorm));
                // The With inputs of a loop are the results of its parts and its round: the round
                // is a value of its own, and the body's state port is what the previous round left.
                // A loop with a condition part lists it between the two (`loop.cpp`,
                // `LoopView::bodyResult` / `condResult` / `roundPort`).
                if (condRegion == 0) {
                    const gc_node_ref_t roundValue = draft.materializeStaticValue(
                        camel::core::rtdata::toSlot<camel::core::rtdata::Int64>(0),
                        Type::Int64(),
                        rt::kGCNodeFlagConstant);
                    const std::array<gc_node_ref_t, 2> loopWith{regionResult, roundValue};
                    draft.setWithInputs(loopNode, std::span<const gc_node_ref_t>(loopWith));
                } else {
                    const gc_node_ref_t roundSlot =
                        draft.addPortNode(Type::Int64(), draft.allocateRuntimeSlot(Type::Int64()));
                    const std::array<gc_node_ref_t, 3> loopWith{
                        regionResult,
                        draft.region(condRegion).result,
                        roundSlot};
                    draft.setWithInputs(loopNode, std::span<const gc_node_ref_t>(loopWith));
                }
                if (carries || carriedCount > 1 || componentTypes.size() > 1) {
                    // The loop's value is one cotangent per state followed by one sum per escaped
                    // value, so each component goes where its own value's cotangent goes: a state's
                    // cotangent to the value that state starts from, a sum to the value that
                    // escaped. When those are the same value the two add, because both are
                    // cotangents of it -- that is `answer=summed`. Different values get different
                    // slots -- `answer=per-target` -- and nothing is added across values.
                    const auto component = [&](uint32_t index) {
                        // The component read is typed like the member it reads (a sum over an array
                        // is an array, and reading it as a float is the same read `add_d` made).
                        // The rule, the type it reads, and the defect an index with no type is, are
                        // on `componentReadOf` in `transpose/walk.h`.
                        return componentReadOf(walkCtx, componentTypes, loopNode, index);
                    };
                    for (size_t i = 0; i < stateCount; ++i) {
                        if (stateComponent[i] == kNoComponent ||
                            stateInitials[i] == rt::kInvalidNodeRef) {
                            continue;
                        }
                        addCotangent(
                            stateInitials[i],
                            component(static_cast<uint32_t>(roundComponent + stateComponent[i])));
                    }
                    for (size_t i = 0; i < caught.size(); ++i) {
                        addCotangent(
                            caught[i].first,
                            component(static_cast<uint32_t>(roundComponent + carriedCount + i)));
                    }
                } else {
                    // One carried component and nothing escaped: the loop's value is that state's
                    // cotangent, and it is the transposed function's whole answer **when the value
                    // the state starts from is a parameter** -- the hand-written loop `thrice(x) =
                    // loop s = x for i in 0..3` is the shape, and there one cotangent, in the
                    // one-slot tuple the signature promises, is exactly right (handing the scalar
                    // out unwrapped would take the process down when the graph is called).
                    //
                    // A state that starts at anything else answers no parameter, and the loop's
                    // cotangent then has nowhere to land: the backward half `split` hands out
                    // starts its tangent at the constant the lifted graph wrote, so its parameters
                    // are the tangents the escapes carry, and a half that escaped nothing is a
                    // function no parameter reaches. Answering the loop there named a cotangent for
                    // a value no parameter is -- `h(x) = loop s = 0.0 for i in [1,2,3,4] do s
                    // + 2.0` answered `1.0` for a derivative of `0.0` -- so the loop is not the
                    // answer. The reference answers zero instead, which is the same reading the
                    // straight-line case takes ("a parameter the body never reads
                    // answers a zero cotangent, not a refusal"): the parameter is not read, so
                    // it has no influence, so its cotangent is zero. The answer is therefore built
                    // from the parameters the walk reached, the way every other transposition
                    // builds it, and a parameter nothing delivered to keeps the zero the tail
                    // already writes for it.
                    // The single carried state is the one the answer comes from; a state the loop
                    // carries unchanged (the iterator, the done flag) answers no parameter.
                    const size_t singleState    = carriedStates.empty() ? 0 : carriedStates.front();
                    const gc_node_ref_t initial = singleState < stateInitials.size()
                                                      ? stateInitials[singleState]
                                                      : rt::kInvalidNodeRef;
                    if (initial != rt::kInvalidNodeRef) {
                        addCotangent(initial, loopNode);
                    }
                    const camel::runtime::GCNode *const start =
                        initial < nodeCount ? function->node(initial) : nullptr;
                    if (start != nullptr && start->kind == rt::GCNodeKind::Port) {
                        // The member type is the loop's own (`loopType`: the state's cotangent
                        // space, or the tuple of the states' and the sums' spaces). Asking the
                        // *source* graph for it by the draft's ref would read whatever source node
                        // sits at that index -- a different value with a type of its own.
                        result = tupleOf({loopNode}, {loopType}).first;
                    } else {
                        // Nothing reaches that value, so nothing the loop did can reach a
                        // parameter, so the loop answers the zero of its cotangent space: the same
                        // reading the straight-line case takes ("a parameter the body
                        // never reads answers a zero cotangent, not a refusal"), read for a loop. A
                        // member carries its closure whatever its answer reads -- a zero answer is
                        // a constant and the closure is still filled -- so there is no refusal
                        // here. The test is not whether the member carries a closure (`closureOf`),
                        // which would refuse the half `vjp` hands out: that half carries the loop's
                        // tape and is exactly the shape the zero is for.
                        //
                        // The constant is not written here. `result` stays invalid, and the answer
                        // is built by the walk below exactly as every other transposition builds
                        // it: one value per parameter the walk reached, each read from that
                        // parameter's own cotangent slot, wrapped in the tuple the signature
                        // promises (`(float,)` for one parameter). A
                        // constant written here instead would take the *loop's* cotangent type for
                        // the answer's: the slot holds the answer's type, so the value has to be
                        // the answer's too -- a bare scalar in a slot or a tuple on its way into a
                        // tuple is what would take the process down, and the loop's
                        // cotangent type is not even a question this graph can answer (the ref is a
                        // node of the draft, the types belong to the source).
                    }
                }
                break;
            }
            case NodeCase::Call:
            case NodeCase::Func: {
                // A call reaches its callee one of two ways in this graph model: a CALL node whose
                // first input is the callee's value, or a FUNC node that is the call itself, with
                // the arguments as its norm inputs. Both are one fact -- a graph is called here --
                // and both are transposed the same way: the callee's transpose is a graph of its
                // own, built beside this one, once per callee (the rule `jvp` reads for a lifted
                // function, so two calls of one function call one graph). The call site passes
                // what the transposed callee takes, its own parameters as they stand -- they are
                // the values the call already has -- and then the cotangent.
                const bool isCall = nodeCase == NodeCase::Call;
                const auto inputs = function->normInputsOf(ref);
                // Where the callee arrives from. A value kept in a `let` is a DATA node naming its
                // graph and the call takes it as a `with` input, with only the arguments as norm
                // inputs; a FUNC node is the call itself. Both name a graph, so both transpose the
                // same way. The call's **operands** are not a place a callee arrives from: they are
                // what the call is applied to, and a call among them is that argument's business.
                GraphId calleeId  = function->calleeIdOf(ref);
                size_t argumentAt = 0;
                // What the one entry that names a *value* answered, when it was asked. Empty means
                // `calleeIdOf` answered and no value had to be named.
                std::string_view namedReason;
                if (!rt::isValid(calleeId)) {
                    // A value the call takes as a `with` input comes first: a function held in a
                    // `let` (a DATA node naming its graph) and a value this graph closed over (the
                    // linear half a cut hands out) both arrive that way, and a call that has one
                    // has its arguments as its norm inputs.
                    //
                    // The **operands** are not asked for the callee at all, and one reading of that
                    // question is why: a FUNC node's first *argument* is read as its callee as soon
                    // as that argument is a call itself. For `split`'s backward
                    // half, whose call of `lin` takes the tangent cell `mul_tangent(..)` as its one
                    // argument, that reads as a call of `mul_tangent` with five parameters and four
                    // arguments
                    // (`skip=call-no-transpose ... params=4`); for `h(g(x), 1.0)`, where `h` is a
                    // closure the body assembled, the walk would transpose `g` -- the callee of the
                    // first *argument* -- and write the transposed CALL with no `with` input, which
                    // `GCGraph` refuses to run (`Runtime graph 'transpose_of_f' has CALL node 2
                    // without callee input`). A callee that names no graph is refused below, by
                    // name, which is the reading a reader can act on.
                    const auto captured = function->withInputsOf(ref);
                    if (!captured.empty()) {
                        // **Which graph does this *value* name** -- not "what does the node answer
                        // as a callee" (`staticFunctionGraphOf`). A FUNC node is a call written by
                        // name, and its value is that call's *answer*: for `mk(x)(2.0)` the `with`
                        // input is the FUNC node `mk(x)`, and asking `calleeIdOf` answered `mk` --
                        // this call's callee read as its argument's callee (as in
                        // `TRANSPOSE function=mk skip=signature` and `callee=mk`). The value names
                        // a graph when it *is* one: a DATA node holding a function, and nothing
                        // else. Everything else is handled by its content below -- a Port is a
                        // value this graph receives, and its transpose is `transpose(v)`; a call's
                        // answer is a value too, and its transpose is the same `transpose(v)`.
                        const auto named  = function->staticFunctionGraphOf(captured.front());
                        GraphId fromValue = named.graph;
                        namedReason       = named.reason;
                        const camel::runtime::GCNode *capturedNode =
                            function->node(captured.front());
                        const bool received =
                            capturedNode != nullptr && capturedNode->kind == rt::GCNodeKind::Port;
                        if (rt::isValid(fromValue) || received) {
                            calleeId   = fromValue;
                            argumentAt = 0;
                        }
                    }
                }
                // The operands are not asked: a value written where a *function* is expected is
                // still an operand of this call, and reading one as the callee is the defect the
                // comment above records. With nothing left to ask, a call whose callee names no
                // graph falls to the `callee == nullptr` reading below, which names *why* it has no
                // graph -- the reading a reader can act on, instead of a diagram the runtime
                // refuses to run.
                if (!rt::isValid(calleeId) && !isCall) {
                    calleeId   = function->calleeIdOf(ref);
                    argumentAt = 0;
                }
                if (inputs.size() <= argumentAt && !rt::isValid(calleeId)) {
                    refuse(TransposeRefusalCause::Kind);
                    os << " node=" << ref << " kind=" << static_cast<int>(node->kind) << '\n';
                    return false;
                }

                auto *callee = state.program->graph(calleeId);
                if (callee == nullptr) {
                    // The callee is the value the first input carries, and a value that is itself
                    // computed -- a call's result, a returned closure -- names no graph here.
                    //
                    // **Unless it is a linear function known at run time**, which is exactly what a
                    // cut hands out: `split`'s second half is a closure value, so a body that calls
                    // it (every backward half that has a call in it does) calls a value and not a
                    // graph. Transposing it is the same rule as transposing a graph, one level
                    // down: the transposition of `v` is `transpose(v)` -- the operator, written
                    // once in the transposed graph -- and the call is that result applied to the
                    // cotangent. No node reads a closure cell, and nothing is recomputed.
                    const auto capturedValues = function->withInputsOf(ref);
                    const gc_node_ref_t carrier =
                        capturedValues.empty()
                            ? (inputs.empty() ? rt::kInvalidNodeRef : inputs.front())
                            : capturedValues.front();
                    // The value has to be one this graph can *carry* into the member: a **Port**,
                    // which is a value the graph receives (a `with` parameter, or a closure port --
                    // how a cut hands its linear half to the half that calls it). Its transpose is
                    // `transpose(v)`, the operator written once in the transposed graph, and the
                    // member takes the same closure, so nothing has to be recomputed.
                    //
                    // A value the body **computes** is not one of these, and no reading of the call
                    // changes that (a call of a function value transposes into a call of
                    // `transpose(v)`, handled by content -- and that is what this branch does for
                    // the value it can carry; the case here is `f(x) = mk(x)(2.0)`). `transpose(v)`
                    // needs `v`, and the transposed function is handed **only the cotangent** (the
                    // declaration in `lib/types/types.cml#Transpose`): a member that recomputed
                    // `mk(x)` would need `x`, a parameter that carries no port of its own -- and a
                    // member that took `v` as a value port is what that declaration refuses. So the
                    // call is refused where the value stands, by the reason `staticFunctionGraphOf`
                    // gave in front of it: the callee's graph is not named in this graph
                    // (`not-a-data-node`), and the reading says so instead of naming `mk`.
                    const bool carried = !capturedValues.empty() &&
                                         function->node(carrier) != nullptr &&
                                         function->node(carrier)->kind == rt::GCNodeKind::Port;
                    const camel::runtime::GCNode *carrierNode =
                        carried && carrier < nodeCount ? function->node(carrier) : nullptr;
                    const auto *linearType =
                        carrierNode != nullptr
                            ? tt::as_ptr<FunctionType>(const_cast<Type *>(carrierNode->dataType()))
                            : nullptr;
                    FunctionType *transposedType =
                        linearType != nullptr
                            ? transposeOperatorType(const_cast<FunctionType *>(linearType))
                            : nullptr;
                    // The answer of a call through a value read a member at a time has its
                    // cotangent in the members' slots: the join writes it as one value, the shape
                    // the transposed function takes.
                    if (cotangent[ref] == rt::kInvalidNodeRef) {
                        if (const auto slots = memberCotangents.find(ref);
                            slots != memberCotangents.end() &&
                            !joinMemberRead(ref, slots->second)) {
                            return false;
                        }
                    }
                    const gc_node_ref_t cotangentOfCall = cotangent[ref];
                    if (transposedType != nullptr && transposedType->exitType() != nullptr &&
                        cotangentOfCall != rt::kInvalidNodeRef) {
                        const size_t linearParams = linearType->normTypesCount();
                        if (inputs.size() != linearParams) {
                            refuse(TransposeRefusalCause::CallNoTranspose);
                            os << " node=" << ref << " callee=none value=" << carrier
                               << " args=" << inputs.size() << " params=" << linearParams << '\n';
                            return false;
                        }
                        const gc_node_ref_t forwarded = forward(carrier);
                        if (forwarded == rt::kInvalidNodeRef) {
                            refuse(TransposeRefusalCause::CallValueComputedByTheBody);
                            os << " node=" << ref << " callee=none value=" << carrier << '\n';
                            return false;
                        }
                        const gc_node_ref_t operand =
                            draft.addOperNode(transposedType, nullptr, transposeOperator());
                        draft.setNormInputs(
                            operand,
                            std::span<const gc_node_ref_t>(&forwarded, size_t(1)));
                        // `transpose(v)` is the **transposed function**; the answer of the call is
                        // what that function answers when it is applied to the cotangent, one level
                        // deeper than the operator's own type: `(f) => (cotangent) =>
                        // (..cotangents)`.
                        const auto *transposedFunction =
                            tt::as_ptr<FunctionType>(transposedType->exitType());
                        if (transposedFunction == nullptr ||
                            transposedFunction->exitType() == nullptr) {
                            refuse(TransposeRefusalCause::CallNoTranspose);
                            os << " node=" << ref << " callee=none value=" << carrier
                               << " no-transposed-signature\n";
                            return false;
                        }
                        Type *const answerType             = transposedFunction->exitType();
                        const gc_node_ref_t transposedCall = draft.addCallNode(answerType);
                        if (lastValueCall != rt::kInvalidNodeRef) {
                            draft.setOrderInputs(
                                transposedCall,
                                std::span<const gc_node_ref_t>(&lastValueCall, 1));
                        }
                        lastValueCall = transposedCall;
                        draft.setNormInputs(
                            transposedCall,
                            std::span<const gc_node_ref_t>(&cotangentOfCall, size_t(1)));
                        draft.setWithInputs(
                            transposedCall,
                            std::span<const gc_node_ref_t>(&operand, size_t(1)));
                        // A callee that answers one value answers it directly (`float`), not as the
                        // first member of a tuple, so the count below is asked of a tuple and every
                        // other answer is the one value it is -- the `: 1` branch, which `as_ptr`
                        // could not reach.
                        const auto *answerTuple =
                            answerType != nullptr &&
                                    answerType->code() == camel::core::type::TypeCode::Tuple
                                ? tt::as_ptr<camel::core::type::TupleType>(answerType)
                                : nullptr;
                        const size_t answerCount = answerTuple != nullptr ? answerTuple->size() : 1;
                        if (answerCount != inputs.size()) {
                            refuse(TransposeRefusalCause::CallNoTranspose);
                            os << " node=" << ref << " callee=none value=" << carrier
                               << " answers=" << answerCount << " args=" << inputs.size() << '\n';
                            return false;
                        }
                        for (size_t k = 0; k < inputs.size(); ++k) {
                            if (answerTuple == nullptr) {
                                // One parameter, one answer: the cotangent is the call's value.
                                addCotangent(inputs[k], transposedCall);
                                break;
                            }
                            const gc_node_ref_t part = draft.addMemberReadNode(
                                answerTuple->typeAt(k),
                                static_cast<uint32_t>(k));
                            draft.setNormInputs(
                                part,
                                std::span<const gc_node_ref_t>(&transposedCall, 1));
                            addCotangent(inputs[k], part);
                        }
                        break;
                    }
                    // The refusal names the node that carries that value and its kind, so a
                    // reader can see what stands in the way without a dump.
                    const auto describe = [&](gc_node_ref_t value) {
                        return describeNodeValue(walkCtx, value);
                    };
                    // **Not linear in the parameter this call was built from.** A bare
                    // `transpose(f)` reads every parameter of `f` as a linear input, and a call
                    // whose **callee the body made out of a parameter** is not one: `f(x) =
                    // mk(x)(2.0)` applies a function `x` produced, so the call is a second-order
                    // use of `x` and `f` is not linear in it. That is the language's rule, and the
                    // sentence names the parameter -- the edit a reader can make -- instead of
                    // saying the answer has no source, which is this walk's state and not the
                    // language's. The parameter is read by walking the value's norm inputs to a
                    // port of this graph, whose position is a parameter index through
                    // `portParameter` (one port per non-`()` parameter, in order).
                    if (!carried && !capturedValues.empty()) {
                        const auto ports = function->normPorts();
                        std::vector<bool> seen(nodeCount, false);
                        std::vector<gc_node_ref_t> work{capturedValues.front()};
                        std::optional<size_t> builtFrom;
                        while (!work.empty() && !builtFrom.has_value()) {
                            const gc_node_ref_t at = work.back();
                            work.pop_back();
                            if (at >= nodeCount || seen[at]) {
                                continue;
                            }
                            seen[at] = true;
                            for (size_t i = 0; i < ports.size(); ++i) {
                                if (ports[i] == at) {
                                    builtFrom = i < portParameter.size() ? portParameter[i] : i;
                                    break;
                                }
                            }
                            if (builtFrom.has_value()) {
                                break;
                            }
                            for (const gc_node_ref_t input : function->normInputsOf(at)) {
                                work.push_back(input);
                            }
                        }
                        if (builtFrom.has_value() &&
                            *builtFrom < function->funcType()->normTypesCount()) {
                            refuse(TransposeRefusalCause::CalleeBuiltFromAParameter, builtFrom);
                            os << " node=" << ref
                               << " callee=none value=" << describe(capturedValues.front())
                               << " built-from=" << *builtFrom;
                            if (!namedReason.empty()) {
                                os << " reason=" << namedReason;
                            }
                            os << '\n';
                            return false;
                        }
                    }
                    refuse(TransposeRefusalCause::CallNoTranspose);
                    os << " node=" << ref << " callee=none value=" << describe(inputs.front());
                    if (!capturedValues.empty()) {
                        os << " with=" << describe(capturedValues.front());
                    }
                    if (!namedReason.empty()) {
                        os << " reason=" << namedReason;
                    }
                    if (carried && transposedType == nullptr) {
                        // The value is a function and the law says nothing about its transpose: the
                        // reason is the law's own, read from the same predicate the operator's type
                        // resolver reads.
                        os << " no-transpose-for-this-value";
                    }
                    os << '\n';
                    return false;
                }
                GraphId transposed = rt::kInvalidGraphId;
                // The member is built below, once the participating set is known: a callee whose
                // arguments the rule marked as tangents is transposed as the linear map it is, and
                // its member answers only for those. Building it here would build the
                // every-parameter form and then call it with the tangents' arguments missing. The
                // member takes the callee's *non-answering* parameters as values and then the
                // cotangent, and answers one cotangent for each parameter it answers for. Which
                // those are is `transposeSignature`'s answer, read here rather than counted a
                // second time: for `xs[i]` the member reads the `int` index and answers the array's
                // cotangent alone -- the array is a linear input, not a value -- so its answer is a
                // one-long tuple of arrays and not `(float, float)`, and the one value the call
                // hands it is the index.
                const size_t calleeParams = callee->funcType()->normTypesCount();
                if (calleeParams == 0 || inputs.size() != argumentAt + calleeParams) {
                    refuse(TransposeRefusalCause::CallNoTranspose);
                    os << " node=" << ref << " callee=" << callee->name()
                       << " params=" << calleeParams << " kind=" << static_cast<int>(node->kind)
                       << " inputs=" << inputs.size() << " argumentAt=" << argumentAt << '\n';
                    return false;
                }
                std::vector<size_t> answersOf;
                // A **rule kernel** call is linear in its tangents, and which arguments those are
                // is the rule's own fact, recorded on this node when `reinterp` expanded it
                // (`GCNode::tangentArgs`, one bit per argument): the values are the captures the
                // rule bound, the tangents are the lambda's parameters. The positions are read and
                // not counted -- a rule may write a tangent before a value (`index_into(dxs, i)`),
                // and a run of trailing ones would call that call's value a tangent. The arm path
                // has read the record since it existed; the straight-line body reads it here for
                // the same reason -- a closed half's body is nothing but such calls, and a tangent
                // has no value to forward.
                const uint16_t tangentMask = function->callTangentArgsOf(ref);
                std::vector<bool> participates;
                if (tangentMask != 0) {
                    size_t tangentCount    = 0;
                    bool markedPastTheCall = false;
                    for (size_t i = 0; i < calleeParams; ++i) {
                        if (function->isTangentArgument(ref, i)) {
                            ++tangentCount;
                        }
                    }
                    for (size_t i = calleeParams; i < rt::kTangentArgumentBits; ++i) {
                        markedPastTheCall =
                            markedPastTheCall || function->isTangentArgument(ref, i);
                    }
                    if (markedPastTheCall) {
                        refuse(TransposeRefusalCause::CallNoTranspose);
                        os << " node=" << ref << " callee=" << callee->name()
                           << " tangent-args=" << tangentCount << " params=" << calleeParams
                           << '\n';
                        return false;
                    }
                    participates.assign(calleeParams, false);
                    for (size_t i = 0; i < calleeParams; ++i) {
                        if (function->isTangentArgument(ref, i)) {
                            participates[i] = true;
                        }
                    }
                }
                // A callee that answers the pair (value, tangent). **The same rule the arm path
                // applies** -- cut the callee by its content, transpose the second half, turn this
                // call into a call of that transposition -- through the same function, so a
                // straight-line body and an arm cannot answer the same shape differently. A
                // hand-written graph of the same content is answered here exactly as a lifted one
                // is.
                if (tangentMask == 0 && answersAPair(callee)) {
                    // The cotangent this call's **tangent component** carries. The pair is read a
                    // component at a time, so the cotangent is the tuple's slot 1 -- the slot the
                    // component read put it in (`memberCotangents`), which is what the component
                    // read above stands for. A call whose answer is the pair *as a whole* has no
                    // such slot: this step has no rule for a cotangent arriving on a pair, and
                    // saying so is the refusal rather than reading one component's cotangent as
                    // another's.
                    gc_node_ref_t pairCotangent = rt::kInvalidNodeRef;
                    if (const auto slots = memberCotangents.find(ref);
                        slots != memberCotangents.end() && slots->second.size() > 1) {
                        pairCotangent = slots->second[1];
                    }
                    if (pairCotangent == rt::kInvalidNodeRef) {
                        // Its own cause: nothing here read a value it could not reach. The walk
                        // never reached a *cotangent*, because the pair was read as a whole, and a
                        // sentence about a lost value would send a reader looking for one.
                        refuse(TransposeRefusalCause::CotangentOnAPair);
                        os << " node=" << ref << " callee=" << callee->name()
                           << " pair=1 why=no-cotangent-on-the-tangent-component\n";
                        return false;
                    }
                    PairCall pairCall;
                    pairCall.callee    = callee;
                    pairCall.ref       = ref;
                    pairCall.cotangent = pairCotangent;
                    for (size_t i = 0; i < calleeParams; ++i) {
                        pairCall.arguments.push_back(inputs[argumentAt + i]);
                    }
                    for (const gc_node_ref_t with : function->withInputsOf(ref)) {
                        pairCall.withArguments.push_back(with);
                    }
                    const std::function<void(gc_node_ref_t, gc_node_ref_t)> handOver =
                        [&](gc_node_ref_t target, gc_node_ref_t value) {
                            addCotangent(target, value);
                        };
                    std::string whyPair;
                    if (!transposePairCall(
                            state,
                            draft,
                            pairCall,
                            forward,
                            handOver,
                            os,
                            whyPair)) {
                        refuse(TransposeRefusalCause::CallNoTranspose);
                        os << " node=" << ref << " callee=" << callee->name()
                           << " pair=1 why=" << whyPair << '\n';
                        return false;
                    }
                    break;
                }
                // The cotangent this call's answer carries, before it is named below. A call whose
                // answer the body read **one member at a time** (`p.0`, `p.1`) has no whole
                // cotangent anywhere: the component reads filed their cotangents in
                // `memberCotangents` and marked the call answered, and the member this step builds
                // is handed the whole of what the call answered. So the parts are joined back into
                // that whole here -- the same join a parameter read by member gets
                // (`joinMemberRead`) -- rather than left as the hole an unassembled aggregate would
                // put in the member's argument list.
                if (cotangent[ref] == rt::kInvalidNodeRef) {
                    const auto answerSlots = memberCotangents.find(ref);
                    if (answerSlots == memberCotangents.end()) {
                        // Nothing read the answer: no cotangent reaches the member, and a call with
                        // a missing argument is not a shape the encoder has. Named, not built.
                        refuse(TransposeRefusalCause::Component);
                        os << " node=" << ref << " callee=" << callee->name()
                           << " why=no-cotangent-for-the-answer\n";
                        return false;
                    }
                    if (!joinMemberRead(ref, answerSlots->second)) {
                        return false;
                    }
                }
                // The member, built as the shape the participating set names -- the same build the
                // arm path asks for, one graph per callee. It is built **before** the signature is
                // asked for, because the build is what discovers the values the member needs
                // (`TransposeState::calleeNeeds`, from the probe the build runs first) and those
                // values are capture ports of the signature: a type written before the discovery
                // would name a member that is one argument short.
                {
                    const auto known = state.callees.find({callee, participates});
                    if (known == state.callees.end()) {
                        transposed = group.reserve(
                            "transpose_of_" + std::string(callee->name()),
                            "transpose_of_" + std::string(callee->name()));
                        state.callees.emplace(
                            TransposeState::MemberKey{callee, participates},
                            transposed);
                        if (!buildTransposeMember(state, callee, transposed, os, participates)) {
                            refuse(TransposeRefusalCause::CallNoTranspose);
                            os << " node=" << ref << " callee=" << callee->name() << '\n';
                            return false;
                        }
                    } else {
                        transposed = known->second;
                    }
                }
                FunctionType *calleeType = transposeSignature(
                    callee->funcType(),
                    participates,
                    &answersOf,
                    &state.calleeNeeds[{callee, participates}],
                    callee->lineage() != rt::kInvalidGraphId);
                if (calleeType == nullptr || calleeType->normTypesCount() == 0) {
                    refuse(TransposeRefusalCause::CallNoTranspose);
                    os << " node=" << ref << " callee=" << callee->name() << " signature\n";
                    return false;
                }
                // The member's value parameters are the callee's parameters it answers nothing for,
                // in the order they stand, so the call hands one forwarded value per such
                // parameter. `xs[i]` is why this is read from the same predicate the member's
                // signature was built from: one value per *leading* parameter would hand it the
                // array where the index belongs, and `(xs, i)` is the shape where an answered
                // parameter stands before a value.
                const size_t memberValues = calleeType->normTypesCount() - 1;
                // Which of the two shapes a value this call cannot hand over is. The call site has
                // one diagnostic for both, but they must not share a word, or a refusal that meant
                // the second would read like the first and look fixed:
                //
                // - the value is the **parameter's own**, and this call does not carry it (the
                // shape
                //   the membership test above answers, and the one the array cases left behind);
                // - the value is one this **half's body computes** -- a loop's result, a branch's
                // --
                //   and it is not missing from the call at all: it stands in this graph, and
                //   handing it over means copying a node whose value comes out of a region, which
                //   `forward` cannot do (it copies Data, Port, Accs, Fill and Oper, and stops at
                //   `Loop`). `vjp_loop.rounds_are_undone_in_reverse` is that shape: the call is
                //   `index_into(dxs, 0)` and `dxs` is the backward half's own loop.
                //
                // The node's kind is the whole of the difference, so it is read and not guessed: a
                // value that comes out of a region is one the walk would have to transpose the
                // region for, and a value that does not is one the call or its closure owes.
                const auto unforwardedCause = [&](gc_node_ref_t ref, size_t param) {
                    // Ask again with the flag cleared, so the answer is this attempt's: a failure
                    // is not memoised, so the walk repeats the same path and stops at the same
                    // node. The two causes it tells apart are on `noteUnforwardedCause` in
                    // `transpose/walk.h`.
                    noteUnforwardedCause(walkCtx, stoppedAtARegion, forward, ref, param);
                };
                std::vector<gc_node_ref_t> arguments;
                // Which of the callee's parameters this call hands a value for: this file's reading
                // of the callee's signature (`transposedPlacesOf`, which starts from the lift law's
                // answer), the same entry the member's own signature was built from -- including
                // which of the law's two readings the callee graph's signature takes -- so the
                // argument list and the ports cannot be decided differently.
                const LiftedParameters calleePlaces = transposedPlacesOf(
                    callee->funcType(),
                    callee->lineage() != rt::kInvalidGraphId);
                for (size_t i = 0; i < calleeParams; ++i) {
                    const bool answered =
                        participates.empty() ? calleePlaces.answers(i) : participates[i];
                    if (answered) {
                        continue;
                    }
                    if (argumentAt + i >= inputs.size()) {
                        refuse(TransposeRefusalCause::CallValueMissing, i);
                        os << " param=" << i << " node=" << ref << " arg=" << i
                           << " callee=" << callee->name() << " callee-params=" << calleeParams
                           << " call-inputs=" << inputs.size() << " argument-at=" << argumentAt
                           << '\n';
                        return false;
                    }
                    const gc_node_ref_t argument = forward(inputs[argumentAt + i]);
                    if (argument == rt::kInvalidNodeRef) {
                        unforwardedCause(inputs[argumentAt + i], i);
                        os << " param=" << i << " node=" << ref << " arg=" << inputs[argumentAt + i]
                           << " callee=" << callee->name() << " callee-params=" << calleeParams
                           << " call-inputs=" << inputs.size() << " argument-at=" << argumentAt
                           << '\n';
                        return false;
                    }
                    arguments.push_back(argument);
                }
                // The values the member needs and its own parameters cannot give it: the call site
                // forwards them from the arguments it stands on, one per index of the set, in the
                // set's order -- which is the order the member's capture ports stand in. A value
                // that cannot be forwarded refuses the whole call: a capture port left unfilled is
                // a member called with a hole in its list, which is worse than a refusal.
                for (const size_t idx : state.calleeNeeds[{callee, participates}]) {
                    if (argumentAt + idx >= inputs.size()) {
                        refuse(TransposeRefusalCause::CallValueMissing, idx);
                        os << " param=" << idx << " node=" << ref << " arg=" << idx
                           << " callee=" << callee->name() << '\n';
                        return false;
                    }
                    const gc_node_ref_t captured = forward(inputs[argumentAt + idx]);
                    if (captured == rt::kInvalidNodeRef) {
                        unforwardedCause(inputs[argumentAt + idx], idx);
                        os << " param=" << idx << " node=" << ref
                           << " arg=" << inputs[argumentAt + idx] << '\n';
                        return false;
                    }
                    arguments.push_back(captured);
                }
                if (arguments.size() != memberValues) {
                    refuse(TransposeRefusalCause::CallNoTranspose);
                    os << " node=" << ref << " values=" << arguments.size()
                       << " member=" << memberValues << '\n';
                    return false;
                }
                // The callee's transpose stands where the call stood: it takes the arguments as the
                // call has them and then the cotangent, and answers one cotangent for each argument
                // -- a number for one parameter, one tuple for several.
                // The answer is the signature's, not a second computation of it: `calleeType` is
                // what the transposed member answers, and building it again from the parameter
                // count is how a call site ends up saying `(float, float)` about a member that
                // answers `(float[])`.
                Type *const answerType = calleeType->exitType();
                std::vector<gc_node_ref_t> callArgs;
                callArgs.reserve(arguments.size() + 2);
                // Where the callee stood at the call site, it stands in the transposed call: as the
                // first normal input when the original wrote it in place, as a `with` input when
                // the original took it as a value (`let h = double; h(x)`). A call whose callee
                // value is put back in the wrong place is a CALL node without a callee.
                gc_node_ref_t calleeValue = rt::kInvalidNodeRef;
                if (isCall) {
                    if (argumentAt == 1) {
                        // Written in place: a FUNC node, whose type is the call's value -- which is
                        // the member's own type `calleeType`, the same one the static function
                        // value below is written at. A `float` written here is a call whose callee
                        // value is typed `float` while the call's answer is not.
                        //
                        // GUARD for "written in place", so that this branch is not taken for dead
                        // code: `argumentAt == 1` is exactly "`calleeIdOf` answered for the call's
                        // **first ordinary input**" (the two lines that set it above), i.e. the
                        // callee stands at the call site as an ordinary operand rather than as a
                        // named graph (`calleeIdOf(ref)`, a FUNC node -- a call written by name) or
                        // as a `with` input (a value kept in a `let`). A program reaches it by
                        // writing a function value where the call's first argument goes; none of
                        // the five `floatgate_f32_*` cases does, which is why it is unchanged in
                        // reading and not because no such program can be written.
                        calleeValue = draft.addFuncNode(transposed, calleeType);
                        callArgs.push_back(calleeValue);
                    } else {
                        // Taken as a value: it has to be a function value, a static function of the
                        // transposed graph with an empty closure (nothing captured). A call whose
                        // callee *captures* cannot be transposed here -- the transposed callee
                        // would have to take the captured values as parameters of its own -- and
                        // refusing that is the next question this shape asks, not one this step
                        // answers.
                        auto *closureType =
                            camel::core::type::TupleType::create(std::vector<Type *>{});
                        auto *function = ::Function::create(
                            state.program,
                            transposed,
                            closureType,
                            camel::core::mm::autoSpace());
                        calleeValue = draft.materializeStaticValue(
                            toSlot<::Function *>(function),
                            calleeType);
                    }
                }
                callArgs.insert(callArgs.end(), arguments.begin(), arguments.end());
                callArgs.push_back(cotangent[ref]);
                const gc_node_ref_t made = isCall ? draft.addCallNode(answerType, rt::GCCallBody{})
                                                  : draft.addFuncNode(transposed, answerType);
                draft.setNormInputs(made, std::span<const gc_node_ref_t>(callArgs));
                if (calleeValue != rt::kInvalidNodeRef && argumentAt == 0) {
                    draft.setWithInputs(
                        made,
                        std::span<const gc_node_ref_t>(&calleeValue, size_t(1)));
                }
                // The cotangent goes back where the member answers it: one slot per *answering*
                // parameter, in the member's order -- not one per parameter of the callee. The
                // `int` of `xs[i]` is a parameter the member reads and answers nothing for, so no
                // slot of the answer is its, and a cotangent handed to it would be a value invented
                // for a position that has none.
                const auto *answerTuple =
                    answerType == nullptr
                        ? nullptr
                        : dynamic_cast<const camel::core::type::TupleType *>(answerType);
                for (size_t k = 0; k < answersOf.size(); ++k) {
                    if (answersOf[k] >= calleeParams) {
                        continue;
                    }
                    if (answerTuple == nullptr) {
                        // One parameter, one answer: the cotangent is the call's value.
                        addCotangent(inputs[argumentAt + answersOf[k]], made);
                        continue;
                    }
                    const gc_node_ref_t part =
                        draft.addMemberReadNode(answerTuple->typeAt(k), static_cast<uint32_t>(k));
                    draft.setNormInputs(part, std::span<const gc_node_ref_t>(&made, 1));
                    addCotangent(inputs[argumentAt + answersOf[k]], part);
                }
                break;
            }
            default:
                refuse(TransposeRefusalCause::Kind);
                os << " node=" << ref << '\n';
                return false;
            }
        }
        if (walkCtx.cotangentArithmeticMissing) {
            // A value read twice whose cotangent space registers no addition: the sums it needs are
            // not a thing its type has, so this member answers no cotangent. Refused here rather
            // than at the first failed sum, because one reading of the cause is what a reader
            // greps and the walk may have gone on to place other cotangents meanwhile.
            refuse(TransposeRefusalCause::NoCotangentArithmetic);
            os << '\n';
            return false;
        }
        if (result == rt::kInvalidNodeRef) {
            // The answer is one cotangent per parameter the transposition answers for, in the order
            // the parameters stand -- a tuple for every function, a one-long one for a function of
            // one parameter, because the law states one shape for every arity. This is the only way
            // the answer is built: no exit is a bare cotangent, so the type the signature promised
            // and the tuple this builds cannot come apart.
            //
            // A parameter no cotangent reached is answered with a zero. A parameter the graph never
            // reads pulls nothing back -- the `x` and `w` of `add_tangent(x, w, dx, dw) = dx + dw`
            // are in the signature and nowhere in the body -- and refusing the whole function
            // because one of its parameters has no derivative would refuse a function that is
            // written correctly. The zero is the same statement the walk makes when it drops the
            // cotangent of a value: that component is read, not differentiated.
            const auto &ports      = function->normPorts();
            const size_t firstPort = bundlesResiduals ? 1 : 0;
            std::vector<gc_node_ref_t> parts;
            // Each answered parameter's cotangent, and the type it has: an array parameter's
            // cotangent is an array. The type comes from the parameter's own answer
            // (`tangentSpaceOf`, the query the signature reads), so nothing here says `float` on
            // behalf of a type that is not one. A parameter with no tangent space answers the empty
            // member `()` -- the signature has one place per parameter, and this is that place with
            // nothing in it -- which is what keeps the tuple the signature promised and the tuple
            // this builds the same length and the same order.
            Type *const unitType = camel::core::type::TupleType::create(std::vector<Type *>{});
            const auto unit      = [&]() { return unitMemberOf(walkCtx, unitType); };
            // The type a member of the answer has: the parameter's own **user** tangent
            // (`gradientTypeOf`, principle 9.9) where it exists, and the machinery's space
            // otherwise. A space that exists is not the same statement as a space with a place to
            // accumulate in, and the answer says the first (`Tangent<T>`), not the second.
            const auto answerTypeOf = [](const Type *portType, Type *spaceType) -> Type * {
                if (portType != nullptr) {
                    if (Type *const gradient =
                            camel::core::gradientTypeOf(const_cast<Type *>(portType))) {
                        // Only a tuple can be the `()` slot: a number's tangent is that number, and
                        // it is a space that exists, so the cast is asked of a tuple.
                        const bool gradientIsTuple =
                            gradient->code() == camel::core::type::TypeCode::Tuple;
                        const auto *asTuple =
                            gradientIsTuple ? tt::as_ptr<camel::core::type::TupleType>(gradient)
                                            : nullptr;
                        if (!(asTuple != nullptr && asTuple->size() == 0)) {
                            return gradient;
                        }
                    }
                }
                return spaceType;
            };
            std::vector<Type *> partTypes;
            // The **parameters**, not the ports: the walk above says which port a parameter asks
            // for, and a `()` place has no port at all. Iterating `ports` was the same reading of a
            // port index as a parameter index that named the wrong parameter everywhere else.
            for (size_t at = firstPort; at < paramCount; ++at) {
                if (!participatesOf(at)) {
                    // A parameter the transposition answers nothing for. A `()` place owns a member
                    // of the answer and that member is empty -- `Tangent<int>` is `()` -- while an
                    // `int` parameter, which the caller still passes as a value, owns no member at
                    // all. The two are told apart by the type (`isUnitType`), the same query the
                    // signature answered with.
                    Type *const parameterType = function->funcType()->normTypeAt(at);
                    // Only where the signature wrote the place as an answer member: a call site
                    // that names the places it answers for (`participates`) passes a discrete value
                    // as an ordinary argument, and owns no member for it.
                    if (const std::string zeroOperator =
                            participates.empty()
                                ? camel::core::discreteZeroOperatorOf(parameterType)
                                : std::string{};
                        !zeroOperator.empty()) {
                        // A discrete array: the zero is the operator's, of the value's shape. The
                        // shape is the parameter's forward value, which the cut carried for it
                        // (`typeNeedsAShapeWitness`), or the shape the type states.
                        Type *const answerType = answerTypeOf(parameterType, nullptr);
                        gc_node_ref_t zero     = rt::kInvalidNodeRef;
                        if (const gc_node_ref_t witness = shapeWitnessOfParameter(at);
                            witness != rt::kInvalidNodeRef) {
                            zero = draft.addOperNode(answerType, nullptr, zeroOperator.c_str());
                            draft.setNormInputs(zero, std::span<const gc_node_ref_t>(&witness, 1));
                        } else {
                            zero = zeroOfType(parameterType, answerType);
                        }
                        if (zero == rt::kInvalidNodeRef) {
                            refuse(TransposeRefusalCause::UnreadParameter);
                            os << " at=" << at
                               << " type=" << camel::core::type::typeToString(parameterType)
                               << " no-shape-for-the-zero\n";
                            return false;
                        }
                        parts.push_back(zero);
                        partTypes.push_back(answerType);
                        continue;
                    }
                    if (camel::core::isDiscreteScalarAggregate(parameterType)) {
                        // A record of integers and booleans: every member at its own zero, in the
                        // record's own type.
                        Type *const answerType = answerTypeOf(parameterType, nullptr);
                        const std::function<gc_node_ref_t(Type *)> zeroRecord =
                            [&](Type *recordType) -> gc_node_ref_t {
                            std::vector<gc_node_ref_t> members;
                            const size_t count = camel::core::aggregateSize(recordType);
                            for (size_t m = 0; m < count; ++m) {
                                Type *const member = camel::core::aggregateElement(recordType, m);
                                if (const std::optional<slot_t> zero =
                                        camel::core::discreteZeroSlot(member)) {
                                    members.push_back(draft.materializeStaticValue(
                                        *zero,
                                        member,
                                        rt::kGCNodeFlagConstant));
                                } else {
                                    members.push_back(zeroRecord(member));
                                }
                            }
                            return aggregateOfMembers(walkCtx, recordType, members);
                        };
                        parts.push_back(zeroRecord(answerType));
                        partTypes.push_back(answerType);
                        continue;
                    }
                    if (const std::optional<slot_t> discrete =
                            participates.empty() ? camel::core::discreteZeroSlot(parameterType)
                                                 : std::nullopt) {
                        // The tangent space exists and the answer says so: the member is the
                        // parameter's own type, at its zero. No cotangent lands in it -- "a space
                        // with no reader is still a space" -- and nothing is passed for it, so it
                        // takes no port: the zero is written here, where the answer is.
                        Type *const answerType = answerTypeOf(parameterType, nullptr);
                        parts.push_back(draft.materializeStaticValue(
                            *discrete,
                            answerType,
                            rt::kGCNodeFlagConstant));
                        partTypes.push_back(answerType);
                        continue;
                    }
                    if (isUnitType(parameterType)) {
                        parts.push_back(unit());
                        partTypes.push_back(unitType);
                    }
                    continue;
                }
                const size_t port = at < portOfParameter.size() ? portOfParameter[at] : paramCount;
                if (port >= ports.size()) {
                    refuse(TransposeRefusalCause::UnreadParameter);
                    os << " at=" << at << '\n';
                    return false;
                }
                const camel::runtime::GCNode *portNode = function->node(ports[port]);
                const Type *portType = portNode != nullptr ? portNode->dataType() : nullptr;
                const camel::core::TangentSpaceAnswer space =
                    portType == nullptr ? camel::core::TangentSpaceAnswer{}
                                        : camel::core::tangentSpaceOf(portType);
                if (hasCotangent[ports[port]]) {
                    // Answered, and answered with a *node*: a port the walk marked and then left
                    // empty is the one shape that would reach the encoder as a node with no
                    // input, and a signal there says nothing about which parameter it was. The
                    // `Port` case above is what joins a tuple's slots back into a cotangent; this
                    // line is the check that no other reader of the slot table leaves a hole for
                    // the encoder.
                    if (cotangent[ports[port]] == rt::kInvalidNodeRef) {
                        refuse(TransposeRefusalCause::Component);
                        os << " port=" << ports[port] << " at=" << at
                           << " why=answered-with-no-cotangent\n";
                        return false;
                    }
                    parts.push_back(cotangent[ports[port]]);
#ifndef NDEBUG
                    // **The pullback's own exit, asserted.** Every law was checked as it ran
                    // (`LawAnswerShape`), and this is the net under that check at the one place the
                    // answer leaves the graph. The two facts are the same two, read from the
                    // assembled member instead of from the law: the node that lands in slot `at`
                    // and the cotangent space the signature promised for that parameter. They must
                    // state the same shape; where one of them states none,
                    // `statedShapeDisagreement` says nothing (that is the same hedge the law check
                    // makes, and it is why this cannot turn a right answer into a crash).
                    //
                    // A Debug-only assertion and not a `GUARD`: no program reaches it, because the
                    // law check runs first on the same answer and refuses there with the law's
                    // name. It exists so that a future law site which answers without passing
                    // through `ruleCotangent` -- a second entrance this file does not have today --
                    // cannot put a wrong shape in the pullback's tuple in silence. `npm run debug`
                    // is the build that runs it; `test/plans/debug` is how the tree proves that
                    // build reaches its assertions at all.
                    {
                        const camel::runtime::DraftNodeHeader *const answeredNode =
                            draft.header(cotangent[ports[port]]);
                        const Type *const answeredType =
                            answeredNode != nullptr ? answeredNode->dataType : nullptr;
                        ASSERT(
                            !statedShapeDisagreement(
                                 answeredType,
                                 answerTypeOf(portType, space.space))
                                 .has_value(),
                            ("the pullback's exit for parameter " + std::to_string(at) +
                             " answers the type " + camel::core::type::typeToString(answeredType) +
                             " where the signature's cotangent space is " +
                             camel::core::type::typeToString(answerTypeOf(portType, space.space)) +
                             "; a law's answer and the parameter's own shape disagree")
                                .c_str());
                    }
#endif
                    partTypes.push_back(answerTypeOf(portType, space.space));
                    continue;
                }
                // The zero is the parameter's own cotangent space's (`zeroOfSpaceOf`), built from
                // the value the walk forwarded for that parameter when there is one and from the
                // type's stated extents otherwise -- never from a source ref written into a node of
                // this graph. An `f32` slot is an `f32` zero; an array slot is the space's own
                // `:tangent/zeros_arr` of that array's shape.
                //
                // A parameter with no tangent space answers the empty member `()` above, so a null
                // space here is a signature that admitted a parameter nothing can answer for: a
                // refusal by name, not a `float` member the signature never promised.
                if (space.space == nullptr) {
                    if (const std::optional<slot_t> discrete =
                            camel::core::discreteZeroSlot(portType)) {
                        Type *const answerType = answerTypeOf(portType, nullptr);
                        parts.push_back(draft.materializeStaticValue(
                            *discrete,
                            answerType,
                            rt::kGCNodeFlagConstant));
                        partTypes.push_back(answerType);
                        continue;
                    }
                    if (camel::core::hasPartialTangent(portType)) {
                        // A model with a discrete member that nothing read: its cotangent is the
                        // model's own gradient type, each member at its own zero.
                        Type *const answerType   = answerTypeOf(portType, nullptr);
                        const gc_node_ref_t zero = zeroOfType(portType, answerType);
                        if (zero != rt::kInvalidNodeRef) {
                            parts.push_back(zero);
                            partTypes.push_back(answerType);
                            continue;
                        }
                    }
                    refuse(TransposeRefusalCause::UnreadParameter);
                    os << " port=" << ports[port] << " at=" << at
                       << " type=" << camel::core::type::typeToString(portType)
                       << " no-cotangent-space\n";
                    return false;
                }
                gc_node_ref_t zero = zeroOfSpaceOf(
                    draft,
                    space.space,
                    ports[port] < forwardOf.size() ? forwardOf[ports[port]] : rt::kInvalidNodeRef);
                if (zero == rt::kInvalidNodeRef) {
                    // The witness this parameter's zero needs: the parameter's **forward value**,
                    // which the cut carries among its residuals (split.cpp, the
                    // last block of residualsOf). That channel is read here and nowhere else: this
                    // channel carries one fact -- the forward value of parameter `at`, as the shape
                    // witness of a zero -- and it is not a law's read of a value.
                    //
                    if (const gc_node_ref_t witness = shapeWitnessOfParameter(at);
                        witness != rt::kInvalidNodeRef) {
                        zero = zeroOfSpaceOf(draft, space.space, witness);
                    }
                }
                if (zero == rt::kInvalidNodeRef) {
                    // A space whose zero is built from a shape, and a type that states none: the
                    // walk has no value for this parameter and the type writes no extents, so there
                    // is no shape to build the space's zero from. `zeroOfType` writes the zero the
                    // type itself states -- an array of the stated extents with every element zero,
                    // and for an open dimension (or for `T[..]`, which states none) an array with 0
                    // elements there: the zero of that type is empty, because it has no element to
                    // be anything else. A later reader that needs the parameter's own shape meets
                    // an empty array and says so, instead of meeting a number of the wrong extent.
                    zero = zeroOfType(portType, space.space);
                }
                if (zero == rt::kInvalidNodeRef) {
                    refuse(TransposeRefusalCause::UnreadParameter);
                    os << " port=" << ports[port]
                       << " type=" << (portType != nullptr ? portType->toString() : "?")
                       << " no-cotangent-zero\n";
                    return false;
                }
                parts.push_back(zero);
                partTypes.push_back(answerTypeOf(portType, space.space));
            }
            if (!parts.empty()) {
                Type *const tupleType      = camel::core::type::TupleType::create(partTypes);
                ::Tuple *emptyTuple        = ::Tuple::create(parts.size(), mm::autoSpace());
                const gc_node_ref_t source = draft.materializeStaticValue(
                    camel::core::rtdata::toSlot<camel::core::rtdata::Object *>(emptyTuple),
                    tupleType);
                result =
                    draft.addConstruction(tupleType, source, std::span<const gc_node_ref_t>(parts));
            }
        }
        if (result == rt::kInvalidNodeRef) {
            refuse(TransposeRefusalCause::Output);
            os << '\n';
            return false;
        }
        draft.setExitNode(result);
        draft.setOutputNode(result);
        draft.setReturnNode(result, rt::GCReturnKind::Self);
    }
    if (state.refusal.cause != TransposeRefusalCause::None) {
        // A member that recorded a refusal did not do the whole job, and answering the graph anyway
        // would hand back zeros where the program asked for a derivative -- the fault this walk
        // refuses by name rather than fills in. The module-value step is the one that used to reach
        // here silently: a cotangent landed on `Device<...>`, which holds the numbers a derivative
        // was asked for under a meaning the language does not number, and `noteZeroContribution`
        // records that step as the refusal it is (`lookup="no-tangent-space"`). The entry point
        // already turns a failed member into that sentence
        // (`transpose/entry.cpp#buildTransposeGraph`), so the member stops here instead of building
        // zeros around the value (design principles 9.9).
        return false;
    }
    // The member implements the linear source's body. Its root region carries
    // the same declaration tags as the source, as for the lifted and split members.
    if (const auto *body = function->region(0);
        body && body->attrs != camel::core::attr::kNoAttrs) {
        group.transaction(member).edit().setRegionAttrs(0, body->attrs);
    }
    std::string rhs;
    for (const std::string &rule : usedRules) {
        rhs += (rhs.empty() ? "" : ",") + rule;
    }
    os << "TRANSPOSE function=" << function->name() << " graph=" << rt::toValue(member)
       << " type=" << signature->toString() << " nodes=" << nodeCount
       << " arms=" << armRegionsBuilt.size() << " rhs=" << (rhs.empty() ? "-" : rhs) << '\n';
    return true;
}

bool transposePairCall(
    TransposeState &state, rt::GraphDraft &draft, const PairCall &call,
    const std::function<gc_node_ref_t(gc_node_ref_t)> &forward,
    const std::function<void(gc_node_ref_t, gc_node_ref_t)> &deliver, std::ostream &os,
    std::string &why) {
    const auto fail = [&why](std::string reason) {
        why = std::move(reason);
        return false;
    };
    // The cut. The criterion answered that the callee *is* a pair; whether the cut can be built is
    // the cut's own question, and its answer -- in its own words -- is this call's answer. It is
    // never a reason to fall back on another rule for the same call.
    SplitGraph cut = buildSplitGraph(state.context, state.program, call.callee, os);
    if (cut.forward == nullptr || cut.backward == nullptr) {
        return fail(
            cut.refusedWhy.empty()
                ? "the callee answers the pair (value, tangent) and the cut does not build it"
                : "the callee answers the pair (value, tangent) and the cut does not build it: " +
                      cut.refusedWhy);
    }
    // The values the second half reads, found at the call **by identity**: a residual that is a
    // parameter is that parameter's argument, and a residual that is a `with` port is that `with`
    // argument. A residual neither of those is a value the callee computes inside itself, which
    // this call does not stand on -- so the call is refused by name rather than handed a
    // neighbouring argument ("a positional convention would make the answer depend on what the
    // caller wrote").
    std::vector<gc_node_ref_t> closureValues;
    for (const Residual &residual : residualsOf(*call.callee, state.program)) {
        gc_node_ref_t atCall = rt::kInvalidNodeRef;
        if (residual.parameter != Residual::kNotAParameter) {
            if (residual.parameter < call.arguments.size()) {
                atCall = call.arguments[residual.parameter];
            }
        } else {
            const std::span<const gc_node_ref_t> withPorts = call.callee->withPorts();
            for (size_t i = 0; i < withPorts.size() && i < call.withArguments.size(); ++i) {
                if (withPorts[i] == residual.node) {
                    atCall = call.withArguments[i];
                    break;
                }
            }
        }
        if (atCall == rt::kInvalidNodeRef) {
            return fail(
                "a value the second half reads is computed inside the callee, so this call does "
                "not stand on it");
        }
        const gc_node_ref_t placed = forward(atCall);
        if (placed == rt::kInvalidNodeRef) {
            return fail("a value the second half reads cannot be carried across this call");
        }
        closureValues.push_back(placed);
    }
    // The member: the transposition of the **second half**, built once per graph (the map the main
    // walk fills too), so two calls of one callee call one member.
    GraphId member = rt::kInvalidGraphId;
    if (const auto known = state.callees.find({cut.backward, {}}); known != state.callees.end()) {
        member = known->second;
    } else {
        member = state.group.reserve(
            "transpose_of_" + std::string(cut.backward->name()),
            "transpose_of_" + std::string(cut.backward->name()));
        state.callees.emplace(TransposeState::MemberKey{cut.backward, {}}, member);
        if (!buildTransposeMember(state, cut.backward, member, os, {})) {
            return fail("the second half of the callee cannot be transposed");
        }
    }
    // What that member takes and answers. `participates` is empty -- every parameter of the second
    // half is a linear input -- and it is the same query the member itself was built from, so the
    // call cannot hand it a list of a different length than its ports.
    std::vector<size_t> answersOf;
    // Which of the law's two readings the second half's signature takes: the graph's own fact,
    // asked once and read by both the signature above and the argument list below.
    const bool memberLifted        = cut.backward->lineage() != rt::kInvalidGraphId;
    FunctionType *const memberType = transposeSignature(
        cut.backward->funcType(),
        {},
        &answersOf,
        &state.calleeNeeds[{cut.backward, {}}],
        memberLifted);
    if (memberType == nullptr || memberType->exitType() == nullptr) {
        return fail("the second half of the callee has no transposition signature");
    }
    // The values the member takes for the parameters it answers nothing for, and then the values
    // the member asked for (`calleeNeeds`), in that order: the order the signature wrote them in.
    // Which parameters those are is this file's reading of the second half's signature
    // (`transposedPlacesOf`, which starts from the lift law's answer in
    // `lift.h#liftedParametersOf`), the same entry `transposeSignature` above built the member's
    // type from, so the list this loop writes and the ports it must fill are one reading.
    const size_t half        = call.callee->funcType()->normTypesCount() / 2;
    const size_t memberCount = cut.backward->funcType()->normTypesCount();
    const LiftedParameters memberPlaces =
        transposedPlacesOf(cut.backward->funcType(), memberLifted);
    std::vector<gc_node_ref_t> arguments;
    for (size_t at = 0; at < memberCount; ++at) {
        Type *const parameter = cut.backward->funcType()->normTypeAt(at);
        if (memberPlaces.answers(at)) {
            continue; // answered: the caller passes no value for it
        }
        if (isUnitType(parameter)) {
            continue; // `()` is an answer with an empty slot, not a port nobody can fill
        }
        if (half + at >= call.arguments.size()) {
            return fail("the call does not carry a value the member takes");
        }
        const gc_node_ref_t placed = forward(call.arguments[half + at]);
        if (placed == rt::kInvalidNodeRef) {
            return fail("a value the member takes cannot be carried across this call");
        }
        arguments.push_back(placed);
    }
    for (const size_t at : state.calleeNeeds[{cut.backward, {}}]) {
        if (half + at >= call.arguments.size()) {
            return fail("the call does not carry a value the member needs");
        }
        const gc_node_ref_t placed = forward(call.arguments[half + at]);
        if (placed == rt::kInvalidNodeRef) {
            return fail("a value the member needs cannot be carried across this call");
        }
        arguments.push_back(placed);
    }
    if (arguments.size() + 1 != memberType->normTypesCount()) {
        return fail("the values this call can hand the member are not the ones it takes");
    }
    // The call: an **indirect** call of a closure value. The value is the second half's own graph
    // closed over the values above -- the writer the cut uses for `lin`, so a closure a call site
    // makes and one the cut makes are the same value -- and the runtime fills the member's closure
    // ports from it (`populateIndirectCallFrame`: `with`-arg 0 is the function).
    const gc_node_ref_t calleeValue = buildLinearClosure(
        draft,
        state.program,
        member,
        cut.backward->closureType(),
        cut.backward->funcType(),
        std::span<const gc_node_ref_t>(closureValues.data(), closureValues.size()));
    std::vector<gc_node_ref_t> callArgs = arguments;
    callArgs.push_back(call.cotangent);
    Type *const answerType   = memberType->exitType();
    const gc_node_ref_t made = draft.addCallNode(answerType, rt::GCCallBody{});
    draft.setNormInputs(made, std::span<const gc_node_ref_t>(callArgs));
    draft.setWithInputs(made, std::span<const gc_node_ref_t>(&calleeValue, size_t(1)));
    draft.addDependency(cut.backward->id());
    // The answers: one cotangent per parameter of the second half, in the member's order. Each one
    // is the cotangent of the tangent that stands in the same place at the call -- the second
    // half's parameter `k` is the callee's parameter `half + k`, which is the argument the call
    // passed.
    const auto *answerTuple = answerType->code() == camel::core::type::TypeCode::Tuple
                                  ? tt::as_ptr<camel::core::type::TupleType>(answerType)
                                  : nullptr;
    for (size_t k = 0; k < answersOf.size(); ++k) {
        if (half + answersOf[k] >= call.arguments.size()) {
            continue;
        }
        if (answerTuple == nullptr) {
            deliver(call.arguments[half + answersOf[k]], made);
            continue;
        }
        const gc_node_ref_t part =
            draft.addMemberReadNode(answerTuple->typeAt(k), static_cast<uint32_t>(k));
        draft.setNormInputs(part, std::span<const gc_node_ref_t>(&made, 1));
        deliver(call.arguments[half + answersOf[k]], part);
    }
    return true;
}

} // namespace camel::transforms
