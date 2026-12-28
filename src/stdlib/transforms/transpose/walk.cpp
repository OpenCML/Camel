// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include <stdexcept>

#include "transpose.h"

#include "camel/graph/gc_graph_view.h"
#include "camel/runtime/branch_draft.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/node_operator_view.h"
#include "jvp.h"
#include "lift.h"
#include "node_order.h"
#include "operand_direction.h"
#include "rule_expand.h"
#include "split.h"
#include "transpose/closure_expand.h"
#include "transpose/cotangent.h"
#include "transpose/rules.h"
#include "transpose/signature.h"
#include "transpose/walk.h"
#include "transpose/walk_member.h"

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
#include "camel/graph/graph_view.h"
#include "camel/runtime/draft.h"
#include "camel/runtime/draft_session.h"
#include "camel/utils/assert.h"

#include <algorithm>
#include <cstring>
#include <functional>
#include <limits>
#include <queue>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_set>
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
    case TransposeRefusalCause::EachKeyed:
        return "each-keyed";
    case TransposeRefusalCause::EachFiltered:
        return "each-filtered";
    case TransposeRefusalCause::EachArrived:
        return "each-arrived";
    case TransposeRefusalCause::EachSpace:
        return "each-space";
    case TransposeRefusalCause::EachResults:
        return "each-results";
    case TransposeRefusalCause::EachShape:
        return "each-shape";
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

/// What the requirements table names a member by: the graph (its id in its program, the revision of
/// its content), the program by number -- never by address, since a probe's scratch graph is gone
/// with the probe and the next graph may stand where it stood -- the places it answers for, and
/// for a cut which half (0 the graph itself, 1 forward, 2 backward).
using MemberGraphKey = std::tuple<GraphId, std::uint64_t, std::uint32_t, std::uint8_t>;

/// The needs and the cuts one transposition has found and built, shared by every probe it runs and
/// the build after them (`TransposeShared`, `walk.h`).
struct TransposeShared {
    struct Requirements {
        std::vector<size_t> found;
        bool settled   = false; // the rounds converged: no later ask probes the member again
        bool computing = false; // a probe is finding this entry now
    };
    std::map<std::pair<MemberGraphKey, std::vector<bool>>, Requirements> needs;
    std::map<MemberGraphKey, std::pair<SplitGraph, std::string>> splits; // cut and the log it wrote
    std::vector<std::pair<const camel::runtime::Program *, camel::runtime::ProgramHold>> programs;
    std::uint64_t readWhileComputing = 0; // a probe read an entry it was in the middle of finding
};

namespace {

MemberGraphKey graphKeyOf(
    TransposeState &state, const camel::runtime::Program *program,
    const camel::runtime::GCGraph *graph, std::uint8_t half = 0) {
    if (!state.shared) {
        state.shared = std::make_shared<TransposeShared>();
    }
    auto &known = state.shared->programs;
    size_t at   = 0;
    while (at < known.size() && known[at].first != program) {
        ++at;
    }
    if (at == known.size()) {
        known.emplace_back(program, camel::runtime::ProgramHold(*state.context, program));
    }
    return MemberGraphKey{graph->id(), graph->revision(), static_cast<std::uint32_t>(at), half};
}

} // namespace

std::vector<size_t> &needsOf(
    TransposeState &state, const camel::runtime::Program *program,
    const camel::runtime::GCGraph *graph, const std::vector<bool> &participates,
    std::uint8_t half) {
    return state.shared->needs[{graphKeyOf(state, program, graph, half), participates}].found;
}

SplitGraph &cutOf(TransposeState &state, camel::runtime::GCGraph *callee, std::ostream &os) {
    const MemberGraphKey key = graphKeyOf(state, state.program, callee);
    auto &splits             = state.shared->splits;
    if (const auto known = splits.find(key); known != splits.end()) {
        os << known->second.second;
        return known->second.first;
    }
    std::ostringstream log;
    SplitGraph cut = buildSplitGraph(state.context, state.origin, state.program, callee, log);
    os << log.str();
    return splits.emplace(key, std::make_pair(std::move(cut), log.str())).first->second.first;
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
bool buildTransposeMember(
    TransposeState &state, camel::runtime::GCGraph *function, const GraphId member,
    std::ostream &os, const std::vector<bool> &participates, std::vector<size_t> *needs,
    bool builtForACallSite, camel::runtime::GCGraph *cutSource) {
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
    walkCtx.member            = member;
    walkCtx.builtForACallSite = builtForACallSite;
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
    // The needs are filed under the member's key: its graph's, or for the backward half of a cut
    // the graph the cut was made from and half 2. Asking for the key makes the table exist, so the
    // rule path's own `needsOf` finds it.
    const MemberGraphKey needGraph = cutSource != nullptr
                                         ? graphKeyOf(state, state.program, cutSource, 2)
                                         : graphKeyOf(state, state.program, function, 0);
    // A function that declares `#vjp(rule)`, called with tangents, is its rule: the body is not
    // what is transposed (`reverse_rule.cpp`).
    if (!participates.empty() && function->declaredRule("vjp").has_value()) {
        return buildReverseRuleMember(state, function, member, os, participates);
    }
    // What this member needs is discovered by asking (the body decides which parameters it reads by
    // asking for their values); the ask is itself a build, run in a scratch group of its own
    // because the member's id is already reserved and cannot be taken back, with a log of its own
    // so the build that succeeds prints none of the trial's requests. Needs and cuts live in the
    // table the whole transposition shares, so a probe and the build after it read one answer.
    if (!state.expansions) {
        state.expansions = makeExpansionCache();
    }
    TransposeShared &shared = *state.shared;
    auto &entry             = shared.needs[{needGraph, participates}];
    if (entry.computing) {
        // An outer probe is finding this entry now: this ask takes what is found so far, which may
        // still grow. The probe building the entry itself is not counted.
        if (needs == nullptr) {
            ++shared.readWhileComputing;
        }
    } else if (!entry.settled) {
        entry.computing           = true;
        std::vector<size_t> found = entry.found;
        bool settled              = false;
        for (size_t pass = 0; pass < 32 && !settled; ++pass) {
            const std::uint64_t before = shared.readWhileComputing;
            bool grown                 = true;
            // One attempt answers only the asks it reaches before the first value it is not
            // handed: the port has to exist before the walk that reads it. So the probe repeats
            // while its answer grows, each round built with the ports the rounds before it found.
            for (size_t round = 0; round < 8 && grown; ++round) {
                const size_t known = found.size();
                entry.found        = found;
                camel::runtime::GraphDraftGroup scratch(state.context, state.program);
                TransposeState probe{scratch, state.program, {}, state.context, state.family, true};
                probe.origin     = state.origin;
                probe.expansions = state.expansions;
                probe.shared     = state.shared;
                std::ostringstream probeLog;
                // A probe is a scratch graph no source names, so its name comes from no source
                // place.
                const GraphId probeMember =
                    scratch.reserve("transpose_probe", "transpose_probe", false);
                std::vector<size_t> asked;
                (void)buildTransposeMember(
                    probe,
                    function,
                    probeMember,
                    probeLog,
                    participates,
                    &asked,
                    builtForACallSite,
                    cutSource);
                for (const size_t at : asked) {
                    if (std::find(found.begin(), found.end(), at) == found.end()) {
                        found.push_back(at);
                    }
                }
                // The ask is the probe's, so the fact it was a parameter's *shape* is the probe's
                // too: a fact recorded only there would be lost with the probe's state.
                if (!state.inProbe && probe.shapeWanted && !state.shapeWanted) {
                    state.shapeWanted = true;
                    state.shapeParam  = probe.shapeParam;
                    state.shapeName   = probe.shapeName;
                    state.shapeType   = probe.shapeType;
                }
                grown = found.size() != known;
            }
            // An answer resting on an entry still being found is kept but not settled: a later ask
            // runs the rounds again, so mutual recursion is followed until nothing grows.
            settled = !grown && shared.readWhileComputing == before;
        }
        entry.found     = found;
        entry.settled   = settled;
        entry.computing = false;
    }
    // A callee's member a probe's walk asks for: the probe is a discovery, so nothing it would
    // write is kept. The call site reads only the callee's *signature* (from `participates` and
    // the values its body reads), and a walked build would refuse at those values before the call
    // site reached the arguments its own body forwards. So the set is found above, nothing built.
    if (state.inProbe && needs == nullptr) {
        return true;
    }
    // The graph being built takes the ports the walk fills, so it asks for the shape its ports can
    // honour: the plain one. A closed half answers `(ct) => (cotangents)` at the call site (the
    // resolver, which sees only the type) and this graph still takes the tangents, which is what
    // `same=no` reports until the graph side learns where their cotangents land.
    // The values the body asked for are capture ports of the member, and a port is a parameter of
    // the type the member is called with -- the table above found them, and they are read here
    // rather than decided a second time.
    const std::vector<size_t> &capturesOf = entry.found;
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
    // principles 12.1), so the half declares it as `int` and the caller passes the zero of that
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
    // passed to the function (design principles 12.1: "a value the transposition reads has a port";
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
    const std::function<std::optional<size_t>(gc_node_ref_t)> parameterOwnValue =
        [&](gc_node_ref_t value) -> std::optional<size_t> {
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
    const std::function<bool(gc_node_ref_t)> askForParameterValue =
        [&](gc_node_ref_t value) -> bool {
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
    // The parameters whose own values a value is computed from. A value the walk cannot forward
    // that no rule asked for -- a branch's condition (`len(xs) == 1` read off the array parameter
    // `xs`) -- is a value the transposed member reads: when what it reads is a parameter of its
    // own, the caller has the value and the signature gives it a port (design principles 9.9: "a
    // value the transposition reads has a port"). Asking for each one behind the value lets the
    // probe hand it a port, and the walk reaches the step again with the value in hand; a value
    // no parameter hands (a tangent's own) is not asked for and stays refused where it was.
    const std::function<bool(gc_node_ref_t)> askForParametersBehind =
        [&](gc_node_ref_t value) -> bool {
        bool learned = false;
        std::vector<gc_node_ref_t> pending{value};
        std::unordered_set<gc_node_ref_t> seen;
        while (!pending.empty()) {
            const gc_node_ref_t at = pending.back();
            pending.pop_back();
            if (at >= nodeCount || !seen.insert(at).second) {
                continue;
            }
            if (askForParameterValue(at)) {
                learned = true;
            }
            for (const gc_node_ref_t input : function->normInputsOf(at)) {
                pending.push_back(input);
            }
            for (const gc_node_ref_t input : function->withInputsOf(at)) {
                pending.push_back(input);
            }
        }
        return learned;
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
        const std::function<gc_node_ref_t(size_t)> shapeWitnessOfParameter =
            [&](size_t at) -> gc_node_ref_t {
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
        // Three spellings below (`aggregateOf`, `accumulate`, `joinMemberRead`) are kept although
        // this walk no longer calls them: every family file spells the same three names
        // (`transpose/walk_member.h`), and which writing stays is the next step's subject.
        [[maybe_unused]] const auto aggregateOf =
            [&walkCtx](Type *aggregateType, const std::vector<gc_node_ref_t> &parts)
            -> gc_node_ref_t { return aggregateOfMembers(walkCtx, aggregateType, parts); };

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
        [[maybe_unused]] const auto accumulate =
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
        // it by: the answer is assembled in declaration order (design principles 12.1), so the read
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
        const std::function<bool(gc_node_ref_t)> reachesAParticipant =
            [&](gc_node_ref_t target) -> bool {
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
        // 7.5: one writing). What the expansion is handed, the two shapes it is guarded against,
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
            // What a round was handed is a function of the round's number: the member reversing the
            // region writes that function (`roundValue`) and this is where the value of a round's
            // port is asked for. The answer is cached like any other forwarded value.
            if (walkCtx.roundValue) {
                const gc_node_ref_t made = walkCtx.roundValue(ref);
                if (made != rt::kInvalidNodeRef) {
                    forwardOf[ref] = made;
                    return made;
                }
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
                const rt::GCGraph *named = state.program != nullptr
                                               ? state.program->calleeOf(
                                                     state.program->enclosingTable(*function),
                                                     *function,
                                                     ref)
                                               : nullptr;
                const GraphId target = named != nullptr ? named->id() : function->calleeIdOf(ref);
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
            if (node->kind == rt::GCNodeKind::Call) {
                // A call through a **value** -- the rule's closure a forward transform applied
                // (`vmap_mul(dx, w)` under `vmap`) -- is recomputed forward as the same call: the
                // callee value and the arguments computed forward, the callee still the value the
                // old graph held. A call a law needs the value of (the transposed EACH's closure
                // reads the batch it captured) is a number, not a region: reading it off the
                // forward copy is the same step the FUNC branch below takes for a call by name.
                std::vector<gc_node_ref_t> with;
                for (gc_node_ref_t input : function->withInputsOf(ref)) {
                    const gc_node_ref_t copied = forward(input);
                    if (copied == rt::kInvalidNodeRef) {
                        return rt::kInvalidNodeRef;
                    }
                    with.push_back(copied);
                }
                if (with.empty()) {
                    complete = false;
                    return rt::kInvalidNodeRef;
                }
                std::vector<gc_node_ref_t> arguments;
                for (gc_node_ref_t input : function->normInputsOf(ref)) {
                    const gc_node_ref_t copied = forward(input);
                    if (copied == rt::kInvalidNodeRef) {
                        return rt::kInvalidNodeRef;
                    }
                    arguments.push_back(copied);
                }
                const gc_node_ref_t made = draft.addCallNode(node->dataType(), rt::GCCallBody{});
                if (!arguments.empty()) {
                    draft.setNormInputs(made, std::span<const gc_node_ref_t>(arguments));
                }
                draft.setWithInputs(made, std::span<const gc_node_ref_t>(with));
                forwardOf[ref] = made;
                return made;
            }
            if (node->kind == rt::GCNodeKind::Func) {
                // A call the cotangent path also needs as a *value* -- a tangent feeds the next
                // tangent, so the second rule needs the first rule's number -- is computed forward
                // as it stands: the same callee graph, its arguments computed forward. It is
                // transposed as well, where its own cotangent arrives; this is only the number.
                const rt::GCGraph *named = state.program != nullptr
                                               ? state.program->calleeOf(
                                                     state.program->enclosingTable(*function),
                                                     *function,
                                                     ref)
                                               : nullptr;
                const GraphId calleeId = named != nullptr ? named->id() : function->calleeIdOf(ref);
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
        // The values an arm takes: a parameter (a stop), a residual projection, a constant, or a
        // value the arm computes from those -- the shapes a cut half's arm has. A call's arguments
        // ask this forward, and so does the oper branch's read of one element
        // (`transposeLengthlessElementRead`); a shape none of them covers still stops the arm
        // by name. `std::function` rather than `auto`: a value the arm computes is forwarded by
        // rebuilding the operation from what its own inputs forward to, so the lambda answers
        // itself -- the same shape `forward` has, and for the same reason. It is assigned before
        // the arm walk runs, so a read that comes before any call reads it as well.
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
                    if (const gc_node_ref_t port =
                            i < portOfParam.size() ? portOfParam[i] : rt::kInvalidNodeRef;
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
                        const gc_node_ref_t rebuilt =
                            draft.addOperNode(sourced->dataType(), nullptr, oper->uri());
                        if (!operands.empty()) {
                            draft.setNormInputs(rebuilt, std::span<const gc_node_ref_t>(operands));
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
        // A branch is transposed the same way in a region as at the top of the graph, so the arm
        // that meets one calls the one place that reverses it. `std::function` and not `auto`
        // because the writer of that place is defined after this arm.
        std::function<gc_node_ref_t(gc_node_ref_t, gc_node_ref_t, const ArmLevel &)>
            transposeBranchInRegion;
        const std::function<
            std::vector<gc_node_ref_t>(uint32_t, const std::vector<ArmSeed> &, const ArmLevel &)>
            runSeeded = [&](uint32_t oldRegion,
                            const std::vector<ArmSeed> &seeds,
                            const ArmLevel &level) -> std::vector<gc_node_ref_t> {
            const std::vector<gc_node_ref_t> &stops = level.stops;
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
            arm.stops           = &level.stops;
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
                        } else {
                            // A port of the round's own body -- the LoopBody or EachBody this arm
                            // walks, or, for a branch arm, the body of the round the branch stands
                            // in -- is a value of the round: the iterated element, its index, a
                            // residual's carrier. A port of a region *above* that body is a value
                            // the round read from outside the round: it is reached, and its
                            // cotangent escapes to the member that answers it over its rounds (an
                            // inner `each` reading the element of the outer one, a loop reading a
                            // state of the loop it stands in). Looking past the round's own body is
                            // what made a nested `each` drop the outer element's cotangent.
                            bool roundPort = false;
                            for (uint32_t at = oldRegion; at != 0;
                                 at          = function->region(at)->parent) {
                                const rt::GCRegion *const region = function->region(at);
                                if (region == nullptr) {
                                    break;
                                }
                                const auto ownPorts = function->regionPorts(at);
                                if (std::find(ownPorts.begin(), ownPorts.end(), target) !=
                                    ownPorts.end()) {
                                    roundPort = true;
                                    break;
                                }
                                if (region->kind == rt::GCRegionKind::LoopBody ||
                                    region->kind == rt::GCRegionKind::EachBody) {
                                    break;
                                }
                            }
                            reach = roundPort ? false : wantsCotangent(target);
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
                    // A construction's whole cotangent is its components' cotangents: the
                    // projection is `projectFillCotangent`, the same rule the main walk applies
                    // at `NodeCase::Fill`.
                    const gc_node_ref_t whole       = local[ref];
                    const FillProjection projection = projectFillCotangent(
                        walkCtx,
                        ref,
                        whole,
                        [&](gc_node_ref_t target, gc_node_ref_t member) {
                            deliver(target, member, ref);
                        });
                    if (projection.failure != FillProjectionFailure::None) {
                        os << "TRANSPOSE function=" << function->name()
                           << " arm-stop region=" << oldRegion << " node=" << ref
                           << " kind=fill why=a-member-could-not-be-read\n";
                        armsOk = false;
                        return {};
                    }
                    continue;
                }
                if (node->kind == rt::GCNodeKind::Port) {
                    // A stop's cotangent arrives by two channels: a delivery inside this region
                    // files the law's answer on the port itself (`local`), and a branch this
                    // region holds answers its stops directly (`transposeBranchInRegion` sums the
                    // arms into `portCotangents`). The port stands after every node that reads it
                    // (`cotangentWalkOrder`), so storing `local` here in place of the slot threw
                    // away what the branch had already answered: a loop state's cotangent kept
                    // the step's product alone and lost the branch's `0.5 * ds`. The two are one
                    // cotangent and add, whichever arrived first.
                    for (size_t i = 0; i < stops.size(); ++i) {
                        if (stops[i] != ref) {
                            continue;
                        }
                        if (!hasLocal[ref]) {
                            break;
                        }
                        Type *const space = cotangentTypeOf(ref);
                        portCotangents[i] =
                            space != nullptr
                                ? sumOfCotangents(walkCtx, space, portCotangents[i], local[ref])
                                : local[ref];
                        break;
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
                    auto *callee = state.program != nullptr
                                       ? state.program->calleeOf(
                                             state.program->enclosingTable(*function),
                                             *function,
                                             ref)
                                       : nullptr;
                    const GraphId calleeId =
                        callee != nullptr ? callee->id() : function->calleeIdOf(ref);
                    if (callee == nullptr && node->kind != rt::GCNodeKind::Call) {
                        os << "TRANSPOSE function=" << function->name()
                           << " arm-stop region=" << oldRegion << " node=" << ref
                           << " kind=call callee=none\n";
                        armsOk = false;
                        return {};
                    }
                    // A **lifted call** -- a JVP-lifted function or a rule helper variant
                    // -- is flat: the value projection's parameters first, the tangent arguments
                    // after them. Which arguments are tangents follows from the callee's type
                    // application (`Jvp<F>` or `JvpTangent<F, T>`), not from a record on this
                    // node: `F`'s ordinary count says the values and `T`'s tuple (or the rest of
                    // a `Jvp` call's arguments) says the tangents. The rule is the one source;
                    // nothing here re-derives the split, and there is no second table to keep in
                    // step when a rule is added.
                    const auto callInputs     = function->normInputsOf(ref);
                    const size_t calleeParams = callee != nullptr && callee->funcType() != nullptr
                                                    ? callee->funcType()->normTypesCount()
                                                    : callInputs.size();
                    const FunctionType *const calleeType =
                        callee != nullptr ? callee->funcType() : nullptr;
                    const bool liftedCallee = isLiftedCalleeType(calleeType);
                    const std::optional<LiftedCallLayout> callLayout =
                        liftedCallee ? liftedCallLayoutOf(calleeType, callInputs.size())
                                     : std::nullopt;
                    if (liftedCallee && !callLayout.has_value()) {
                        os << "TRANSPOSE function=" << function->name()
                           << " arm-stop region=" << oldRegion << " node=" << ref
                           << " callee=" << callee->name() << " args=" << callInputs.size()
                           << " kind=call-layout\n";
                        armsOk = false;
                        return {};
                    }
                    const bool hasTangents = callLayout.has_value() && callLayout->hasTangents();
                    if (node->kind == rt::GCNodeKind::Call) {
                        // A call inside an arm whose callee is a closure value the body holds: the
                        // `Bind` over a code and the values it captured (skeleton 6.1). The arm's
                        // call is the call of the **expanded** code -- the captures leading -- the
                        // same graph the main walk calls (`nodeClosureCall`), so it is transposed
                        // the same way: the expanded member, called with the captures and the
                        // arguments the arm forwards as values, the cotangent, and the answers back
                        // on the sources the signature is about. A closed arm-call whose callee is
                        // a Bind read as the generic `transpose(v)` operation would hand the code's
                        // arguments a `transpose` of the closure value, which holds no place for a
                        // capture's cotangent: refused by name, never read as one of the others.
                        const auto armCallWiths = function->withInputsOf(ref);
                        const gc_node_ref_t armCarrier =
                            armCallWiths.empty() ? rt::kInvalidNodeRef : armCallWiths.front();
                        const camel::runtime::GCNode *const armCarrierNode =
                            armCarrier < function->nodeCount() ? function->node(armCarrier)
                                                               : nullptr;
                        if (armCarrier != rt::kInvalidNodeRef && armCarrierNode != nullptr &&
                            armCarrierNode->kind == rt::GCNodeKind::Bind) {
                            const auto boundInputs = function->withInputsOf(armCarrier);
                            const std::vector<gc_node_ref_t> bound(
                                boundInputs.begin(),
                                boundInputs.end());
                            const camel::runtime::GCGraph *const code =
                                state.program != nullptr
                                    ? state.program->calleeOf(
                                          state.program->enclosingTable(*function),
                                          *function,
                                          armCarrier)
                                    : nullptr;
                            std::string expansionWhy;
                            const ClosureExpansion *const expansion =
                                code != nullptr
                                    ? expandedClosureCode(state, code, bound.size(), expansionWhy)
                                    : nullptr;
                            const auto stopArmClosure = [&](std::string_view why) {
                                os << "TRANSPOSE function=" << function->name()
                                   << " arm-stop region=" << oldRegion << " node=" << ref
                                   << " callee=" << (code != nullptr ? code->name() : "<closure>")
                                   << " kind=closure " << why << '\n';
                                armsOk = false;
                                return std::vector<gc_node_ref_t>{};
                            };
                            if (expansion == nullptr) {
                                return stopArmClosure(
                                    expansionWhy.empty() ? "why=no-code" : "why=" + expansionWhy);
                            }
                            FunctionType *const codeType = expansion->graph->funcType();
                            const size_t captures        = expansion->captures.size();
                            const size_t codeParams =
                                codeType != nullptr ? codeType->normTypesCount() : 0;
                            const auto armArgs = function->normInputsOf(ref);
                            if (codeType == nullptr || bound.size() != captures ||
                                bound.size() + armArgs.size() != codeParams ||
                                armCallWiths.size() != 1 + codeType->withTypesCount()) {
                                return stopArmClosure("shape");
                            }
                            std::vector<gc_node_ref_t> closureArgs(bound.begin(), bound.end());
                            closureArgs.insert(closureArgs.end(), armArgs.begin(), armArgs.end());
                            const ParticipatingPlaces places = participatingPlacesOf(
                                walkCtx,
                                function,
                                closureArgs,
                                0,
                                codeType,
                                codeParams,
                                portParameter,
                                paramCount);
                            if (places.layoutMissing) {
                                return stopArmClosure("layout");
                            }
                            const std::vector<bool> &closurePlaces = places.places;
                            GraphId transposed                     = rt::kInvalidGraphId;
                            const auto known =
                                state.callees.find({expansion->graph, closurePlaces});
                            if (known == state.callees.end()) {
                                transposed = group.reserve(
                                    "transpose_of_" + std::string(expansion->graph->name()),
                                    "transpose_of_" + std::string(expansion->graph->name()),
                                    expansion->graph->nameComesFromSource());
                                state.callees.emplace(
                                    TransposeState::MemberKey{expansion->graph, closurePlaces},
                                    transposed);
                                const rt::Program *const reading = state.program;
                                state.program                    = expansion->program;
                                const bool built                 = buildTransposeMember(
                                    state,
                                    expansion->graph,
                                    transposed,
                                    os,
                                    closurePlaces,
                                    nullptr,
                                    true);
                                state.program = reading;
                                if (!built) {
                                    const TransposeRefusal nested = state.refusal;
                                    refuse(TransposeRefusalCause::CallNoTranspose);
                                    state.refusal = nested;
                                    return stopArmClosure("member");
                                }
                            } else {
                                transposed = known->second;
                            }
                            std::vector<size_t> answersOf;
                            FunctionType *const transposedType = transposeSignature(
                                codeType,
                                closurePlaces,
                                &answersOf,
                                &needsOf(
                                    state,
                                    expansion->program,
                                    expansion->graph,
                                    closurePlaces),
                                expansion->graph->lineage() != rt::kInvalidGraphId);
                            if (transposedType == nullptr) {
                                return stopArmClosure(
                                    transposeRefusalWord(TransposeRefusalCause::Signature));
                            }
                            const size_t memberValues = transposedType->normTypesCount() - 1;
                            const auto answered       = [&](size_t i) {
                                return std::find(answersOf.begin(), answersOf.end(), i) !=
                                       answersOf.end();
                            };
                            std::vector<gc_node_ref_t> arguments;
                            // The values the member takes are the values the arm hands it; a
                            // parameter's own value the arm cannot forward is asked for like the
                            // straight-line call site asks (`askForParameterValue`): the probe
                            // gives the member of this region of the function a capture port and
                            // the arm is walked again with it in hand. A value that is nobody's
                            // parameter keeps the stop by name.
                            for (size_t i = 0; i < codeParams; ++i) {
                                if (answered(i)) {
                                    continue;
                                }
                                const gc_node_ref_t forwarded = forwardInArm(closureArgs[i]);
                                if (forwarded == rt::kInvalidNodeRef) {
                                    if (askForParameterValue(closureArgs[i])) {
                                        return stopArmClosure("asked");
                                    }
                                    return stopArmClosure("argument");
                                }
                                arguments.push_back(forwarded);
                            }
                            for (const size_t idx : needsOf(
                                     state,
                                     expansion->program,
                                     expansion->graph,
                                     closurePlaces)) {
                                if (idx >= codeParams) {
                                    return stopArmClosure("need");
                                }
                                const gc_node_ref_t forwarded = forwardInArm(closureArgs[idx]);
                                if (forwarded == rt::kInvalidNodeRef) {
                                    if (askForParameterValue(closureArgs[idx])) {
                                        return stopArmClosure("asked");
                                    }
                                    return stopArmClosure("captured");
                                }
                                arguments.push_back(forwarded);
                            }
                            if (arguments.size() != memberValues) {
                                return stopArmClosure("values");
                            }
                            if (armCallWiths.size() - 1 != transposedType->withTypesCount()) {
                                return stopArmClosure("withs");
                            }
                            auto *const closureType =
                                camel::core::type::TupleType::create(std::vector<Type *>{});
                            const gc_node_ref_t calleeValue = group.materializeFunctionValue(
                                walkCtx.member,
                                transposed,
                                transposedType,
                                closureType);
                            if (calleeValue == rt::kInvalidNodeRef) {
                                return stopArmClosure("value");
                            }
                            std::vector<gc_node_ref_t> callWiths;
                            callWiths.push_back(calleeValue);
                            for (size_t i = 1; i < armCallWiths.size(); ++i) {
                                const gc_node_ref_t forwarded = forwardInArm(armCallWiths[i]);
                                if (forwarded == rt::kInvalidNodeRef) {
                                    if (askForParameterValue(armCallWiths[i])) {
                                        return stopArmClosure("asked");
                                    }
                                    return stopArmClosure("with");
                                }
                                callWiths.push_back(forwarded);
                            }
                            Type *const answerType              = transposedType->exitType();
                            std::vector<gc_node_ref_t> callArgs = arguments;
                            callArgs.push_back(local[ref]);
                            const gc_node_ref_t made =
                                draft.addCallNode(answerType, rt::GCCallBody{});
                            draft.setNormInputs(made, std::span<const gc_node_ref_t>(callArgs));
                            draft.setWithInputs(made, std::span<const gc_node_ref_t>(callWiths));
                            const auto *const answerTuple =
                                answerType != nullptr
                                    ? dynamic_cast<const camel::core::type::TupleType *>(answerType)
                                    : nullptr;
                            for (size_t k = 0; k < answersOf.size(); ++k) {
                                if (answersOf[k] >= codeParams) {
                                    continue;
                                }
                                const gc_node_ref_t target = closureArgs[answersOf[k]];
                                if (isConstant(target)) {
                                    continue;
                                }
                                if (answerTuple == nullptr) {
                                    deliver(target, made, ref);
                                    continue;
                                }
                                const gc_node_ref_t part = draft.addMemberReadNode(
                                    answerTuple->typeAt(k),
                                    static_cast<uint32_t>(k));
                                draft.setNormInputs(part, std::span<const gc_node_ref_t>(&made, 1));
                                deliver(target, part, ref);
                            }
                            continue;
                        }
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
                    // The graph whose transposition this call calls. A kernel and a plain call are
                    // transposed as themselves; a callee that answers the pair is transposed
                    // through its second half, and that branch answers and moves on before this is
                    // read.
                    auto *calleeToTranspose = callee;
                    // The parameters the transposition answers for. Empty = every parameter, which
                    // is what a plain call needs; a lifted call answers for its tangents.
                    std::vector<bool> participates;
                    size_t valueCount  = calleeParams;
                    size_t answerCount = calleeParams;
                    // Which argument each member of the callee's answer is the cotangent of, as a
                    // position among the call's normal inputs; and which arguments are values the
                    // member reads. Both follow from the same reading the member's signature was
                    // built from: the value segment comes from the lifted application's own
                    // expansion, and the tangent positions are the rest.
                    std::vector<size_t> answerAt;
                    std::vector<size_t> valueAt;
                    if (hasTangents && callLayout.has_value()) {
                        os << "TRANSPOSE function=" << function->name()
                           << " arm-call region=" << oldRegion << " node=" << ref
                           << " callee=" << callee->name() << " args=" << callInputs.size()
                           << " tangent-args=" << callLayout->tangentCount << '\n';
                        participates.assign(calleeParams, false);
                        for (size_t i = 0; i < calleeParams; ++i) {
                            if (i >= callLayout->valueCount && i < callInputs.size()) {
                                participates[i] = true;
                                answerAt.push_back(i);
                            } else {
                                valueAt.push_back(i);
                            }
                        }
                        valueCount  = callLayout->valueCount;
                        answerCount = callLayout->tangentCount;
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
                        // callee's lifted label (`JvpTangent<F, T>`): the two answer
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
                            "transpose_of_" + std::string(calleeToTranspose->name()),
                            calleeToTranspose->nameComesFromSource());
                        state.callees.emplace(
                            TransposeState::MemberKey{calleeToTranspose, participates},
                            transposed);
                        if (!buildTransposeMember(
                                state,
                                calleeToTranspose,
                                transposed,
                                os,
                                participates,
                                nullptr,
                                true)) {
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
                    for (const size_t idx :
                         needsOf(state, state.program, calleeToTranspose, participates)) {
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
                        &needsOf(state, state.program, calleeToTranspose, participates),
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
                    // The source call's `with` arguments travel with the transposed call exactly as
                    // they travel from the main walk: the transposed member declares the same
                    // `with` parameters (`transposeSignature`), so a call inside an arm that
                    // dropped them would hand the member a shorter list than its signature states
                    // (`each for x in xs do mulk<3.0>(x)`). Their values are the forward values the
                    // arm reads, through the same `forwardInArm` every other value of the arm goes
                    // through; one that cannot be forwarded stops the arm by name.
                    std::vector<gc_node_ref_t> armWiths;
                    for (const gc_node_ref_t with : function->withInputsOf(ref)) {
                        const gc_node_ref_t copied = forwardInArm(with);
                        if (copied == rt::kInvalidNodeRef) {
                            os << "TRANSPOSE function=" << function->name()
                               << " arm-stop region=" << oldRegion << " node=" << ref
                               << " callee=" << calleeToTranspose->name() << " with-value\n";
                            armsOk = false;
                            return {};
                        }
                        armWiths.push_back(copied);
                    }
                    if (!armWiths.empty()) {
                        draft.setWithInputs(made, std::span<const gc_node_ref_t>(armWiths));
                    }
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
                    // A value the graph only reads -- a closure member the cut carried -- holds no
                    // cotangent of this transposition, so the member cotangent is dropped here. The
                    // aggregate may hold a function member and then has no cotangent space to join
                    // its members in, which is not a refusal: nothing is answered for it.
                    if (!wantsCotangent(read->value)) {
                        continue;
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
                    // float)`, and the `float` is the state's own cotangent. Design principles 12.1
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
                                transposeBranchInRegion(ref, part, level);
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
                        transposeBranchInRegion(ref, local[ref], level);
                    for (const auto &landed : pendingHome) {
                        deliver(landed.first, landed.second, ref);
                    }
                    pendingHome.clear();
                    if (!armsOk || branchCotangent == rt::kInvalidNodeRef) {
                        return {};
                    }
                    // The stops the branch answers: the tuple the enclosing branch answers
                    // (`ArmLevel::answered`), or -- when the enclosing arm answers one value -- the
                    // first stop of that arm. A nested branch whose answer is one value therefore
                    // answers the first stop, the stop `armCotangentOf` reads an arm's answer from,
                    // and not every stop the region has: the region's other stops can be closure
                    // captures the answer never reaches.
                    std::vector<size_t> answered;
                    if (level.answered.empty()) {
                        const std::optional<size_t> answerParts =
                            camel::core::type::tree::arity(draft.header(branchCotangent)->dataType);
                        // A scalar names no parts (`arity` answers nothing for it), and a tuple of
                        // one names one: both are one answer.
                        const bool oneAnswer = !answerParts.has_value() || *answerParts <= 1;
                        if (oneAnswer && stops.size() > 1) {
                            answered.push_back(0);
                        } else {
                            for (size_t i = 0; i < stops.size(); ++i) {
                                answered.push_back(i);
                            }
                        }
                    } else {
                        for (const size_t at : level.answered) {
                            if (at >= stops.size()) {
                                // An answer table indexes the stops of the level that recorded it
                                // (`ArmLevel`); a region walk takes a level of its own, so reading
                                // past these stops is the walk's own defect, raised as such and
                                // not answered as a refusal to differentiate.
                                throw std::logic_error(
                                    "transpose: answered stop " + std::to_string(at) +
                                    " is not one of the " + std::to_string(stops.size()) +
                                    " stops of region " + std::to_string(oldRegion) + " (join " +
                                    std::to_string(ref) + ")");
                            }
                        }
                        answered = level.answered;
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
                               << " kind=join parts="
                               << (producedArity.has_value() ? std::to_string(*producedArity)
                                                             : std::string("?"))
                               << " places=" << answered.size()
                               << " why=a-branch-answers-a-different-number-of-parts-"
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
                if (node->kind == rt::GCNodeKind::Loop) {
                    // A loop inside an arm is transposed by the loop member, one layer at a time:
                    // the member builds the reverse loop in this arm and hands the values it
                    // answers for back through this arm's delivery, so they take the stops and the
                    // escape channel of the arm. Its body runs the seeded walk again, so an inner
                    // loop in that body reaches this case for the next layer. The loop member's own
                    // escapes are its body's; what it hands the enclosing arm leaves through the
                    // enclosing arm's channel, which is why the arm's escape pointer is moved aside
                    // for it.
                    const bool savedAllowEscapes                           = allowEscapes;
                    std::unordered_map<gc_node_ref_t, Escape> savedEscapes = std::move(escapes);
                    escapes.clear();
                    auto *const savedArmEscapes = arm.escapes;
                    arm.escapes                 = &savedEscapes;
                    allowEscapes                = true;
                    gc_node_ref_t loopResult    = rt::kInvalidNodeRef;
                    MemberWalk loopMembers{
                        .walkCtx                 = walkCtx,
                        .state                   = state,
                        .group                   = group,
                        .function                = function,
                        .os                      = os,
                        .participates            = participates,
                        .reachesAParticipant     = reachesAParticipant,
                        .draft                   = draft,
                        .cotangent               = local,
                        .hasCotangent            = hasLocal,
                        .constantOf              = constantOf,
                        .forwardOf               = forwardOf,
                        .memberCotangents        = memberCotangents,
                        .extentsValue            = extentsValue,
                        .portParameter           = portParameter,
                        .walkOrder               = walkOrder,
                        .closurePorts            = closurePorts,
                        .level                   = level,
                        .pendingHome             = pendingHome,
                        .escapes                 = escapes,
                        .carriesClosure          = carriesClosure,
                        .bundlesResiduals        = bundlesResiduals,
                        .nodeCount               = nodeCount,
                        .paramCount              = paramCount,
                        .result                  = loopResult,
                        .complete                = complete,
                        .allowEscapes            = allowEscapes,
                        .armsOk                  = armsOk,
                        .stoppedAtARegion        = stoppedAtARegion,
                        .lastValueCall           = lastValueCall,
                        .forward                 = forward,
                        .runSeeded               = runSeeded,
                        .parameterOwnValue       = parameterOwnValue,
                        .askForParameterValue    = askForParameterValue,
                        .shapeWitnessOfParameter = shapeWitnessOfParameter,
                        .knownValue              = knownValue,
                        .transposeBranchInRegion = transposeBranchInRegion,
                        .answerCotangent =
                            [&](gc_node_ref_t target, gc_node_ref_t cotangent) {
                                deliver(target, cotangent, ref);
                            },
                    };
                    const bool loopOk = loopMembers.nodeLoop(ref, node);
                    arm.escapes       = savedArmEscapes;
                    allowEscapes      = savedAllowEscapes;
                    escapes           = std::move(savedEscapes);
                    if (!loopOk || !armsOk) {
                        return {};
                    }
                    continue;
                }
                if (node->kind == rt::GCNodeKind::Each) {
                    // An each inside an arm is transposed by the each member, one layer at a time:
                    // the member builds the reverse each in this arm and hands what it answers back
                    // through this arm's delivery, so it takes the stops and the escape channel of
                    // the arm. Its body runs the seeded walk again, so an inner each in that body
                    // reaches this case for the next layer. The member's own escapes are its
                    // body's; what it hands the enclosing arm leaves through the enclosing arm's
                    // channel, which is why the arm's escape pointer is moved aside for it.
                    const bool savedAllowEscapes                           = allowEscapes;
                    std::unordered_map<gc_node_ref_t, Escape> savedEscapes = std::move(escapes);
                    escapes.clear();
                    auto *const savedArmEscapes = arm.escapes;
                    arm.escapes                 = &savedEscapes;
                    allowEscapes                = true;
                    gc_node_ref_t eachResult    = rt::kInvalidNodeRef;
                    MemberWalk eachMembers{
                        .walkCtx                 = walkCtx,
                        .state                   = state,
                        .group                   = group,
                        .function                = function,
                        .os                      = os,
                        .participates            = participates,
                        .reachesAParticipant     = reachesAParticipant,
                        .draft                   = draft,
                        .cotangent               = local,
                        .hasCotangent            = hasLocal,
                        .constantOf              = constantOf,
                        .forwardOf               = forwardOf,
                        .memberCotangents        = memberCotangents,
                        .extentsValue            = extentsValue,
                        .portParameter           = portParameter,
                        .walkOrder               = walkOrder,
                        .closurePorts            = closurePorts,
                        .level                   = level,
                        .pendingHome             = pendingHome,
                        .escapes                 = escapes,
                        .carriesClosure          = carriesClosure,
                        .bundlesResiduals        = bundlesResiduals,
                        .nodeCount               = nodeCount,
                        .paramCount              = paramCount,
                        .result                  = eachResult,
                        .complete                = complete,
                        .allowEscapes            = allowEscapes,
                        .armsOk                  = armsOk,
                        .stoppedAtARegion        = stoppedAtARegion,
                        .lastValueCall           = lastValueCall,
                        .forward                 = forward,
                        .runSeeded               = runSeeded,
                        .parameterOwnValue       = parameterOwnValue,
                        .askForParameterValue    = askForParameterValue,
                        .shapeWitnessOfParameter = shapeWitnessOfParameter,
                        .knownValue              = knownValue,
                        .transposeBranchInRegion = transposeBranchInRegion,
                        .answerCotangent =
                            [&](gc_node_ref_t target, gc_node_ref_t cotangent) {
                                deliver(target, cotangent, ref);
                            },
                    };
                    const bool eachOk = eachMembers.nodeEach(ref, node);
                    arm.escapes       = savedArmEscapes;
                    allowEscapes      = savedAllowEscapes;
                    escapes           = std::move(savedEscapes);
                    if (!eachOk || !armsOk) {
                        return {};
                    }
                    continue;
                }
                if (node->kind == rt::GCNodeKind::Gate) {
                    // A gate hands its first input on and waits on the rest: the cotangent goes to
                    // the value behind it and never to a statement it waits on, the same reading
                    // `nodeGate` makes in the main walk. An `each` body's result stands behind a
                    // gate the builder closed the region with, so the round's seed reaches the
                    // round's result through this node.
                    const gc_node_ref_t behind = valueBehindGates(*function, ref);
                    if (behind != rt::kInvalidNodeRef) {
                        deliver(behind, local[ref], ref);
                    }
                    continue;
                }
                if (isConstantNode(walkCtx, ref)) {
                    // A constant takes no cotangent: `isConstantNode` is the one statement of that
                    // kind, and the main walk's `Data` case asks it through `MemberWalk::nodeData`.
                    // A branch's normal arm may answer a value outside its own region -- a
                    // terminal reader's arm hands out the loop's state answer -- so this seeded
                    // walk follows that answer into the outer loop, where the loop delivers a
                    // cotangent to its constant state initial. What the round read from outside
                    // leaves through the loop's escape channel; the constant contributes nothing.
                    // Passing over it is not a refusal of the arm's region.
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
                    // The answer's own space is a question about this node, not about its operands:
                    // a step whose value holds no cotangent stops here, before any law is asked.
                    if (!hasTangentSpace(ref)) {
                        noteZero(ref, ref);
                        continue;
                    }
                    // The shared shape asks whether any operand carries a direction; what a
                    // direction is here is a value with a cotangent space that is not a constant
                    // whose cotangent lands in this arm -- the reachability question belongs to the
                    // arm, not to the shape, because the receivers are the arm's stops.
                    const bool anyReceiver = anyOperandWithADirection(
                        function->normInputsOf(ref),
                        [&](gc_node_ref_t operand) {
                            return !isConstant(operand) && hasTangentSpace(operand) &&
                                   reachesAReceiver(operand);
                        });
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
                // A read of one element out of a rank-one array whose type states no length: the
                // same reading the member walk calls (`transposeLengthlessElementRead`), with this
                // arm's own forward, delivery and ask. An arm that has to ask for the array's value
                // stops the way a call's ask does, so the probe retries with the port and this walk
                // is handed it.
                {
                    const LengthlessReadAnswer reading = transposeLengthlessElementRead(
                        walkCtx,
                        ref,
                        local[ref],
                        forwardInArm,
                        [&](gc_node_ref_t target, gc_node_ref_t node) {
                            deliver(target, node, ref);
                        },
                        askForParameterValue,
                        portParameter,
                        false);
                    if (reading == LengthlessReadAnswer::Answered) {
                        continue;
                    }
                    if (reading == LengthlessReadAnswer::Asked ||
                        reading == LengthlessReadAnswer::Refused) {
                        armsOk = false;
                        return {};
                    }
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
                    state.program,
                    state.family,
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
                        refuseOperandCotangent(
                            walkCtx,
                            ref,
                            body->uri(),
                            inputs,
                            i,
                            chosenRule,
                            why,
                            noInstance,
                            unboundSlot,
                            refusedAtTheLaw,
                            true,
                            false,
                            askForParameterValue,
                            portParameter);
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
                                const ArmLevel &level) -> gc_node_ref_t {
            return armCotangentOf(walkCtx, runSeeded, oldRegion, armResult, armCotangent, level);
        };

        // The adjoint of reading a value **member by member** (`q.0` by place, `qq.a` by name) is
        // that value's own cotangent, assembled member by member -- `Tangent<(float, float)>` is
        // the tuple of the members' tangents and `Tangent<Point>` the struct of them, in the
        // declaration's order (design principles 12.1). Such a value never receives a whole
        // cotangent from anywhere else: the `Accs` case below files each member's cotangent in
        // `book.memberCotangents` and marks the value answered, and this is the join that turns
        // those places back into the value the answer, or a call's cotangent port, needs.
        //
        // Two readers ask it, so it is written once: a **parameter** the body read that way
        // (`Port`'s case), and a **call's answer** the body read that way -- the member of that
        // call is handed the whole cotangent of what the call answered, and a component's cotangent
        // is not that whole. The join and the refusals it makes are on `joinMemberReadOf` in
        // `transpose/walk.h` and applied in `transpose/walkmachinery.cpp`.
        [[maybe_unused]] const auto joinMemberRead =
            [&](gc_node_ref_t ref, const std::vector<gc_node_ref_t> &slots) -> bool {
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
        transposeBranchInRegion =
            [&](gc_node_ref_t joinRef, gc_node_ref_t ctIn, const ArmLevel &level) -> gc_node_ref_t {
            const std::vector<gc_node_ref_t> &stops = level.stops;
            Type *joinType = level.joinType != nullptr ? level.joinType : cotangentTypeOf(joinRef);
            if (joinType == nullptr) {
                Type *const arrived = cotangentTypeOf(ctIn);
                if (arrived != nullptr) {
                    joinType = arrived;
                }
            }
            if (joinType == nullptr) {
                // A join of a tuple that mixes moving and discrete members has no cotangent
                // space as a whole, but a gradient type of its own: the arms carry the
                // memberwise tuple and answer at that aggregate's places.
                const rt::GCNode *const joinNode = function->node(joinRef);
                if (joinNode != nullptr && joinNode->dataType() != nullptr &&
                    camel::core::hasPartialTangent(joinNode->dataType())) {
                    joinType =
                        camel::core::gradientTypeOf(const_cast<Type *>(joinNode->dataType()));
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
            if (condition == rt::kInvalidNodeRef) {
                // A condition the walk cannot forward is a value the member reads. A parameter
                // behind it takes a port (`askForParametersBehind`) and the probe asks for it;
                // a condition that reads a value no parameter hands keeps its refusal.
                if (!askForParametersBehind(conditionInputs.front())) {
                    refuse(TransposeRefusalCause::Condition);
                }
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
            std::vector<bool> faultArms(arms.size(), false);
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
                const rt::GCNode *armNode  = function->node(arms[k]);
                const bool armFaults =
                    armNode != nullptr && armNode->dataType() != nullptr &&
                    armNode->dataType()->code() == camel::core::type::TypeCode::Never;
                if (armFaults) {
                    // An arm that faults answers no value, so there is no cotangent this arm
                    // could answer. Its reverse is the same fault: the branch's condition is
                    // the one the forward run chose by, and when it chose this arm the reverse
                    // run faults too rather than answering a zero the forward run never gave.
                    faultArms[k] = true;
                    armCotangent = forward(arms[k]);
                } else if (level.answered.empty()) {
                    armCotangent = runArm(oldRegion, arms[k], ctIn, level);
                } else {
                    // The arm answers a tuple: the cotangent of each tangent port that has a space,
                    // the zero of its own space for a port the arm did not reach.
                    const std::vector<gc_node_ref_t> back =
                        runSeeded(oldRegion, {ArmSeed{arms[k], ctIn}}, level);
                    std::vector<gc_node_ref_t> parts;
                    std::vector<Type *> partTypes;
                    bool complete = !back.empty();
                    for (const size_t at : level.answered) {
                        if (at >= stops.size()) {
                            // An answer table indexes the stops of the level that recorded it
                            // (`ArmLevel`); reading past them is the walk's own defect, raised as
                            // such and not answered as a refusal to differentiate.
                            throw std::logic_error(
                                "transpose: answered stop " + std::to_string(at) +
                                " is not one of the " + std::to_string(stops.size()) +
                                " stops of the branch join " + std::to_string(joinRef) + " (arm " +
                                std::to_string(k) + ")");
                        }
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
                if (!escaped.empty() && !faultArms[k]) {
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
        // The top of the graph is a level of its own: the stops `Pick` builds for a branch there,
        // with no answer table until `Pick` makes one for the branch it is reversing.
        const ArmLevel topLevel;
        // One file per node family, and the names they answer with: this struct owns nothing --
        // each field is a local of this walk, bound by reference -- and the entry each arm calls
        // answers `false` exactly where the arm answered `false`.
        MemberWalk members{
            .walkCtx                 = walkCtx,
            .state                   = state,
            .group                   = group,
            .function                = function,
            .os                      = os,
            .participates            = participates,
            .reachesAParticipant     = reachesAParticipant,
            .draft                   = draft,
            .cotangent               = cotangent,
            .hasCotangent            = hasCotangent,
            .constantOf              = constantOf,
            .forwardOf               = forwardOf,
            .memberCotangents        = memberCotangents,
            .extentsValue            = extentsValue,
            .portParameter           = portParameter,
            .walkOrder               = walkOrder,
            .closurePorts            = closurePorts,
            .level                   = topLevel,
            .pendingHome             = pendingHome,
            .escapes                 = escapes,
            .carriesClosure          = carriesClosure,
            .bundlesResiduals        = bundlesResiduals,
            .nodeCount               = nodeCount,
            .paramCount              = paramCount,
            .result                  = result,
            .complete                = complete,
            .allowEscapes            = allowEscapes,
            .armsOk                  = armsOk,
            .stoppedAtARegion        = stoppedAtARegion,
            .lastValueCall           = lastValueCall,
            .forward                 = forward,
            .runSeeded               = runSeeded,
            .parameterOwnValue       = parameterOwnValue,
            .askForParameterValue    = askForParameterValue,
            .shapeWitnessOfParameter = shapeWitnessOfParameter,
            .knownValue              = knownValue,
            .transposeBranchInRegion = transposeBranchInRegion,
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
            // One entry per node family, one file per entry (`transpose/members/`). An entry
            // answers `false` exactly where the arm answered `false` -- the walk failed -- and
            // `true` where the arm fell out of its `break`.
            case NodeCase::Port:
                if (!members.nodePort(ref, node)) {
                    return false;
                }
                break;
            case NodeCase::Data:
                if (!members.nodeData(ref, node)) {
                    return false;
                }
                break;
            case NodeCase::Access:
                if (!members.nodeAccess(ref, node)) {
                    return false;
                }
                break;
            case NodeCase::Fill:
                if (!members.nodeFill(ref, node)) {
                    return false;
                }
                break;
            case NodeCase::Cast:
            case NodeCase::Copy:
                if (!members.nodeCastCopy(ref, node)) {
                    return false;
                }
                break;
            case NodeCase::Gate:
                if (!members.nodeGate(ref, node)) {
                    return false;
                }
                break;
            case NodeCase::Pick:
                if (!members.nodePick(ref, node)) {
                    return false;
                }
                break;
            case NodeCase::Oper:
                if (!members.nodeOper(ref, node)) {
                    return false;
                }
                break;
            case NodeCase::Loop:
                if (!members.nodeLoop(ref, node)) {
                    return false;
                }
                break;
            case NodeCase::Each:
                if (!members.nodeEach(ref, node)) {
                    return false;
                }
                break;
            case NodeCase::Call:
            case NodeCase::Func:
                if (!members.nodeCallFunc(ref, nodeCase, node)) {
                    return false;
                }
                break;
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
            // (`gradientTypeOf`, principle 12.1) where it exists, and the machinery's space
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
                                    members.push_back(
                                        draft.materializeStaticValue(*zero, member, 0));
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
                        parts.push_back(draft.materializeStaticValue(*discrete, answerType, 0));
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
                    // is the build that runs it; the abort cases of `feat/mm/blocks.plan.toml` are
                    // how the tree proves that build reaches its assertions at all.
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
                        parts.push_back(draft.materializeStaticValue(*discrete, answerType, 0));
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
        // refuses by name rather than fills in. A module-value step is one such case: a cotangent
        // landed on a value a module defines, which holds the numbers a derivative was asked for
        // under a meaning the language does not number, and `noteZeroContribution`
        // records that step as the refusal it is (`lookup="no-tangent-space"`). The entry point
        // already turns a failed member into that sentence
        // (`transpose/entry.cpp#buildTransposeGraph`), so the member stops here instead of building
        // zeros around the value (design principles 12.1).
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
    SplitGraph &cut = cutOf(state, call.callee, os);
    if (cut.forward == nullptr || cut.backward == nullptr) {
        return fail(
            cut.stop.why.empty()
                ? "the callee answers the pair (value, tangent) and the cut does not build it"
                : "the callee answers the pair (value, tangent) and the cut does not build it: " +
                      cut.stop.why);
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
    rt::GCGraph *const callee = call.callee;
    GraphId member            = rt::kInvalidGraphId;
    if (const auto known = state.callees.find({cut.backward, {}}); known != state.callees.end()) {
        member = known->second;
    } else {
        member = state.group.reserve(
            "transpose_of_" + std::string(cut.backward->name()),
            "transpose_of_" + std::string(cut.backward->name()),
            cut.backward->nameComesFromSource());
        state.callees.emplace(TransposeState::MemberKey{cut.backward, {}}, member);
        if (!buildTransposeMember(state, cut.backward, member, os, {}, nullptr, true, callee)) {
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
        &needsOf(state, state.program, call.callee, {}, 2),
        memberLifted);
    if (memberType == nullptr || memberType->exitType() == nullptr) {
        return fail("the second half of the callee has no transposition signature");
    }
    // The values the member takes for the parameters it answers nothing for, and then the values
    // the member asked for (the table), in that order: the order the signature wrote them in.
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
    for (const size_t at : needsOf(state, state.program, call.callee, {}, 2)) {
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
