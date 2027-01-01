// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * What `split.cpp` and `split_loop_cut.cpp` share: the reading helpers both ask (what a node takes,
 * which port is a value, whether a callee answers a pair, what a tuple fill is), the two structs
 * the build passes around (`Half`, the member being written, and `CutMember`, a cut already made),
 * and the loop cut -- the node and the regions it is read as, and the two functions that read and
 * build it. A helper is declared here when the other file calls it; the ones only `split.cpp` uses
 * stay there.
 */

#pragma once

#include "camel/graph/graph_view.h"
#include "camel/runtime/graph.h"
#include "split.h"
#include <functional>

#include "camel/runtime/node_operator_view.h"
#include "jvp.h"
#include "lift.h"
#include "lifted_operator.h"
#include "refusal_readings.h"
#include "walk_stop.h"

#include "camel/core/mm.h"
#include "camel/core/rtdata/base.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/tangent_space.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/resolver.h"
#include "camel/facts/arrangeable.h"
#include "camel/runtime/draft.h"
#include "camel/runtime/draft_clone.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/graph_txn.h"
#include "camel/runtime/program.h"
#include "camel/utils/type.h"

#include "camel/core/operator_names.h"
#include "camel/core/operator_table.h"
#include <algorithm>
#include <array>
#include <memory>
#include <numeric>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace camel::transforms {

using camel::runtime::gateWaitsOf;
using camel::runtime::valueBehindGates;

namespace mm = camel::core::mm;
namespace rt = camel::runtime;
using camel::core::rtdata::toSlot;
using camel::core::type::ArrayType;
using camel::core::type::FunctionType;
using camel::core::type::param_vec_t;
using camel::core::type::TupleType;
using camel::core::type::Type;
using camel::core::type::TypeCode;
using camel::runtime::gc_node_ref_t;
using camel::runtime::GraphId;

// ---------------------------------------------------------------------------------------------
// The readings both translation units ask of a graph. A declaration here is a call across the two
// files; the definition is the one `split.cpp` already had, and `split.cpp` keeps it.
// ---------------------------------------------------------------------------------------------

/// A refusal, said at the node of the source graph that caused it: the construct the plumbing does
/// not copy, and why. A build that answered with a graph anyway would be a graph that computes
/// something else (design principles 12.1).
///
/// The source is read through its view: all a refusal needs of it is the node's **origin** -- where
/// the construct was written -- and that is `originOf`, the reading the graph already stores.
bool refuseAt(
    SplitGraph &refusal, const camel::graph::GraphView &source, gc_node_ref_t ref,
    std::string construct, std::string why);

/// The `Pick` node whose Join is `join` (or `kInvalidNodeRef`), and the condition that node reads.
gc_node_ref_t branchNodeOf(const rt::GCGraph *graph, gc_node_ref_t join);
gc_node_ref_t branchConditionOf(const rt::GCGraph *graph, gc_node_ref_t join);

/// Whether `function` is recursive in a shape the cut does not enter -- it calls itself in a place
/// that is not the last thing its arm does, calls itself twice on one path, or calls a function
/// that calls it back -- and if so, fills `refusal` with the sentence and the call it stands at and
/// prints the reading. False when `function` is not recursive. Names are resolved through the
/// function value `origin`, whose closure holds `function`: the graph a call names is the graph
/// the value's tables answer for it, and the graph a lift was made from is the one its closure
/// reaches.
bool refuseRecursion(
    const rt::GCGraph &function, const ::Function &origin, std::ostream &os, SplitGraph &refusal,
    camel::core::context::Context &ctx);

/// The node's data inputs: its norm inputs followed by its with inputs, in order.
std::vector<gc_node_ref_t> dataInputsOf(const camel::graph::GraphView &view, gc_node_ref_t ref);

/// A call through a closure this lift made over values that move (nested-transforms 2.5): a CALL
/// whose one `with` input is a BIND of the lifted code over the captures followed by their
/// directions. `values` is the number of ordinary parameters the code has, and `captures` the
/// number of captured values (the directions are as many again). The cut reads such a call as a
/// call of the code with the captures as extra parameters -- see `closureCallInputsOf`.
struct ClosureCallShape {
    gc_node_ref_t bind = rt::kInvalidNodeRef;
    size_t values      = 0;
    size_t captures    = 0;
};
std::optional<ClosureCallShape>
closureCallShapeOf(const camel::graph::GraphView &view, gc_node_ref_t ref);

/// The code of a closure with its captured values and their directions as parameters after the
/// declared ones, in the order of a lifted signature (argument values, captured values, argument
/// tangents, directions): the graph a call through the closure is cut as. Built once per code in
/// the cut that asks, from the lifted code, by cloning it and declaring its capture ports as
/// ordinary ones; null when `code` is not a graph of the program or its captures do not come with
/// their directions.
const rt::GCGraph *closureCodeAsParams(const rt::Program *program, GraphId code);

/// A call through a **function member of a lifted answer**: the answer call the member is read
/// from, the lifted value whose exit holds the member, the lifted code the member is the lift of,
/// and the member's place in the lifted answer. When the lift, its code and its capture ports are
/// readable where the call stands, the call is cut as a call of the lifted code with its captures
/// as parameters, the same shape a call through a lifted closure has. When the lifted code is not
/// readable there, `answer` and `place` still name the answer and the member, and `lifted`/`code`
/// stay null: the value half splits the member's lifted closure at the call's value arguments, and
/// the linear half crosses to the backward half as a residual; the backward half only calls it at
/// the call's tangents.
struct LiftedMemberCallSite {
    gc_node_ref_t answer      = rt::kInvalidNodeRef;
    const rt::GCGraph *lifted = nullptr;
    const rt::GCGraph *code   = nullptr;
    size_t place              = 0;
    /// The graph of the lifted closure the answer call goes through, when the member is not a
    /// member of that closure's own exit: the member's bind lives in a callee graph the lifted
    /// body called, and that graph's type is still the lifted closure's type for aligning the
    /// answer call's arguments. Null when the member is read directly off the lifted exit.
    const rt::GCGraph *callee = nullptr;
    /// The bind of the member's lifted code when that bind is not in the exit's member list
    /// (`memberCallCaptures` reads its captures directly). Invalid for a direct member bind.
    gc_node_ref_t memberBind = rt::kInvalidNodeRef;
};

/// The site `callee` names, when `callee` is a read of a function member of a lifted answer and the
/// lift, its code and its capture ports are readable where the call stands. False for every other
/// value.
bool liftedMemberCallSiteOf(
    const rt::GCGraph &graph, const rt::Program *program, gc_node_ref_t callee,
    LiftedMemberCallSite &site);

/// The site the call `ref` goes through, when `ref` calls a function member of a lifted answer as
/// its callee value. False for a call by name and for any other callee. A site whose lifted code is
/// not readable where the call stands has a null `code`; its `answer` and `place` are still set.
bool memberCallSiteOf(
    const rt::GCGraph &graph, const rt::Program *program, gc_node_ref_t ref,
    LiftedMemberCallSite &site);

/// The captures the member's lifted code closes over, as the lifted answer's bind holds them: the
/// value captures first, their directions after (`closureCodeAsParams` takes the first half as the
/// parameters of the code it declares). Each is either a node of the lifted graph's own body or
/// one of its ports; `memberCallCaptureArgument` says which argument a port is, and
/// `memberCallCaptureLeaves` walks the body of a computed one down to the arguments it reads.
bool memberCallCaptures(
    const rt::GCGraph &graph, const rt::Program *program, gc_node_ref_t answer,
    const LiftedMemberCallSite &site, std::vector<gc_node_ref_t> &captures, std::string &why);

/// The answer call's arguments the computation of `capture` in the lifted body reads, one per port
/// it reaches. A capture the lifted body computed from the call's arguments is recomputed in either
/// half from those arguments; the values among them that the second half reads are residuals.
std::vector<gc_node_ref_t> memberCallCaptureLeaves(
    const rt::GCGraph &graph, gc_node_ref_t answer, const LiftedMemberCallSite &site,
    gc_node_ref_t capture);

/// The answer call's argument a capture of the member's lifted code stands for, when the capture is
/// one of the lifted graph's ports, and `kInvalidNodeRef` when the lifted body computed it.
gc_node_ref_t memberCallCaptureArgument(
    const rt::GCGraph &graph, gc_node_ref_t answer, const LiftedMemberCallSite &site,
    gc_node_ref_t capture, std::span<const gc_node_ref_t> arguments);

/// The `with` arguments of a call that are *arguments*: all of them, except that the callee of a
/// call through a closure is the closure itself and not a value the callee takes.
std::vector<gc_node_ref_t> callCarriesOf(const rt::GCGraph &graph, gc_node_ref_t ref);

/// Whether the node waits for a statement: an order or sync edge.
inline bool waitsOnAStatement(const rt::GCGraph &graph, gc_node_ref_t ref) {
    return !graph.view().predecessors(ref, camel::graph::EdgeKind::Order).empty() ||
           !graph.view().predecessors(ref, camel::graph::EdgeKind::Sync).empty();
}

/// Whether the function holds a statement: a node with an effect of the program's own
/// (`camel::facts::nodeIsStatement`). The order and sync edges an inline writes on a node that may
/// fault, and the gates that carry them, order a fault and are not statements, so they do not
/// count. A fold is as effectful as the function it folds, which the rewrite asks of that
/// function. A call is answered by the wait it carries, because what it runs is another graph's.
inline bool holdsAStatement(const rt::GCGraph &graph) {
    for (gc_node_ref_t ref = 0; ref < graph.nodeCount(); ++ref) {
        const rt::GCNode *node = graph.node(ref);
        if (node == nullptr || node->kind == rt::GCNodeKind::Gate ||
            node->kind == rt::GCNodeKind::Dead) {
            continue;
        }
        // A branch or a loop stands for what runs in its regions, and those nodes are nodes of this
        // graph and are read one by one: asked as a whole, a branch whose arm makes a call would
        // be answered by the call, which the fact declines for.
        if (rt::nodeStandsForItsRegion(graph, ref)) {
            continue;
        }
        if (node->kind == rt::GCNodeKind::Call || node->kind == rt::GCNodeKind::Func) {
            if (waitsOnAStatement(graph, ref)) {
                return true;
            }
            continue;
        }
        // A fold is as effectful as the function it folds, which is asked of that function
        // (`reduceLoopOf`) and not of the operator that hands the function on.
        if (node->kind == rt::GCNodeKind::Oper &&
            graph.nodeBodyAs<rt::GCOperBody>(ref)->uri() == camel::core::uri::ReduceArr) {
            continue;
        }
        if (camel::facts::nodeIsStatement(graph.view(), ref)) {
            return true;
        }
    }
    return false;
}

/// The statements `ref` waits for: its order and sync predecessors, each list as the graph stores
/// it. The two edge kinds are carried to a copy one by one (`setOrderInputs`, `setSyncInputs`), so
/// they are kept apart.
struct StatementPreds {
    std::vector<gc_node_ref_t> order;
    std::vector<gc_node_ref_t> sync;
    bool any() const { return !order.empty() || !sync.empty(); }
};
inline StatementPreds statementPredsOf(const rt::GCGraph &graph, gc_node_ref_t ref) {
    StatementPreds preds;
    for (const gc_node_ref_t pred : graph.view().predecessors(ref, camel::graph::EdgeKind::Order)) {
        preds.order.push_back(pred);
    }
    for (const gc_node_ref_t pred : graph.view().predecessors(ref, camel::graph::EdgeKind::Sync)) {
        preds.sync.push_back(pred);
    }
    return preds;
}

/// The kind word a half's refusal names: the kind's `displayName` (`node_kind.h`), and empty for a
/// kind the table prints no word for (an each today), where the reader keeps the generic sentence
/// "a node whose input was not copied". The word is the kind's wherever the table has one, and it
/// is not the list of constructs a half leaves out: a branch and a loop are refused at the node
/// itself (`copyHalf`), and a construct a half cannot copy is refused in `makeCopy`, so this
/// sentence is reached only where the walk could not finish the graph at all -- a cycle, or a
/// reference that is not a node -- which no graph a builder makes holds. A join is not seen by the
/// cut either: `jvp` builds no join in a lifted graph (`split.cpp`, the Join exit shape). No plan
/// locks a positive `a node reading a <kind>` sentence; what the half copies is still decided by
/// the kind's own dispatch in `makeCopy`, not by the word.
inline std::string_view halfAbsentWordOf(const rt::GCNode *node) {
    return node == nullptr ? std::string_view{}
                           : std::string_view(rt::kindFactsOf(node->kind).displayName);
}

/// A `Tuple` fill of `members`, with the empty tuple as the static operand the fill reads.
gc_node_ref_t fillTuple(rt::GraphDraft &draft, Type *type, std::span<const gc_node_ref_t> members);

/// The type of the operator itself: `f`'s lifted type with the pair it answers as the exit.
FunctionType *splitOperatorType(FunctionType *function);

/// The lifted signature a call node passes a value for, or null when it passes no function value or
/// the value's type is not one.
camel::core::type::FunctionType *
callValueSignatureOf(const camel::graph::GraphView &view, gc_node_ref_t ref);

/// The ports of a lifted signature that the caller passes values for: the ones whose paired
/// position has a tangent space, which is the column `parameterOfPort` numbers.
std::vector<size_t> valuePortsOf(const camel::core::type::FunctionType *liftedType);

/// Which parameter a lifted signature's port is the value of, and whether it is that parameter's
/// tangent: port `k < half` is parameter `k`'s value, port `half + k` is its tangent.
std::pair<size_t, bool>
parameterOfPort(const camel::core::type::FunctionType *liftedType, size_t port);

/// The graph a call node names, or null when it names none (or the program does not have it).
const rt::GCGraph *calleeGraphOf(
    const rt::GCGraph &graph, const rt::Program *program, gc_node_ref_t ref,
    const rt::Program *fallback                                 = nullptr,
    const std::unordered_map<gc_node_ref_t, GraphId> *overrides = nullptr);

std::string graphLeafNameOf(const std::string &filed);

rt::GCGraph *
calleeGraphNamedOf(const rt::Program *program, const std::string &name, std::string *why = nullptr);

/// Whether the `Bind` at `ref` is a lifted closure over moving captures: its code is a lifted graph
/// (a graph with a lineage), and its context inputs are the captures. One criterion, asked by the
/// cut (`readsLiftedClosure`) and by a half's `reducesFunctions`; a lift's graph that has no
/// lineage is no lifted closure here, and a lifted Bind with no captures does not move a value.
bool liftedClosureAt(const rt::GCGraph &graph, const rt::Program *program, gc_node_ref_t ref);

/// Whether the graph holds at least one lifted closure over moving captures (`liftedClosureAt`).
bool readsLiftedClosure(const rt::GCGraph &graph, const rt::Program *program);

/// Whether the value a call at `ref` passes is a function that answers a pair. It reads the graph
/// through `GraphView`: the call's value signature is one query of that face (`callValueSignatureOf`)
/// and nothing here asks the representation.
bool answersAPairByValueAt(const camel::graph::GraphView &graph, gc_node_ref_t ref);

/// Whether `ref` is a call to a function that answers a pair -- by the value it passes or by the
/// callee it names. `acceptLiftedCallExit` (true by default) is the readers' question: a lifted
/// callee whose exit is a call's result answers a pair by its signature, and the member and tangent
/// reads of a lifted answer read the pair off the call. Pass false for the cut's question --
/// whether the call is a pair call of the cut: the walk of callee cuts
/// (`pairCalleesOnValueChainFrom`), the copy of the call, the slicing of its inputs -- because such
/// a callee has no pair-shaped exit for its own cut and its forward half does not answer it
/// (`answersAPair`).
bool answersAPairAt(
    const rt::GCGraph &graph, const rt::Program *program, gc_node_ref_t ref,
    bool acceptLiftedCallExit = true);

/// Whether the call `ref` names a lifted callee whose answer lifts **by component** (the source
/// result holds a function, so `Lift<R>` is a tuple of lifted members and not the pair
/// `(R, Tangent<R>)`). The value half's copy of such a call answers `(valueHalf, lin)`: its first
/// member holds the lifted function members and the values of the value members, while the source
/// graph reads the members of `Lift<R>` itself. A read of a member of that answer is answered by
/// the member of the copy's first component, not by the copy's own second member (`lin`).
bool callAnswerLiftsByComponent(
    const rt::GCGraph &graph, const rt::Program *program, gc_node_ref_t ref);

/// The tangents of a call to a pair-answering callee: the second half of the arguments the call
/// passes, minus the `()` slots.
std::vector<gc_node_ref_t>
tangentArgumentsOf(const rt::GCGraph &graph, const rt::Program *program, gc_node_ref_t ref);

/// The type of the function value a call names: a call through a value or a call to a named graph.
/// Null when the call names no type the cut can read.
const camel::core::type::FunctionType *
calleeTypeOfCall(const rt::GCGraph &graph, const rt::Program *program, gc_node_ref_t value);

/// The type of the linear half of a call to a function that answers the pair: the callee's own
/// backward half, `(tangents) => tangent`. Null when the call has no linear half.
Type *linearHalfTypeOf(const rt::GCGraph &graph, const rt::Program *program, gc_node_ref_t call);

/// The linear half of a call whose tangent a cut reads, or null when the cut cannot carry it:
/// the call has no linear half, or the function value it names has no code the graph can read.
/// A call to a graph the cut can name has code; a call through a value whose code is unknown has
/// only a signature, and its linear half would be `split` of a value the cut has not read. The
/// callers refuse such a call by name instead of recording a half they cannot build.
Type *
linearHalfCarriedByCut(const rt::GCGraph &graph, const rt::Program *program, gc_node_ref_t call);

/// Whether a call to `calleeType` answers in the pair form `(R, Tangent<R>)` rather than the
/// component-wise form a result that holds a function lifts to.
bool callAnswerIsPairForm(const camel::core::type::FunctionType *calleeType);

/// The type a call's linear half answers: the tangent its backward half computes, which a nested
/// cut's answer gives as the internal pair's second member (`(float, float)` where the source's
/// tangent read is declared `(float,)`).
Type *linearAnswerTypeOf(const rt::GCGraph &graph, const rt::Program *program, gc_node_ref_t call);

/// The call whose pair's **tangent** component `ref` reads, when `ref` is that read.
gc_node_ref_t
pairTangentReadOf(const rt::GCGraph &graph, const rt::Program *program, gc_node_ref_t ref);

/// The call whose **value member's tangent** `ref` reads, when `ref` is that read: a call whose
/// answer lifts **by component** reads each value member as the pair `(value, tangent)`, and `ref`
/// is the read of that pair's second place. Its tangent is the call's own linear half applied to
/// the call's tangent arguments, the same law `pairTangentReadOf` names for the pair form.
gc_node_ref_t
componentTangentReadOf(const rt::GCGraph &graph, const rt::Program *program, gc_node_ref_t ref);

/// The cut a callee already has in this build: the graph its forward half is, and the type that
/// half answers. Both are reserved before either member is built, so a body that calls itself -- or
/// two functions that call each other -- names the graph it is being built into. The table lives
/// only for the length of one transform call: it is not part of any graph and it is not in the
/// core.
struct CutMember {
    GraphId forwardId = rt::kInvalidGraphId;
    Type *answer      = nullptr;
    FunctionType *forwardType = nullptr;
    size_t forwardClosures    = 0;
};

struct InnerLoopCut;

/// One arm of a branch, as the cut needs it: the region it lives in, its number in the branch, and
/// the two nodes that hold its halves of the pair. `value` is what the forward half answers with,
/// `tangent` what the backward half answers with -- both read off the arm's yield, never guessed.
struct ArmCut {
    uint32_t region       = 0;
    uint32_t index        = 0;
    gc_node_ref_t value   = rt::kInvalidNodeRef;
    gc_node_ref_t tangent = rt::kInvalidNodeRef;
    /// The arm yields the result of a fault (`Never`): it has no value and no tangent, and each
    /// half rebuilds it in its arm with the fault node it was written with.
    bool fault           = false;
    gc_node_ref_t result = rt::kInvalidNodeRef;
    /// The loops the arm runs: each forward loop is built in the arm, its tape is a field of the
    /// arm's variant, and its backward loop is built in the matched backward arm from that field.
    std::vector<std::shared_ptr<InnerLoopCut>> loops;
    /// A branch that yields a tuple of members (`BranchShape::Mixed`): each member's value, and its
    /// tangent where the member is a pair (`kInvalidNodeRef` where it is not).
    std::vector<gc_node_ref_t> memberValue;
    std::vector<gc_node_ref_t> memberTangent;
    /// A member the literal leaves to its template (a constant of a discrete type): there is no node
    /// for it, and this is its word.
    std::vector<slot_t> memberSlot;
};

/// What a branch's Join carries, read from its type. `Pair`: the pair (value, tangent) of one value.
/// `Mixed`: a tuple whose members are some pairs and some values with no tangent space (an integer, a
/// bool, a constant). `Pure`: a value with no tangent space at all -- the cut copies it as it is in
/// the forward half and the backward half never reads it as a branch.
enum class BranchShape { Pair, Mixed, Pure };

/// A branch the cut crosses, read off the lifted graph: its Join and Pick, the condition, its arms,
/// and for each arm the values the arm's tangent side reads that the arm itself computes (the
/// fields of that arm's variant of the residual enum), and the values it reads from outside the
/// arm (ordinary residuals of the function).
struct BranchPlan {
    gc_node_ref_t join      = rt::kInvalidNodeRef;
    gc_node_ref_t pick      = rt::kInvalidNodeRef;
    gc_node_ref_t condition = rt::kInvalidNodeRef;
    std::vector<ArmCut> arms;
    std::vector<std::vector<gc_node_ref_t>> fields;
    std::vector<gc_node_ref_t> outside;
    Type *valueType    = nullptr;
    Type *tangentType  = nullptr;
    Type *residualType = nullptr;
    BranchShape shape  = BranchShape::Pair;
    /// The branch of a graph that is not lifted (copied whole, arms and all): an arm that yields a
    /// constant yields it as the source wrote it.
    bool plain = false;
    /// The branch joins a tangent of its own (every arm yields something that reads a tangent, the
    /// rule of a scalar maximum: `if a >= b then da else db`): there is no value half, the forward
    /// half carries only the arm taken, and the backward half is the branch over the tangents.
    bool tangentOnly = false;
    /// The region the branch stands in (the function's body, or a loop's round).
    uint32_t home = 0;
    /// The tangent ports of the enclosing loop the arms' tangent side reads.
    std::vector<gc_node_ref_t> portsRead;
    /// The type of each field of each arm's variant (the field's own type, or the enum of a branch
    /// nested in the arm), and the fields that are such a nested branch: its enum is the field.
    std::vector<std::vector<Type *>> fieldTypes;
    std::unordered_set<gc_node_ref_t> branchFields;
    /// No arm keeps a field: the enum would be the index of the arm that ran and nothing else,
    /// which the condition already is, so `residualType` is that condition (a `bool`) and the
    /// variants are not made.
    bool fieldless = false;
    /// The fields that are the **linear half** of a call a pair-answering callee made inside the
    /// arm
    /// (`lin`, the second component of what its forward half answered): the field is the call, and
    /// the value that crosses is its `lin`, of the type the callee's cut gives it.
    std::unordered_map<gc_node_ref_t, Type *> linearFields;
    /// Pair-answering calls outside the arms whose tangent an arm reads: their linear half crosses
    /// as a residual (the call itself is a pair and does not cross), as in a straight body.
    std::unordered_set<gc_node_ref_t> linearOutside;
    /// `Mixed`: for each member whether it is a pair, the type of each member in the forward half
    /// (the value's type for a pair), and the tangent types of the pair members in order.
    std::vector<char> pairMember;
    std::vector<Type *> memberTypes;
    std::vector<Type *> pairTangentTypes;
};

/// Reads the branch `join` closes: false, with `why`, when it is not a branch of two arms whose
/// yields are the pair, or when an arm is not a shape the cut reads (a branch inside an arm).
/// `tangentPorts`: ports that are tangent-side though they are no parameter of the function -- the
/// tangent ports of a loop's states and element when the branch stands in a loop's round.
bool planBranch(
    const rt::GCGraph *function, const rt::Program *program, gc_node_ref_t join, BranchPlan &plan,
    std::string &why, const std::unordered_set<gc_node_ref_t> *tangentPorts = nullptr,
    bool plain = false);

/// The hooks a half installs to build the branches it meets, so a function's body and a loop's round
/// build a branch one way. The forward hook builds the branch with the enum of the arm that ran; the
/// backward hook matches the enum `enumPortOf` answers for the Join.
struct Half;
std::function<bool(gc_node_ref_t, SplitGraph &)> forwardBranchHook(
    rt::GraphDraft &draft, Half &forward, const rt::GCGraph *function, const rt::Program *program,
    const std::unordered_set<gc_node_ref_t> *tangentPorts = nullptr);
/// A branch of a graph that is not lifted: its arms yield plain values, and the half copies it whole.
std::function<bool(gc_node_ref_t, SplitGraph &)> plainBranchHook(
    rt::GraphDraft &draft, Half &half, const rt::GCGraph *function, const rt::Program *program);
std::function<bool(gc_node_ref_t, SplitGraph &)> backwardBranchHook(
    rt::GraphDraft &draft, Half &backward, const rt::GCGraph *function, const rt::Program *program,
    const std::unordered_set<gc_node_ref_t> *tangentPorts,
    std::function<gc_node_ref_t(gc_node_ref_t, SplitGraph &)> enumPortOf);

/// The source-world function a **lifted self** is the lift of. A value a lift wrote of a function
/// expression -- the closure it made over captures that move, the function-answering operator's
/// answer, a call of a lifted graph that answers a function -- carries the label `Jvp<F, m>` with
/// captures moving (`kCapturesMoveLabel`) or a moved `with` prefix, and is the lift of a value of
/// `F`: its type is the lifted signature, so its source-world value is a value of the function the
/// label names (`liftedCallLayoutOf`'s `valuesFunction`). Empty for a value the source program
/// itself holds: a boundary `Jvp<F>` (the answer of `jvp(f)`, no captures moving) is already the
/// source-world value, and a value that is no lifted function is no lifted self either.
inline camel::core::type::Type *
liftedSelfSourceType(camel::core::type::Type *type, bool unmovedIsLift = false) {
    if (type == nullptr || type->code() != camel::core::type::TypeCode::Function) {
        return nullptr;
    }
    auto *lifted = tt::as_ptr<camel::core::type::FunctionType>(type);
    if (lifted == nullptr || !lifted->isInstanceOfTypeFunction("Jvp")) {
        return nullptr;
    }
    const auto &moving = lifted->nominalValueArguments();
    const bool moves   = !moving.empty() && moving.front().isInt() && moving.front().number != 0;
    // An unmoved label is the boundary `Jvp<F>` (the answer of `jvp(f)`, no captures moving), which
    // is already the source-world value; a caller that reads a **lifted code** by the label asks
    // for its source-world type too (`unmovedIsLift`), because the lifted code says by its lineage
    // that it is a lift and its label then names the source function the same way a moved one does.
    if (!moves && !unmovedIsLift) {
        return nullptr;
    }
    if (!moving.empty() && (!moving.front().isInt() || moving.front().number != 0) && !moves) {
        return nullptr;
    }
    const auto layout = liftedCallLayoutOf(lifted, lifted->normTypesCount());
    return layout.has_value() && layout->valuesFunction != nullptr
               ? const_cast<camel::core::type::FunctionType *>(layout->valuesFunction)
               : nullptr;
}

/// One half of the split while it is being built: the member's draft, the source graph it copies
/// from, and the port this member gives each parameter of the source (`kInvalidNodeRef` where the
/// half does not take that component -- the forward half does not take tangents, and the backward
/// half reads values only as residuals).
struct Half {
    rt::GraphDraft &draft;
    const rt::GCGraph *source;
    /// The program the graphs belong to, so a call node's callee can be read: a lifted graph's
    /// record of the graph it was lifted from is the only way to reach the primal from the call.
    // program-holder-exempt: borrow-or-foreign-type -- the half reads the program its pass was
    // given; the pass keeps it for the build.
    const rt::Program *program;
    std::vector<gc_node_ref_t> portOf;
    std::unordered_map<gc_node_ref_t, size_t> portIndex;
    /// A `with` parameter of the source graph -> this half's port for it. A `with` value is not a
    /// component of a pair and not a residual: it is a value the caller supplies to the call, and
    /// the half reads it the way the lifted body did, through a port of its own (see
    /// `addWithPorts`). Kept beside `portIndex` rather than in it, because that map is the ordinary
    /// parameters' -- the pair positions `valuePortsOf` and `parameterOfPort` number.
    std::unordered_map<gc_node_ref_t, gc_node_ref_t> withPortOf;
    /// A value the source graph **captured** from where it was written -> this half's port for it
    /// (`addCapturePorts`). A capture is not a `with` parameter and arrives by neither of the two
    /// roads the other maps name: it is read through a closure node of the source, and the half
    /// receives it out of the function value's closure tuple, which the operator copies over
    /// (`split_operator.cpp`, `splitKernel`: `f`'s tuple goes to the forward half unchanged).
    /// A closure port is forwarded into the member's own port, and the call site fills it as usual.
    std::unordered_map<gc_node_ref_t, gc_node_ref_t> capturePortOf;
    std::vector<gc_node_ref_t> copyOf;
    std::vector<char> seen;
    /// Which component of every parameter this half takes: false the value, true the tangent.
    bool tangent = false;
    /// The answer of `reducesFunctions`, asked once per half.
    mutable std::optional<bool> reducesFunctionsMemo;
    /// The backward half's residual captures: one closure port per residual, in the order
    /// `residualsOf` numbered them. A residual travels in the closure tuple of the `lin` the
    /// forward half builds, not in a parameter of this half -- which is
    /// what keeps this half an ordinary function type and the residual count out of every
    /// signature.
    std::vector<gc_node_ref_t> closurePorts;
    /// The calls whose `lin` this half reads from the variant of the arm it is building, not from
    /// the function's residual tuple: the call is seeded with that `lin`.
    std::unordered_set<gc_node_ref_t> linearFields;
    /// What crosses the cut, when this half is the backward one: a source node the forward half
    /// computes and this half reads is *not* rebuilt here -- it enters by the closure port of its
    /// place in the list. Nothing is recomputed on this side of the cut.
    const std::vector<Residual> *residuals                           = nullptr;
    const std::unordered_map<gc_node_ref_t, size_t> *residualIndexOf = nullptr;
    /// The cuts this build already made, keyed by the graph they cut; null when this half is built
    /// outside one -- a branch or a loop body builds its members one at a time, and a call to a
    /// pair-answering callee inside one is refused by name rather than answered with a graph that
    /// does not exist. The value half answers such a call with the callee's **forward half**, so it
    /// needs that graph's id and its answer type before either is built.
    const std::unordered_map<GraphId, CutMember> *calleeCuts = nullptr;
    /// How this half builds the branch whose Join it meets: set by the cut that knows the branch's
    /// plan and the residual enum. Unset, a branch is refused at the node as it always was.
    std::function<bool(gc_node_ref_t, SplitGraph &)> branchHook;
    /// The forward half: a branch's Join -> the node that holds the enum the arm that ran made.
    std::unordered_map<gc_node_ref_t, gc_node_ref_t> branchEnum;
    /// A branch whose Join is a tuple with pair members (`BranchShape::Mixed`): the Join -> for each
    /// member, its place among the pair members, or -1 for a member that is not a pair. The forward
    /// half keeps a pair member as its value alone and the backward half as its tangent alone, so a
    /// read of the member and of either half of it is answered from this.
    std::unordered_map<gc_node_ref_t, std::vector<int>> branchPairs;
    /// The Type of the member the half keeps, for a pair member of a Mixed Join: the value's type
    /// (forward) or the tangent's (backward), by pair place.
    std::unordered_map<gc_node_ref_t, std::vector<Type *>> branchKept;
    /// The tangent ports of the round the half builds, when it builds one (a nested branch reads them).
    const std::unordered_set<gc_node_ref_t> *roundTangentPorts = nullptr;

    /// The copy of a read of a Mixed branch's member, or of a half of a pair member, or false when
    /// `ref` is none of these. `copyOf[join]` is the half's own tuple.
    bool copyMixedRead(gc_node_ref_t ref, bool &answered) {
        answered = false;
        const std::optional<MemberRead> read = memberReadOf(*source, ref);
        const std::span<const gc_node_ref_t> in = source->normInputsOf(ref);
        if (!read.has_value() || read->kind != rt::MemberKind::TupleIndex || in.size() != 1) {
            return true;
        }
        const gc_node_ref_t from = in.front();
        const rt::GCNode *fromNode = source->node(from);
        if (fromNode == nullptr) {
            return true;
        }
        // The member itself: a read of the Join at j.
        if (source->view().isBranchValue(from)) {
            const auto at = branchPairs.find(from);
            if (at == branchPairs.end() || copyOf[from] == rt::kInvalidNodeRef ||
                read->place >= at->second.size()) {
                return true;
            }
            const int pairPlace = at->second[read->place];
            if (pairPlace < 0) {
                return true;
            }
            // A pair member is only ever read half by half; the forward half keeps the value at the
            // member's own place, the backward half the tangent at its place among the pair members.
            const size_t place = tangent ? static_cast<size_t>(pairPlace) : read->place;
            Type *kept         = branchKept.at(from)[static_cast<size_t>(pairPlace)];
            if (tangent && branchKept.at(from).size() == 1) {
                // The one pair member's tangent is what the backward branch answers, whole.
                copyOf[ref] = copyOf[from];
                answered    = true;
                return true;
            }
            const gc_node_ref_t made = draft.addMemberReadNode(kept, place);
            draft.setNormInputs(made, std::span<const gc_node_ref_t>(&copyOf[from], 1));
            copyOf[ref] = made;
            answered    = true;
            return true;
        }
        // A half of such a member: the half this side keeps is the member's copy; the other half is
        // never read by this side.
        if (nodeOperatorOf(*source, from) == NodeOperator::Access) {
            const std::optional<MemberRead> inner = memberReadOf(*source, from);
            const std::span<const gc_node_ref_t> innerIn = source->normInputsOf(from);
            if (!inner.has_value() || inner->kind != rt::MemberKind::TupleIndex ||
                innerIn.size() != 1 || !source->view().isBranchValue(innerIn.front())) {
                return true;
            }
            const auto at = branchPairs.find(innerIn.front());
            if (at == branchPairs.end() || inner->place >= at->second.size() ||
                at->second[inner->place] < 0 || copyOf[from] == rt::kInvalidNodeRef) {
                return true;
            }
            if ((tangent ? 1u : 0u) != read->place) {
                return true;
            }
            copyOf[ref] = copyOf[from];
            answered    = true;
        }
        return true;
    }

    Half(
        rt::GraphDraft &memberDraft, const rt::GCGraph *sourceGraph,
        const rt::Program *programGraph, bool tangentHalf,
        const std::vector<Residual> *crossing                            = nullptr,
        const std::unordered_map<gc_node_ref_t, size_t> *crossingIndexOf = nullptr,
        const std::unordered_map<GraphId, CutMember> *cuts               = nullptr)
        : draft(memberDraft), source(sourceGraph), program(programGraph), tangent(tangentHalf),
          residuals(crossing), residualIndexOf(crossingIndexOf), calleeCuts(cuts) {
        const std::span<const gc_node_ref_t> ports = source->normPorts();
        portOf.assign(ports.size(), rt::kInvalidNodeRef);
        for (size_t i = 0; i < ports.size(); ++i) {
            portIndex[ports[i]] = i;
        }
        copyOf.assign(static_cast<size_t>(source->nodeCount()), rt::kInvalidNodeRef);
        seen.assign(static_cast<size_t>(source->nodeCount()), 0);
    }

    /// The graph a call node names, or null when it names none (or the program does not have it).
    const rt::GCGraph *calleeOf(gc_node_ref_t ref) const {
        return calleeGraphOf(*source, program, ref);
    }

    /// The site a call through a function member of a lifted answer names: empty unless the member,
    /// the answer call and the lift it reads are all readable where the call stands.
    LiftedMemberCallSite memberSiteOf(gc_node_ref_t ref) const {
        LiftedMemberCallSite site;
        if (memberCallSiteOf(*source, program, ref, site) && site.code != nullptr &&
            site.answer != rt::kInvalidNodeRef) {
            return site;
        }
        return LiftedMemberCallSite{};
    }

    /// The source inputs this half takes from `ref`: a call to a function that answers a pair takes
    /// the values its caller passes, which are the lifted signature's value ports (read from its
    /// types); on the backward half, the read of such a call's tangent component takes the call's
    /// tangent arguments, because the value it stands for is `lin_g` applied to them. Every other
    /// node takes all of them, in order.
    /// The member a read of a tuple construction names: the read **is** that member, so a half that
    /// takes the read takes the member and leaves the rest of the construction -- which may hold
    /// what the other half owns, the tangent beside the value -- where it is. Invalid for a read of
    /// anything else, and for a place the construction leaves to its template.
    gc_node_ref_t constructionMemberOf(gc_node_ref_t ref) const {
        if (nodeOperatorOf(*source, ref) != NodeOperator::Access) {
            return rt::kInvalidNodeRef;
        }
        const std::optional<MemberRead> read = memberReadOf(*source, ref);
        if (!read.has_value() || read->kind != rt::MemberKind::TupleIndex) {
            return rt::kInvalidNodeRef;
        }
        const auto fill = fillPayloadOf(*source, read->value);
        if (!fill || fill->fillKind != rt::GCFillKind::Tuple) {
            return rt::kInvalidNodeRef;
        }
        for (size_t i = 0; i < fill->values.size(); ++i) {
            if (static_cast<size_t>(fill->slotOf(i)) == read->place) {
                return fill->values[i];
            }
        }
        return rt::kInvalidNodeRef;
    }

    std::vector<gc_node_ref_t> halfInputsOf(gc_node_ref_t ref) const {
        if (!tangent) {
            // A lifted function value is copied as its source-world value
            // (`copySourceWorldFunction`); what that copy is computed from is not every value the
            // lifted node reads. A closure over moving captures is computed from the capture values
            // alone (the directions are the other half's values); a call of a lifted graph that
            // answers a function is computed from the values the call passes, not their tangents.
            if (std::optional<std::vector<gc_node_ref_t>> reads = sourceWorldReadsOf(ref)) {
                return *reads;
            }
        }
        if (const gc_node_ref_t member = constructionMemberOf(ref); member != rt::kInvalidNodeRef) {
            return {member};
        }
        const std::vector<gc_node_ref_t> all = dataInputsOf(source->view(), ref);
        if (tangent) {
            gc_node_ref_t call = pairTangentReadOf(*source, program, ref);
            if (call == rt::kInvalidNodeRef) {
                call = componentTangentReadOf(*source, program, ref);
            }
            return call != rt::kInvalidNodeRef ? tangentArgumentsOf(*source, program, call) : all;
        }
        // The cut's question, not the readers': a lifted callee whose exit is a call's result is
        // copied as the call it is, so this half needs all of its inputs.
        if (!answersAPairAt(*source, program, ref, /*acceptLiftedCallExit=*/false)) {
            return all;
        }
        // Which half of the call's list this half takes is the **callee's signature's** answer, and
        // it is read from the type: `valuePortsOf` asks each port of `Lift<F>` whether the port
        // `half` places on is its tangent space, and the ports that pass are the values the caller
        // passes. For a call by name that is the callee graph's type; for a call through a value it
        // is the value's own type (there is no graph yet).
        //
        // Neither a record of what the call passes nor a count is a reading here: the callee's
        // lifted label already says which ports are values and which are tangents, and the call
        // node carries no split of its own. The label's expansion is the one source, so a call
        // this transform copies reads the same layout as one `jvp` built.
        const camel::core::type::FunctionType *liftedType =
            callValueSignatureOf(source->view(), ref);
        const auto *callee = liftedType != nullptr ? nullptr : calleeOf(ref);
        if (liftedType == nullptr) {
            liftedType = callee != nullptr ? callee->funcType() : source->funcType();
        }
        const std::vector<size_t> valuePorts = valuePortsOf(liftedType);
        if (valuePorts.empty()) {
            // The callee's signature is not a lift: there is no half to read, and a half that took
            // some of the arguments and not others would place the rest in the wrong slots.
            return all;
        }
        std::vector<gc_node_ref_t> values;
        values.reserve(valuePorts.size());
        for (size_t port : valuePorts) {
            if (port < all.size()) {
                values.push_back(all[port]);
            }
        }
        // ...and the call's `with` arguments, which `valuePortsOf` does not name: they are not
        // ordinary parameters of the lifted signature, they stand at the end of the data list
        // (`dataInputsOf`), and the forward half still passes them on. A half that takes
        // the value ports and not these places the last value it did take in the `with` slot, which
        // is a call the runtime refuses by name (for example `FUNC node 2 passing 0
        // arguments and 1 'with' arguments to 'weighted', which takes 1 and 1`).
        for (gc_node_ref_t input : callCarriesOf(*source, ref)) {
            // A call through a function member of a lifted answer whose lifted code the cut can
            // read is copied as the cut of that code with the call's values and the member bind's
            // captures (`copyMemberPairCall`); the member read the call names is its callee, not a
            // value the copy reads. Leaving it out lets the read stay a dead node of the source.
            if (LiftedMemberCallSite memberSite;
                memberCallSiteOf(*source, program, ref, memberSite) && memberSite.code != nullptr &&
                input == source->withInputsOf(ref).front()) {
                continue;
            }
            values.push_back(input);
        }
        return values;
    }

    /// The port residual `index` enters by: the closure port this half declared for it. The values
    /// are in the closure tuple of the `lin` the forward half builds, in `residualsOf`' order, so a
    /// read of one is the port itself -- no projection node, and no count in any type.
    gc_node_ref_t projectResidual(size_t index, SplitGraph &refusal) {
        if (index >= closurePorts.size()) {
            refuseAt(
                refusal,
                source->view(),
                rt::kInvalidNodeRef,
                "a residual",
                "the backward half reads a value of the forward half and this build gave it no "
                "residual capture to read it from");
            return rt::kInvalidNodeRef;
        }
        return closurePorts[index];
    }

    /// Whether `ref` is a value that crosses the cut, so this half takes it from the tuple.
    bool crossesCut(gc_node_ref_t ref) const {
        return residualIndexOf != nullptr && residualIndexOf->find(ref) != residualIndexOf->end();
    }

    /// Pre-seeds the copy of a source node: this half already knows what `ref` is on its side of
    /// the cut -- a loop region's port, or a value the tape hands the round -- so the walk must
    /// neither copy it again nor follow what computes it. `seen` is set with `copyOf`, because the
    /// walk asks `seen` before it asks `copyOf`.
    void seed(gc_node_ref_t ref, gc_node_ref_t target) {
        if (ref >= copyOf.size() || target == rt::kInvalidNodeRef) {
            return;
        }
        copyOf[ref] = target;
        seen[ref]   = 1;
    }

    /// Whether a call of a plain function of the program is copied as the body of that function
    /// (a loop built from a recursion carries its step, and a step that calls a helper has the
    /// helper's arithmetic inline, as the same arithmetic written there would).
    bool inlineCallees = false;
    int inlineDepth    = 0;
    /// How many calls this half copied as the body of their callee, counting the ones inside.
    size_t inlined = 0;

    /// The call at `ref` copied as the body of its callee: the callee's ports are the call's copied
    /// arguments, and the answer is the copy of the callee's value. False, with nothing recorded,
    /// when the callee is not a plain function of ordinary parameters that runs no statement (the
    /// call is then copied as the call it is). `knownCallee` names the body of a call through a
    /// function value the caller has resolved to a plain function (`a CALL node`), whose callee
    /// graph `calleeOf` cannot read from the node itself.
    bool inlineCall(
        gc_node_ref_t ref, const std::vector<gc_node_ref_t> &inputs,
        const rt::GCGraph *knownCallee = nullptr) {
        const rt::GCGraph *callee = knownCallee != nullptr ? knownCallee : calleeOf(ref);
        if (!inlineCallees || callee == nullptr || callee == source || inlineDepth >= 8 ||
            program == nullptr || callee->funcType() == nullptr) {
            return false;
        }
        const std::span<const gc_node_ref_t> ports = callee->normPorts();
        if (ports.size() != source->normInputsOf(ref).size() || !callee->withPorts().empty() ||
            !callee->closureNodes().empty() || inputs.size() != ports.size()) {
            return false;
        }
        for (gc_node_ref_t node = 0; node < callee->nodeCount(); ++node) {
            if (callee->node(node) != nullptr && waitsOnAStatement(*callee, node)) {
                return false;
            }
        }
        // A recursive helper is a call to keep: copying its body would only move the call inside.
        // A helper that reaches the function being copied, or itself, through any chain of calls is
        // one.
        const GraphId calleeId = callee->id();
        {
            std::vector<const rt::GCGraph *> pending{callee};
            std::unordered_set<const rt::GCGraph *> reached;
            while (!pending.empty()) {
                const rt::GCGraph *graph = pending.back();
                pending.pop_back();
                if (!reached.insert(graph).second) {
                    continue;
                }
                for (gc_node_ref_t node = 0; node < graph->nodeCount(); ++node) {
                    const rt::GCNode *face = graph->node(node);
                    if (face == nullptr) {
                        continue;
                    }
                    if (graph == callee && face->kind == rt::GCNodeKind::Loop) {
                        return false;
                    }
                    if (face->kind != rt::GCNodeKind::Func) {
                        continue;
                    }
                    const rt::GCGraph *nextGraph =
                        program != nullptr
                            ? program->calleeOf(program->enclosingTable(*graph), *graph, node)
                            : nullptr;
                    if (nextGraph == nullptr) {
                        continue;
                    }
                    const GraphId next = nextGraph->id();
                    if (next == calleeId || next == source->id()) {
                        return false;
                    }
                    pending.push_back(nextGraph);
                }
            }
        }
        const gc_node_ref_t exit = valueBehindGates(*callee, callee->exitNodeRef());
        if (exit >= callee->nodeCount()) {
            return false;
        }
        Half child(draft, callee, program, false);
        child.inlineCallees = true;
        child.inlineDepth   = inlineDepth + 1;
        child.branchHook    = plainBranchHook(draft, child, callee, program);
        for (size_t i = 0; i < ports.size(); ++i) {
            child.seed(ports[i], inputs[i]);
        }
        SplitGraph attempt;
        if (!child.copyHalf(exit, attempt) || child.copyOf[exit] == rt::kInvalidNodeRef) {
            return false;
        }
        copyOf[ref] = child.copyOf[exit];
        inlined += child.inlined + 1;
        return true;
    }

    /// The copy of a source constant, or `kInvalidNodeRef` when `ref` is not a constant or the slot
    /// of one is not readable. A constant has no producer on either side of the cut, so a half that
    /// reads one writes the value the source holds rather than taking it from the tuple (vmap's
    /// `liftConstant` does the same for its constants). This is the one writer: the reachability
    /// walk and the DATA case both write a constant through it, so the two cannot disagree about
    /// how a constant becomes a node of a half. The value is the source graph's, not this half's:
    /// `materializeBorrowedStaticValue` takes a count of its own for the new slot, so each graph
    /// holding the constant releases a count it owns.
    gc_node_ref_t writeConstant(gc_node_ref_t ref) {
        if (ref >= source->nodeCount()) {
            return rt::kInvalidNodeRef;
        }
        const rt::GCNode *node = source->node(ref);
        if (node == nullptr || node->kind != rt::GCNodeKind::Data) {
            return rt::kInvalidNodeRef;
        }
        const std::span<const slot_t> slots = source->staticSlots();
        const std::ptrdiff_t index          = -static_cast<std::ptrdiff_t>(node->dataIndex);
        if (node->dataIndex >= 0 || index < 0 || static_cast<size_t>(index) >= slots.size()) {
            return rt::kInvalidNodeRef;
        }
        return draft.materializeBorrowedStaticValue(
            slots[static_cast<size_t>(index)],
            node->dataType());
    }

    /// Places a call's arguments on its copy: the ordinary ones as the call's norm inputs and the
    /// context ones as its `with` inputs. `halfInputsOf` is `dataInputsOf`, which is the ordinary
    /// inputs followed by the context ones (`dataInputsOf` above), so a copy that hands that one
    /// list to `setNormInputs` passes the call's `with` argument as an ordinary one -- and a call
    /// the graph names is checked against what the callee declares at run time. For example, on the
    /// composition `vjp((ww) => weighted<ww>(2.0))(3.0)`: `Runtime graph
    /// 'split_of_jvp_of___g_247___forward' has FUNC node 2 passing 1 arguments and 0 'with'
    /// arguments to 'weighted', which takes 1 and 1`.
    void placeCallArguments(
        gc_node_ref_t made, gc_node_ref_t ref, const std::vector<gc_node_ref_t> &placed) {
        size_t withCount = callCarriesOf(*source, ref).size();
        if (withCount > placed.size()) {
            withCount = placed.size();
        }
        const size_t normCount = placed.size() - withCount;
        draft.setNormInputs(made, std::span<const gc_node_ref_t>(placed.data(), normCount));
        draft.setWithInputs(
            made,
            std::span<const gc_node_ref_t>(placed.data() + normCount, withCount));
    }

    /// Whether the cut of the callee the call at `ref` names is in `calleeCuts`: a pair call of
    /// the cut is written as `split`'s forward half of its callee, and the walk of callee cuts
    /// makes that cut only for a callee whose exit is the pair itself. A lifted callee whose exit
    /// is a call's result answers a pair by its signature but its cut is not made, so its call is
    /// the call it is (`pairCallCutInHand` is false).
    bool pairCallCutInHand(gc_node_ref_t ref) const {
        if (calleeCuts == nullptr) {
            return false;
        }
        const auto *callee = calleeOf(ref);
        return callee != nullptr && calleeCuts->find(callee->id()) != calleeCuts->end();
    }

    /// The call at `ref`, which answers the pair, as the value half writes it: a call of `split`'s
    /// forward half of the callee, at the values the caller passes.
    bool
    copyPairCall(gc_node_ref_t ref, const std::vector<gc_node_ref_t> &inputs, SplitGraph &refusal) {
        const rt::GCNode *node = source->node(ref);
        // The callee answers the pair (value, tangent) by its content (`answersAPair`), so
        // the value half answers the call with **`split`'s forward half of that callee**:
        // the same values in, `(result, lin)` out. `lin` is the callee's own linear half,
        // closed over whatever its body reads, so the call site never sees those values --
        // `residualsOf` names `lin` itself for the backward half to call.
        const auto *calleeGraph = calleeOf(ref);
        CutMember nested;
        if (calleeCuts != nullptr && calleeGraph != nullptr) {
            // A callee is the function its id names: the table is keyed by it.
            const auto known = calleeCuts->find(calleeGraph->id());
            if (known != calleeCuts->end()) {
                nested = known->second;
            }
        }
        if (nested.answer == nullptr) {
            return refuseAt(
                refusal,
                source->view(),
                ref,
                "a call to a function that answers the pair",
                "the cut of that callee has not been made here, so the value half has no "
                "forward half of it to call -- a branch or a loop body builds its members "
                "one "
                "at a time, and this call is inside one");
        }
        // A call hands on its callee value alone: the copy answers what the callee's forward half
        // answers, and nothing of what the callee writes to its captures.
        if (nested.forwardClosures > 0) {
            // The forward half is a closure: it closes over the captures' **values** only
            // (`addCapturePorts`), which are the first half of the bind's captures -- the same
            // half `closureCallShapeOf` halves off. The directions are later inputs, bound on the
            // backward half's side; the value half's Bind carries none of them.
            const auto shape = closureCallShapeOf(source->view(), ref);
            // Where the call hands over the captures of the callee's code: a call through a value
            // names them on the bind it carries as its callee; a direct call of the code hands them
            // over as the trailing context arguments (`callPortCount`: the `with` arguments, then
            // the captures). Both are the call's own record of the binding; the reader asks the
            // record, not the shape of the callee.
            const bool directCall = !shape.has_value() && node != nullptr &&
                                    node->kind == rt::GCNodeKind::Func && calleeGraph != nullptr;
            std::vector<gc_node_ref_t> held;
            if (shape.has_value()) {
                for (gc_node_ref_t capture : source->withInputsOf(shape->bind)) {
                    held.push_back(capture);
                }
            } else if (directCall) {
                const std::span<const gc_node_ref_t> with = source->withInputsOf(ref);
                const size_t closureArgs                  = calleeGraph->closureNodes().size();
                const size_t withArgs                     = calleeGraph->withPorts().size();
                if (with.size() != withArgs + closureArgs) {
                    return refuseAt(
                        refusal,
                        source->view(),
                        ref,
                        "a call to a function that answers the pair",
                        "the forward half of that callee closes over captures, and this call does "
                        "not hand them over as the trailing context arguments of its callee's "
                        "code");
                }
                held.assign(with.begin() + static_cast<std::ptrdiff_t>(withArgs), with.end());
            } else {
                return refuseAt(
                    refusal,
                    source->view(),
                    ref,
                    "a call to a function that answers the pair",
                    "the forward half of that callee closes over captures, and this call does not "
                    "name the bind that holds them");
            }
            // The forward half closes over the callee's captures that are not later inputs of the
            // cut (`addCapturePorts`): the call hands over one actual per closure port, in the
            // code's own order, and the forward half's closure ports are those in that order.
            std::vector<gc_node_ref_t> captures;
            {
                const std::span<const gc_node_ref_t> closurePorts =
                    calleeGraph != nullptr ? calleeGraph->closureNodes()
                                           : std::span<const gc_node_ref_t>{};
                for (size_t at = 0; at < closurePorts.size(); ++at) {
                    if (laterInputOf(*calleeGraph, closurePorts[at]) == LaterInput::None) {
                        captures.push_back(at < held.size() ? held[at] : rt::kInvalidNodeRef);
                    }
                }
            }
            if (captures.size() != nested.forwardClosures ||
                std::find(captures.begin(), captures.end(), rt::kInvalidNodeRef) !=
                    captures.end()) {
                return refuseAt(
                    refusal,
                    source->view(),
                    ref,
                    "a call to a function that answers the pair",
                    "the forward half of that callee closes over captures the call does not hand "
                    "over as its closure arguments");
            }
            for (gc_node_ref_t capture : captures) {
                if (!copyHalf(capture, refusal)) {
                    return false;
                }
                if (capture >= copyOf.size() || copyOf[capture] == rt::kInvalidNodeRef) {
                    return refuseAt(
                        refusal,
                        source->view(),
                        ref,
                        "a call to a function that answers the pair",
                        "a capture of the forward half has no copy in the value half");
                }
            }
            std::vector<gc_node_ref_t> madeCaptures;
            madeCaptures.reserve(captures.size());
            for (gc_node_ref_t capture : captures) {
                madeCaptures.push_back(copyOf[capture]);
            }
            if (nested.forwardType == nullptr) {
                return refuseAt(
                    refusal,
                    source->view(),
                    ref,
                    "a call to a function that answers the pair",
                    "the forward half of that callee declares no function type for the bind of its "
                    "captures");
            }
            const gc_node_ref_t bound = draft.addBindNode(
                nested.forwardId,
                nested.forwardType,
                madeCaptures,
                draft.allocateRuntimeSlot(nested.forwardType));
            draft.addDependency(nested.forwardId);
            const gc_node_ref_t made = draft.addCallNode(nested.answer);
            const size_t withCount   = callCarriesOf(*source, ref).size();
            const size_t normCount   = inputs.size() > withCount ? inputs.size() - withCount : 0;
            if (normCount > 0) {
                draft.setNormInputs(made, std::span<const gc_node_ref_t>(inputs.data(), normCount));
            }
            std::vector<gc_node_ref_t> withInputs;
            withInputs.push_back(bound);
            // The captures now travel on the bind; only the code's own `with` arguments stay on the
            // call. A direct call's data list ends with the captures among its context arguments,
            // and those are the ones the bind holds.
            const size_t carried = inputs.size() > normCount
                                       ? inputs.size() - normCount - (directCall ? held.size() : 0)
                                       : 0;
            withInputs.insert(
                withInputs.end(),
                inputs.begin() + static_cast<std::ptrdiff_t>(normCount),
                inputs.begin() + static_cast<std::ptrdiff_t>(normCount + carried));
            draft.setWithInputs(made, withInputs);
            copyOf[ref] = made;
            return true;
        }
        const gc_node_ref_t made = draft.addFuncNode(
            nested.forwardId,
            nested.answer,
            0,
            draft.allocateRuntimeSlot(nested.answer));
        placeCallArguments(made, ref, inputs);
        draft.addDependency(nested.forwardId);
        copyOf[ref] = made;
        return true;
    }

    /// This half's copy of one capture of the member's lifted code. A capture that is one of the
    /// lifted graph's own ports is the argument the answer call passes for it and is copied by the
    /// half's ordinary copy; a capture the lifted body computed is made again from the copies of
    /// the port values it reads, the way the body made it (its constants, operators and rule
    /// calls). `made` is `kInvalidNodeRef`, with `why` set, when the capture cannot be made in this
    /// half.
    bool copyMemberCapture(
        const LiftedMemberCallSite &site, gc_node_ref_t capture,
        std::unordered_map<gc_node_ref_t, gc_node_ref_t> &madeOf, SplitGraph &refusal,
        gc_node_ref_t &made, std::string &why) {
        made = rt::kInvalidNodeRef;
        if (const auto known = madeOf.find(capture); known != madeOf.end()) {
            made = known->second;
            return true;
        }
        const std::vector<gc_node_ref_t> arguments = dataInputsOf(source->view(), site.answer);
        if (const gc_node_ref_t argument =
                memberCallCaptureArgument(*source, site.answer, site, capture, arguments);
            argument != rt::kInvalidNodeRef) {
            if (argument < copyOf.size() && copyOf[argument] == rt::kInvalidNodeRef &&
                !copyHalf(argument, refusal)) {
                return false;
            }
            if (argument >= copyOf.size() || copyOf[argument] == rt::kInvalidNodeRef) {
                why = "the argument the answer call passes for a capture of the member's code has "
                      "no copy in this half";
                return true;
            }
            made            = copyOf[argument];
            madeOf[capture] = made;
            return true;
        }
        const rt::GCNode *node =
            capture < site.lifted->nodeCount() ? site.lifted->node(capture) : nullptr;
        if (node == nullptr || node->dataType() == nullptr) {
            why = "a capture the lifted body computed is not a node of the lifted graph";
            return true;
        }
        std::vector<gc_node_ref_t> inputs;
        for (gc_node_ref_t input : site.lifted->normInputsOf(capture)) {
            gc_node_ref_t madeInput = rt::kInvalidNodeRef;
            if (!copyMemberCapture(site, input, madeOf, refusal, madeInput, why)) {
                return false;
            }
            if (madeInput == rt::kInvalidNodeRef) {
                return true;
            }
            inputs.push_back(madeInput);
        }
        std::vector<gc_node_ref_t> contextInputs;
        for (gc_node_ref_t input : site.lifted->withInputsOf(capture)) {
            gc_node_ref_t madeInput = rt::kInvalidNodeRef;
            if (!copyMemberCapture(site, input, madeOf, refusal, madeInput, why)) {
                return false;
            }
            if (madeInput == rt::kInvalidNodeRef) {
                return true;
            }
            contextInputs.push_back(madeInput);
        }
        switch (node->kind) {
        case rt::GCNodeKind::Data: {
            const std::span<const slot_t> slots = site.lifted->staticSlots();
            const std::ptrdiff_t index          = -static_cast<std::ptrdiff_t>(node->dataIndex);
            if (node->dataIndex >= 0 || index < 0 || static_cast<size_t>(index) >= slots.size()) {
                why = "the value the lifted body computed for a capture is a constant the cut "
                      "cannot read";
                return true;
            }
            made = draft.materializeBorrowedStaticValue(
                slots[static_cast<size_t>(index)],
                node->dataType());
            if (made == rt::kInvalidNodeRef) {
                why = "the constant the lifted body computed for a capture has no slot in this "
                      "half";
                return true;
            }
            break;
        }
        case rt::GCNodeKind::Oper: {
            const auto *body = site.lifted->nodeBodyAs<rt::GCOperBody>(capture);
            if (body == nullptr) {
                why = "the lifted body computes a capture with an operator whose record is not "
                      "readable";
                return true;
            }
            made = draft.addOperNode(node->dataType(), nullptr, body->uri());
            break;
        }
        case rt::GCNodeKind::Func: {
            const rt::GCGraph *callee = calleeGraphOf(*site.lifted, program, capture);
            if (callee == nullptr) {
                why = "the lifted body computes a capture by a call whose callee is not readable";
                return true;
            }
            made = draft.addFuncNode(
                callee->id(),
                node->dataType(),
                0,
                draft.allocateRuntimeSlot(node->dataType()));
            draft.addDependency(callee->id());
            break;
        }
        case rt::GCNodeKind::Call: {
            // The lifted body computed the capture by applying a value -- an operator, or a
            // function the graph names -- at its arguments: make the same application from the
            // copies this half holds of the callee (the call's first context input) and the
            // arguments. A capture a lifted body computes can be such a call: the residual the
            // lifted forward half hands its backward member (the split's answer, a value the
            // forward computed and the backward half was closed over) is one, and without it the
            // backward half's closure cannot be bound on this side.
            if (contextInputs.empty()) {
                why = "the lifted body computes a capture by a call that names no callee";
                return true;
            }
            const auto *callBody = site.lifted->nodeBodyAs<rt::GCCallBody>(capture);
            made = callBody != nullptr ? draft.addCallNode(node->dataType(), *callBody)
                                       : draft.addCallNode(node->dataType());
            if (made == rt::kInvalidNodeRef) {
                why = "the lifted body computes a capture by a call the cut cannot add";
                return true;
            }
            break;
        }
        default:
            why = "the lifted body computes a capture with a node the cut cannot copy";
            return true;
        }
        if (!inputs.empty()) {
            draft.setNormInputs(made, std::span<const gc_node_ref_t>(inputs.data(), inputs.size()));
        }
        if (!contextInputs.empty()) {
            draft.setWithInputs(
                made,
                std::span<const gc_node_ref_t>(contextInputs.data(), contextInputs.size()));
        }
        madeOf[capture] = made;
        return true;
    }

    /// The value half's copy of a call through a function member of a lifted answer: a call of the
    /// **forward half** of the cut of the member's lifted code with its captures as parameters,
    /// at the call's value arguments and then the values the answer call gives the captures. The
    /// answer is `(result, lin)` like any cut pair; the backward half calls `lin` at the call's
    /// tangents and the captures' directions.
    bool copyMemberPairCall(
        gc_node_ref_t ref, const std::vector<gc_node_ref_t> &inputs,
        const LiftedMemberCallSite &site, SplitGraph &refusal) {
        CutMember nested;
        const rt::GCGraph *params =
            site.code != nullptr ? closureCodeAsParams(program, site.code->id()) : nullptr;
        if (params != nullptr && calleeCuts != nullptr) {
            const auto known = calleeCuts->find(params->id());
            if (known != calleeCuts->end()) {
                nested = known->second;
            }
        }
        if (nested.answer == nullptr) {
            return refuseAt(
                refusal,
                source->view(),
                ref,
                "a call through a function member of a lifted answer",
                "the cut of the member's lifted code has not been made here, so the value half "
                "has no forward half of it to call");
        }
        // The call's value arguments, then the captures the member's code closes over. When the
        // member's bind holds the captures, the call itself is the lifted call: its first arguments
        // are the argument values and the rest of the values the cut expects are the bind's value
        // captures. Taking every value port from the call would hand the call's tangent arguments
        // to the cut as if they were captures (a call of a lifted closure passes its tangents, not
        // the captures its bind holds). `valueCaptures` is how many the code's closure carries and
        // `expected` is the signature of the cut's forward half, so the argument values are the
        // rest.
        // The cut of the member's code is `split` of `closureCodeAsParams(site.code)`: its
        // forward half takes the values of that code's parameters and its captures, which is the
        // first half of the declares-parameters signature. `program->graph(nested.forwardId)` may
        // not hold the half yet (it lives in the cut's own program), so the signature is read from
        // the graph the cut was built over, which is in hand here.
        const size_t expected = params != nullptr && params->funcType() != nullptr
                                    ? params->funcType()->normTypesCount() / 2
                                    : 0;
        const size_t valueCaptures =
            site.code != nullptr ? site.code->closureNodes().size() / 2 : 0;
        const bool capturesFromBind = valueCaptures > 0 && expected > valueCaptures;
        std::vector<gc_node_ref_t> placed;
        std::vector<size_t> ports;
        if (capturesFromBind) {
            const size_t argumentValues = expected - valueCaptures;
            for (size_t i = 0; i < argumentValues && i < inputs.size(); ++i) {
                placed.push_back(inputs[i]);
            }
        } else {
            ports = valuePortsOf(callValueSignatureOf(source->view(), ref));
            for (size_t port : ports) {
                if (port < inputs.size()) {
                    placed.push_back(inputs[port]);
                }
            }
        }
        const std::vector<gc_node_ref_t> answerArgs = dataInputsOf(source->view(), site.answer);
        if (!capturesFromBind) {
            ports = valuePortsOf(callValueSignatureOf(source->view(), site.answer));
        }
        if (!capturesFromBind && !ports.empty()) {
            // The answer call passes the captures at its own value ports.
            for (size_t port : ports) {
                if (port >= answerArgs.size()) {
                    break;
                }
                const gc_node_ref_t argument = answerArgs[port];
                if (argument < copyOf.size() && copyOf[argument] == rt::kInvalidNodeRef &&
                    !copyHalf(argument, refusal)) {
                    return false;
                }
                if (argument >= copyOf.size() || copyOf[argument] == rt::kInvalidNodeRef) {
                    return refuseAt(
                        refusal,
                        source->view(),
                        ref,
                        "a call through a function member of a lifted answer",
                        "the value the answer call passes for a capture of the member has no copy "
                        "in the value half");
                }
                placed.push_back(copyOf[argument]);
            }
        } else {
            // The answer call goes through the lifted closure the lift made where the call stands:
            // the member's code closes over the captures of the lifted answer's bind, and the
            // answer call's arguments carry the ones that are the lifted graph's ports. A capture
            // the lifted body computed is made again here from those arguments -- the value half
            // makes the value captures, the backward half the directions.
            std::vector<gc_node_ref_t> captures;
            std::string why;
            const bool gotCaptures =
                memberCallCaptures(*source, program, site.answer, site, captures, why);
            if (!gotCaptures) {
                return refuseAt(
                    refusal,
                    source->view(),
                    ref,
                    "a call through a function member of a lifted answer",
                    why.empty() ? "the captures the member's code closes over are not readable "
                                  "where the call stands"
                                : why);
            }
            const size_t valueCaptures = site.code->closureNodes().size() / 2;
            std::unordered_map<gc_node_ref_t, gc_node_ref_t> madeCaptures;
            for (size_t i = 0; i < valueCaptures && i < captures.size(); ++i) {
                gc_node_ref_t madeCapture = rt::kInvalidNodeRef;
                if (!copyMemberCapture(
                        site,
                        captures[i],
                        madeCaptures,
                        refusal,
                        madeCapture,
                        why)) {
                    return false;
                }
                if (madeCapture == rt::kInvalidNodeRef) {
                    return refuseAt(
                        refusal,
                        source->view(),
                        ref,
                        "a call through a function member of a lifted answer",
                        why.empty() ? "a capture of the member's code has no copy in the value half"
                                    : why);
                }
                placed.push_back(madeCapture);
            }
        }
        // The forward half's closure is what its cut declared (`addCapturePorts`, asked of the
        // captures that are not later inputs). The member's code is cut as `closureCodeAsParams`,
        // whose closure is the captures' directions -- later inputs -- so the forward half closes
        // over nothing and the value half binds nothing. A forward half that did close over
        // captures would be a shape this call cannot bind: refused by name.
        const size_t forwardClosures = params != nullptr ? nested.forwardClosures : 0;
        if (forwardClosures > 0) {
            return refuseAt(
                refusal,
                source->view(),
                ref,
                "a call through a function member of a lifted answer",
                "the forward half of the member's cut closes over captures the call cannot bind");
        }
        const gc_node_ref_t made = draft.addFuncNode(
            nested.forwardId,
            nested.answer,
            0,
            draft.allocateRuntimeSlot(nested.answer));
        draft.setNormInputs(made, placed);
        draft.addDependency(nested.forwardId);
        copyOf[ref] = made;
        return true;
    }

    /// The copy of one source node, its inputs already copied. The kinds below are the tier the
    /// plumbing copies; every other kind is refused at the node.
    bool makeCopy(gc_node_ref_t ref, SplitGraph &refusal) {
        if (crossesCut(ref)) {
            const size_t at = residualIndexOf->at(ref);
            if (residuals != nullptr && at < residuals->size() && (*residuals)[at].linearHalf) {
                // The call itself is the residual, not a value of it: what crosses the cut is
                // `lin_g`, which the forward half read as the second component of what its call
                // answered. A reader that wants the pair whole wants something neither half has.
                return refuseAt(
                    refusal,
                    source->view(),
                    ref,
                    "the pair a call answers",
                    "the backward half reads the pair itself, and what crosses the cut is only the "
                    "linear half of it -- the second half of a call reads `lin` and calls it on "
                    "the "
                    "tangents, it does not read the value and the tangent together");
            }
            const gc_node_ref_t accs = projectResidual(at, refusal);
            if (accs == rt::kInvalidNodeRef) {
                return false;
            }
            copyOf[ref] = accs;
            return true;
        }
        const rt::GCNode *node = source->node(ref);
        if (node == nullptr) {
            return refuseAt(
                refusal,
                source->view(),
                ref,
                "a node",
                "the node is not a node of the graph");
        }
        if (branchHook && nodeOperatorOf(*source, ref) == NodeOperator::Access &&
            !branchPairs.empty()) {
            bool answered = false;
            copyMixedRead(ref, answered);
            if (answered) {
                return true;
            }
        }
        // The tangent half of a branch's pair: the branch is built by the hook, and the half of the
        // pair this half keeps is the branch itself (its Join answers the tangent alone).
        if (tangent && branchHook && nodeOperatorOf(*source, ref) == NodeOperator::Access) {
            const std::optional<MemberRead> read = memberReadOf(*source, ref);
            const std::span<const gc_node_ref_t> in = source->normInputsOf(ref);
            if (read.has_value() && read->kind == rt::MemberKind::TupleIndex && read->place == 1 &&
                in.size() == 1 && source->view().isBranchValue(in.front()) &&
                copyOf[in.front()] != rt::kInvalidNodeRef) {
                copyOf[ref] = copyOf[in.front()];
                return true;
            }
        }
        // The effect runs (control, order, sync) are not data: a node that has one stands in a
        // block or on a chain, and copying its values without its place would move a statement.
        // Refused by name, never dropped. The value half is the side that runs the body, so it
        // carries the statements with their edges (`wireStatementEdges`); the backward half is a
        // linear map that runs no statement, and a statement it was asked to copy is refused.
        if (tangent && waitsOnAStatement(*source, ref)) {
            return refuseAt(
                refusal,
                source->view(),
                ref,
                "a node on an effect edge",
                "the backward half copies the data ports of a straight-line body and runs no "
                "statement; the control, order and sync edges are a later tier");
        }
        // A branch and a loop are refused here, before their inputs are asked for. A loop's inputs
        // are the body's yield -- a node of another region -- and the round counter it writes into
        // a port that is nobody's parameter, so asking for them first answers "an operand of the
        // node is not reachable from the half's exit" (or, deeper, "a port") about a graph whose
        // answer is "a loop". The answer is the same either way; only the sentence is not
        // (measured: jvp of a loop of two states).
        switch (node->kind) {
        case rt::GCNodeKind::Pick:
            if (branchHook && source->view().isBranchValue(ref)) {
                return branchHook(ref, refusal);
            }
            // The word is the kind's (`node_kind.h`, `displayName`); the dispatch above and below
            // stays the kind's own, because what the half copies is decided per kind.
            return refuseAt(
                refusal,
                source->view(),
                ref,
                std::string("a ") + rt::kindFactsOf(node->kind).displayName,
                "the plumbing copies straight-line bodies");
        case rt::GCNodeKind::Loop:
            // A loop the cut can copy is one the exit reads through its two projections:
            // `exitShapeOf` answers that shape, records the pair of `TupleIndex` reads and seeds
            // each half with its own value for the component it reads, so the walk stops at the
            // projection and the cell is never entered. A loop reached here is on the chain the
            // exit reads without that pairing -- read whole, or from one side only -- and a loop
            // cell is not a value: its inputs are the body's yield, a node of another region, and
            // the round counter it writes into a port that is nobody's parameter. Copying it means
            // copying a body region.
            return refuseAt(
                refusal,
                source->view(),
                ref,
                std::string("a ") + rt::kindFactsOf(node->kind).displayName,
                "this loop is on the chain the exit reads and neither half has a value for it: the "
                "cut "
                "copies a loop where the exit reads its two components through one projection "
                "each, and "
                "here the half would have to copy a body region");
        default:
            break;
        }
        // Every input must be available: either copied already, or one of the values that cross the
        // cut, which this half takes out of the residual tuple at its place in the list. A graph
        // the walk could not finish (a cycle, a reference that is not a node) is a refusal, not a
        // node with a hole in its inputs.
        std::vector<gc_node_ref_t> inputs;
        const std::vector<gc_node_ref_t> namedInputs = halfInputsOf(ref);
        for (gc_node_ref_t input : namedInputs) {
            // A constant has no producer, so either half can write it again: a half that reads one
            // takes it as available rather than as an operand that failed to arrive. Without this
            // the answer would turn on where a literal sits and not on what the half computes -- a
            // constant on a value operand is a value like any other, so a body whose only
            // peculiarity is a bare constant there cuts like any other body. A constant whose slot
            // this build cannot read is not written here, and the operand then fails to arrive.
            if (input < source->nodeCount() && copyOf[input] == rt::kInvalidNodeRef) {
                const gc_node_ref_t written = writeConstant(input);
                if (written != rt::kInvalidNodeRef) {
                    copyOf[input] = written;
                }
            }
            if (input < source->nodeCount() && copyOf[input] == rt::kInvalidNodeRef &&
                crossesCut(input)) {
                const gc_node_ref_t accs = projectResidual(residualIndexOf->at(input), refusal);
                if (accs == rt::kInvalidNodeRef) {
                    return false;
                }
                copyOf[input] = accs;
            }
            if (input >= source->nodeCount() || copyOf[input] == rt::kInvalidNodeRef) {
                // The operand that failed to arrive is the answer: the walk could not finish the
                // graph (a cycle, a reference that is not a node), which no graph a builder makes
                // holds. A construct a half leaves out is refused before this line -- at the node
                // (`copyHalf`'s refused-at-node rule, `makeCopy`'s cases) -- so this sentence names
                // the kind of the operand whose producer never got copied, when there is one. The
                // word is the kind's display word (`halfAbsentWordOf` above); a kind the table
                // prints no word for keeps the generic sentence below.
                const rt::GCNode *absent =
                    input < source->nodeCount() ? source->node(input) : nullptr;
                const std::string_view word = halfAbsentWordOf(absent);
                if (!word.empty()) {
                    return refuseAt(
                        refusal,
                        source->view(),
                        ref,
                        std::string("a node reading a ") + std::string(word),
                        std::string("the ") + std::string(word) +
                            " is not part of this half, so the operand it gives is not reachable");
                }
                return refuseAt(
                    refusal,
                    source->view(),
                    ref,
                    "a node whose input was not copied",
                    "the node its operand comes from is not part of this half, so the operand is "
                    "not reachable");
            }
            inputs.push_back(copyOf[input]);
        }
        // A lifted function value the forward half reads is answered as the source-world value it
        // is the lift of (`copySourceWorldFunction`); what that value is computed from is what
        // `halfInputsOf` named for it, and the loop above copied it. A node that is no lifted
        // function value is copied by the cases below, as it stands.
        if (!tangent) {
            if (const std::optional<bool> answered =
                    copySourceWorldFunction(ref, node, inputs, refusal);
                answered.has_value()) {
                return *answered;
            }
        }
        // The four families read as ordinary operators are cases by operator; every other
        // kind is a case by its kind (`node_operator.h`).
        if (node->kind == rt::GCNodeKind::Bind) {
            // The copy binds the same graph over the copied captures.
            const GraphId target =
                calleeOf(ref) != nullptr ? calleeOf(ref)->id() : rt::kInvalidGraphId;
            if (!rt::isValid(target)) {
                return refuseAt(
                    refusal,
                    source->view(),
                    ref,
                    "a bind",
                    "the node names no graph to close over the captures");
            }
            copyOf[ref] = draft.addBindNode(target, node->dataType(), inputs);
            draft.addDependency(target);
            return true;
        }
        const NodeCase nodeCase = nodeCaseOf(*source, ref);
        switch (nodeCase) {
        case NodeCase::Port: {
            // A `with` parameter is a value the caller supplies, not a component of a pair: this
            // half made a port of its own for it, and the read is that port.
            const auto with = withPortOf.find(ref);
            if (with != withPortOf.end()) {
                copyOf[ref] = with->second;
                return true;
            }
            const auto at = portIndex.find(ref);
            if (!tangent) {
                const auto captured = capturePortOf.find(ref);
                if (captured != capturePortOf.end()) {
                    copyOf[ref] = captured->second;
                    return true;
                }
            }
            if (at == portIndex.end()) {
                // A value the body captured from where it was written: the half declared a port
                // for it out of the source's closure (`addCapturePorts`), and the read is that
                // port. The value comes in with the function value, not as an argument.
                const auto captured = capturePortOf.find(ref);
                if (captured != capturePortOf.end()) {
                    copyOf[ref] = captured->second;
                    return true;
                }
                // A direction of a moved closure's captures that is no tangent port of this
                // function (a capture the lift computed): a later input (`laterInputOf`), so the
                // forward half declared no port for it and takes none now. Refused by name.
                size_t laterAt = 0;
                if (!tangent &&
                    laterInputOf(*source, ref, &laterAt) == LaterInput::CaptureDirection) {
                    return refuseAt(
                        refusal,
                        source->view(),
                        ref,
                        "a capture's direction",
                        "the value half reads the direction of capture " + std::to_string(laterAt) +
                            ", which only the backward half takes");
                }
                if (tangent &&
                    laterInputOf(*source, ref, &laterAt) == LaterInput::CaptureDirection) {
                    return refuseAt(
                        refusal,
                        source->view(),
                        ref,
                        "a capture's direction",
                        "the backward half reads the direction of capture " +
                            std::to_string(laterAt) +
                            ", and it is not one of the values the cut carries");
                }

                return refuseAt(
                    refusal,
                    source->view(),
                    ref,
                    "a port",
                    "the port (node " + std::to_string(ref) + ", " +
                        (tangent ? "backward" : "forward") + " half, " +
                        (crossesCut(ref) ? "a residual" : "not a residual") +
                        ") is not a parameter of the graph, so neither half takes it");
            }
            const size_t index = at->second;
            if (portOf[index] != rt::kInvalidNodeRef) {
                copyOf[ref] = portOf[index];
                return true;
            }
            // A parameter is a pair and this half takes the other component. The forward half does
            // not take tangents or a capture's direction: both are later inputs (`laterInputOf`),
            // the second half of the signature or of the closure's capture layout. A value the
            // backward half needs is a residual -- a parameter's value is one like any other -- and
            // `makeCopy` takes those out of the tuple before it gets here, so a parameter port
            // that reaches this point is one the cut does not carry.
            if (!tangent) {
                size_t laterAt = 0;
                if (laterInputOf(*source, ref, &laterAt) == LaterInput::CaptureDirection) {
                    return refuseAt(
                        refusal,
                        source->view(),
                        ref,
                        "a capture's direction",
                        "the value half reads the direction of capture " + std::to_string(laterAt) +
                            ", which only the backward half takes");
                }
                const auto [parameter, isTangent] = parameterOfPort(source->funcType(), index);
                // The value half reads a port of the second half of the signature it was built
                // from. That half is the parameter law's tangents -- and, in a closure code's
                // regrouped signature (`closureCodeAsParams`), the captures' directions beside
                // them. Not every slot there is a tangent of a parameter: a discrete capture's
                // direction is its own type at zero and a function's is `()`. The refusal says
                // which slot it is rather than calling every slot a tangent.
                return refuseAt(
                    refusal,
                    source->view(),
                    ref,
                    "a parameter port",
                    isTangent
                        ? "the value half reads the tangent of parameter " +
                              std::to_string(parameter) + ", which the forward half does not take"
                        : "the value half reads the value of parameter " +
                              std::to_string(parameter) + ", which its ports do not carry");
            }
            return refuseAt(
                refusal,
                source->view(),
                ref,
                "a parameter",
                "the backward half reads the value of parameter " +
                    std::to_string(parameterOfPort(source->funcType(), index).first) +
                    ", and it is not one of the values the cut carries");
        }
        // What the refusal above states is the invariant this cut keeps: the tangent half reads
        // only values that cross the cut -- the ones `residualsOf` listed -- plus what the tangent
        // half itself computes from them. A parameter's value is one of the former whenever the
        // tangent half reads it: `residualsOf` asks the tangent side's own walk what it reads, not
        // which parameter index a port belongs to, and it keeps a parameter's value port on the
        // same terms it keeps a computed value (the rule does not split by type: everything the
        // later half reads is a residual). That is also why the refusal is not
        // reachable today: a parameter value the backward half reads is in the residual list before
        // this walk runs, so `makeCopy` answers it from the tuple (`crossesCut`, above) and never
        // arrives here.
        //
        // It is kept, deliberately, and not replaced by an assertion: 对 > 明确拒绝 > 错数 > 崩 is
        // the order, and an assertion here would turn a refusal into the worst of the four. Its
        // being unreachable in the shapes tried is a reading and not a proof: no case in the tree
        // pins this message, and no shape found so far reaches it. Zero entries and unreachable are
        // two different conclusions, and counting must not stand in for proving. If it is ever
        // *proved* unreachable for every input, delete this refusal and demote the invariant above
        // to a comment -- do not delete it on the strength of a count. Never delete it while it is
        // the only refusal standing between this walk and a half that reads a value nothing
        // carries.
        case NodeCase::Data: {
            // A constant stands for the same value in the copy; `writeConstant` is that writer, so
            // the DATA case and the reachability walk write it the same way. A constant whose slot
            // is not readable has no copy.
            const gc_node_ref_t written = writeConstant(ref);
            if (written == rt::kInvalidNodeRef) {
                return refuseAt(
                    refusal,
                    source->view(),
                    ref,
                    "a constant",
                    "the slot of the constant is not readable");
            }
            copyOf[ref] = written;
            return true;
        }
        // A conversion and a copy are operators the front end calls by their own records: their
        // operands are copied like any other operator's.
        case NodeCase::Cast:
        case NodeCase::Copy:
        case NodeCase::Oper: {
            // The inputs arrive as one list in port order -- the ordinary ones and then the context
            // ones (`halfInputsOf` is `dataInputsOf`) -- so they are placed back on the copy the
            // way they were found: a member read's place, an `append`'s value or a `softmax<1>`'s
            // axis handed to `setNormInputs` would be an ordinary operand of a different call.
            const auto *body         = source->nodeBodyAs<rt::GCOperBody>(ref);
            const gc_node_ref_t made = draft.addOperNode(node->dataType(), nullptr, body->uri());
            placeCallArguments(made, ref, inputs);
            copyOf[ref] = made;
            return true;
        }
        case NodeCase::Fill: {
            // The copy keeps the construction's own payload: the slot list is what says which
            // member each value fills, and a call's operands already are that list
            // (`fillPayloadOf`).
            const auto body = fillPayloadOf(*source, ref);
            if (!body) {
                return refuseAt(
                    refusal,
                    source->view(),
                    ref,
                    "a construction",
                    "the node builds a value and its payload says neither which slots its values "
                    "fill nor what it hands the template");
            }
            // The copy keeps the construction's own slot list; its operands are the copied
            // template and then one copied value per entry of the list.
            if (inputs.size() < 1 + body->values.size()) {
                return refuseAt(
                    refusal,
                    source->view(),
                    ref,
                    "a construction",
                    "an operand of the construction is not reachable from the half's exit");
            }
            copyOf[ref] = draft.addConstruction(
                node->dataType(),
                inputs.front(),
                std::span<const gc_node_ref_t>(inputs.data() + 1, body->values.size()),
                body->slots);
            return true;
        }
        case NodeCase::Gate: {
            // A gate forwards its **first** input; every input after it is a statement the gate
            // waits on (`camel/runtime/graph.h`). The value is what a reader of the gate reads, and
            // it is what this half copies.
            //
            // The waits are refused here rather than dropped: a half that copied the value and left
            // the waits behind would stop the body's prints from running at all, and one that
            // copied the waits without their place on a chain would run them at a point nobody
            // wrote. Carrying the effect skeleton across the cut is a tier of its own -- until it
            // exists, this is a refusal and not a silent wrong answer (a cut that read the gate's
            // last input as the value would place a print where the result should be).
            //
            // The answer is named and held here, not viewed: `gateWaitsOf` answers with a vector by
            // value (`camel/runtime/graph.h`), so a `std::span` over it would be a view of a
            // temporary destroyed at the end of the declaration -- `.empty()` alone would still
            // read the span's own size and say nothing, and the first reader of an element would
            // read freed memory.
            const std::vector<gc_node_ref_t> waits = gateWaitsOf(*source, ref);
            if (waits.empty() && !tangent && waitsOnAStatement(*source, ref)) {
                // A gate that waits on statements only (control, order or sync edges): the value
                // half keeps it as a gate over the copied value, and `wireStatementEdges` places
                // the statements it waits on.
                const gc_node_ref_t gate = draft.addGateNode(
                    node->dataType(),
                    draft.allocateRuntimeSlot(node->dataType()));
                draft.setNormInputs(gate, std::span<const gc_node_ref_t>(inputs.data(), 1));
                copyOf[ref] = gate;
                return true;
            }
            if (!waits.empty()) {
                return refuseAt(
                    refusal,
                    source->view(),
                    ref,
                    "a gate that waits on a statement",
                    "the gate forwards its value and waits on the statements written beside it, "
                    "and "
                    "the cut does not carry a statement across yet: a half would either drop the "
                    "print or run it where it was not written");
            }
            const gc_node_ref_t forwarded = valueBehindGates(*source, ref);
            if (forwarded == rt::kInvalidNodeRef) {
                return refuseAt(
                    refusal,
                    source->view(),
                    ref,
                    "a gate",
                    "the gate forwards no value, so there is nothing for this half to read");
            }
            copyOf[ref] = inputs.front();
            return true;
        }
        case NodeCase::Call: {
            // A call through a closure the lift made over values that move: a call of the closure's
            // code with the captures as parameters, so it is cut like the call of any callee that
            // answers the pair (`calleeGraphOf` reads the code with its captures regrouped).
            if (closureCallShapeOf(source->view(), ref).has_value()) {
                // A closure call is the callee's cut: its code answers the pair by its content, or
                // -- for a lifted code whose exit is a call's result -- by its signature, where the
                // cut is in hand. A code whose cut the walk did not make is refused here, as any
                // closure call whose code does not answer the pair is.
                if (tangent || !answersAPairAt(*source, program, ref) ||
                    (!answersAPairAt(*source, program, ref, /*acceptLiftedCallExit=*/false) &&
                     !pairCallCutInHand(ref))) {
                    return refuseAt(
                        refusal,
                        source->view(),
                        ref,
                        "a call through a closure",
                        "the code of the closure does not answer the pair, or the backward half "
                        "reads the call itself and not the linear half of it");
                }
                return copyPairCall(ref, inputs, refusal);
            }
            // A rule's right side reaches the transform as a call: the operands are its ordinary
            // inputs and the rule's own graph is the function value on its context port (`jvp.cpp`
            // builds exactly that shape). The callee is a graph of the program and is not copied,
            // so the call is the same call with its inputs placed on this half's side of the cut.
            //
            // A call through a value whose **signature answers the pair** is the other shape: the
            // value is a lifted function (it came from `jvp(v)`), so the value half cannot call it
            // -- it takes the tangents too -- and the call it places is `split(v)`, the forward
            // half of whatever cut that value turns out to have: the forward half
            // calls `split(v)`, and the backward half hands the cotangent to the `lin` it returns.
            // Which graph `v` is is asked at run time by the operator, never read here. The answer
            // is `(result, lin)`, and the tangent the source read is the second half's call of that
            // `lin` (`residualsOf` carries it as the call's linear half).
            if (!tangent && answersAPairByValueAt(source->view(), ref)) {
                camel::core::type::FunctionType *valueType =
                    callValueSignatureOf(source->view(), ref);
                FunctionType *splitType =
                    valueType != nullptr ? splitOperatorType(valueType) : nullptr;
                const size_t withCount = source->withInputsOf(ref).size();
                if (splitType == nullptr || withCount == 0 || withCount > inputs.size()) {
                    return refuseAt(
                        refusal,
                        source->view(),
                        ref,
                        "a call through a function value",
                        "the value's signature has no halves and no `split` of it to call, or the "
                        "call passes no value for the place its callee stands in");
                }
                const size_t values      = inputs.size() - withCount;
                const SplitHalves halves = splitHalvesOf(valueType);
                // What the `transforms:split` node answers: the forward half itself, whose type is
                // the value the operator hands on (`halves.pair`, the forward half with the
                // source's resources). Not the operator's own signature `(f: F) => forward`: that
                // is the type of the *value* `split` stands for before it is applied, and a node
                // carrying it would tell a reader (the effect analysis, the run-time call) that the
                // value it builds is the operator instead of the half the cut is about to call.
                Type *splitAnswer = halves.forward;
                if (halves.forward == nullptr) {
                    return refuseAt(
                        refusal,
                        source->view(),
                        ref,
                        "a call through a function value",
                        "the value's signature has no forward half, so the call has no value to "
                        "answer with");
                }
                std::vector<gc_node_ref_t> placed = inputs;
                // The member's lifted code is at hand where the cut runs: the call is the call of
                // the cut of that code, its forward half at the call's value arguments and the
                // values the answer call passes for the captures.
                //
                // A member whose lifted code the cut cannot read where the call stands is answered
                // in the value half the way every other call through a lifted function value is:
                // the value half holds the un-lifted function or, for a capture port typed
                // `Lift<F>`, the lifted closure itself, and the call it places is the forward half
                // of `split` of the value at the call's value arguments. The closure is its own cut
                // there: its captures and their directions travel the way `split` of that value
                // carries them. Its linear half is the residual the backward half calls at the
                // call's tangents; the backward half does not build the lifted answer again.
                if (const LiftedMemberCallSite memberSite = memberSiteOf(ref);
                    memberSite.code != nullptr) {
                    return copyMemberPairCall(ref, inputs, memberSite, refusal);
                }
                // The half runs in the source world, where the callee can be the plain function
                // value the source holds (a parameter of the source function, an un-lifted
                // function member of an answer) while the source call read it lifted. The cut
                // then splits the run-time lift of that value: `jvp(v)` is the one operator that
                // answers the lift of a value whose graph is not known here, and `split` of it is
                // the cut of the value the lift would have made.
                Type *const copiedCalleeType =
                    draft.header(placed[values]) != nullptr
                        ? const_cast<Type *>(draft.header(placed[values])->dataType)
                        : nullptr;
                const bool sourceCalleeLifted =
                    valueType != nullptr && valueType->code() == TypeCode::Function &&
                    isLiftedCalleeType(tt::as_ptr<FunctionType>(valueType));
                const bool copiedCalleeLifted =
                    copiedCalleeType != nullptr && copiedCalleeType->code() == TypeCode::Function &&
                    isLiftedCalleeType(
                        tt::as_ptr<FunctionType>(const_cast<Type *>(copiedCalleeType)));
                if (sourceCalleeLifted && copiedCalleeType != nullptr &&
                    copiedCalleeType->code() == TypeCode::Function && !copiedCalleeLifted) {
                    Type *const liftedCalleeType =
                        liftedValueTypeOf(const_cast<Type *>(copiedCalleeType));
                    if (liftedCalleeType == nullptr ||
                        liftedCalleeType->code() != TypeCode::Function) {
                        return refuseAt(
                            refusal,
                            source->view(),
                            ref,
                            "a call through a function value",
                            "the function the call reads is a value whose lift has no type here, "
                            "so the cut of the call has no code to read");
                    }
                    const gc_node_ref_t liftedCallee =
                        draft.addOperNode(liftedCalleeType, nullptr, "transforms:jvp");
                    draft.setNormInputs(
                        liftedCallee,
                        std::span<const gc_node_ref_t>(&placed[values], size_t(1)));
                    placed[values] = liftedCallee;
                    const SplitHalves liftedHalves = splitHalvesOf(
                        tt::as_ptr<FunctionType>(const_cast<Type *>(liftedCalleeType)));
                    splitType = splitOperatorType(
                        tt::as_ptr<FunctionType>(const_cast<Type *>(liftedCalleeType)));
                    if (splitType == nullptr || liftedHalves.forward == nullptr) {
                        return refuseAt(
                            refusal,
                            source->view(),
                            ref,
                            "a call through a function value",
                            "the lift of the function the call reads has no `split` to call");
                    }
                    splitAnswer = liftedHalves.forward;
                }
                const gc_node_ref_t splitValue =
                    draft.addOperNode(splitAnswer, nullptr, "transforms:split");
                draft.setNormInputs(
                    splitValue,
                    std::span<const gc_node_ref_t>(&placed[values], size_t(1)));
                placed[values]           = splitValue;
                const gc_node_ref_t made = draft.addCallNode(halves.forward->exitType());
                placeCallArguments(made, ref, placed);
                copyOf[ref] = made;
                return true;
            }
            const auto *body         = source->nodeBodyAs<rt::GCCallBody>(ref);
            const gc_node_ref_t made = body != nullptr ? draft.addCallNode(node->dataType(), *body)
                                                       : draft.addCallNode(node->dataType());
            const size_t normCount   = source->normInputsOf(ref).size();
            if (normCount > 0) {
                draft.setNormInputs(made, std::span<const gc_node_ref_t>(inputs.data(), normCount));
            }
            if (inputs.size() > normCount) {
                draft.setWithInputs(
                    made,
                    std::span<const gc_node_ref_t>(
                        inputs.data() + normCount,
                        inputs.size() - normCount));
            }
            copyOf[ref] = made;
            return true;
        }
        case NodeCase::Func: {
            // A call to a named function, which is the shape a rule reaches a half in now that
            // `reinterp` expands a rule's right side at the match site (`jvp.cpp`): what was a call
            // through a function value is a call the graph names. The callee is a graph of the
            // program and not a value on either side of the cut, so the copy names the same graph
            // and the call's inputs are placed on this half's side.
            const GraphId callee =
                calleeOf(ref) != nullptr ? calleeOf(ref)->id() : rt::kInvalidGraphId;
            if (!rt::isValid(callee)) {
                return refuseAt(
                    refusal,
                    source->view(),
                    ref,
                    "a call to a named function",
                    "the node names no callee graph, so there is no function to call");
            }
            if (inlineCallees && source->withInputsOf(ref).empty() && inlineCall(ref, inputs)) {
                return true;
            }
            // A call of a callee whose cut is in hand -- the pair by its content, or a lifted
            // callee whose exit is a call's result and whose cut the walk made -- is the callee's
            // forward half on the value half. A lifted callee whose exit is a call's result and
            // whose cut is not in hand answers a pair by its signature only: the call is copied as
            // the call it is below, and the value half reads the first component of its answer.
            if (!tangent && answersAPairAt(*source, program, ref) &&
                (answersAPairAt(*source, program, ref, /*acceptLiftedCallExit=*/false) ||
                 pairCallCutInHand(ref))) {
                return copyPairCall(ref, inputs, refusal);
            }
            // A call is copied as the same call: its callee and its arguments. What says which
            // arguments are tangents is the callee's own lifted label (`Jvp<F, m>` /
            // `JvpTangent<F, T, m>`), which both halves read through `liftedCallLayoutOf`; the
            // call node carries no split of its own.
            const gc_node_ref_t made = draft.addFuncNode(
                callee,
                node->dataType(),
                0,
                draft.allocateRuntimeSlot(node->dataType()));
            placeCallArguments(made, ref, inputs);
            draft.addDependency(callee);
            copyOf[ref] = made;
            return true;
        }
        case NodeCase::Access: {
            if (const gc_node_ref_t member = constructionMemberOf(ref);
                member != rt::kInvalidNodeRef && member < copyOf.size()) {
                if (copyOf[member] == rt::kInvalidNodeRef && !copyHalf(member, refusal)) {
                    return false;
                }
                copyOf[ref] = copyOf[member];
                return true;
            }
            // A component of the pair a call answers. On the value half the call in hand answers
            // `(result, lin)`, so component 0 is the value the source's call computed and component
            // 1 is the linear half -- a function value, not the source's tangent. On the backward
            // half a read of component 1 is **the call of that linear half**: one indirect call, on
            // the tangents the source call passed, and the call site never sees what the callee's
            // body reads.
            const std::optional<MemberRead> read   = memberReadOf(*source, ref);
            const std::vector<gc_node_ref_t> reads = dataInputsOf(source->view(), ref);
            if (!read.has_value() || reads.empty()) {
                return refuseAt(
                    refusal,
                    source->view(),
                    ref,
                    "an access node",
                    "the node reads no input, so the half has nothing to project");
            }
            // A member of a **struct** is read by name (`qq.a`, `MemberKind::StructKey`) and a
            // member of a tuple by place (`qq.0`, `MemberKind::TupleIndex`). The draft writes both
            // forms
            // (`addMemberReadNode(type, key)` and `addMemberReadNode(type, index)`), and the copy
            // says whichever one the source said: a keyed read copied as a place would name another
            // member, and on a `Struct` it would index the value as if it were a `Tuple` -- `idx <
            // t->size()`, "Tuple index out of bounds" in `nodevm.cpp` (as in
            // `split(jvp((qq: Point) => qq.a * 4.0 + qq.b))(p)` when the copy drops the key).
            //
            // The name needs no place in either half's port list. A struct is a port like any other
            // -- `Tangent<Point>` is the struct of the members' tangents (design principles 12.1),
            // so the two halves take one `Point` each and read the same member of it by the same
            // name
            // (`jvp.cpp#LiftState` projects a keyed access the same way, with
            // `addMemberReadNode(type, key)`). What the cut was missing was the name in the copy
            // and not the shape of the ports: `split_struct_field_read` reads `forward y= 11.0` and
            // `lin dp= 4.0`, the two `jvp` alone already answered, and `split_struct_port` -- the
            // same program without the field read -- reads a struct through both halves.
            // A read of a member of a lifted call whose answer lifts **by component** (the source
            // result holds a function): the source reads a member of `Lift<R>`, while the value
            // half's copy of that call answers `(valueHalf, lin)`. `valueHalf` holds the function
            // member lifted as it stands and each value member's **value** (the tangent of a value
            // member is the copy's `lin`, not a member of `valueHalf`). So the read is answered by
            // the same-place member of the copy's **first** component: place 1 of the source answer
            // is the lifted function (the linear half lifted), not the copy's own `lin`.
            if (!tangent && read->kind == rt::MemberKind::TupleIndex && !reads.empty() &&
                answersAPairAt(*source, program, read->value, /*acceptLiftedCallExit=*/true) &&
                callAnswerLiftsByComponent(*source, program, read->value)) {
                const gc_node_ref_t callCopy            = inputs.front();
                const rt::DraftNode *const callCopyNode = draft.node(callCopy);
                const Type *const copyType =
                    callCopyNode != nullptr ? callCopyNode->header.dataType : nullptr;
                const auto *const copyPair =
                    copyType != nullptr && copyType->code() == TypeCode::Tuple
                        ? tt::as_ptr<TupleType>(const_cast<Type *>(copyType))
                        : nullptr;
                const Type *const valueHalfType =
                    copyPair != nullptr && copyPair->size() >= 1 ? copyPair->typeAt(0) : nullptr;
                const auto *const valueHalfTuple =
                    valueHalfType != nullptr && valueHalfType->code() == TypeCode::Tuple
                        ? tt::as_ptr<TupleType>(const_cast<Type *>(valueHalfType))
                        : nullptr;
                Type *copyReadType               = nullptr;
                const Type *const sourceReadType = node->dataType();
                if (valueHalfTuple != nullptr && read->place < valueHalfTuple->size()) {
                    Type *const memberType =
                        const_cast<Type *>(valueHalfTuple->typeAt(read->place));
                    if (memberType != nullptr && sourceReadType != nullptr) {
                        if (sourceReadType->equals(memberType)) {
                            // A function member (or an already un-lifted member): the copy's
                            // value-half member has the source's own type.
                            copyReadType = memberType;
                        } else if (sourceReadType->code() == TypeCode::Tuple) {
                            const auto *const readPair =
                                tt::as_ptr<TupleType>(const_cast<Type *>(sourceReadType));
                            if (readPair->size() == 2 && readPair->typeAt(0) != nullptr &&
                                readPair->typeAt(0)->equals(memberType)) {
                                // A value member: the source reads its lifted value
                                // `(value, tangent)`; the value half's member is the value, and
                                // the tangent is what `lin` computes.
                                copyReadType = memberType;
                            }
                        } else if (
                            sourceReadType->code() == TypeCode::Function &&
                            tt::as_ptr<FunctionType>(const_cast<Type *>(sourceReadType))
                                ->isInstanceOfTypeFunction("Jvp")) {
                            // A function member: the source reads the lifted signature `Lift<F>`
                            // and the value half holds the un-lifted function `F`. The read is the
                            // member itself, typed `F`; what the source calls lifted is then a call
                            // through the un-lifted function, which the call copy translates.
                            const FunctionType *liftedRead =
                                tt::as_ptr<FunctionType>(const_cast<Type *>(sourceReadType));
                            const auto layout =
                                liftedCallLayoutOf(liftedRead, liftedRead->normTypesCount());
                            if (layout.has_value() && layout->valuesFunction != nullptr &&
                                layout->valuesFunction->equals(memberType)) {
                                copyReadType = memberType;
                            }
                        }
                    }
                }
                if (copyReadType == nullptr) {
                    return refuseAt(
                        refusal,
                        source->view(),
                        ref,
                        "a read of a lifted answer that holds a function",
                        "the value half's copy of the call answers `(valueHalf, lin)` and member " +
                            std::to_string(read->place) +
                            " of its first component is not the member the source reads");
                }
                const gc_node_ref_t valueHalf =
                    draft.addMemberReadNode(const_cast<Type *>(valueHalfType), 0);
                draft.setNormInputs(
                    valueHalf,
                    std::span<const gc_node_ref_t>(&callCopy, size_t(1)));
                const gc_node_ref_t made = draft.addMemberReadNode(copyReadType, read->place);
                draft.setNormInputs(made, std::span<const gc_node_ref_t>(&valueHalf, size_t(1)));
                copyOf[ref] = made;
                return true;
            }
            // The value of a lifted value member: a call whose answer lifts by component reads
            // each value member as `(value, Tangent<value>)`, and the value half's copy of that
            // member is the value alone -- its tangent is the call's linear half, not a member of
            // what the half answers (the handler above). A read of place 0 of that member is
            // therefore the copy of the member itself, not a read of a float.
            if (!tangent && read->kind == rt::MemberKind::TupleIndex && read->place == 0 &&
                !reads.empty()) {
                const gc_node_ref_t member         = read->value;
                const rt::GCNode *const memberNode = source->node(member);
                if (memberNode != nullptr &&
                    nodeOperatorOf(*source, member) == NodeOperator::Access &&
                    liftedMemberOf(const_cast<Type *>(memberNode->dataType())).value) {
                    const std::optional<MemberRead> inner = memberReadOf(*source, member);
                    if (inner.has_value() && inner->kind == rt::MemberKind::TupleIndex &&
                        answersAPairAt(
                            *source,
                            program,
                            inner->value,
                            /*acceptLiftedCallExit=*/true) &&
                        callAnswerLiftsByComponent(*source, program, inner->value)) {
                        copyOf[ref] = inputs.front();
                        return true;
                    }
                }
            }
            if (const gc_node_ref_t call = pairTangentReadOf(*source, program, ref);
                call != rt::kInvalidNodeRef) {
                if (!tangent) {
                    // The value half's copy of that call answers `(result, lin)`, and the source's
                    // read of component 1 is a read of the **lifted** linear half -- `Lift<lin>`,
                    // which is what `jvp(lin)` denotes (`Lift<A => B> = Lift<A> => Lift<B>`; the
                    // direction is a parameter of the lifted function, so the second order is fed
                    // twice and never captured).
                    //
                    // That this is the value the source asked for is a reading and not an
                    // assumption: the type the source's read has and `jvpSignature` of the linear
                    // half are the **same type object**, compared by pointer, which is the same
                    // object for `(float, float) => (float, float) pure`. Where they differ, the
                    // read asks for something that is no component's lift, and it is refused below
                    // by name.
                    FunctionType *calleeType = nullptr;
                    if (source->node(call) != nullptr &&
                        source->node(call)->kind == rt::GCNodeKind::Call) {
                        calleeType = callValueSignatureOf(source->view(), call);
                    } else if (
                        const auto *callee = calleeGraphOf(*source, program, call);
                        callee != nullptr) {
                        calleeType = callee->funcType();
                    }
                    const SplitHalves halves = splitHalvesWith(calleeType, nullptr);
                    FunctionType *linType    = halves.backward;
                    FunctionType *liftedType =
                        linType != nullptr && linType->code() == TypeCode::Function
                            ? jvpSignature(linType)
                            : nullptr;
                    if (liftedType == nullptr || node->dataType() != liftedType) {
                        return refuseAt(
                            refusal,
                            source->view(),
                            ref,
                            "a tangent of a call",
                            "the value half hands the call's linear half on lifted, and this read "
                            "is "
                            "not that lifted type: the linear half of this call lifts to `" +
                                (liftedType != nullptr ? liftedType->toString()
                                                       : std::string("no type")) +
                                "`, while the read asks for `" +
                                (node->dataType() != nullptr ? node->dataType()->toString()
                                                             : std::string("no type")) +
                                "`");
                    }
                    // `lin` is the value half's own component 1 of the copied call -- the read of a
                    // value the copy already answers, not a second call to anything -- and the
                    // value handed on is `jvp` of it, typed by the one spelling of that operator's
                    // signature (`liftedOperatorType`).
                    const gc_node_ref_t callCopy = inputs.front();
                    const gc_node_ref_t lin      = draft.addMemberReadNode(linType, 1);
                    draft.setNormInputs(lin, std::span<const gc_node_ref_t>(&callCopy, size_t(1)));
                    const gc_node_ref_t lifted =
                        draft.addOperNode(liftedOperatorType(linType), nullptr, "transforms:jvp");
                    draft.setNormInputs(lifted, std::span<const gc_node_ref_t>(&lin, size_t(1)));
                    copyOf[ref] = lifted;
                    return true;
                }
                gc_node_ref_t lin = rt::kInvalidNodeRef;
                if (linearFields.contains(call) && copyOf[call] != rt::kInvalidNodeRef) {
                    // A call made inside the arm being built: its `lin` is the field of the arm's
                    // variant that the walk was seeded with.
                    lin = copyOf[call];
                } else {
                    const auto index = residualIndexOf->find(call);
                    if (index == residualIndexOf->end()) {
                        return refuseAt(
                            refusal,
                            source->view(),
                            ref,
                            "a linear half",
                            "the cut does not carry the linear half of this call, so the second "
                            "half has no function to call");
                    }
                    lin = projectResidual(index->second, refusal);
                    if (lin == rt::kInvalidNodeRef) {
                        return false;
                    }
                }
                // A call through a function member whose lifted code the cut can read: the linear
                // half takes the call's tangents and then the directions of the captures the
                // member's code closes over (`copyMemberPairCall`); what the walk handed here are
                // the call's tangents and the answer call's tangents, and those are the second
                // half's arguments, not the code's. The directions are made here from the call's
                // tangents and the residuals the value half carried. A call whose lifted code the
                // cut cannot read was left to the value half's `split` path, which carries the
                // linear half as a residual and needs no directions made here.
                std::vector<gc_node_ref_t> placedInputs = inputs;
                if (LiftedMemberCallSite memberSite;
                    memberCallSiteOf(*source, program, call, memberSite) &&
                    memberSite.code != nullptr) {
                    const size_t answerTangents =
                        tangentArgumentsOf(*source, program, memberSite.answer).size();
                    const size_t own =
                        inputs.size() > answerTangents ? inputs.size() - answerTangents : 0;
                    placedInputs.assign(inputs.begin(), inputs.begin() + own);
                    std::vector<gc_node_ref_t> captures;
                    std::string why;
                    if (!memberCallCaptures(
                            *source,
                            program,
                            memberSite.answer,
                            memberSite,
                            captures,
                            why)) {
                        return refuseAt(
                            refusal,
                            source->view(),
                            ref,
                            "a call through a function member of a lifted answer",
                            why.empty() ? "the captures the member's code closes over are not "
                                          "readable where the call stands"
                                        : why);
                    }
                    const size_t valueCaptures = memberSite.code->closureNodes().size() / 2;
                    std::unordered_map<gc_node_ref_t, gc_node_ref_t> madeCaptures;
                    for (size_t i = valueCaptures; i < captures.size(); ++i) {
                        gc_node_ref_t madeDirection = rt::kInvalidNodeRef;
                        if (!copyMemberCapture(
                                memberSite,
                                captures[i],
                                madeCaptures,
                                refusal,
                                madeDirection,
                                why)) {
                            return false;
                        }
                        if (madeDirection == rt::kInvalidNodeRef) {
                            return refuseAt(
                                refusal,
                                source->view(),
                                ref,
                                "a call through a function member of a lifted answer",
                                why.empty() ? "a direction of the member's code has no copy in the "
                                              "backward half"
                                            : why);
                        }
                        placedInputs.push_back(madeDirection);
                    }
                }
                Type *linearAnswer = linearAnswerTypeOf(*source, program, call);
                const gc_node_ref_t made =
                    draft.addCallNode(linearAnswer != nullptr ? linearAnswer : node->dataType());
                if (!placedInputs.empty()) {
                    draft.setNormInputs(
                        made,
                        std::span<const gc_node_ref_t>(placedInputs.data(), placedInputs.size()));
                }
                draft.setWithInputs(made, std::span<const gc_node_ref_t>(&lin, 1));
                copyOf[ref] = made;
                return true;
            }
            if (const gc_node_ref_t call = componentTangentReadOf(*source, program, ref);
                tangent && call != rt::kInvalidNodeRef) {
                // A tangent of a **value member** of a call whose answer lifts by component: the
                // member the source reads as `(value, tangent)` is the pair the lift writes for a
                // value member, and the tangent is what the call's linear half computes from the
                // call's tangent arguments (`halfInputsOf` hands those). Like the pair form above,
                // the backward half calls the linear half the cut carries -- the residual `lin` --
                // and does not recompute the call: its answer is a tuple with a lifted function
                // member, and a tuple that holds a function has no cotangent space to join.
                gc_node_ref_t lin = rt::kInvalidNodeRef;
                if (linearFields.contains(call) && copyOf[call] != rt::kInvalidNodeRef) {
                    // A call made inside the round being built: its `lin` is the tape field the
                    // loop cut seeded this half with.
                    lin = copyOf[call];
                } else {
                    const auto index = residualIndexOf->find(call);
                    if (index == residualIndexOf->end()) {
                        return refuseAt(
                            refusal,
                            source->view(),
                            ref,
                            "a tangent of a value member",
                            "the cut does not carry the linear half of this call, so the second "
                            "half "
                            "has "
                            "no function to call");
                    }
                    lin = projectResidual(index->second, refusal);
                    if (lin == rt::kInvalidNodeRef) {
                        return false;
                    }
                }
                const gc_node_ref_t made = draft.addCallNode(node->dataType());
                if (!inputs.empty()) {
                    draft.setNormInputs(
                        made,
                        std::span<const gc_node_ref_t>(inputs.data(), inputs.size()));
                }
                draft.setWithInputs(made, std::span<const gc_node_ref_t>(&lin, 1));
                copyOf[ref] = made;
                return true;
            }
            Type *readType = node->dataType();
            // A call that answers a pair is read at its first component for the value, and the copy
            // of the call answers `(result, lin)`: the read is the same type or the copy answers
            // something this cut has no half for. The answer `Lift<(float, fn)>` holds a lifted
            // function beside the pair, and that function's closure carries the directions of what
            // it captures, so it is built from the residuals (forward half) and from directions
            // (backward half) at once; a cut that wrote it into one half would read a pair where
            // the call answers `(float, fn)`.
            if (!tangent && read->kind == rt::MemberKind::TupleIndex && !inputs.empty() &&
                answersAPairAt(*source, program, read->value, /*acceptLiftedCallExit=*/true)) {
                const Type *copied = draft.node(inputs.front())->header.dataType;
                if (copied != nullptr && copied->code() == TypeCode::Tuple &&
                    read->place < static_cast<const TupleType *>(copied)->size() &&
                    static_cast<const TupleType *>(copied)->typeAt(read->place) != readType &&
                    !static_cast<const TupleType *>(copied)
                         ->typeAt(read->place)
                         ->equals(const_cast<Type *>(readType))) {
                    // An internal cut's answer carries the moved captures' direction cotangents
                    // after the answers the source reads. The read follows the
                    // value the call answers, so its copy is typed the member the cut answers; the
                    // source reads that address the leading members still land on the same values.
                    const Type *memberType =
                        static_cast<const TupleType *>(copied)->typeAt(read->place);
                    const TupleType *declared =
                        readType != nullptr && readType->code() == TypeCode::Tuple
                            ? tt::as_ptr<TupleType>(readType)
                            : nullptr;
                    const TupleType *answered =
                        memberType->code() == TypeCode::Tuple
                            ? tt::as_ptr<TupleType>(const_cast<Type *>(memberType))
                            : nullptr;
                    bool followsValue = declared != nullptr && answered != nullptr &&
                                        answered->size() >= declared->size();
                    for (size_t i = 0; followsValue && i < declared->size(); ++i) {
                        followsValue = declared->typeAt(i)->equals(answered->typeAt(i));
                    }
                    if (followsValue) {
                        readType = const_cast<Type *>(memberType);
                    } else {
                        return refuseAt(
                            refusal,
                            source->view(),
                            ref,
                            "a read of a call whose answer holds a lifted function beside its pair",
                            "the function's closure captures values that carry directions, so it "
                            "is "
                            "built from residuals and from directions together, and the cut has no "
                            "half "
                            "that holds it: the forward half would answer `" +
                                static_cast<const TupleType *>(copied)
                                    ->typeAt(read->place)
                                    ->toString() +
                                "` where the source reads `" + readType->toString() + "`");
                    }
                }
            }
            const gc_node_ref_t made = read->kind == rt::MemberKind::StructKey
                                           ? draft.addMemberReadNode(readType, read->key)
                                           : draft.addMemberReadNode(readType, read->place);
            // The read's one ordinary operand is the aggregate; the member is the constant
            // `addMemberReadNode` already linked, and `inputs` also holds the source's own copy of
            // it.
            draft.setNormInputs(made, std::span<const gc_node_ref_t>(inputs.data(), 1));
            copyOf[ref] = made;
            return true;
        }
        default:
            return refuseAt(
                refusal,
                source->view(),
                ref,
                "a node of another kind",
                std::string("node kind ") + std::to_string(static_cast<int>(node->kind)) +
                    " has no reading in the plumbing tier");
        }
    }

    /// Places the statements `ref` waited for on its copy: the copies of its order, sync and
    /// control predecessors, in the order the source stores them. Only the value half carries
    /// statements (`makeCopy`), and every predecessor was copied before `ref` (`copyHalf`).
    bool wireStatementEdges(gc_node_ref_t ref, SplitGraph &refusal) {
        const StatementPreds preds = statementPredsOf(*source, ref);
        const auto mapped          = [&](const std::vector<gc_node_ref_t> &from,
                                         std::vector<gc_node_ref_t> &into) {
            for (gc_node_ref_t pred : from) {
                if (pred >= copyOf.size() || copyOf[pred] == rt::kInvalidNodeRef) {
                    return false;
                }
                into.push_back(copyOf[pred]);
            }
            return true;
        };
        std::vector<gc_node_ref_t> order, sync;
        if (!mapped(preds.order, order) || !mapped(preds.sync, sync)) {
            return refuseAt(
                refusal,
                source->view(),
                ref,
                "a node on an effect edge",
                "a statement the node waits for has no copy in this half");
        }
        if (!order.empty()) {
            draft.setOrderInputs(copyOf[ref], order);
        }
        if (!sync.empty()) {
            draft.setSyncInputs(copyOf[ref], sync);
        }
        return true;
    }

    /// The **lifted code** a lifted function value names, with a lineage: a bind names its code by
    /// the bind's own payload (the value's code graph), a call by the graph it calls. A graph a
    /// lift wrote records the code it was made from (`GCGraph::lineage`); a source graph records
    /// none, so a value whose code has no lineage is no lifted function value.
    const rt::GCGraph *liftedCodeOf(gc_node_ref_t ref, const rt::GCNode *node) const {
        const rt::GCGraph *code = nullptr;
        if (node->kind == rt::GCNodeKind::Bind && program != nullptr) {
            // A bind's target graph is named by the bind's payload; the view's callee query answers
            // it only where the reference resolves through the program's tables, which a graph a
            // lift made in a group of its own is not always found by.
            if (const auto bound = rt::bindOf(*source, ref)) {
                code = program->graph(bound->target);
            }
        }
        if (code == nullptr) {
            code = calleeOf(ref);
        }
        return code != nullptr && rt::isValid(code->lineage()) ? code : nullptr;
    }

    /// The source code graph a lifted graph names: the lineage graph, looked for where the lift
    /// read the code from (the program the cut reads, the graphs the lifted graph references).
    const rt::GCGraph *primalOf(GraphId id) const {
        if (!rt::isValid(id)) {
            return nullptr;
        }
        if (program != nullptr) {
            if (const rt::GCGraph *found = program->graph(id); found != nullptr) {
                return found;
            }
        }
        for (const rt::GCGraph *candidate : source->refs()) {
            if (candidate != nullptr && candidate->id() == id) {
                return candidate;
            }
        }
        return nullptr;
    }

    /// Whether `ref` is the callee of a call through a value: the first `with` input of a `Call`
    /// (`nodevm.cpp#NodeVMSchedPass::run` reads `withInputs().front()` for the callee). A call
    /// through a function value is the call of the value's `split` half, so the half keeps the
    /// lifted self the lift made where the value itself may be reduced to its source-world
    /// function: the lifted self `jvp(v)` is what `split` cuts, and its value half answers
    /// `(result, lin)` at the call's value arguments.
    bool isCalleeValue(gc_node_ref_t ref) const {
        const size_t count = source->nodeCount();
        for (gc_node_ref_t r = 0; r < count; ++r) {
            const rt::GCNode *candidate = source->node(r);
            if (candidate == nullptr || candidate->kind != rt::GCNodeKind::Call) {
                continue;
            }
            const std::span<const gc_node_ref_t> with =
                source->view().inputs(r, camel::graph::PortGroup::Context);
            if (!with.empty() && with.front() == ref) {
                return true;
            }
        }
        return false;
    }

    /// Whether this forward half reduces the lifted function values it reads to the source-world
    /// values they lift (`copySourceWorldFunction`). A lift that closed a function value over
    /// captures that move made a closure whose captures carry directions; the forward half does not
    /// take tangents, so it cannot read that closure and answers the source-world closure instead.
    /// Every lifted function value of such a graph is read in the source world together -- a call's
    /// arguments and its callee reduce or stay by the same answer -- so the question is asked of
    /// the graph once: a lifted graph holding no such closure keeps every lifted function value
    /// lifted, and its calls are the cuts of the lifted callees at their lifted arguments, as the
    /// cut of a lifted call reads its own lifted signature. Reducing the lifted self of a plain
    /// function there would hand a lifted callee's cut the source-world function, whose type is not
    /// the lifted one its parameter names.
    bool reducesFunctions() const {
        if (reducesFunctionsMemo.has_value()) {
            return *reducesFunctionsMemo;
        }
        bool reduces = false;
        if (!tangent) {
            const size_t count = source->nodeCount();
            for (gc_node_ref_t r = 0; r < count && !reduces; ++r) {
                reduces = liftedClosureAt(*source, program, r);
            }
        }
        reducesFunctionsMemo = reduces;
        return reduces;
    }

    /// A **lifted function value**: the code it names (a lift's graph) and the source-world type it
    /// is the lift of. The source-world type is the label's source function
    /// (`liftedSelfSourceType`) where the label names one -- moved captures, a moved `with` prefix,
    /// or a value place that is itself a function -- and the source code's own type otherwise
    /// (`__g_...` closures a lift made from a signature with no label to read). A closure the lift
    /// made over captures that move names a lifted code here, and so does a call of a lifted graph
    /// that answers a function; a function-answering operator (`transforms:lift_X` is the source's
    /// `transforms:X`) names no code but its type; a source closure is no lifted value at all. A
    /// lifted self read as a call's callee is not reduced (`isCalleeValue`): the call is the call
    /// of the self's `split`, and the operand the self lifts passes the half unchanged.
    /// Whether `ref` is `jvp(v)` where `v` is the source-world function the lift read: the lifted
    /// self of a function value the lift could not name the code of. The law names no lifted self
    /// for a function of no ordinary parameter by its type alone (`liftedShapeOf` answers none), so
    /// the self is read from its operand: `v` is a function value in the source world -- not
    /// itself a lifted signature -- and the operator takes it alone.
    bool isLiftedSelf(gc_node_ref_t ref, const rt::GCNode *node) const {
        if (node == nullptr || node->kind != rt::GCNodeKind::Oper) {
            return false;
        }
        const auto *body = source->nodeBodyAs<rt::GCOperBody>(ref);
        if (body == nullptr || body->uri() != "transforms:jvp") {
            return false;
        }
        const std::span<const gc_node_ref_t> operands = source->normInputsOf(ref);
        if (operands.size() != 1) {
            return false;
        }
        const rt::GCNode *operand = source->node(operands.front());
        if (operand == nullptr || operand->dataType() == nullptr ||
            operand->dataType()->code() != TypeCode::Function) {
            return false;
        }
        return !isLiftedCalleeType(
            tt::as_ptr<FunctionType>(const_cast<Type *>(operand->dataType())));
    }

    struct LiftedFunction {
        const rt::GCGraph *code = nullptr;
        Type *sourceType        = nullptr;
    };
    std::optional<LiftedFunction>
    liftedFunctionOf(gc_node_ref_t ref, const rt::GCNode *node) const {
        if (tangent || node == nullptr || !reducesFunctions()) {
            return std::nullopt;
        }
        const bool call = node->kind == rt::GCNodeKind::Func;
        const bool bind = node->kind == rt::GCNodeKind::Bind;
        const bool oper = node->kind == rt::GCNodeKind::Oper;
        if (!call && !bind && !oper) {
            return std::nullopt;
        }
        if (oper && isCalleeValue(ref) && isLiftedSelf(ref, node)) {
            // A lifted self read as a callee stays lifted: `split` of the self is the call's cut,
            // and the operand the self lifts is the source-world value the call passes unchanged.
            // Reducing the self to its operand would hand the half the plain function whose lift
            // the call reads, and the lift of a closure of no ordinary parameter is no `jvp`
            // application the operator takes (`liftSignature(F, 0)` is refused for such a code).
            return std::nullopt;
        }
        const rt::GCGraph *code = nullptr;
        if (!oper) {
            code = liftedCodeOf(ref, node);
            if (code == nullptr) {
                return std::nullopt;
            }
        }
        Type *sourceType = liftedSelfSourceType(const_cast<Type *>(node->dataType()), true);
        if (sourceType == nullptr && code != nullptr) {
            // A lift of a graph the label does not name (a signature with no argument to attach):
            // the source code says what the value is. A **call** answers what the source code
            // answers, not the code's own type -- `jvp(seed_of)(value, tangent)` answers a pair,
            // the source `seed_of(value)` a float, and reading the code's type for it would make
            // the source-world call answer its own function.
            if (const rt::GCGraph *primal = primalOf(code->lineage());
                primal != nullptr && primal->funcType() != nullptr) {
                sourceType = call ? primal->funcType()->exitType() : primal->funcType();
            }
        }
        // A lifted **function value** this half may reduce: its source-world value is a function.
        // The lifted answer of any other node is the lift's pair, which the half copies as it
        // stands (the operator cases and the call cases below).
        if (sourceType == nullptr || sourceType->code() != TypeCode::Function) {
            return std::nullopt;
        }
        if (call && (code->funcType() == nullptr || valuePortsOf(code->funcType()).empty())) {
            return std::nullopt;
        }
        return LiftedFunction{code, sourceType};
    }

    /// The reads of a **lifted function value** the forward half reduces to its source-world value
    /// (`copySourceWorldFunction`): a closure the lift made over captures that move is read through
    /// the capture **values** alone -- the directions the lifted code takes after them are values
    /// of the second half, and a forward half that walked into them would read a parameter's
    /// tangent. Empty for every other node.
    std::optional<std::vector<gc_node_ref_t>> sourceWorldReadsOf(gc_node_ref_t ref) const {
        if (tangent) {
            return std::nullopt;
        }
        const rt::GCNode *node = source->node(ref);
        if (!liftedFunctionOf(ref, node).has_value()) {
            return std::nullopt;
        }
        if (node->kind == rt::GCNodeKind::Func) {
            // A call of a lifted graph that answers a function is read through the values the call
            // passes, not their tangents: the ports of the lifted code's signature that are value
            // places (`valuePortsOf`), then the values it carries (`callCarriesOf`).
            const rt::GCGraph *code = liftedCodeOf(ref, node);
            if (code == nullptr || code->funcType() == nullptr) {
                return std::nullopt;
            }
            const std::vector<size_t> valuePorts = valuePortsOf(code->funcType());
            if (valuePorts.empty()) {
                return std::nullopt;
            }
            const std::vector<gc_node_ref_t> all = dataInputsOf(source->view(), ref);
            std::vector<gc_node_ref_t> reads;
            reads.reserve(valuePorts.size());
            for (size_t port : valuePorts) {
                if (port < all.size()) {
                    reads.push_back(all[port]);
                }
            }
            for (gc_node_ref_t carry : callCarriesOf(*source, ref)) {
                reads.push_back(carry);
            }
            return reads;
        }
        if (node->kind != rt::GCNodeKind::Bind) {
            // An operator's operands are all source-world values already: a lifted operator reads
            // the lifted operands its source-world counterpart is computed from, and nothing else.
            return std::nullopt;
        }
        const std::span<const gc_node_ref_t> held =
            source->view().inputs(ref, camel::graph::PortGroup::Context);
        if (held.size() % 2 != 0) {
            return std::nullopt;
        }
        return std::vector<gc_node_ref_t>(held.begin(), held.begin() + held.size() / 2);
    }

    /// The forward half's copy of a **lifted function value** as the source-world value it is the
    /// lift of. The lift replaced every value by its lift: a closure over captures that move by the
    /// lifted code closed over the captures and their directions, a function-answering operator by
    /// the lifted operator over the lifted operand, a call of a lifted graph by a call of the lift.
    /// The forward half answers in the source world -- the value the source expression computed --
    /// so reading the lifted value would take the directions of the captures, which this half does
    /// not have (`split_internal.h`, the Port case refuses them). The source-world value is
    /// `liftedSelfSourceType` of the lifted one: the closure's code is the graph the lifted code
    /// names its lineage after, closed over the capture values; a function-answering operator is
    /// the same operator (the lift's `transforms:lift_X` is the source's `transforms:X`, and
    /// `reinterp` and `jvp` are their own) over the source-world operands; a call of a lifted graph
    /// is the call of the graph that lift names. Nothing for a node that is no lifted function
    /// value: the half copies it as it stands. The caller has already copied the operands
    /// `halfInputsOf` names.
    std::optional<bool> copySourceWorldFunction(
        gc_node_ref_t ref, const rt::GCNode *node, const std::vector<gc_node_ref_t> &inputs,
        SplitGraph &refusal) {
        const std::optional<LiftedFunction> lifted = liftedFunctionOf(ref, node);
        if (!lifted.has_value()) {
            return std::nullopt;
        }
        Type *const sourceType = lifted->sourceType;
        if (node->kind == rt::GCNodeKind::Func) {
            const rt::GCGraph *code = lifted->code;
            const size_t carries    = callCarriesOf(*source, ref).size();
            if (carries > inputs.size()) {
                return refuseAt(
                    refusal,
                    source->view(),
                    ref,
                    "a call of a lifted function",
                    "the call names fewer values than it has `with` positions, so its source-world "
                    "call has no argument list to pass");
            }
            const GraphId primal = code->lineage();
            const gc_node_ref_t made =
                draft.addFuncNode(primal, sourceType, 0, draft.allocateRuntimeSlot(sourceType));
            const size_t normCount = inputs.size() - carries;
            if (normCount > 0) {
                draft.setNormInputs(made, std::span<const gc_node_ref_t>(inputs.data(), normCount));
            }
            if (carries > 0) {
                draft.setWithInputs(
                    made,
                    std::span<const gc_node_ref_t>(inputs.data() + normCount, carries));
            }
            draft.addDependency(primal);
            copyOf[ref] = made;
            return made != rt::kInvalidNodeRef;
        }
        if (node->kind == rt::GCNodeKind::Bind) {
            const GraphId primal = lifted->code->lineage();
            copyOf[ref]          = draft.addBindNode(primal, sourceType, inputs);
            draft.addDependency(primal);
            return copyOf[ref] != rt::kInvalidNodeRef;
        }
        if (node->kind != rt::GCNodeKind::Oper) {
            return std::nullopt;
        }
        const auto *body = source->nodeBodyAs<rt::GCOperBody>(ref);
        if (body == nullptr) {
            return std::nullopt;
        }
        if (isLiftedSelf(ref, node)) {
            // `jvp(v)` in lifted code is the lifted self of the source-world value `v`: the value
            // itself is what the source-world half holds, so the reduction hands the operand's
            // copy through (the same reading `isLiftedSelf` makes for the reader).
            if (inputs.size() != 1) {
                return refuseAt(
                    refusal,
                    source->view(),
                    ref,
                    "a lifted function value",
                    "the lift operator takes one operand, and the source-world half reads the "
                    "value it lifts as that one");
            }
            copyOf[ref] = inputs.front();
            return true;
        }
        // The primal of a lifted operator, from the one table both directions read
        // (`lifted_operator.h`): a lift is asked as a lift, by the operator-table id, never by URI
        // text. `jvp` and `reinterp` keep their own name in lifted code, so their source-world copy
        // is the same operator.
        const std::optional<LiftedOperatorPair> liftPair = liftPairOfLifted(body->oper);
        camel::core::OperId primal = liftPair.has_value() ? liftPair->primal : camel::core::kNoOper;
        if (primal == camel::core::kNoOper) {
            static const camel::core::OperId jvpOper =
                camel::core::OperatorTable::instance().intern("transforms:jvp");
            static const camel::core::OperId reinterpOper =
                camel::core::OperatorTable::instance().intern("transforms:reinterp");
            if (body->oper != jvpOper && body->oper != reinterpOper) {
                return std::nullopt;
            }
            primal = body->oper;
        }
        const gc_node_ref_t made = draft.addOperNode(sourceType, nullptr, primal);
        placeCallArguments(made, ref, inputs);
        copyOf[ref] = made;
        return made != rt::kInvalidNodeRef;
    }

    /// Copies everything `root` needs, inputs first, and answers whether the half is complete.
    bool copyHalf(gc_node_ref_t root, SplitGraph &refusal) {
        if (root >= source->nodeCount()) {
            return refuseAt(refusal, source->view(), root, "the exit", "the exit is not a node");
        }
        seen[root] = 1;
        std::vector<std::pair<gc_node_ref_t, bool>> stack{{root, false}};
        while (!stack.empty()) {
            const auto [ref, expanded] = stack.back();
            if (copyOf[ref] != rt::kInvalidNodeRef) {
                stack.pop_back();
                continue;
            }
            if (!expanded && crossesCut(ref)) {
                // A value that crosses the cut is read out of the residual tuple wherever it is
                // met, including as the value a walk starts from (an arm's yield): walking into
                // what computes it would copy the forward half into this one.
                stack.pop_back();
                if (!makeCopy(ref, refusal)) {
                    return false;
                }
                continue;
            }
            if (!expanded) {
                stack.back().second = true;
                seen[ref]           = 2;
                // A branch or a loop is refused at the node, not through what its inputs name. A
                // loop's inputs are the body's yield -- a node of another region -- and the round
                // counter the loop writes into a port that is nobody's parameter, so expanding them
                // copies a body region into a straight-line half and reports the first port of it
                // ("a port, the round number") for a graph whose answer is "a loop". The answer is
                // the same either way; only the sentence is not (measured: `jvp` of a loop of two
                // states, `the port is not a parameter of the graph`).
                const rt::GCNode *here   = source->node(ref);
                const bool refusedAtNode =
                    here != nullptr && (here->kind == rt::GCNodeKind::Loop ||
                                        source->view().kindOf(ref) == camel::graph::NodeKind::Pick);
                if (refusedAtNode) {
                    // A branch with a hook is built whole when the walk comes back to it; its arms
                    // are not data inputs of anything the walk follows.
                    continue;
                }
                std::vector<gc_node_ref_t> reads = halfInputsOf(ref);
                if (!tangent) {
                    // The statements come with the node: it is copied after everything it waits
                    // for.
                    const StatementPreds preds = statementPredsOf(*source, ref);
                    reads.insert(reads.end(), preds.order.begin(), preds.order.end());
                    reads.insert(reads.end(), preds.sync.begin(), preds.sync.end());
                }
                for (gc_node_ref_t input : reads) {
                    // A value that crosses the cut is read out of the residual tuple: walking into
                    // what computes it would copy the forward half into this one, which is exactly
                    // the recomputation the cut exists to avoid.
                    // A node already pushed but not yet expanded (`seen == 1`) is pushed again: it
                    // may also be an input of a node pushed after it (`f(dx, g(dx))`), and that
                    // node is copied first, so the copy has to be on top of the stack, not
                    // beneath it. Only a node being expanded (`seen == 2`) is skipped.
                    if (input >= source->nodeCount() || seen[input] == 2 || crossesCut(input) ||
                        copyOf[input] != rt::kInvalidNodeRef) {
                        continue;
                    }
                    seen[input] = 1;
                    stack.emplace_back(input, false);
                }
                continue;
            }
            stack.pop_back();
            if (!makeCopy(ref, refusal)) {
                return false;
            }
            if (!tangent && waitsOnAStatement(*source, ref) && !wireStatementEdges(ref, refusal)) {
                return false;
            }
        }
        return copyOf[root] != rt::kInvalidNodeRef;
    }

    /// The forward half's answer for a **function member** of a lifted answer: the
    /// un-lifted function. A function value the lift closed over moving captures is the lifted
    /// code's primal: the code the lift's target names its lineage after, closed over the capture
    /// **values** alone -- the directions the lifted code takes after them are values of the second
    /// half, which the forward half does not have. Any other function value (a named function, a
    /// parameter, a closure the lift did not make over moving captures) carries no direction and is
    /// copied as it stands.
    bool copyFunctionAnswer(
        gc_node_ref_t sourceFunction, GraphId primalCode,
        std::span<const gc_node_ref_t> valueCaptures, SplitGraph &refusal) {
        if (!rt::isValid(primalCode)) {
            return copyHalf(sourceFunction, refusal);
        }
        std::vector<gc_node_ref_t> captures;
        captures.reserve(valueCaptures.size());
        for (gc_node_ref_t capture : valueCaptures) {
            if (!copyHalf(capture, refusal)) {
                return false;
            }
            captures.push_back(copyOf[capture]);
        }
        const rt::GCNode *face = source->node(sourceFunction);
        Type *type             = face != nullptr ? const_cast<Type *>(face->dataType()) : nullptr;
        copyOf[sourceFunction] = draft.addBindNode(primalCode, type, captures);
        draft.addDependency(primalCode);
        return copyOf[sourceFunction] != rt::kInvalidNodeRef;
    }
};

/// The backward half's residual captures: one closure port per residual, in the order `residualsOf`
/// numbered them, each of the residual's own type. The order and the count are the graph's answer,
/// so the closure tuple the forward half builds and the ports this declares are read off the same
/// list.
///
/// The draft is a template parameter for the reason the branch helpers give: this file builds
/// through what the transaction hands it, and a parameter written as the type would name it.
template <typename Draft>
void addResidualCaptures(Draft &draft, const std::vector<Residual> &residuals, Half &backward) {
    backward.closurePorts.reserve(residuals.size());
    for (const Residual &residual : residuals) {
        if (residual.type == nullptr) {
            continue;
        }
        const gc_node_ref_t port =
            draft.addPortNode(residual.type, draft.allocateRuntimeSlot(residual.type));
        draft.appendClosureNode(port);
        backward.closurePorts.push_back(port);
    }
}

/// One state the loop carries, as the cut reads it off the lifted loop. A state that has a tangent
/// space is a pair `(value, tangent)` in the lifted loop and is read through two projections of its
/// port; a state that has none (a round counter) is its own value and has no second half.
struct LoopState {
    /// The body region's port of the state, and the condition region's (invalid when the loop has
    /// no condition region).
    gc_node_ref_t bodyPort = rt::kInvalidNodeRef;
    gc_node_ref_t condPort = rt::kInvalidNodeRef;
    /// Whether the state is a pair. Everything below that names a tangent is meaningful only then.
    bool paired       = false;
    Type *valueType   = nullptr;
    Type *tangentType = nullptr;
    /// The state's value and tangent as the body reads them: the two projections `jvp` wrote of the
    /// port, or the port itself for the value of a state that is not a pair. `condValue` is the
    /// value as the condition reads it (invalid when the condition does not read the state).
    gc_node_ref_t bodyValue   = rt::kInvalidNodeRef;
    gc_node_ref_t bodyTangent = rt::kInvalidNodeRef;
    gc_node_ref_t condValue   = rt::kInvalidNodeRef;
    /// The two halves of what the loop starts the state from, and of what the body hands the next
    /// round, as the halves `jvp` wrote them.
    gc_node_ref_t initialValue   = rt::kInvalidNodeRef;
    gc_node_ref_t initialTangent = rt::kInvalidNodeRef;
    gc_node_ref_t nextValue      = rt::kInvalidNodeRef;
    gc_node_ref_t nextTangent    = rt::kInvalidNodeRef;
};

/// A node outside the loop that reads one half of one state of the loop's value: the half a cut
/// seeds the node with, on the side that computes it.
struct LoopProjection {
    gc_node_ref_t node = rt::kInvalidNodeRef;
    size_t state       = 0;
    bool tangent       = false;
    /// The collection slot the node reads (the array of what a round collected, or the array of its
    /// tangents when `tangent`), or -1 when it reads a state.
    int collection = -1;
    /// The node reads the count of a loop whose value is a terminal record, not one of its states.
    /// The forward half answers it with the number of rounds in the tape; nothing of a state's
    /// tangent belongs to it.
    bool count = false;
};

/// A loop that runs in another loop's round: its cut and the tape type that rides in the outer
/// round's tape. The cut is owned here so a loop in a loop is the same `LoopCut` again, one level
/// down; `tape` is its own tape, an array carried as one field of the outer tape's element.
struct InnerLoopCut;

/// The loop a lifted graph's exit is, as the cut needs it: the node, its regions, the states it
/// carries, and what the backward half reads from a round (the tape) and from outside the loop (the
/// invariants that cross the cut).
struct LoopCut {
    gc_node_ref_t loop = rt::kInvalidNodeRef;
    /// The loop's value is the terminal record `(terminal, rounds)` rather than the loop's own
    /// state (and collected arrays). Its state is the terminal, its rounds are the tape's length,
    /// and the collection the program wrote is not exposed by the record.
    bool terminalRecord = false;
    rt::GCLoopBody body{};
    uint32_t bodyRegion = 0;
    /// A branch of the round whose enum rides in the tape: its Join -> the enum's type.
    std::unordered_map<gc_node_ref_t, Type *> branchEnum;
    /// A call of the round whose answer is the pair (value, tangent) and whose tangent the round's
    /// tangent side reads: the call node -> the type of its linear half (`linearHalfTypeOf`). The
    /// forward round tapes the call's copy, which answers `(result, lin)`, and the backward round
    /// seeds the call with member 1 of that field so a read of the call's tangent is the call of
    /// `lin` on the round's tangents -- the law `residualsOf` carries across a straight cut.
    std::unordered_map<gc_node_ref_t, Type *> linearCalls;
    /// The values the round's tangent side reads from outside the body region, before the cut
    /// picks the invariants among them: what is not in `outside` is rebuilt by the backward half.
    /// An enclosing cut walks these (with the tangent iterable and the initial tangents) to find a
    /// branch the rebuild reads that its own arms never name -- a branch behind the loop's tangent
    /// chain needs its enum across that enclosing cut, the law `residualsOf` follows in a straight
    /// body.
    std::vector<gc_node_ref_t> tangentOutside;
    /// The ports of this loop that carry a tangent (the states' and the element's): the tangent side
    /// of an arm of a branch in a round reads them.
    std::unordered_set<gc_node_ref_t> tangentPorts;
    /// The condition region of a `while` and the node it ends in; 0 and invalid for a `for`.
    uint32_t condRegion      = 0;
    gc_node_ref_t condResult = rt::kInvalidNodeRef;
    /// The body region's first port when the loop iterates (a `for` loop has one): the round's
    /// element. Invalid for a `while`.
    gc_node_ref_t elementPort = rt::kInvalidNodeRef;
    std::vector<LoopState> states;
    /// The states that are pairs, in order: the backward half carries one tangent for each.
    std::vector<size_t> paired;
    /// What the backward half reads from the round: this is the tape, in node order.
    std::vector<gc_node_ref_t> tape;
    /// The loops that run in this loop's round. Each one's tape is a field of this loop's tape (its
    /// loop node is the field's name), and the rounds' closures stop at the loop cell and its
    /// tangent projections: the forward round builds the inner forward loop and the backward round
    /// builds the inner backward loop from the field.
    std::vector<std::shared_ptr<InnerLoopCut>> innerLoops;
    /// What the backward half reads from outside the loop: the invariants that cross the cut, then
    /// the values it reads *above* the loop -- the ones computed from the loop's own result, marked
    /// `afterLoop`. One list because both cross the cut
    /// the same way, one closure member each; the flag says where the forward half takes the value,
    /// before the loop or after it.
    std::vector<Residual> outside;
    /// The nodes outside the body that read one half of one state of the loop's value: a half seeds
    /// each of them with its own value for that half, so the chain above the loop is copied without
    /// the walk ever entering the loop cell. `projections` is every one of them;
    /// `valueProjections` is the nodes of the value ones, including the ones only the tangent chain
    /// reads (they feed a residual taken after the loop). Only the tangent ones are seeded in the
    /// backward half: a value seeded there would carry the wrong value.
    std::vector<LoopProjection> projections;
    std::vector<gc_node_ref_t> valueProjections;
    Type *elementType = nullptr;
    /// The values the loop collects each round whose tangents it collects beside them (the lifted
    /// loop has twice as many collection slots, the values' and then the tangents'): how many, the
    /// nodes of the body's result that are each round's value and each round's tangent of it, and
    /// the types of the two arrays the loop's value holds for them.
    size_t collected = 0;
    /// Why the loop could not be read as a cut, in the words the refusal says to the reader: the
    /// same record every transform's stop is read from (`WalkStop`), so a cut's reason and a lift's
    /// are one kind of fact.
    WalkStop stop;
    std::vector<gc_node_ref_t> collectedValue;
    std::vector<gc_node_ref_t> collectedTangent;
    std::vector<Type *> collectedValueArrayType;
    std::vector<Type *> collectedTangentArrayType;
    /// A loop over an array that carries a tangent hands its body the pair (element, the element's
    /// tangent) out of the two arrays zipped (`jvp`): then `elementPort` is the pair port, the two
    /// projections of it are the body's reads of the value and of the tangent, and the loop's array
    /// is a zip of the value array and the tangent array. The forward half walks the value array
    /// alone and the backward half walks the tape zipped with the tangent array.
    bool elementPaired            = false;
    gc_node_ref_t elementValue    = rt::kInvalidNodeRef;
    gc_node_ref_t elementTangent  = rt::kInvalidNodeRef;
    gc_node_ref_t valueIterable   = rt::kInvalidNodeRef;
    gc_node_ref_t tangentIterable = rt::kInvalidNodeRef;
    Type *elementValueType        = nullptr;
    Type *elementTangentType      = nullptr;
    /// The exit as the program wrote it, when the pair the exit answers with is not the loop cell's
    /// own value but a chain above it: the loop is then *inside* the chain the exit reads (for
    /// example `g(s) = (loop x = s ...)[0]` -- the exit is a tuple fill whose two members are
    /// `idx_arr` of the loop's component 0 and component 1). These are the tops of those two
    /// chains, and each half computes its own above the loop it made. `kInvalidNodeRef` on both
    /// when the exit is the cell itself, which is the shape `jvp` gives a loop a function returns
    /// whole.
    gc_node_ref_t exitValueRoot   = rt::kInvalidNodeRef;
    gc_node_ref_t exitTangentRoot = rt::kInvalidNodeRef;
    /// The gate the body's result waits behind, when the body's last node is a statement the round
    /// runs (a print, a write): in the lifted graph that statement sits on the order of the gate
    /// that hands the round's state on, and the gate forwards the pair. The cut reads the value
    /// behind the gate, and the forward half rebuilds a gate over the value half with the same
    /// waits, so the statement runs once per round there and never in the backward half.
    /// `kInvalidNodeRef` when the body's result is the value itself.
    gc_node_ref_t bodyGate = rt::kInvalidNodeRef;
};

/// The loop a half of an exit comes from, and every node that reads its cell. `ok` is false when
/// the half reads no loop, reads two, or reaches one other than through a `TupleIndex` of it.
struct LoopReach {
    bool ok            = false;
    gc_node_ref_t loop = rt::kInvalidNodeRef;
    /// Every node the walk met above the loop, the nodes that read the cell among them.
    std::vector<gc_node_ref_t> visited;
};

/// What each node of a chain reads of the loop's cell, as one half of one state: appended to
/// `reads`. False when a node reads something the cut cannot hand a half, or the chain reads
/// nothing of it.
bool classifyLoopReads(
    const rt::GCGraph *function, const LoopReach &reach, const LoopCut &cut,
    std::vector<LoopProjection> &reads);

/// Declares the ports a half stands on for what the source reads besides its parameters: the
/// `with` parameters, then the values the source captured where it was written. Only a forward half
/// declares them -- a backward half reads what it needs from `lin`'s closure -- and every layer of
/// the cut (a straight body, a branch, a loop) declares them the same way.
bool addWithPorts(Half &half, const camel::graph::GraphView &view);
/// The values the source captured where it was written, as closure ports of one half. A lifted
/// layer's cut reads the layer's own graph (`split.cpp#inlineLayerGraph`), so the closure declared
/// is the layer's closure like any other graph's.
bool addCapturePorts(Half &half, const rt::GCGraph *function);

/// The states a lifted loop carries, read off its body region (and its condition region): their
/// ports, which of them are pairs, the two projections of each pair's port. False, with `why`,
/// when the loop is not a loop `jvp` wrote.
bool readLoopStates(
    const rt::GCGraph *function, gc_node_ref_t loop, LoopCut &cut, std::string &why);

/// Reads the loop the exit is, or says at the node why this loop is not the shape the cut handles.
/// Every refusal here names what is missing rather than saying "not supported": a loop that is
/// lifted but not cut is a reading of its own (`skip=loop ... why=`), and the next cell of the cut
/// is one of these lines, not a second entry.
bool readLoopCut(
    const rt::GCGraph *function, const rt::Program *program, gc_node_ref_t loop, std::ostream &os,
    LoopCut &cut);

/// The nodes a branch reads that stand outside its arms, on one side of the cut: for the value side
/// the condition and what the arms' values and fields read; for the tangent side what the arms'
/// tangents read (`plan.outside`) and the tangent ports of the loop they read. The closure of a
/// round stops at a branch and goes on from these, because an arm is a region of its own.
std::vector<gc_node_ref_t> branchInputsOf(
    const rt::GCGraph *function, const rt::Program *program,
    const std::unordered_set<gc_node_ref_t> *tangentPorts, const BranchPlan &plan,
    bool tangentSide);

/// The nodes outside `region` that `roots` read through nodes of the region, a branch nested in the
/// region standing for what its arms read outside themselves; `stops` are not entered.
std::vector<gc_node_ref_t> armOutsideOf(
    const rt::GCGraph *function, const rt::Program *program,
    const std::unordered_set<gc_node_ref_t> *tangentPorts, uint32_t region,
    const std::vector<gc_node_ref_t> &roots, const std::vector<gc_node_ref_t> &stops,
    bool tangentSide);

/// True for a read of a member of a branch's tuple that is a pair: such a member is read half by half
/// and never carried itself.
bool isPairMemberRead(const rt::GCGraph *function, gc_node_ref_t ref);

/// What a loop's tape is made of: the element type (one tuple per round) and the array of them. A
/// body whose tangent half reads nothing from the round still has to say how many rounds ran
/// (design principles 12.1: 循环体回传不读残差时仍收一个 常量 1，反向循环靠它知道轮数), so the tape
/// is then one `1` per round.
struct LoopTape {
    Type *elementType = nullptr;
    Type *arrayType   = nullptr;
    bool countingOnly = false;
};

/// The tape of one loop's cut, or nothing after saying why not.
std::optional<LoopTape>
loopTapeOf(const rt::GCGraph *function, const LoopCut &cut, std::ostream &os);

/// A loop that runs in another loop's round: its cut and its own tape. `cut` is the same cut a
/// loop at the top of a straight body has; its tape type is a field of the outer round's tape.
struct InnerLoopCut {
    gc_node_ref_t loop = rt::kInvalidNodeRef;
    std::shared_ptr<LoopCut> cut;
    LoopTape tape;
};

/// The forward and backward loops one `LoopCut` builds, in the shared sub-cut every reader of a
/// loop uses: the program's own loop cut and a loop in an outer straight body or branch alike.
struct LoopSubCut {
    struct ForwardOut {
        std::vector<gc_node_ref_t> values;
        std::vector<gc_node_ref_t> collected;
        gc_node_ref_t tapeValue = rt::kInvalidNodeRef;
        /// The loop's delivered count (its tape's length) when its value is a terminal record,
        /// valid beside the loop the forward half built.
        gc_node_ref_t roundsValue = rt::kInvalidNodeRef;
        gc_node_ref_t loop        = rt::kInvalidNodeRef;
    };
    struct BackwardOut {
        gc_node_ref_t loop = rt::kInvalidNodeRef;
    };

    /// The forward loop over the value states, with one collection slot for the tape. `stop` is
    /// called before a false return, so a caller that names its refusal does so once.
    static bool buildForward(
        rt::GraphDraft &draft, Half &forward, SplitGraph &built, const rt::GCGraph *function,
        LoopCut &cut, const LoopTape &tape, ForwardOut &out, const std::function<void()> &stop);

    /// The backward loop over the tape. `tapePort` is the closure port the tape arrives on.
    static bool buildBackward(
        rt::GraphDraft &draft, Half &backward, SplitGraph &built, const rt::GCGraph *function,
        LoopCut &cut, const LoopTape &tape, gc_node_ref_t tapePort, BackwardOut &out,
        const std::function<void()> &stop);

    /// The tangent states a backward loop ends on, as the readers of its cell see them.
    static std::vector<gc_node_ref_t> tangentValues(
        rt::GraphDraft &draft, const rt::GCGraph *function, const LoopCut &cut,
        gc_node_ref_t backwardLoop);
};

/// Seeds the value projections of a loop's cell with the components its forward loop answers.
void seedForwardProjections(Half &forward, const LoopCut &cut, const LoopSubCut::ForwardOut &out);

/// Seeds the tangent projections of a loop's cell with the tangent states its backward loop ends
/// on.
void seedBackwardProjections(
    rt::GraphDraft &draft, Half &backward, const rt::GCGraph *function, const LoopCut &cut,
    gc_node_ref_t backwardLoop);

/// Plans the loops that run in a branch arm: the loops reachable from the arm's roots and standing
/// in `armRegion`, in the order they run. A loop's tape becomes a field of the arm's variant; its
/// cut stays owned here. False, after saying why, when one of them is not a loop the cut can read.
bool planArmLoops(
    const rt::GCGraph *function, const rt::Program *program, uint32_t armRegion,
    const std::vector<gc_node_ref_t> &roots, std::ostream &os,
    std::vector<std::shared_ptr<InnerLoopCut>> &loops, std::string &why);

/// Plans the loops an outer cut's roots depend on, in the order they run, from the straight body
/// outside any branch arm. Each loop is read as a loop of its own: its states, tape, invariants and
/// the projections its readers seed. False, after saying why, when one of them is not a loop the
/// cut can read. `roots` are the exit's value roots, the values the cut carries and the condition
/// the branch reads; loops in an arm are not planned here.
bool loopsBehindRoots(
    const rt::GCGraph *function, const rt::Program *program,
    const std::vector<gc_node_ref_t> &roots, std::ostream &os, std::vector<LoopCut> &loops,
    std::string &why);

/// The loops an outer cut plans, with the residuals they add to its residual tuple: each loop's
/// invariants (once per node, in the order its cut lists them) and then its tape.
struct OuterLoopPlan {
    std::vector<LoopCut> cuts;
    std::vector<LoopTape> tapes;
    std::vector<Residual> residuals;
    /// Where each loop's tape sits in `residuals`.
    std::vector<size_t> tapeResidual;
};

bool planOuterLoops(
    const rt::GCGraph *function, const rt::Program *program,
    const std::vector<gc_node_ref_t> &roots, std::ostream &os, OuterLoopPlan &plan,
    std::string &why);

/// Adds the plan's residuals to a cut's list and answers where each tape landed in it.
void mergeLoopResiduals(
    const OuterLoopPlan &plan, std::vector<Residual> &residuals, std::vector<size_t> &tapeAt);

/// Builds the plan's forward loops in order, with the invariants each loop reads before it and the
/// values taken after it after it; seeds every value projection its readers use. `tapeValues` is
/// each loop's tape, in the plan's order, for the closure the outer cut builds.
bool buildOuterLoopsForward(
    const OuterLoopPlan &plan, rt::GraphDraft &draft, Half &forward, SplitGraph &built,
    const rt::GCGraph *function, std::vector<gc_node_ref_t> &tapeValues);

/// Builds the plan's backward loops in order from their closure tapes, and seeds every tangent
/// projection. `tapeAt` says where each tape sits in the backward half's closure ports.
bool buildOuterLoopsBackward(
    const OuterLoopPlan &plan, const std::vector<size_t> &tapeAt, rt::GraphDraft &draft,
    Half &backward, SplitGraph &built, const rt::GCGraph *function);

/// The whole cut of a loop: the forward half runs the primal loop and tapes each round, the
/// backward half loops over that tape and hands the tangent on.
SplitGraph cutLoopGraph(
    const camel::core::context::context_ptr_t &context, const rt::Program *program,
    rt::GCGraph *function, std::ostream &os, LoopCut &cut);

// ---------------------------------------------------------------------------------------------
// Reading the function value a call goes through. The lift (`jvp.cpp`) and the cut (`split.cpp`)
// ask the same reader: where a call, member, lift or bind leaves a function value, which code graph
// it names, and which graph holds the captures that code closes over. The reader follows the value
// and reports where it stopped; it never guesses a code graph the program does not name.
// ---------------------------------------------------------------------------------------------

/// What the reader followed from a function value: the closure it reaches, the graph that closure
/// lives in, and where it stopped when no closure was reached. The code is the closure's target;
/// `captureGraph` is the graph whose nodes the captures name, which is the caller's graph only when
/// the closure is a node there.
struct ResolvedFunctionValue {
    gc_node_ref_t source    = rt::kInvalidNodeRef;
    gc_node_ref_t boundNode = rt::kInvalidNodeRef;
    std::optional<rt::BindPayload> bound;
    const ::Function *value = nullptr;
    /// A code graph reached by a lifted closure port whose captures are not nodes of the graph
    /// being read: the code is known, the captures are not.
    const rt::GCGraph *codeOnly     = nullptr;
    const rt::GCGraph *captureGraph = nullptr;
    gc_node_ref_t stopNode          = rt::kInvalidNodeRef;
    std::string stopWhy;
};

/// The operand of an operator that lifts a function value: `jvp(v)` writes the lifted self
/// (`liftedValueTypeOf(v)`) where a function value is read. The reader recognizes the lift by the
/// value's type, not by the operator's name.
std::optional<gc_node_ref_t> functionLiftOperandOf(const rt::GCGraph &graph, gc_node_ref_t value);

/// Follows `value` to the code graph and the captures of the function value it names. A bind names
/// its target in `bound` and the graph that holds its captures in `captureGraph`; a call, a member
/// read, a lift and a direct call are followed to the graph that answers them. When the value is a
/// closure port whose captures are not nodes of the graph being read, `codeOnly` names the code and
/// `stopWhy` says why the captures could not be named. A value asked again on the chain being read
/// is a cycle; `stopWhy` then lists the chain, and a legitimate chain is not bounded by a length
/// cap.
bool resolveFunctionValue(
    const rt::GCGraph &graph, const rt::Program *program, gc_node_ref_t value,
    ResolvedFunctionValue &out);

bool resolveFunctionValue(
    const rt::GCGraph &graph, const rt::Program *program, const ::Tuple *closureSlots,
    const camel::core::type::TupleType *closureTypes, gc_node_ref_t value,
    ResolvedFunctionValue &out);

const ::Function *knownFunctionValueInGraph(
    const rt::GCGraph &graph, const ::Tuple *closureSlots,
    const camel::core::type::TupleType *closureTypes, gc_node_ref_t value);

/// Reads the function value a tuple member of a call's answer carries, following the answer call to
/// its callee's code graph. `read.value` is the call or value the member is read from.
bool resolveMemberFunction(
    const rt::GCGraph &graph, const rt::Program *program, const MemberRead &read,
    ResolvedFunctionValue &out);

} // namespace camel::transforms
