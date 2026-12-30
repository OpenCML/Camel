// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The edge invariants of an encoded graph, checked at every commit
 * (docs/design/graph-model/storage.cn.md 4). The owner of these rules is the finished graph,
 * executed by the seal check at commit, not the draft's writers: a node still being built answers a
 * different question.
 *
 *  - no cycle: following the inputs of a node (value, `with` and control alike) never comes back
 *    to it. A graph calls itself through other graphs, never through an edge;
 *  - the types agree along the edges: what a node produces has the type its readers need.
 *    The rules are the ones the compiler's own graphs satisfy, node kind by node kind (see
 *    checkNode); a rewrite that breaks one has built a graph that a back end would run on the
 *    wrong slot type;
 *  - a block's statements are one chain (docs/design/graph-model/model.cn.md 5.3): each statement
 *    follows one other of its block and one statement follows it. A statement with two predecessors
 *    or with two statements after it is a chain that forks, which is no chain -- the layout walks
 *    one of them and the other is reached by nothing.
 *
 * Violations are collected; the commit fails with all of them, named by graph and node.
 */

#include "camel/facts/arrangeable.h"
#include "runtime/graph_build.h"
#include "runtime/graph_validate.h"

#include "camel/core/operator_table.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/typevar.h"
#include "camel/execute/fault_isolation.h"
#include "camel/graph/graph_placement.h"
#include "camel/graph/graph_view.h"
#include "camel/graph/oper_shape.h"
#include "camel/runtime/control_regions.h"
#include "camel/runtime/cycle.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/frozen_resource_owner.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/graph_ref_check.h"
#include "camel/runtime/node_operator.h"
#include "camel/runtime/program.h"
#include "camel/runtime/resources.h"
#include "camel/runtime/type_agreement.h"
#include "camel/utils/assert.h"

#include <algorithm>
#include <array>
#include <format>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace camel::runtime {

using namespace camel::core::type;

namespace {

/// Reads a frozen graph for `camel::runtime::findInputCycle`: the data, `with`, control and sync
/// and order edges are runs of refs, and the adaptor hands out the run asked for.
class FrozenCycleEdges {
  public:
    explicit FrozenCycleEdges(const GCGraph &graph) : graph_(graph) {}

    size_t slotCount() const { return graph_.nodeCount(); }
    bool present(gc_node_ref_t ref) const {
        return graph_.containsNodeRef(ref) && graph_.node(ref)->kind != GCNodeKind::Dead;
    }
    std::span<const gc_node_ref_t> inputsOf(gc_node_ref_t ref, CycleEdgeKind kind) {
        switch (kind) {
        case CycleEdgeKind::Norm:
            return graph_.normInputsOf(ref);
        case CycleEdgeKind::With:
            return graph_.withInputsOf(ref);
        case CycleEdgeKind::Sync:
            sideEdges_.clear();
            for (const gc_node_ref_t pred :
                 graph_.view().predecessors(ref, camel::graph::EdgeKind::Sync)) {
                sideEdges_.push_back(pred);
            }
            return std::span<const gc_node_ref_t>(sideEdges_);
        case CycleEdgeKind::Order:
            sideEdges_.clear();
            for (const gc_node_ref_t pred :
                 graph_.view().predecessors(ref, camel::graph::EdgeKind::Order)) {
                sideEdges_.push_back(pred);
            }
            return std::span<const gc_node_ref_t>(sideEdges_);
        }
        return {};
    }

  private:
    const GCGraph &graph_;
    /// The predecessors of the edge kind asked for last: sync and order edges are records, not
    /// runs of refs, so the adaptor hands out this scratch until the next call.
    std::vector<gc_node_ref_t> sideEdges_;
};

class EdgeChecker {
  public:
    EdgeChecker(const Program &program, const GCGraph &graph, GraphState state)
        : program_(program), graph_(graph), state_(state), owner_(frozenResourceOwner(program)),
          table_(program.enclosingTable(graph)) {}

    std::vector<std::string> run() {
        checkNodeTypeIds();
        checkReturnValueType();
        checkWritings();
        checkOrderEdges();
        checkSyncEdges();
        checkSyncChainForks();
        checkBranchBackReferences();
        findCycle();
        for (auto it = graph_.nodes().begin(); it != graph_.nodes().end(); ++it) {
            checkNode(it.ref(), **it);
        }
        return std::move(violations_);
    }


    /// The violations of `checkPortTypes` alone: a graph's ports are the parameters its own
    /// signature declares. Asked of every graph a commit encodes, beside the seal
    /// (`validateRuntimeGraphPortTypes`, below), which is why it is not one of the checks `run()`
    /// makes on every graph.
    std::vector<std::string> portTypeViolations() {
        checkPortTypes();
        return std::move(violations_);
    }

  private:
    /**
     * The four references a graph's numbering can break -- see
     * camel::runtime::checkGraphCrossReferences, which this calls. It lives outside this class
     * because the encoder runs the same four checks on the graph it is about to publish: a draft
     * can hold a number that its own graph cannot resolve, and a frozen graph that is refused here
     * and encoded there would be two answers.
     */
    void checkBranchBackReferences() {
        for (const std::string &violation : camel::runtime::crossReferenceViolations(graph_)) {
            violations_.push_back(violation);
        }
    }

    /**
     * Every type id a frozen node names came from the type table's interning path, and the debug
     * assertion is this check: `TypeTable::adopt` -- the door an id could be handed to an object
     * beside the table, which is how a type's *object identity* got written into a graph -- is
     * gone, so an id the table does not hold is a type no path built. A build without assertions
     * still reports it here rather than reading a type out of the table's range.
     */
    void checkNodeTypeIds() {
        const auto &table = TypeTable::instance();
        for (auto it = graph_.nodes().begin(); it != graph_.nodes().end(); ++it) {
            const GCNode &node = **it;
            if (node.typeId != kNoTypeId && !table.holds(node.typeId)) {
                violations_.push_back(
                    std::format(
                        "graph '{}' node {}: names type id {} the type table does not hold",
                        graph_.name(),
                        it.ref(),
                        node.typeId));
            }
        }
        GUARD(
            violations_.empty(),
            "A frozen graph names a type id that did not come from the type table's interning "
            "path (see typeIdOf in src/runtime/graph.cpp).");
    }

    /**
     * A graph's ports are the parameters its own signature declares: a port node's value is what a
     * caller passes, and `funcType()` is what the caller is told the parameter is. They are one
     * statement about one parameter, written twice -- once as a node the graph computes with, once
     * as an entry of the function type a call site, a translation and the entry-argument reader go
     * by -- so a graph that publishes both is a graph that publishes two answers to one question.
     *
     * "The parameters its signature declares" is the parameters that take a port, and which those
     * are is itself a rule of the signature: a parameter typed `()` is a place the graph answers,
     * not an argument it takes, so it holds no port (the rule's one statement is
     * `portParametersOf`, src/stdlib/transforms/transpose/signature.h; the walk below restates it).
     * Reading the port list as one port per declared parameter refused a graph the transform wrote
     * by that rule -- a backward half declaring `((), float)` and holding the tangent's one port.
     *
     * Which of the two a reader believes today is not one answer. A call site is checked against
     * the port node (`EdgeChecker::checkCall`, which reads `callee->node(ports[i])->dataType()`),
     * the value a graph hands on is checked against the signature (`checkReturnValueType` below,
     * which reads `funcType()->exitType()`), the frame is laid out from the node types
     * (`GCGraph::runtimeDataType`) and the entry arguments are read through the signature. A draft
     * that republishes a graph under another signature -- `GraphDraft::setFuncType`, which is how a
     * fold, a retype and `test::commit_tier` all write a new signature -- moves the second and
     * leaves the first where it was, so the graph says `float` to its callers and `int` to its own
     * body. Without this check, no path asks whether the two are the same promise:
     * with `test/cases/opt/commit_checks/port_type.cml` and a draft that writes one
     * graph's signature over another's port nodes, the commit publishes the graph and every plan
     * stays green.
     *
     * The relation is the seal's own one spelling of "the types agree" (`typesCompatible`,
     * camel/runtime/graph.h), not a stricter one written here: two parameters that agree in either
     * assignability direction, unify, or are `void` are the same promise, which is what keeps this
     * check from refusing the graphs the call-edge and exit checks already accept.
     *
     * The two lists are walked together only as far as both of them reach, and neither list's
     * length is judged against the other's by the walk itself: an instance of a generic function
     * carries its type argument as a `with` port the signature of the instance does not declare
     * (`math::is_inf<float>` publishes one `with` port and declares no capture, which is what a
     * call to it passes and what the call edge counts), so the two counts are two questions and not
     * one. The one direction that is judged is a *norm* port past the last parameter that takes
     * one, below: no shape of a program has one, and it is where an edit that adds a port owes the
     * declaration that names it.
     *
     * This is asked of every graph a commit encodes, in every build (see
     * `validateRuntimeGraphPortTypes` below for where it is called). It is asked of every graph and
     * not only of one the commit gave another signature, because a graph that is wrong from the
     * moment it is made would otherwise be missed: a specialization whose norm-port list is one
     * entry short of the signature it publishes gives the port of parameter 0 the type of parameter
     * 1
     * (`walk$spec0` in `test/cases/opt/generic/specialize_dim_name_recursion.cml` declared
     * `(n: int, xs: f32[n])` over one port whose type was `f32[n]`).
     *
     * The port of a `var` parameter holds the variable and the parameter is typed by
     * its value -- the relation `reinferDraftTypes` holds the signature to when it re-infers one
     * (src/kernel/runtime/draft_types.cpp) -- so both sides are read by value, and the declaration
     * and the port node are judged the same way whichever of the two a rewrite moved.
     */
    void checkPortTypes() {
        camel::core::type::FunctionType *funcType = graph_.funcType();
        if (funcType == nullptr) {
            return;
        }
        const std::span<const gc_node_ref_t> norm = graph_.normPorts();
        const std::span<const gc_node_ref_t> with = graph_.withPorts();
        // How the port list lines up with the parameters is a statement of the builder, and the two
        // shapes a walked graph has are told apart by the two counts:
        //
        // * one port per parameter -- the counts are equal -- so position `i` is parameter `i`;
        // * a port per parameter that takes one -- fewer ports than parameters -- where a parameter
        //   typed `()` is one the graph **answers** rather than takes (the empty member a lifted
        //   half answers for a parameter with no tangent space, `Tangent<int>` being `()`), so it
        //   holds no port and the ports run over the parameters that take one, in their order.
        //
        // The second rule has one statement in this code base, `portParametersOf`
        // (src/stdlib/transforms/transpose/signature.h: "`normPorts()` position `i` belongs to the
        // parameter `portParametersOf(...)[i]`; a `()` place is an answer the half gives and never
        // an argument it takes, so it takes none"), which is what the halved graphs of a transform
        // are written by. The kernel holds the signature and not that layer's reading of it, so the
        // rule is restated here as the one fact it can ask -- whether a declared type is the empty
        // tuple
        // -- and only in the count shape that rule describes: a lifted graph (`jvp_of_*`) writes a
        // port for its `()` slots too, and reading its ports by the halved rule refused it (its
        // third port was a `()` the rule had already passed over).
        // Judge the two shapes: one port per parameter, or one fewer port per `()` parameter.
        size_t taken = 0;
        if (norm.size() == funcType->normTypesCount()) {
            for (size_t i = 0; i < norm.size(); ++i) {
                judgePort(norm[i], funcType->normTypeAt(i), "parameter", i);
            }
            taken = norm.size();
        } else {
            for (size_t i = 0; i < funcType->normTypesCount() && taken < norm.size(); ++i) {
                if (declaresNoPort(funcType->normTypeAt(i))) {
                    continue;
                }
                judgePort(norm[taken], funcType->normTypeAt(i), "parameter", i);
                ++taken;
            }
        }
        for (size_t i = 0; i < with.size() && i < funcType->withTypesCount(); ++i) {
            judgePort(with[i], funcType->withTypeAt(i), "capture", i);
        }
        // One direction of the two lengths *is* judged, and it is the one the walk above cannot
        // reach: a port node past the last parameter that takes one. The other direction is the
        // `with` exemption above (an instance's type argument is a `with` port its signature does
        // not declare) and stays unjudged, but an ordinary parameter has no such shape: a graph
        // that holds one more port node than it declares parameters hands a caller's argument to a
        // parameter the caller was never told about (`add_param` adds the port, and the declaration
        // that would name it -- the block head -- is a write of its own). Refusing it names the
        // port node and the count, so the message says which one is the one the signature does not
        // declare rather than "the graph is inconsistent".
        if (norm.size() > taken) {
            for (size_t i = taken; i < norm.size(); ++i) {
                violations_.push_back(
                    std::format(
                        "graph '{}' declares {} parameter(s) the graph takes and holds {} port "
                        "node(s): port node {} (port {}) is one its signature does not declare",
                        graph_.name(),
                        taken,
                        norm.size(),
                        norm[i],
                        i));
            }
        }
    }

    /// Whether a declared parameter takes no port: it is typed `()`, the empty tuple -- the place a
    /// halved graph answers and never an argument it takes. See `checkPortTypes` for where the rule
    /// comes from.
    static bool declaresNoPort(const Type *type) {
        if (type == nullptr || type->code() != TypeCode::Tuple) {
            return false;
        }
        const auto *tuple = static_cast<const camel::core::type::TupleType *>(type);
        return tuple->size() == 0;
    }

    /// One parameter: the type the signature declares it as, and the type the port node a graph
    /// publishes for it carries. See `checkPortTypes`.
    void judgePort(gc_node_ref_t port, Type *declared, const char *what, size_t index) {
        const GCNode *node = graph_.node(port);
        if (node == nullptr) {
            return; // no node answers that number: `validateRuntimeGraphPayloadImpl` owns it
        }
        // Both sides are read by value: the port of a `var` parameter holds the variable, and the
        // parameter itself is typed by that variable's value (`var int` and `int` are one promise).
        declared     = camel::core::type::valueTypeOf(declared);
        Type *actual = camel::core::type::valueTypeOf(node->dataType());
        if (isUndecidedType(declared) || isUndecidedType(actual)) {
            return; // a type the reading cannot fill in is not another type (as in
                    // checkReturnValueType)
        }
        if (compatible(declared, actual)) {
            return;
        }
        violations_.push_back(
            std::format(
                "graph '{}' declares {} {} as '{}', and its port node {} carries a '{}'",
                graph_.name(),
                what,
                index,
                show(declared),
                port,
                show(actual)));
    }

    /// The value a graph hands on is a value of the type the graph declares: that is the promise a
    /// caller reads off the signature, and the shape a back end trusts when it writes the result
    /// into the declared slot. "Of the type" is the relation a position holds a value to everywhere
    /// else -- `Type::assignableFrom`, the same judgement the builder makes at a `return` and at
    /// every argument (design principles 7.1): equality for the numbers and the texts (nothing is
    /// converted, so an `int` value under a `float` declaration is a mismatch and not a widening),
    /// `float[3]` where `float[]` is declared, `float[]` where `float[..]` is, and `T?` / `T!` only
    /// from themselves -- the boxed form, which is the shape a second writing of the exit leaves
    /// out: that is how the node VM came to write a slot of another shape.
    ///
    /// Four declared types are not judged, and each says why:
    ///
    ///   * `void`: a function that declares `void` hands on the value it computes and the caller
    ///     reads nothing back, so the value is kept in the graph and no return is recorded
    ///     (`setGraphReturnFromResult`). `func f(): void { 42 }` is a legal program whose exit
    ///     names an `int` under a `void` signature -- the purity of a function type is likewise no
    ///     difference the value's type shows -- and judging the pair would refuse it
    ///     (`test/cases/runtime/exit_type/legal_exits.cml`, `void_hands_on_its_value`).
    ///   * an undecided type (`Ref`, a type variable): an undecided type is not another type, and
    ///     a committed graph holds none (design principles 7.1). `validateRuntimeGraphTypes` owns
    ///     that question; asking it a second time here would give it two answers.
    ///   * no declared exit type: the builder takes the exit type from the value the graph returns,
    ///     so there is no promise to break. Camel has no `any` to stand in for one (5.10) -- an
    ///     empty declaration is not "no type", it is "whatever the body returns".
    ///   * a graph whose exit is a fault boundary (`FaultsBecomeErrors`, a `try` block's body): the
    ///     value the body hands on is boxed by the exit itself, so the declared type is that
    ///     value's with the boundary applied (see `checkReturnValueType`).
    ///
    /// Everything else is judged, tagged or not. With a rule library that replaces the node a
    /// function returns by a value of
    /// another type (`import { rewrite } from rewrite`): `func target(n: float): float` handed on a
    /// `float[]` and the run printed `6.3956244425295e-310` -- the array's address read as a float
    /// -- and `func target(n: int): int` handed on a `float` and printed `4612811918334230528`,
    /// both with exit code 0 and nothing refused anywhere. Neither graph is a defect of the
    /// compiler: the rewrite's right side is not of the type of its left side
    /// (`test/cases/runtime/exit_type/float_declared_array_returned.cml` and
    /// `test/cases/runtime/exit_type/int_declared_float_returned.cml`).
    ///
    /// The graph's name is the function the writer declared: a frozen node carries no origin
    /// column the seal could turn into a file and a line (`GCGraph::nodeOrigin` answers an id, and
    /// there is no source context here to resolve it), so the value it hands on is named by the
    /// node's ref and by the source name of its value when it has one -- enough to find it under
    /// `std::gir`.
    void checkReturnValueType() {
        const gc_node_ref_t returned = graph_.returnNodeRef();
        if (returned == kInvalidNodeRef || graph_.returnKind() == GCReturnKind::None) {
            return;
        }
        const GCNode *node                        = graph_.returnNode();
        camel::core::type::FunctionType *funcType = graph_.funcType();
        if (node == nullptr || funcType == nullptr || !funcType->hasExitType()) {
            return;
        }
        camel::core::type::Type *declared = funcType->loweredExitType();
        camel::core::type::Type *actual   = node->dataType();
        if (declared == nullptr || actual == nullptr || declared->equals(actual)) {
            return;
        }
        // A `void` declaration promises nothing about the value, and an undecided type is not a
        // different type (see the comment above).
        if (declared->code() == TypeCode::Void || isUndecidedType(declared) ||
            isUndecidedType(actual)) {
            return;
        }
        if (declared->assignableFrom(actual)) {
            return;
        }
        // A graph whose exit is a fault boundary (a `try` block's body, GraphExitBehavior::
        // FaultsBecomeErrors) hands the caller its value boxed: the exit turns a fault that reached
        // it into the error of that value, so what it declares is the value's own type with the
        // boundary applied -- `T` gives `T!`, and a value that already is `U!` keeps it, because
        // there is no `U!!` (design principles 3.6). The value node is the body's, and the exit is
        // what makes it the declared type.
        if (graph_.exitBehavior() == GraphExitBehavior::FaultsBecomeErrors &&
            declared->equals(camel::execute::faultIsolationResultType(actual))) {
            return;
        }
        std::string what = std::format(
            "the value the graph '{}' hands on has type '{}', and the graph declares '{}'",
            graph_.name(),
            actual->toString(),
            declared->toString());
        const std::string_view name = graph_.nodeName(returned);
        if (!name.empty()) {
            what += std::format(", the value '{}'", name);
        }
        report(returned, what);
    }

    /// A type that is still being decided: a name whose target is not filled in, or a type
    /// variable. Neither is a type a value of another type could fail to be (design principles
    /// 7.1: every type on a committed graph is determined), so a judge of assignability leaves
    /// them alone rather than reading "not assignable" out of "not known yet".
    static bool isUndecidedType(const Type *type) {
        return type->code() == TypeCode::Ref || type->code() == TypeCode::TypeVar;
    }

    /// The question the sync edges of this check ask is whether a node may hold a chain place, not
    /// whether it does: a graph a builder or a pass leaves behind can name a call whose callee is
    /// not finished yet, and a later pass folds the chain statements of that callee away, leaving
    /// an edge whose end is no chain statement by the placement reading. `is_chain_statement` with
    /// the `Program` (graph_placement.h) is that placement reading -- whether a node occupies a
    /// chain place -- and it follows a direct call's callee; here a direct call is accepted on
    /// either side of a sync edge whatever its callee holds, as the builder placed it. The
    /// placement reading is the one the builder and the passes write by.
    static bool canStartSyncEdge(const GCGraph &graph, gc_node_ref_t ref) {
        if (graph::is_chain_statement(graph, ref)) {
            return true;
        }
        const GCNode *node = graph.node(ref);
        if (node != nullptr && node->kind == GCNodeKind::Func) {
            return !graph.view().successors(ref, camel::graph::EdgeKind::Sync).empty() ||
                   graph.view().predecessors(ref, camel::graph::EdgeKind::Sync).empty();
        }
        return node != nullptr &&
               graph.view().predecessors(ref, camel::graph::EdgeKind::Sync).empty();
    }

    std::optional<uint32_t> ownBlockValueRegion(gc_node_ref_t ref) const {
        const uint32_t actual = controlBlockOf(ref);
        if (actual == 0 && (graph_.exitNodeRef() == ref || graph_.outputNodeRef() == ref ||
                            graph_.returnNodeRef() == ref)) {
            return 0;
        }
        for (uint32_t id = 1; id < graph_.regionCount(); ++id) {
            const GCRegion *record = graph_.region(id);
            if (record == nullptr || record->kind == GCRegionKind::Dead || record->result != ref) {
                continue;
            }
            uint32_t block = id;
            while (block != 0) {
                const GCRegion *enclosing = graph_.region(block);
                if (enclosing == nullptr) {
                    break;
                }
                if (enclosing->kind != GCRegionKind::Inline) {
                    break;
                }
                block = enclosing->parent;
            }
            if (block == actual) {
                return block;
            }
        }
        return std::nullopt;
    }

    bool reachesOwnBlockValue(gc_node_ref_t ref) const {
        std::vector<bool> seen(graph_.nodeCount(), false);
        std::vector<gc_node_ref_t> work{ref};
        while (!work.empty()) {
            const gc_node_ref_t current = work.back();
            work.pop_back();
            if (!graph_.containsNodeRef(current) || seen[current]) {
                continue;
            }
            seen[current] = true;
            if (ownBlockValueRegion(current).has_value()) {
                return true;
            }
            for (auto users :
                 {graph_.view().users(current, camel::graph::PortGroup::Normal),
                  graph_.view().users(current, camel::graph::PortGroup::Context)}) {
                for (gc_node_ref_t user : users) {
                    if (graph_.containsNodeRef(user) && !seen[user]) {
                        work.push_back(user);
                    }
                }
            }
        }
        return false;
    }

    bool canEndSyncEdge(const GCGraph &graph, gc_node_ref_t ref) const {
        const GCNode *node = graph.node(ref);
        if (node == nullptr) {
            return false;
        }
        if (node->kind == GCNodeKind::Gate) {
            return !graph.view().successors(ref, camel::graph::EdgeKind::Sync).empty() ||
                   reachesOwnBlockValue(ref);
        }
        if (node->kind == GCNodeKind::Func) {
            // The same tolerance the start of an edge takes: a direct call may hold a chain place
            // whichever callee it names (`canStartSyncEdge`).
            return true;
        }
        if (graph::is_chain_statement(graph, ref)) {
            return true;
        }
        return graph.view().successors(ref, camel::graph::EdgeKind::Sync).empty() &&
               ownBlockValueRegion(ref).has_value();
    }

    static bool continuesSyncChain(const GCGraph &graph, gc_node_ref_t ref) {
        const GCNode *node = graph.node(ref);
        // A direct call is a chain place either way (`canStartSyncEdge`): `is_chain_statement`
        // here answers the kind-only reading, and a call whose callee holds no chain statement may
        // still stand where a builder put it.
        return node != nullptr &&
               (!graph.view().successors(ref, camel::graph::EdgeKind::Sync).empty() ||
                (node->kind != GCNodeKind::Gate && graph::is_chain_statement(graph, ref)));
    }

    /// A node that only reads the resources it reaches. A read after a write waits on the write by
    /// a sync edge (evaluation 6.9), but that edge is the read's wait and not a link of the
    /// statement chain: several reads may wait on one write, and a read does not continue the
    /// chain the write stands on. `resourcesOf` is the fact's own reading of the node's accesses.
    bool isReadOnlyAccess(gc_node_ref_t ref) const {
        const NodeResources resources = resourcesOf(owner_, graph_, ref);
        if (resources.accesses.empty()) {
            return false;
        }
        for (const NodeAccess &access : resources.accesses) {
            if (access.mode != sem::AccessMode::Read) {
                return false;
            }
        }
        return true;
    }

    /// Whether the sync edge `pred -> user` is only a read's wait on a write. A node that reads
    /// one resource and writes another still waits on the write by a sync edge (evaluation 6.9);
    /// that edge is not a link of the statement chain, however that statement uses other
    /// resources. The wait is one on a resource both accesses name, and the later side must not
    /// write it: a later write is the chain's next statement, not a read waiting on the write.
    bool readsOnlyTheWrite(gc_node_ref_t pred, gc_node_ref_t user) const {
        const NodeResources earlier = resourcesOf(owner_, graph_, pred);
        const NodeResources later   = resourcesOf(owner_, graph_, user);
        bool waits                  = false;
        for (const NodeAccess &written : earlier.accesses) {
            if (!sem::writes(written.mode) || written.anyValue) {
                continue;
            }
            for (const NodeAccess &access : later.accesses) {
                if (access.anyValue || written.resource.cls != access.resource.cls ||
                    !(written.resource == access.resource)) {
                    continue;
                }
                if (written.resource.cls != sem::ResourceClass::Ambient &&
                    written.value != access.value) {
                    continue;
                }
                if (sem::writes(access.mode)) {
                    return false;
                }
                waits = true;
            }
        }
        return waits;
    }

    /// Whether the sync edge `pred -> user` is an effect, may-fault node or chain-place GATE of a
    /// body an inline splice moved into the block waiting on the statement written before the call
    /// (evaluation 4; model 5.2): the user is code the splice moved into the block -- its own
    /// region is an `Inline` region -- and the pred is code of the block around it. The splice
    /// writes that wait for every node the body's own sync waits do not carry to the statement
    /// before the call, so a fault in that statement still stops the body's effects; the body's
    /// other effects follow the body's own chain, so the edge is beside the block's chain and not a
    /// link of it (a read's wait is beside it the same way, and a GATE's waits are not links
    /// either).
    bool inlinedEffectWait(gc_node_ref_t pred, gc_node_ref_t user) const {
        const auto inlineRegionOf = [&](gc_node_ref_t ref) -> uint32_t {
            uint32_t region = graph_.nodeRegion(ref);
            for (uint32_t steps = 0; region != 0 && region < graph_.regionCount(); ++steps) {
                const GCRegion *enclosing = graph_.region(region);
                if (enclosing == nullptr) {
                    return 0;
                }
                if (enclosing->kind == GCRegionKind::Inline) {
                    return region;
                }
                region = enclosing->parent;
            }
            return 0;
        };
        const uint32_t inlineRegion = inlineRegionOf(user);
        if (inlineRegion == 0) {
            return false;
        }
        for (uint32_t region = graph_.nodeRegion(pred), steps = 0;
             region != 0 && region < graph_.regionCount();
             ++steps) {
            if (region == inlineRegion) {
                return false;
            }
            const GCRegion *enclosing = graph_.region(region);
            if (enclosing == nullptr) {
                break;
            }
            region = enclosing->parent;
        }
        return true;
    }

    /// Whether the sync edge `pred -> user` is a wait beside the statement chain rather than a link
    /// of it: a read waiting on a write it reads (evaluation 6.9), or an effect/may-fault node of
    /// an inlined body waiting on the statement before the call (evaluation 4). Every other sync
    /// edge to a statement is the chain link, and only one statement follows one other.
    bool waitsBesideChain(gc_node_ref_t pred, gc_node_ref_t user) const {
        return readsOnlyTheWrite(pred, user) || inlinedEffectWait(pred, user);
    }

    void checkSyncEdges() {
        if (!graph_.hasSyncEdges()) {
            return;
        }
        for (gc_node_ref_t edgeUser = 0; edgeUser < graph_.nodeCount(); ++edgeUser) {
            for (const gc_node_ref_t edgePred :
                 graph_.view().predecessors(edgeUser, camel::graph::EdgeKind::Sync)) {
                const auto bad = [&](const std::string &what) {
                    violations_.push_back(
                        std::format(
                            "graph '{}': sync edge {} -> {} {}",
                            graph_.name(),
                            edgePred,
                            edgeUser,
                            what));
                };
                if (!graph_.containsNodeRef(edgeUser) || !graph_.containsNodeRef(edgePred)) {
                    bad("names a node the graph does not have");
                    continue;
                }
                const GCNode *user = graph_.node(edgeUser);
                const GCNode *pred = graph_.node(edgePred);
                if (user->kind == GCNodeKind::Dead || pred->kind == GCNodeKind::Dead) {
                    bad("names a node a rewrite removed");
                    continue;
                }
                if (edgeUser == edgePred) {
                    bad("chains a node to itself");
                    continue;
                }
                // A GATE is where a block or a region hands its value on, and what it waits for is
                // the block's or the region's own affair: it takes sync edges from any statement of
                // its region, in any number, and it is not a link of a statement chain.
                const bool toGate = user->kind == GCNodeKind::Gate;
                if (!toGate && !isReadOnlyAccess(edgeUser) &&
                    !waitsBesideChain(edgePred, edgeUser) && !canEndSyncEdge(graph_, edgeUser)) {
                    bad(std::format(
                        "ends on a node that is not a statement, a chain GATE, or the block's "
                        "value "
                        "(kind {}, data type '{}')",
                        static_cast<int>(user->kind),
                        user->dataType() != nullptr ? user->dataType()->toString() : "-"));
                    continue;
                }
                if (!toGate && !canStartSyncEdge(graph_, edgePred)) {
                    bad(std::format(
                        "starts at a node that is not a statement, a branch, or "
                        "a chain head (kind {}, data type '{}')",
                        static_cast<int>(pred->kind),
                        pred->dataType() != nullptr ? pred->dataType()->toString() : "-"));
                    continue;
                }
                const bool terminalValueGate =
                    user->kind == GCNodeKind::Gate &&
                    graph_.view().successors(edgeUser, camel::graph::EdgeKind::Sync).empty() &&
                    ownBlockValueRegion(edgeUser).has_value();
                if (!toGate && controlBlockOf(edgeUser) != controlBlockOf(edgePred) &&
                    !terminalValueGate) {
                    bad(std::format(
                        "joins two blocks: {} is in the block of region {} and {} in region {}",
                        edgePred,
                        controlBlockOf(edgePred),
                        edgeUser,
                        controlBlockOf(edgeUser)));
                    continue;
                }
                // A GATE is where a block or a region hands its value on, and it waits for as many
                // nodes as the block or region owes, writes included; every other node of the
                // chain follows one statement. A read's wait on a write and an inlined body's
                // effects' waits on the statement before the call are beside the chain: they are
                // not predecessors of the chain the statement stands on.
                if (!toGate) {
                    size_t links = 0;
                    for (const gc_node_ref_t predecessor :
                         graph_.view().predecessors(edgeUser, camel::graph::EdgeKind::Sync)) {
                        if (!waitsBesideChain(predecessor, edgeUser)) {
                            ++links;
                        }
                    }
                    if (links > 1) {
                        bad("is the second predecessor of one statement");
                    }
                }
            }
        }
    }

    /// The block a statement is written in: the innermost region that holds code of its own, with
    /// the region an inline splice gave the code it moved looked through -- that code is the code
    /// of the block it was moved into (docs/design/evaluation/evaluation.cn.md 4), which is exactly
    /// what `statementRegionOf` reads back in the fact layer (`facts/chain_place.cpp`, beside
    /// `sameSyncBlock`). Nothing else is looked through: a region that holds code of its own -- an
    /// arm, a part of a loop, a block written as a statement -- separates blocks, and its chain is
    /// its own.
    uint32_t controlBlockOf(gc_node_ref_t ref) const {
        uint32_t region = graph_.nodeRegion(ref);
        while (region != 0) {
            const GCRegion *enclosing = graph_.region(region);
            if (enclosing == nullptr || enclosing->kind != GCRegionKind::Inline) {
                break;
            }
            region = enclosing->parent;
        }
        return region;
    }

    /// The other half of 5.3, and the one a splice can break: a block's statements are one chain,
    /// so one statement follows one other at most *and* one statement follows it. `checkSyncEdges`
    /// reads the first half back; this is the second. Two statements of one block following the
    /// same statement is a chain that forks, which is no chain: the layout takes one of the two and
    /// the other is reached by nothing, so its work does not happen and a program that prints twice
    /// prints once. The owner of this rule is the finished graph, executed by the seal check at
    /// commit, not the draft's writers.
    ///
    /// What counts is the chain 5.3 and 3.4 make. A node the model lets a pass arrange freely is
    /// not on the chain at all (3.4: a sync block orders its effects, and a node that is pure and
    /// cannot fault has no order to keep), so an edge forking there is nothing to report. A GATE is
    /// where a chain's tail hands its value on (5.3) -- an end of the chain, not a continuation of
    /// it -- and a value that several nested blocks hand on is reached from the one tail by one
    /// GATE each.
    ///
    /// The splice resolves a statement's place again once the body's code is in
    /// (`resolvePlaceForks`, src/kernel/runtime/draft_inline.cpp) and moves a statement that finds
    /// itself following one a second statement follows to the end of the chain growing from it. The
    /// move is refused when that end waits on the statement being moved -- moving it would put the
    /// graph on a cycle of inputs -- and the fork then stands: the splice has no other place to put
    /// the statement, so the graph it would leave is one the model does not have. No such graph is
    /// frozen: this names the statement the two follow, which is where the defect is looked for,
    /// instead of leaving a chain the layout may walk one way and silently drop the other.
    void checkSyncChainForks() {
        if (!graph_.hasSyncEdges()) {
            return;
        }
        std::unordered_map<gc_node_ref_t, std::vector<gc_node_ref_t>> followers;
        for (gc_node_ref_t edgeUser = 0; edgeUser < graph_.nodeCount(); ++edgeUser) {
            for (const gc_node_ref_t edgePred :
                 graph_.view().predecessors(edgeUser, camel::graph::EdgeKind::Sync)) {
                if (!graph_.containsNodeRef(edgeUser) || !graph_.containsNodeRef(edgePred)) {
                    continue; // reported by checkSyncEdges
                }
                const GCNode *user = graph_.node(edgeUser);
                const GCNode *pred = graph_.node(edgePred);
                if (user->kind == GCNodeKind::Dead || pred->kind == GCNodeKind::Dead) {
                    continue; // reported by checkSyncEdges
                }
                if (user->kind == GCNodeKind::Gate || isReadOnlyAccess(edgeUser) ||
                    waitsBesideChain(edgePred, edgeUser) || !continuesSyncChain(graph_, edgeUser) ||
                    !canStartSyncEdge(graph_, edgePred)) {
                    continue; // a block value, a read or an inlined effect waits but continues no
                              // chain
                }
                // A direct call's callee is a by-name reference. The encoder checks the structure
                // before the program's environment table is attached, so a call there has no
                // footprint to read: its wait on a write and its chain place look alike, and its
                // resources are empty rather than read-only. The compiled program is checked again
                // once the table is attached (`validateRuntimeGraphCalls`, after `builder_env`),
                // where the call resolves; a call that cannot be followed here is not counted as
                // one of the statements that follow `pred`.
                if (user->kind == GCNodeKind::Func && program_.envTables() == nullptr) {
                    continue;
                }
                if (controlBlockOf(edgeUser) != controlBlockOf(edgePred)) {
                    continue; // reported by checkSyncEdges
                }
                followers[edgePred].push_back(edgeUser);
            }
        }
        for (const auto &[pred, users] : followers) {
            if (users.size() < 2) {
                continue;
            }
            std::string named;
            for (gc_node_ref_t user : users) {
                if (!named.empty()) {
                    named += ", ";
                }
                named += std::to_string(user);
            }
            violations_.push_back(
                std::format(
                    "graph '{}': sync chain forks at node {} (kind {}): statements {} follow it, "
                    "and a block's statements are one chain (docs/design/graph-model/model.cn.md "
                    "5.3)",
                    graph_.name(),
                    pred,
                    static_cast<int>(graph_.node(pred)->kind),
                    named));
        }
    }

    /// The rule the design has the seal check enforce (docs/design/graph-model/model.cn.md 5.2): an
    /// order edge only orders, and only something that has an order can carry one.
    void checkOrderEdges() {
        if (!graph_.hasOrderEdges()) {
            return;
        }
        for (gc_node_ref_t edgeUser = 0; edgeUser < graph_.nodeCount(); ++edgeUser) {
            for (const gc_node_ref_t edgePred :
                 graph_.view().predecessors(edgeUser, camel::graph::EdgeKind::Order)) {
                const auto bad = [&](const std::string &what) {
                    violations_.push_back(
                        std::format(
                            "graph '{}': order edge {} -> {} {}",
                            graph_.name(),
                            edgePred,
                            edgeUser,
                            what));
                };
                if (!graph_.containsNodeRef(edgeUser) || !graph_.containsNodeRef(edgePred)) {
                    bad("names a node the graph does not have");
                    continue;
                }
                const GCNode *user = graph_.node(edgeUser);
                const GCNode *pred = graph_.node(edgePred);
                if (user->kind == GCNodeKind::Dead || pred->kind == GCNodeKind::Dead) {
                    bad("names a node a rewrite removed");
                    continue;
                }
                if (edgeUser == edgePred) {
                    bad("orders a node after itself");
                    continue;
                }
                if (nodeTakesNoOrder(graph_, edgeUser)) {
                    bad("is on a pure node, which nothing orders");
                }
                if (const uint32_t region = crossedControlRegion(edgePred, edgeUser); region != 0) {
                    bad(std::format(
                        "enters region {}; an arm or a part of a loop runs as a whole, so the "
                        "order it "
                        "has with the code around it is written on the node that owns the region "
                        "(docs/design/graph-model/model.cn.md 5.2)",
                        region));
                }
            }
        }
    }

    /// The control region an order edge would cross, 0 when it crosses none. The owner of this rule
    /// is the finished graph, executed by the seal check at commit, not the draft's writers. An
    /// order edge orders two nodes that both run, and an arm or a part of a loop runs as a whole
    /// with the node that owns it: the order such a region has with the code around it is an order
    /// on the owner (the `PICK` or the `LOOP`), never one that reaches inside the region
    /// (docs/design/evaluation/resources.cn.md docs/design/graph-model/model.cn.md 5.2; the builder
    /// puts them there through `GraphDraft::rehomeOrderEdges`). A region that only records where
    /// code came from -- an inlined body, a tagged block -- is looked through: it holds no
    /// execution of its own (section 5.8).
    uint32_t crossedControlRegion(gc_node_ref_t pred, gc_node_ref_t user) const {
        const std::vector<uint32_t> predChain = controlRegionChain(pred);
        const std::vector<uint32_t> userChain = controlRegionChain(user);
        size_t common                         = 0;
        while (common < predChain.size() && common < userChain.size() &&
               predChain[common] == userChain[common]) {
            ++common;
        }
        if (common == predChain.size() && common == userChain.size()) {
            return 0; // both ends are in the one control region that holds them
        }
        // A node inside a deeper region stands for the owner of the first region the two ends do
        // not share; the owner is where the edge belongs. Any other end is where it is.
        const auto movedInside = [&](gc_node_ref_t end, const std::vector<uint32_t> &chain) {
            if (common >= chain.size()) {
                return false;
            }
            const GCRegion *region = graph_.region(chain[common]);
            return region != nullptr && region->owner != end;
        };
        if (movedInside(pred, predChain)) {
            return predChain[common];
        }
        if (movedInside(user, userChain)) {
            return userChain[common];
        }
        return 0;
    }

    /// The control regions a node runs with, outermost first: the arms and the parts of a loop.
    std::vector<uint32_t> controlRegionChain(gc_node_ref_t ref) const {
        std::vector<uint32_t> chain;
        for (uint32_t region = graph_.nodeRegion(ref); region != 0;) {
            const GCRegion *record = graph_.region(region);
            if (record == nullptr) {
                break;
            }
            if (record->kind == GCRegionKind::Arm || record->kind == GCRegionKind::LoopCond ||
                record->kind == GCRegionKind::LoopBody ||
                record->kind == GCRegionKind::LoopFilter) {
                chain.push_back(region);
            }
            region = record->parent;
        }
        std::reverse(chain.begin(), chain.end());
        return chain;
    }

    /// The equivalences between nodes (the Tabled state): a graph validated as another state has
    /// none; in this one each names two nodes that compute a value of the same type, in the same
    /// control region (the graph's `core.controlRegions` fact, the same answer the merge asks),
    /// and the graph says so by its flag.
    void checkWritings() {
        const auto log = graph_.writings();
        if (log.empty() != graph_.executable()) {
            violations_.push_back(
                std::format(
                    "graph '{}': {} equivalences between nodes but {} the flag that says so",
                    graph_.name(),
                    log.empty() ? "has no" : "has",
                    log.empty() ? "has" : "lacks"));
        }
        if (log.empty()) {
            return;
        }
        if (state_ != GraphState::Tabled) {
            violations_.push_back(
                std::format(
                    "graph '{}': values have several writings, which this state does not allow",
                    graph_.name()));
            return;
        }
        // One reading of the graph's control regions for all the equivalences below; the fact is
        // the same one the merge and the key read, not a tree built for this check.
        const ControlRegions regions(graph_);
        for (size_t i = 0; i < log.size(); ++i) {
            const WritingUnion &entry = log[i];
            const auto bad            = [&](const char *what) {
                violations_.push_back(
                    std::format("graph '{}': equivalence {} {}", graph_.name(), i, what));
            };
            if (!graph_.containsNodeRef(entry.a) || !graph_.containsNodeRef(entry.b)) {
                bad("names a node the graph does not have");
                continue;
            }
            const GCNode *a = graph_.node(entry.a);
            const GCNode *b = graph_.node(entry.b);
            if (a->kind == GCNodeKind::Dead || b->kind == GCNodeKind::Dead) {
                bad("names a node a rewrite removed");
            } else if (
                camel::core::type::TypeTable::instance().canonicalIdOf(a->typeId) !=
                camel::core::type::TypeTable::instance().canonicalIdOf(b->typeId)) {
                // By the canonical id, which is the structural identity of the type: two nodes
                // whose types are one type under `equals` (the names in a key erased) have one
                // canonical id, so this is "the same type" and not "the same object".
                bad("is between nodes of different types");
            } else if (regions.controlOf(entry.a) != regions.controlOf(entry.b)) {
                bad("is between nodes of different control regions");
            }
        }
    }

    Type *typeOf(gc_node_ref_t ref) const {
        const GCNode *node = graph_.node(ref);
        return node ? node->dataType() : nullptr;
    }

    static std::string show(const Type *type) { return type ? type->toString() : "<none>"; }

    /// Two types a value can pass between: the relation is one function, `typesCompatible`
    /// (camel/runtime/graph.h), so a pass that judges a call before writing it and the seal that
    /// judges it afterwards ask the same question.
    static bool compatible(Type *a, Type *b) { return typesCompatible(a, b); }

    void report(gc_node_ref_t ref, const std::string &what) {
        violations_.push_back(
            std::format(
                "graph '{}' node {} ({}): {}",
                graph_.name(),
                ref,
                static_cast<int>(graph_.node(ref)->kind),
                what));
    }

    /// The judgement the draft's check makes, on the frozen graph (camel/runtime/cycle.h): every
    /// edge kind takes part, the sync and order ones included. Each of them makes one node run
    /// after another -- a sync edge is a real ordering (docs/design/evaluation/evaluation.cn.md,
    /// section 2)
    /// -- so a cycle of them is a graph no back end can run, and it is refused here rather than
    /// handed on.
    void findCycle() {
        FrozenCycleEdges edges(graph_);
        std::vector<gc_node_ref_t> path;
        const gc_node_ref_t closes = findInputCycle(edges, &path);
        if (closes == kInvalidNodeRef) {
            return;
        }
        std::string chain;
        for (gc_node_ref_t node : path) {
            chain += std::format("{}({}) <- ", node, static_cast<int>(graph_.node(node)->kind));
        }
        report(closes, "lies on a cycle of inputs: " + chain + std::to_string(closes));
    }

    void checkNode(gc_node_ref_t ref, const GCNode &node) {
        const auto norm = graph_.normInputsOf(ref);
        const auto with = graph_.withInputsOf(ref);
        Type *type      = node.dataType();
        // A copy and a conversion are checked by their shape (`camel/graph/oper_shape.h`): what
        // must hold of the value they hand on is a property of the operator, stated by its
        // record.
        const camel::ops::OperShape operationShape = camel::runtime::shapeOfOperation(graph_, ref);
        if (operationShape == camel::ops::OperShape::Clone) {
            if (norm.size() == 1 && type && typeOf(norm[0]) && !compatible(typeOf(norm[0]), type)) {
                report(ref, std::format("copies a {} as a {}", show(typeOf(norm[0])), show(type)));
            }
            return;
        }
        // A conversion only, and the other two shapes are named so it is clear this is a choice: an
        // entering's pair enters by construction, so the safety table never calls it forbidden, and
        // a refinement's two types differ in their extents, not in their kinds, so neither has a
        // pair this report could be about.
        if (operationShape == camel::ops::OperShape::Conversion) {
            if (norm.size() == 1 && type && typeOf(norm[0]) && !compatible(typeOf(norm[0]), type) &&
                type->castSafetyFrom(typeOf(norm[0])) == CastSafety::Forbidden) {
                report(
                    ref,
                    std::format(
                        "converts a {} to a {}, which is forbidden",
                        show(typeOf(norm[0])),
                        show(type)));
            }
            return;
        }
        switch (node.kind) {
        case GCNodeKind::Gate:
            // The first input is the value the gate forwards; the ones after it are reads it takes
            // and say nothing about what is handed on (design principles 3.1,
            // the region `GATE`).
            if (!norm.empty() && type && typeOf(norm.front()) &&
                !compatible(typeOf(norm.front()), type)) {
                report(
                    ref,
                    std::format("forwards a {} as a {}", show(typeOf(norm.front())), show(type)));
            }
            break;
        case GCNodeKind::Pick:
            if (type && type != Type::Void()) {
                // The arms' values follow the selector.
                for (size_t i = 1; i < norm.size(); ++i) {
                    if (typeOf(norm[i]) && !compatible(typeOf(norm[i]), type)) {
                        report(
                            ref,
                            std::format(
                                "arm {} yields a {}, the PICK is a {}",
                                i - 1,
                                show(typeOf(norm[i])),
                                show(type)));
                    }
                }
            }
            break;
        case GCNodeKind::Func:
            checkCall(ref, node, norm, with);
            break;
        case GCNodeKind::Oper:
            checkOperator(ref, node, norm, with);
            if (const auto read = memberReadOf(graph_, ref)) {
                checkAccess(ref, node, *read);
            }
            break;
        default:
            break;
        }
    }

    /**
     * Whether an operator still takes the arguments its inputs give it, and whether what it yields
     * is the type the node carries. `checkCall` asks the same question of a `FUNC` node through the
     * callee's ports; an `OPER` node had no case in this switch at all, so `default: break` took it
     * and its inputs were compared with nothing -- an edit that re-pointed one of them left the
     * node carrying the type of the *old* argument list, and the commit answered `ok`.
     *
     * The question is asked of the record the compiler wrote when it built the call: the overload
     * it chose, with the type variables its arguments bound (`GCOperBody::chosenSignature`). The
     * kernel does not choose an overload here and holds no second copy of a signature: the
     * declarations, their `when` conditions, the constant-driven rules and the shape rules are the
     * compiler's to order, and ordering them again from the outside was measured to refuse hundreds
     * of graphs the compiler accepts. A node without a record (an operator node a rewrite wrote
     * without a declaration) claims nothing and is not refused.
     */
    void checkOperator(
        gc_node_ref_t ref, const GCNode &node, std::span<const gc_node_ref_t> norm,
        std::span<const gc_node_ref_t> with) {
        const auto *body = graph_.nodeBodyAs<GCOperBody>(ref);
        if (body == nullptr) {
            return;
        }
        const camel::core::type::FunctionType *call = body->chosenSignature();
        if (call == nullptr) {
            return;
        }
        type_vec_t normTypes;
        type_vec_t withTypes;
        const auto typesOf = [&](std::span<const gc_node_ref_t> inputs, type_vec_t &out) {
            for (gc_node_ref_t input : inputs) {
                Type *type = typeOf(input);
                if (type == nullptr) {
                    return false;
                }
                out.push_back(type);
            }
            return true;
        };
        if (!typesOf(norm, normTypes) || !typesOf(with, withTypes)) {
            return;
        }
        std::string spelled;
        for (size_t i = 0; i < normTypes.size(); ++i) {
            spelled += i == 0 ? "" : ", ";
            spelled += show(normTypes[i]);
        }
        const auto refuseArguments = [&]() {
            report(
                ref,
                std::format(
                    "is given ordinary arguments of type ({}) and '{}' takes no such arguments",
                    spelled,
                    body->uri()));
        };
        // The record is the signature the call took; the inputs are the ones the graph has now.
        // A count that no longer matches, or a parameter the argument does not fit, means the edge
        // the edit wrote is not a call of that overload.
        const bool rest    = call->hasRest();
        const size_t named = rest ? call->normTypesCount() - 1 : call->normTypesCount();
        // Only the ordinary inputs are the edges an edit re-points; a `with` argument is a type the
        // call states, and whether it is the one the declaration's parameter takes is the
        // compiler's question (it binds the two while it types the call). A call whose `with`
        // argument count differs is not read here at all.
        if (withTypes.size() != call->withTypesCount()) {
            return;
        }
        if ((!rest && normTypes.size() != named) || (rest && normTypes.size() + 1 < named)) {
            refuseArguments();
            return;
        }
        // The record names the types the call took, each of them the type the input had when the
        // compiler built it; an input an edit re-pointed is the one this comparison finds. The
        // reading is `checkCall`'s: `compatible` (`typesCompatible`), not a one-way assignability,
        // so a `var` argument, a `Ref` and the value it carries are one question here as there.
        for (size_t i = 0; i < named && i < normTypes.size(); ++i) {
            Type *recorded = call->normTypeAt(i);
            if (recorded != nullptr && normTypes[i] != nullptr &&
                !compatible(recorded, normTypes[i])) {
                refuseArguments();
                return;
            }
        }
        Type *yielded  = call->loweredExitType();
        Type *declared = node.dataType();
        if (declared == nullptr || yielded == nullptr || compatible(yielded, declared)) {
            return;
        }
        report(
            ref,
            std::format(
                "is given ordinary arguments of type ({}) and '{}' yields a {}, while the node is "
                "a {}",
                spelled,
                body->uri(),
                show(yielded),
                show(declared)));
    }

    void checkAccess(gc_node_ref_t ref, const GCNode &node, const MemberRead &read) {
        Type *source = typeOf(read.value);
        Type *type   = node.dataType();
        if (!source || !type) {
            return;
        }
        // A struct's member is read by its key, and only by its key. The two back ends disagree
        // about a by-place read of a struct: the node VM reads by whichever form the node itself
        // names (`runAccess`, src/stdlib/std/exec/shaped_operators.cpp) and answers with the wrong
        // value, while the bytecode compiler stops on the invariant that a struct read is keyed
        // (src/stdlib/std/fvm/compile.cpp). A graph that holds one is refused here instead, before
        // either of them sees it, and the message names the member the place would have meant.
        if (source->code() == TypeCode::Struct && read.kind != MemberKind::StructKey) {
            const auto *declared = static_cast<const StructType *>(source);
            if (read.place < declared->size()) {
                report(
                    ref,
                    std::format(
                        "reads member '{}' of a {} by place, and a struct's member is read by key",
                        declared->fieldName(read.place),
                        show(source)));
            } else {
                report(
                    ref,
                    std::format(
                        "reads a {} by place, and a struct's member is read by key",
                        show(source)));
            }
            return;
        }
        if (read.kind == MemberKind::TupleIndex && source->code() == TypeCode::Tuple) {
            const auto *tuple = static_cast<const TupleType *>(source);
            if (read.place >= tuple->size()) {
                report(ref, std::format("reads element {} of a {}", read.place, show(source)));
            } else if (!compatible(tuple->typeAt(read.place), type)) {
                report(
                    ref,
                    std::format(
                        "element {} of a {} is a {}, the node is a {}",
                        read.place,
                        show(source),
                        show(tuple->typeAt(read.place)),
                        show(type)));
            }
        }
    }

    void checkCall(
        gc_node_ref_t ref, const GCNode &node, std::span<const gc_node_ref_t> norm,
        std::span<const gc_node_ref_t> with) {
        const auto *callee = program_.calleeOf(table_, graph_, ref);
        if (!callee) {
            return;
        }
        const auto normPorts = callee->normPorts();
        const auto withPorts = callee->withPorts();
        const auto compare =
            [&](gc_node_ref_t arg, gc_node_ref_t port, const char *kind, size_t index) {
                const GCNode *formal = callee->node(port);
                Type *want           = formal ? formal->dataType() : nullptr;
                Type *have           = typeOf(arg);
                if (want && have && !compatible(want, have)) {
                    report(
                        ref,
                        std::format(
                            "passes a {} as {} argument {} of '{}', which takes a {}",
                            show(have),
                            kind,
                            index,
                            callee->name(),
                            show(want)));
                }
            };
        for (size_t i = 0; i < norm.size() && i < normPorts.size(); ++i) {
            compare(norm[i], normPorts[i], "ordinary", i);
        }
        // The `with` inputs are the callee's context arguments in `callPortCount` order: its
        // declared `with` arguments, then its capture values.
        for (size_t i = 0; i < with.size(); ++i) {
            const size_t formal = normPorts.size() + i;
            if (formal >= callPortCount(*callee)) {
                break;
            }
            compare(
                with[i],
                callPortAt(*callee, formal),
                i < withPorts.size() ? "'with'" : "'capture'",
                i);
        }
        // What the call is: the value it hands on, the callee's exit type.
        camel::core::type::Type *wanted =
            callee->funcType() != nullptr ? callee->funcType()->loweredExitType() : nullptr;
        if (wanted != nullptr && node.dataType() != nullptr &&
            !compatible(wanted, node.dataType())) {
            // A call of a graph whose own exit is a fault boundary hands on that exit's value in
            // the failed form: the exit is where a fault that reached it becomes that form, so the
            // call is a `T!` where the signature the graph states names the `T` its body gives (a
            // `try` block's body graph; GraphExitBehavior::FaultsBecomeErrors, design principles
            // 3.6). The two differ in exactly that shape -- this node is the fallible form of the
            // exit type -- and in nothing wider: a call whose value is neither the exit type nor
            // its failed form is still the graph's error, and one whose callee boxes nothing is
            // too.
            const bool exitBoxes =
                callee->exitBehavior() == GraphExitBehavior::FaultsBecomeErrors &&
                node.dataType()->equals(camel::execute::faultIsolationResultType(wanted));
            if (!exitBoxes) {
                report(
                    ref,
                    std::format(
                        "calls '{}', whose value is a {}, and is a {}",
                        callee->name(),
                        show(wanted),
                        show(node.dataType())));
            }
        }
    }

    // program-holder-exempt: borrow-or-foreign-type -- the check reads the program its caller
    // holds for the check.
    const Program &program_;
    const GCGraph &graph_;
    const GraphState state_;
    const ResourceOwner owner_;
    /// The table the checked graph's by-name calls resolve in, asked once for the graph: the
    /// checker reads calls for every node of one graph.
    const EnvTable *table_;
    std::vector<std::string> violations_;
};

} // namespace

bool typesCompatible(camel::core::type::Type *a, camel::core::type::Type *b) {
    if (a == nullptr || b == nullptr) {
        return true; // a type nobody wrote down is not another type (see isUndecidedType)
    }
    if (a->code() == TypeCode::Void || b->code() == TypeCode::Void) {
        return true;
    }
    return a == b || a->equals(b) || a->unify(b) != nullptr || a->assignableFrom(b) ||
           b->assignableFrom(a);
}

void validateRuntimeGraphEdges(const Program &program, const GCGraph *graph, GraphState state) {
    if (graph == nullptr || !graph->hasNodePayload()) {
        return;
    }
    EdgeChecker checker(program, *graph, state);
    const std::vector<std::string> violations = checker.run();
    if (violations.empty()) {
        return;
    }
    std::string text = std::format(
        "Runtime graph '{}' breaks its edge invariants ({} violation(s)):",
        graph->name(),
        violations.size());
    for (size_t i = 0; i < violations.size() && i < 8; ++i) {
        text += "\n  " + violations[i];
    }
    throw std::runtime_error(text);
}

/**
 * A graph's ports are the parameters its own signature declares -- asked of every graph this commit
 * encoded, in every build (`EdgeChecker::checkPortTypes`, which does the judging).
 *
 * Every graph and not only one the commit gave another signature: a graph that is wrong from the
 * moment it is made is exactly what a check placed on republished graphs misses.
 */
void validateRuntimeGraphPortTypes(const Program &program, const GCGraph *graph, GraphState state) {
    if (graph == nullptr || !graph->hasNodePayload()) {
        return;
    }
    EdgeChecker checker(program, *graph, state);
    const std::vector<std::string> violations = checker.portTypeViolations();
    if (violations.empty()) {
        return;
    }
    std::string text = std::format(
        "Runtime graph '{}' publishes a signature of another type than the ports it holds ({} "
        "violation(s)):",
        graph->name(),
        violations.size());
    for (size_t i = 0; i < violations.size() && i < 8; ++i) {
        text += "\n  " + violations[i];
    }
    throw std::runtime_error(text);
}

/// The two questions the seal check asks of an order edge's user, kept here so that the check and
/// the writers that carry order edges across a rewrite ask one question and not two.
bool nodeStandsForItsRegion(const GCGraph &graph, gc_node_ref_t ref) {
    const GCNode *node = graph.node(ref);
    if (node == nullptr) {
        return false;
    }
    // A node whose kind owns regions stands on the outside for what runs inside it: an order that
    // would reach a node of the region is written on the owner instead. An each says its rounds
    // have no order among them -- that is no order *between rounds*, and the region it stands for
    // is still a statement of this graph, so it answers here as the loop it is shaped after does.
    // Which kinds own regions is the kind table's answer (`ownsControlRegions`, `graph.h`).
    if (!ownsControlRegions(node->kind)) {
        return false;
    }
    for (uint32_t region = 1; region < graph.regionCount(); ++region) {
        const GCRegion *record = graph.region(region);
        if (record != nullptr && record->owner == ref) {
            return true;
        }
    }
    return false;
}

/// The three answers `takesNoOrderFrom` asks of a frozen graph: the operation its node performs,
/// whether a pass may arrange it freely, and whether it stands for a control region it owns.
struct FrozenOrderReads {
    const GCGraph &graph;
    camel::ops::OperShape shape(gc_node_ref_t ref) const {
        return camel::runtime::shapeOfOperation(graph, ref);
    }
    bool freelyArrangeable(gc_node_ref_t ref) const {
        return camel::facts::nodeIsFreelyArrangeable(graph, ref);
    }
    bool standsForItsRegion(gc_node_ref_t ref) const { return nodeStandsForItsRegion(graph, ref); }
};

bool nodeTakesNoOrder(const GCGraph &graph, gc_node_ref_t ref) {
    return takesNoOrderFrom(FrozenOrderReads{graph}, ref);
}
} // namespace camel::runtime

namespace camel::runtime {

/**
 * A branch and its join name each other, and the owner and result a region carries are nodes of
 * this graph. Both are the numbers a lift renumbers: a graph copied into a draft and back keeps its
 * own numbering, and a copy that takes one of these numbers with it reads a node that is not the
 * one it meant -- another branch's join, or a result past the end. Optional references
 * (`kInvalidNodeRef`) are allowed and left alone.
 *
 * One function, two callers: the frozen-graph check (`EdgeChecker`) and the encoder
 * (`encodeDraftGraph`). A draft can hold a number its own graph cannot resolve, and a frozen graph
 * that is refused in one place and encoded in the other would be two answers to one question.
 */
std::vector<std::string> checkGraphCrossReferences(const GCGraph &graph) {
    std::vector<std::string> violations;
    const auto nodeCount      = graph.nodeCount();
    const auto regionKindText = [](const GCGraph &g, uint32_t id) {
        const GCRegion *one = g.region(id);
        if (one == nullptr) {
            return std::string_view("none");
        }
        switch (one->kind) {
        case GCRegionKind::Root:
            return std::string_view("Root");
        case GCRegionKind::Arm:
            return std::string_view("Arm");
        case GCRegionKind::LoopCond:
            return std::string_view("LoopCond");
        case GCRegionKind::LoopBody:
            return std::string_view("LoopBody");
        case GCRegionKind::LoopFilter:
            return std::string_view("LoopFilter");
        case GCRegionKind::Inline:
            return std::string_view("Inline");
        case GCRegionKind::Block:
            return std::string_view("Block");
        case GCRegionKind::Atomic:
            return std::string_view("Atomic");
        default:
            return std::string_view("Dead");
        }
    };
    const auto regionParentOf = [](const GCGraph &g, uint32_t id) {
        const GCRegion *one = g.region(id);
        return one == nullptr ? id : one->parent;
    };
    const auto inRange = [&](gc_node_ref_t ref) {
        return ref == kInvalidNodeRef || (ref >= 0 && static_cast<uint32_t>(ref) < nodeCount);
    };
    const auto kindOf = [&](gc_node_ref_t ref) {
        const GCNode *node = graph.node(ref);
        return node != nullptr ? node->kind : GCNodeKind::Data;
    };
    for (uint32_t id = 1; id < graph.regionCount(); ++id) {
        const GCRegion *region = graph.region(id);
        if (region == nullptr) {
            continue;
        }
        if (!inRange(region->owner)) {
            violations.push_back(
                std::format(
                    "graph '{}' region {}: its owner is {} and the graph has {} nodes",
                    graph.name(),
                    id,
                    region->owner,
                    nodeCount));
        }
        if (!inRange(region->result)) {
            violations.push_back(
                std::format(
                    "graph '{}' region {}: its result is {} and the graph has {} nodes",
                    graph.name(),
                    id,
                    region->result,
                    nodeCount));
        }
    }
    // A port of a region may be read from that region, from a region nested in it, and by the node
    // that owns it -- but the owner only for the region's exit. Those three are one rule with one
    // question behind it: is the frame the port lives in there when the read happens? Inside it, in
    // a region it contains, and in the node it is the inside of, yes; anywhere else, no.
    //
    // Every cross-region port read has the reader inside and the port outside (an `Arm` -> `Root`
    // read, an `Arm` -> `LoopBody` read where the arm sits in the body, a `LoopBody` -> `Root`
    // read, and so on); none crosses two branches.
    //
    // A region reads its ancestors' ports, and commit checks that. The one shape it adds -- a LOOP
    // node reading the value its own body region ends in -- is the owner's read. An `Arm` ->
    // `LoopBody` read is an arm sitting in the loop body and not an arm holding a loop, so the
    // reverse direction is not allowed.
    //
    // The owner's read is narrowed to the region's exit: the
    // rule is written on the port -- is this the value the region ends in -- and not on the
    // reader's identity or on the exit's node kind, because a body ending in `do s` and one ending
    // in `do s + 1` are the same thing to the loop. So `regionIsVisibleFrom` is handed the port,
    // and the owner reading any other port of its own region is refused with everything else.
    //
    // A region's own ports are recorded in the region itself (a port belongs to the graph and is
    // written into the region it serves), so `regionIsVisibleFrom` answers for them by the same
    // walk that answers for the ancestors. Constants are Data nodes and are never ports.
    for (auto it = graph.nodes().begin(); it != graph.nodes().end(); ++it) {
        const gc_node_ref_t ref = it.ref();
        const uint32_t region   = graph.nodeRegion(ref);
        if (region == 0) {
            continue;
        }
        std::array<std::span<const gc_node_ref_t>, 2> readGroups{
            graph.normInputsOf(ref),
            graph.withInputsOf(ref)};
        for (const std::span<const gc_node_ref_t> &reads : readGroups) {
            for (gc_node_ref_t input : reads) {
                if (!inRange(input) || input == kInvalidNodeRef ||
                    kindOf(input) != GCNodeKind::Port) {
                    continue;
                }
                const uint32_t portRegion = graph.nodeRegion(input);
                if (graph.regionIsVisibleFrom(portRegion, input, ref)) {
                    continue;
                }
                violations.push_back(
                    std::format(
                        "graph '{}' node {} in region {} ({} parent {}): it reads port {} of region"
                        " {} ({} parent {}), which is not the region the node runs in, nor one it"
                        " sits in, nor the exit of a region it owns",
                        graph.name(),
                        ref,
                        region,
                        regionKindText(graph, region),
                        regionParentOf(graph, region),
                        input,
                        portRegion,
                        regionKindText(graph, portRegion),
                        regionParentOf(graph, portRegion)));
            }
        }
    }
    return violations;
}

} // namespace camel::runtime
