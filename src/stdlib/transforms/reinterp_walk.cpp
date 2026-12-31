// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "reinterp_walk.h"

#include "branch_walk.h"
#include "camel/graph/graph_view.h"
#include "camel/graph/stored_kind_name.h"
#include "camel/runtime/node_operator_view.h"
#include "node_order.h"

#include "camel/core/context/context.h"
#include "camel/core/mm.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/runtime/draft.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/graph_txn.h"
#include "camel/runtime/program.h"

#include <algorithm>
#include <span>
#include <string_view>
#include <utility>

namespace camel::transforms {

namespace mm = camel::core::mm;
namespace rt = camel::runtime;
using camel::core::rtdata::fromSlot;
using camel::core::rtdata::toSlot;
using camel::core::type::ArrayType;
using camel::core::type::ExtentForm;
using camel::core::type::FunctionType;
using camel::core::type::TupleType;
using camel::core::type::Type;
using camel::core::type::TypeCode;
using camel::core::type::TypeId;
using camel::runtime::gc_node_ref_t;
using camel::runtime::GraphId;

namespace {

/// The flat rows-of form of a nested array: the outer value's rows (`T[]` of `T[]`, the rows
/// unknown) read as the flat array `T[?, ...]` that the rows-of rule writes for a source result
/// that states its own array shape. nullptr for every other type.
Type *flatRowsOfNested(const Type *type) {
    if (type == nullptr || type->code() != TypeCode::Array) {
        return nullptr;
    }
    const auto *outer = tt::as_ptr<ArrayType>(const_cast<Type *>(type));
    if (outer->anyRank() || outer->extents().size() != 1 || !outer->extents()[0].isUnknown()) {
        return nullptr;
    }
    Type *const row = const_cast<Type *>(outer->elemType());
    if (row == nullptr || row->code() != TypeCode::Array) {
        return nullptr;
    }
    const auto *array = tt::as_ptr<ArrayType>(row);
    std::vector<ExtentForm> forms;
    forms.reserve(array->extents().size() + 1);
    forms.push_back(ExtentForm::unknown());
    forms.insert(forms.end(), array->extents().begin(), array->extents().end());
    return array->anyRank() ? ArrayType::openRank(array->elemType(), forms)
                            : ArrayType::create(array->elemType(), forms, array->packName());
}

template <typename Draft> class DraftAdapter final : public WalkDraft {
  public:
    explicit DraftAdapter(Draft &draft) : draft_(draft), branches_(draft) {}
    gc_node_ref_t staticValue(slot_t value, Type *type, bool constant, bool borrowed) override {
        if (borrowed) {
            return constant ? draft_.materializeBorrowedStaticValue(value, type, 0)
                            : draft_.materializeBorrowedStaticValue(value, type);
        }
        return constant ? draft_.materializeStaticValue(value, type, 0)
                        : draft_.materializeStaticValue(value, type);
    }
    gc_node_ref_t call(
        Type *result, std::span<const gc_node_ref_t> arguments,
        std::span<const gc_node_ref_t> with) override {
        const gc_node_ref_t made = draft_.addCallNode(result);
        if (!arguments.empty()) {
            draft_.setNormInputs(made, arguments);
        }
        draft_.setWithInputs(made, with);
        return made;
    }
    void copyRegions(const rt::GCGraph &source, std::vector<uint32_t> &lifted) override {
        branches_.openRegions(source, lifted);
    }
    void writeIn(uint32_t region) override { draft_.setInsertRegion(region); }
    void setArmResult(gc_node_ref_t pick, uint32_t arm, gc_node_ref_t result) override {
        typename BranchRegions<Draft>::Handle *branch = branches_.branchOf(pick);
        GUARD(branch != nullptr, "setArmResult on a node that is not a branch of this member");
        branch->setArmResult(arm, result);
    }
    gc_node_ref_t
    closeBranch(gc_node_ref_t pick, Type *valueType, gc_node_ref_t condition) override {
        typename BranchRegions<Draft>::Handle *branch = branches_.branchOf(pick);
        GUARD(branch != nullptr, "closeBranch on a node that is not a branch of this member");
        return branch->finishBranch(valueType, condition);
    }
    void discardBranch(gc_node_ref_t pick) override {
        typename BranchRegions<Draft>::Handle *branch = branches_.branchOf(pick);
        if (branch == nullptr) {
            return;
        }
        const gc_node_ref_t node = branch->pick();
        if (branch->state() == rt::BranchState::Open) {
            branch->discard();
        }
        // The node the branch was begun on is not the copy's value -- the host's node is -- and a
        // `PICK` left begun and unwritten reaches the graph as a branch with no arm, which the
        // runtime refuses. The erasure hands the arms' regions and what stands in them to the block
        // the branch was written in, so a value an arm yields is still a node the host can read.
        draft_.eraseNode(node);
    }
    void discardBranches() override { branches_.discardAll(); }
    gc_node_ref_t addEach(const rt::GCEachBody &body, Type *type) override {
        return draft_.addEachNode(body, type);
    }
    uint32_t addRegion(
        rt::GCRegionKind kind, uint32_t parent, gc_node_ref_t owner, uint32_t index) override {
        return draft_.addRegion(kind, parent, owner, index);
    }
    void setRegionOwner(uint32_t region, gc_node_ref_t owner, uint32_t index) override {
        draft_.setRegionOwner(region, owner, index);
    }
    void setRegionResult(uint32_t region, gc_node_ref_t result) override {
        draft_.setRegionResult(region, result);
    }
    void setRegionPorts(uint32_t region, std::span<const gc_node_ref_t> ports) override {
        draft_.setRegionPorts(region, ports);
    }
    void setRegionParams(uint32_t region, const FunctionType *params) override {
        draft_.setRegionParams(region, params);
    }
    void retireRegion(uint32_t region) override { draft_.retireRegion(region); }
    gc_node_ref_t addPortIn(uint32_t region, Type *type) override {
        const uint32_t saved = draft_.insertRegion();
        draft_.setInsertRegion(region);
        const gc_node_ref_t port = draft_.addPortNode(type, draft_.allocateRuntimeSlot(type));
        draft_.setInsertRegion(saved);
        return port;
    }
    void setNodeRegion(gc_node_ref_t node, uint32_t region) override {
        draft_.setNodeRegion(node, region);
    }
    void setNormInputs(gc_node_ref_t node, std::span<const gc_node_ref_t> inputs) override {
        draft_.setNormInputs(node, inputs);
    }
    void setWithInputs(gc_node_ref_t node, std::span<const gc_node_ref_t> inputs) override {
        draft_.setWithInputs(node, inputs);
    }
    gc_node_ref_t primitive(
        Type *type, std::string_view uri, camel::runtime::gc_slot_idx_t dataIndex,
        TypeId signature) override {
        return draft_.addOperNode(type, nullptr, uri, dataIndex, signature);
    }
    gc_node_ref_t directCall(
        GraphId callee, Type *type, std::span<const gc_node_ref_t> arguments,
        std::span<const gc_node_ref_t> with) override {
        const gc_node_ref_t call = draft_.addFuncNode(callee, type);
        draft_.addDependency(callee);
        if (!arguments.empty()) {
            draft_.setNormInputs(call, arguments);
        }
        if (!with.empty()) {
            draft_.setWithInputs(call, with);
        }
        return call;
    }
    void repointInputsIn(uint32_t region, gc_node_ref_t from, gc_node_ref_t to) override {
        for (gc_node_ref_t ref = 0; ref < draft_.nodeCount(); ++ref) {
            if (draft_.node(ref) == nullptr || draft_.nodeRegion(ref) != region) {
                continue;
            }
            const std::vector<gc_node_ref_t> norm(
                draft_.normInputsOf(ref).begin(),
                draft_.normInputsOf(ref).end());
            if (std::find(norm.begin(), norm.end(), from) != norm.end()) {
                std::vector<gc_node_ref_t> next = norm;
                for (gc_node_ref_t &input : next) {
                    if (input == from) {
                        input = to;
                    }
                }
                draft_.setNormInputs(ref, next);
            }
            const std::vector<gc_node_ref_t> with(
                draft_.withInputsOf(ref).begin(),
                draft_.withInputsOf(ref).end());
            if (std::find(with.begin(), with.end(), from) != with.end()) {
                std::vector<gc_node_ref_t> next = with;
                for (gc_node_ref_t &input : next) {
                    if (input == from) {
                        input = to;
                    }
                }
                draft_.setWithInputs(ref, next);
            }
        }
    }

  private:
    Draft &draft_;
    BranchRegions<Draft> branches_;
};

} // namespace

ReinterpWalk::ReinterpWalk(
    WalkState &state, WalkHost &host, const rt::GCGraph &source, GraphId member,
    FunctionType *signature, const ::Tuple *captured, const rt::Program *program, bool capturePorts)
    : state_(state), host_(host), source_(source), member_(member), signature_(signature),
      captured_(captured), program_(program != nullptr ? program : state.program()),
      capturePorts_(capturePorts) {}

void ReinterpWalk::stopAt(
    gc_node_ref_t node, std::string construct, std::string uri, std::string why) {
    WalkStop &stop = state_.stop;
    stop.origin    = static_cast<camel::source::origin_id_t>(source_.nodeOrigin(node));
    stop.construct = std::move(construct);
    stop.uri       = std::move(uri);
    stop.why       = std::move(why);
}

std::optional<GraphId> ReinterpWalk::liftedFunction(
    const rt::GCGraph &graph, GraphId graphId, const ::Tuple *captured, FunctionType *&signature,
    std::string &why, const rt::Program *program) {
    const bool closed  = captured == nullptr || captured->size() == 0;
    const std::string key = calleeKey(graphId);
    if (closed) {
        if (const auto known = state_.callees.find(key); known != state_.callees.end()) {
            signature = state_.calleeTypes.at(key);
            return known->second;
        }
    }
    if (!graph.view().ports(camel::graph::PortGroup::Capture).empty() && closed) {
        why = "the function captures values, and a function of the program that is lifted by "
              "itself has none";
        return std::nullopt;
    }
    // The host may rewrite the callee before it is lifted: `vmap` judges and rewrites the callee's
    // loops into repetitions the same way it does the body's. The graph read after this is the
    // host's, and so is the program it names its graphs in.
    const rt::GCGraph *liftedBody    = &graph;
    const rt::Program *liftedProgram = program != nullptr ? program : program_;
    if (!host_.calleeToLift(liftedBody, liftedProgram)) {
        return std::nullopt;
    }
    signature = host_.liftedSignature(liftedBody->funcType());
    if (signature == nullptr) {
        why = "the rule set has no lifted signature for this function";
        return std::nullopt;
    }
    GraphId member;
    // The lifted graph is named `<host label>_of_<callee>`: the label is the walk's own literal, so
    // the name comes from the source exactly when the callee's does.
    const bool nameComesFromSource = graph.nameComesFromSource();
    if (closed) {
        member =
            state_.liftedCalleeOnce(key, host_.name(), graph.name(), nameComesFromSource).member;
        state_.calleeTypes.emplace(key, signature);
    } else {
        const std::string name = std::string(host_.name()) + "_of_" + std::string(graph.name());
        member                 = state_.group.reserve(name, name, nameComesFromSource);
    }
    // The callee's body is read in the program this walk reads its own body in: a body of a program
    // a transform built at run time (a transpose's graph, a split's) calls the graphs of that
    // program, and the build's own program holds none of them (`Program::calleeOf` resolves a call
    // in the program that holds the caller).
    ReinterpWalk inner(state_, host_, *liftedBody, member, signature, captured, liftedProgram);
    if (!inner.run()) {
        return std::nullopt;
    }
    return member;
}

std::optional<GraphId> ReinterpWalk::liftedClosureCode(
    const rt::GCGraph &code, GraphId codeId, FunctionType *&signature, std::string &why,
    const rt::Program *program) {
    if (code.funcType() == nullptr) {
        why = "the code graph of the closure has no signature";
        return std::nullopt;
    }
    const rt::Program *const readFrom = program != nullptr ? program : program_;
    signature                         = host_.liftedSignature(code.funcType());
    if (signature == nullptr) {
        why = "the rule set has no lifted signature for the closure's code";
        return std::nullopt;
    }
    // The lifted code graph depends on the code graph alone: its capture ports are the lifted
    // closure's, typed by the lift (skeleton 6.1, a closure's captures lift like a tuple's
    // members). One member per code graph, keyed apart from the closed callees and from a lift of
    // the same code reached through a value's closure, whose captures are constants.
    const std::string key = "bind|" + std::to_string(rt::toValue(codeId));
    const WalkState::LiftedCallee once =
        state_.closureCalleeOnce(key, host_.name(), code.name(), code.nameComesFromSource());
    if (once.fresh) {
        // A closure's code is read the way a callee's body is: the host may rewrite its loops
        // before its lift.
        const rt::GCGraph *liftedCode = &code;
        const rt::Program *liftedFrom = readFrom;
        if (!host_.calleeToLift(liftedCode, liftedFrom)) {
            return std::nullopt;
        }
        ReinterpWalk
            inner(state_, host_, *liftedCode, once.member, signature, nullptr, liftedFrom, true);
        if (!inner.run()) {
            return std::nullopt;
        }
    }
    return once.member;
}

bool ReinterpWalk::run() {
    const rt::GCGraph *function = &source_;
    WalkState &st               = state_;
    WalkStop &stop              = st.stop;
    const auto *program         = program_;
    auto &group                 = st.group;
    const std::vector<gc_node_ref_t> sourceParameters =
        function->view().ports(camel::graph::PortGroup::Normal);
    const std::vector<gc_node_ref_t> sourceWith =
        function->view().ports(camel::graph::PortGroup::Context);
    const std::vector<gc_node_ref_t> captures =
        function->view().ports(camel::graph::PortGroup::Capture);
    std::vector<size_t> captureSlot(function->nodeCount(), static_cast<size_t>(-1));
    for (size_t at = 0; at < captures.size(); ++at) {
        captureSlot[captures[at]] = at;
    }
    size_t copiedKinds = 0;
    size_t seenKinds   = 0;
    lift_.assign(function->nodeCount(), Lift{});

    auto &transaction = group.transaction(member_);
    auto &draft       = transaction.edit();
    draft_ = std::make_unique<DraftAdapter<std::remove_reference_t<decltype(draft)>>>(draft);
    draft.setFuncType(signature_);

    // A node the walk keeps as the source wrote it (a call or operator nothing of whose inputs
    // varies with the batch, answering a value the batch does not spread over: `keepsAsSource`) is
    // written again on the source's own values. Those values are read from the source graph, from
    // the closure tuple the walk was handed, or from a node kept earlier in the same walk: a
    // constant the lift wrote as a batch of one row is not the value the source held, and a
    // function value the lift wrote as the lifted function of its graph is not the closure the
    // source computed. Each is written into the copy when it is first needed, once.
    struct SourceValue {
        enum class Form : uint8_t { None, Static, Graph };
        Form form     = Form::None;
        slot_t value  = 0;
        GraphId graph = {};
        Type *type    = nullptr;
    };
    std::vector<SourceValue> sourceValue(function->nodeCount());
    std::vector<gc_node_ref_t> sourceChain(function->nodeCount(), rt::kInvalidNodeRef);
    const auto sourceOf = [&](gc_node_ref_t ref) -> gc_node_ref_t {
        if (ref >= function->nodeCount()) {
            return rt::kInvalidNodeRef;
        }
        if (sourceChain[ref] != rt::kInvalidNodeRef) {
            return sourceChain[ref];
        }
        const SourceValue &held = sourceValue[ref];
        gc_node_ref_t made      = rt::kInvalidNodeRef;
        if (held.form == SourceValue::Form::Static) {
            made = draft.materializeBorrowedStaticValue(held.value, held.type);
        } else if (held.form == SourceValue::Form::Graph) {
            made = draft.addFuncNode(held.graph, held.type);
            if (made != rt::kInvalidNodeRef) {
                draft.addDependency(held.graph);
            }
        }
        sourceChain[ref] = made;
        return made;
    };
    const auto sourceKnown = [&](gc_node_ref_t ref) {
        return ref < function->nodeCount() && (sourceValue[ref].form != SourceValue::Form::None ||
                                               sourceChain[ref] != rt::kInvalidNodeRef);
    };
    // Every value the node takes is one the walk can write again as the source had it, and none of
    // them varies with the batch: the node is the source's own node, computed once, and the rule
    // set is asked nothing about it -- a call of a function that does not vary, like the gradient
    // function of `vmap(grad(f))`, is not a call whose body is lifted.
    const auto everyInputKept = [&](gc_node_ref_t ref) {
        for (gc_node_ref_t input : function->normInputsOf(ref)) {
            if (input >= function->nodeCount() || !lift_[input].valid() || !lift_[input].constant ||
                (!lift_[input].unlifted && !sourceKnown(input))) {
                return false;
            }
        }
        for (gc_node_ref_t input : function->withInputsOf(ref)) {
            if (input >= function->nodeCount() || !lift_[input].valid() || !lift_[input].constant ||
                (!lift_[input].unlifted && !sourceKnown(input))) {
                return false;
            }
        }
        return true;
    };
    // A value the walk kept as the source wrote it has no lifted form, so a node the walk lifts
    // cannot take it: the batched graph has no node that spreads one row over the caller's batch.
    // That is refused where the node is met, by name, rather than written as a node of another
    // type than its operands.
    const auto meetsKeptValue = [&](gc_node_ref_t ref) {
        for (gc_node_ref_t input : function->normInputsOf(ref)) {
            if (input < function->nodeCount() && lift_[input].valid() && lift_[input].unlifted) {
                return true;
            }
        }
        for (gc_node_ref_t input : function->withInputsOf(ref)) {
            if (input < function->nodeCount() && lift_[input].valid() && lift_[input].unlifted) {
                return true;
            }
        }
        return false;
    };
    std::vector<gc_node_ref_t> batchPort;
    for (size_t i = 0; i < signature_->normTypesCount(); ++i) {
        Type *const type         = const_cast<Type *>(signature_->normTypeAt(i));
        const gc_node_ref_t port = draft.addPortNode(type, draft.allocateRuntimeSlot(type));
        draft.appendNormPort(port);
        batchPort.push_back(port);
    }
    liftedParameters_ = batchPort;
    std::vector<gc_node_ref_t> withPort;
    for (size_t i = 0; i < signature_->withTypesCount(); ++i) {
        Type *const type         = const_cast<Type *>(signature_->withTypeAt(i));
        const gc_node_ref_t port = draft.addPortNode(type, draft.allocateRuntimeSlot(type));
        draft.appendWithPort(port);
        withPort.push_back(port);
    }
    liftedWithParameters_ = withPort;

    // The copy's regions and the branches they hold, made before the walk: an arm is a region of
    // the same graph, so a walk that copies node by node reaches it through the region table
    // rather than through an edge, and a branch has to exist before the walk gets to its `Pick`
    // (`branch_walk.h`). A body with no region but its own copies nothing here.
    std::vector<uint32_t> liftedRegion;
    draft_->copyRegions(*function, liftedRegion);
    liftedRegion_ = &liftedRegion;
    // A host that lifts a repetition of the body as a repetition of its own makes the lifted
    // repetition's regions here, before a node is written: the walk then writes the body's nodes
    // into those regions and reads the ports the lifted repetition declares.
    if (!host_.prepareRepetitions(*this, liftedRegion)) {
        liftedRegion_ = nullptr;
        return false;
    }
    struct DiscardOnExit {
        WalkDraft &draft;
        ~DiscardOnExit() { draft.discardBranches(); }
    } discardOnExit{*draft_};

    // The branches a host took: each is closed once its arms have yielded. A branch's value is not
    // an input of the `Pick` -- the arms' results are -- so no order over the value edges puts it
    // before the nodes that read it, and a walk that closed branches only after its loop refused
    // the most ordinary body there is: `let y = if ...; return y * 2.0`.
    struct TakenBranch {
        gc_node_ref_t ref;
        Lift out;
        bool closed = false;
    };
    std::vector<TakenBranch> takenBranches;

    bool complete = true;
    std::string why;

    // A closure's code graph: its capture ports are the lifted closure's. The closure lifts a
    // capture like a tuple lifts a member (skeleton 6.1), so the lifted code graph declares one
    // capture port per source capture, typed by the host's lift, and the closure's layout is the
    // tuple of those lifted types. The caller binds the lifted captures to them (`addBindNode`).
    // A graph reached through a function value's closure reads those slots as constants instead
    // (the ports are not declared, and each is lifted from the closure tuple the value carries).
    if (capturePorts_) {
        for (const gc_node_ref_t capturedPort : captures) {
            const rt::GCNode *const portNode = function->node(capturedPort);
            Type *const liftedType =
                portNode != nullptr ? host_.liftedType(const_cast<Type *>(portNode->dataType()))
                                    : nullptr;
            if (liftedType == nullptr) {
                stopAt(
                    capturedPort,
                    "a capture",
                    "",
                    "the rule set has no lifted type for a capture of the closure");
                complete = false;
                break;
            }
            const gc_node_ref_t port =
                draft.addPortNode(liftedType, draft.allocateRuntimeSlot(liftedType));
            draft.appendClosureNode(port);
            lift_[capturedPort] = Lift{port};
        }
    }

    // What a node needs before it can be lifted is a lift for each of its normal inputs. A node
    // that reads a branch is such a node, and one that is not ready yet is put aside rather than
    // refused, the sweep being repeated while it makes progress. A node that never becomes ready is
    // lifted the way the walk always lifted it -- on the second pass nothing is put aside -- so a
    // body this tier cannot lift stops with the reading it gave before.
    std::vector<char> liftedNode(function->nodeCount(), 0);
    const auto normalsLifted = [&](gc_node_ref_t ref) {
        for (gc_node_ref_t input : function->normInputsOf(ref)) {
            if (input < function->nodeCount() && !lift_[input].valid()) {
                return false;
            }
        }
        return true;
    };

    // Closes every branch whose arms have all yielded. With `onlyReady` false the ones still
    // unready are closed too -- or stopped on -- so a branch whose arms never yielded keeps the
    // reading it always gave. Each arm's value is named on the branch before it is closed, and what
    // the branch is worth is the host's answer: the branch as the body wrote it, or a value the
    // host made another way.
    const auto closeReadyBranches = [&](bool onlyReady) {
        for (TakenBranch &taken : takenBranches) {
            if (!complete || taken.closed) {
                continue;
            }
            const gc_node_ref_t ref = taken.ref;
            const auto normals      = function->normInputsOf(ref);
            if (function->node(ref) == nullptr || normals.empty()) {
                stopAt(ref, "a branch", "", "the branch names no value that chooses an arm");
                complete = false;
                continue;
            }
            const gc_node_ref_t condition = normals.front();
            if (condition >= function->nodeCount() || !lift_[condition].valid()) {
                stopAt(ref, "a branch", "", "the value that chooses an arm was not lifted");
                complete = false;
                continue;
            }
            // The arms in the order the branch numbers them (`GCRegion::index`), which is the order
            // the condition selects by; the region's own number in the graph means nothing to the
            // branch.
            std::vector<std::pair<uint32_t, uint32_t>> armRegions;
            bool everyArmLifted = true;
            for (uint32_t r = 1; r < function->regionCount(); ++r) {
                const rt::GCRegion *arm = function->region(r);
                if (arm == nullptr || arm->kind != rt::GCRegionKind::Arm || arm->owner != ref) {
                    continue;
                }
                if (arm->result >= function->nodeCount() || !lift_[arm->result].valid()) {
                    everyArmLifted = false;
                    break;
                }
                armRegions.emplace_back(arm->index, r);
            }
            if (!everyArmLifted) {
                if (onlyReady) {
                    continue;
                }
                stopAt(ref, "a branch", "", "an arm of the branch was not lifted");
                complete = false;
                continue;
            }
            std::sort(
                armRegions.begin(),
                armRegions.end(),
                [](const auto &left, const auto &right) { return left.first < right.first; });
            std::vector<uint32_t> arms;
            arms.reserve(armRegions.size());
            for (const auto &entry : armRegions) {
                const uint32_t r        = entry.second;
                const rt::GCRegion *arm = function->region(r);
                arms.push_back(liftedRegion[r]);
                draft_->setArmResult(ref, liftedRegion[r], lift_[arm->result].chain);
            }
            Lift out = taken.out;
            if (host_.closeBranch(*this, ref, condition, arms, out)) {
                // The host made the value its own way (a batched condition is an elementwise choice
                // of two arms, not a branch): the branch this walk began is ended as discarded
                // rather than encoded with arms nothing named.
                draft_->discardBranch(ref);
            }
            if (!out.valid()) {
                if (state_.stop.origin == camel::source::kInvalidOriginId) {
                    stopAt(ref, "a branch", "", "no value was named for the branch");
                }
                complete = false;
                continue;
            }
            lift_[ref]   = out;
            taken.closed = true;
        }
    };

    bool progress         = true;
    const auto noteLifted = [&](gc_node_ref_t ref) {
        liftedNode[ref] = 1;
        progress        = true;
        closeReadyBranches(true);
    };

    const std::vector<gc_node_ref_t> order = dependencyOrderOf(*function);
    for (int pass = 0; pass < 2 && complete; ++pass) {
        const bool putAsideUnready = pass == 0;
        progress                   = true;
        while (complete && progress) {
            progress = false;
            for (gc_node_ref_t ref : order) {
                if (!complete) {
                    break;
                }
                const rt::GCNode *node = function->node(ref);
                if (node == nullptr || liftedNode[ref] != 0) {
                    continue;
                }
                if (putAsideUnready && !normalsLifted(ref)) {
                    continue;
                }
                ++seenKinds;
                // A node the host lifts its own way -- a LOOP it turns into an EACH, and the nodes
                // of that loop the EACH has no node for -- is answered here, before the walk's
                // reading of the node.
                {
                    Lift special;
                    bool dropped = false;
                    if (host_.liftNode(*this, ref, special, dropped)) {
                        ++copiedKinds;
                        if (!dropped) {
                            lift_[ref] = special;
                        }
                        noteLifted(ref);
                        continue;
                    }
                }
                // A host hook that recorded why it will not lift the node has stopped the walk:
                // the walk's own reading would only write over the refusal with a later sentence.
                if (state_.stop.origin != camel::source::kInvalidOriginId) {
                    complete = false;
                    break;
                }
                // What the copy of this node is written into: the region of the body it came from.
                // A body whose nodes are all in the member itself writes where it always did.
                const uint32_t sourceRegion = function->nodeRegion(ref);
                draft_->writeIn(
                    sourceRegion < liftedRegion.size() ? liftedRegion[sourceRegion] : 0);
                // A tuple the body builds or reads lifts by component.
                if (const NodeCase nodeCase = nodeCaseOf(*function, ref);
                    nodeCase == NodeCase::Fill || nodeCase == NodeCase::Access) {
                    if (nodeCase == NodeCase::Fill) {
                        const auto fill  = fillPayloadOf(*function, ref);
                        const Type *type = function->node(ref)->dataType();
                        bool ordered = fill.has_value() &&
                                       fill->fillKind == rt::GCFillKind::Tuple && type != nullptr &&
                                       type->code() == TypeCode::Tuple &&
                                       fill->values.size() == fill->slots.size() &&
                                       fill->values.size() ==
                                           tt::as_ptr<TupleType>(const_cast<Type *>(type))->size();
                        for (size_t i = 0; ordered && i < fill->slots.size(); ++i) {
                            ordered = static_cast<size_t>(fill->slots[i]) == i;
                        }
                        std::vector<Type *> memberTypes;
                        std::vector<gc_node_ref_t> members;
                        bool constant = true;
                        for (size_t i = 0; ordered && i < fill->values.size(); ++i) {
                            const gc_node_ref_t member = fill->values[i];
                            if (member >= function->nodeCount() || !lift_[member].valid()) {
                                ordered = false;
                                break;
                            }
                            members.push_back(lift_[member].chain);
                            memberTypes.push_back(
                                const_cast<Type *>(draft.header(lift_[member].chain)->dataType));
                            constant = constant && lift_[member].constant;
                        }
                        if (!ordered) {
                            stopAt(
                                ref,
                                "a construction",
                                "",
                                "only a tuple whose members are listed in order is lifted, member "
                                "by "
                                "member");
                            complete = false;
                            break;
                        }
                        auto *liftedTuple = TupleType::create(memberTypes);
                        std::vector<size_t> slots(members.size());
                        for (size_t i = 0; i < slots.size(); ++i) {
                            slots[i] = i;
                        }
                        const gc_node_ref_t tupleTemplate = draft.materializeStaticValue(
                            toSlot<camel::core::rtdata::Object *>(
                                ::Tuple::create(members.size(), mm::autoSpace())),
                            liftedTuple);
                        const std::vector<rt::gc_slot_idx_t> slotList(slots.begin(), slots.end());
                        const gc_node_ref_t made =
                            draft.addConstruction(liftedTuple, tupleTemplate, members, slotList);
                        lift_[ref] = Lift{made, rt::kInvalidNodeRef, constant};
                        ++copiedKinds;
                        noteLifted(ref);
                        continue;
                    }
                    const std::optional<MemberRead> read = memberReadOf(*function, ref);
                    const Type *liftedTuple = read.has_value() &&
                                                      read->value < function->nodeCount() &&
                                                      lift_[read->value].valid()
                                                  ? draft.header(lift_[read->value].chain)->dataType
                                                  : nullptr;
                    if (!read.has_value() || read->kind != rt::MemberKind::TupleIndex ||
                        liftedTuple == nullptr || liftedTuple->code() != TypeCode::Tuple ||
                        read->place >=
                            tt::as_ptr<TupleType>(const_cast<Type *>(liftedTuple))->size()) {
                        stopAt(
                            ref,
                            "a member read",
                            "",
                            "only the member of a lifted tuple, read by place, is lifted");
                        complete = false;
                        break;
                    }
                    Type *memberType =
                        tt::as_ptr<TupleType>(const_cast<Type *>(liftedTuple))->typeAt(read->place);
                    const gc_node_ref_t made  = draft.addMemberReadNode(memberType, read->place);
                    const gc_node_ref_t whole = lift_[read->value].chain;
                    draft.setNormInputs(made, std::span<const gc_node_ref_t>(&whole, 1));
                    // A member the tuple holds as the source wrote it (a function value the walk
                    // kept) is read as the source's own value, of the source member type; a member
                    // the lift spread over the batch is read as its lifted type.
                    const Type *sourceMemberType = function->view().typeOf(ref);
                    lift_[ref]                   = Lift{
                        made,
                        rt::kInvalidNodeRef,
                        lift_[read->value].constant,
                        sourceMemberType != nullptr && memberType == sourceMemberType};
                    ++copiedKinds;
                    noteLifted(ref);
                    continue;
                }

                // A function value that is a graph of the program lifts to the value that names its
                // lifted graph, with the captures it carries read as constants of that graph.
                //
                // The code graph a function value holds can live in the program a transform built
                // at run time, which the walk's own program does not hold: the value's own table
                // names that program (`Context::programOfRuntimeGraphForFacts`, the reading
                // `jvp.cpp#JvpLift::liftedCapturedFunction` also takes). The group adopts it so the
                // static references the lifted body writes into that program resolve at encode, and
                // the body is walked with it so its callees and function values resolve there. A
                // value whose graph no program names stops with the graph's name.
                const auto liftFunctionValue = [&](gc_node_ref_t at,
                                                   const rt::GCGraph *named,
                                                   const ::Tuple *closure,
                                                   const camel::runtime::EnvTable *env) -> bool {
                    FunctionType *liftedSignature = nullptr;
                    std::string valueWhy          = "the value names no graph of the program";
                    const rt::Program *held       = nullptr;
                    if (named != nullptr) {
                        if (program_->graph(named->id()) != nullptr) {
                            held = program_;
                        } else if (st.context != nullptr) {
                            held = st.context->programOfRuntimeGraphForFacts(*named, env);
                        }
                        if (held == nullptr) {
                            valueWhy = "the value names graph `" + std::string(named->name()) +
                                       "`, which the program the walk builds in does not hold";
                        } else if (held != program_) {
                            st.group.adopt(*held);
                        }
                    }
                    const std::optional<GraphId> lifted = held != nullptr ? liftedFunction(
                                                                                *named,
                                                                                named->id(),
                                                                                closure,
                                                                                liftedSignature,
                                                                                valueWhy,
                                                                                held)
                                                                          : std::nullopt;
                    if (!lifted.has_value()) {
                        // A walk of the value's code that stopped wrote its own place, construct
                        // and reason; keep them. Only a value whose code was never walked is
                        // described by `valueWhy`.
                        if (stop.why.empty() && stop.construct.empty() && stop.uri.empty()) {
                            stopAt(at, "", "a function value", valueWhy);
                        }
                        return false;
                    }
                    // The lifted graph is a member of the group until encode() builds it: the
                    // value that names it takes a static slot here, and the group fills it in
                    // when the graph exists.
                    lift_[at] = Lift{
                        group.materializeFunctionValue(
                            member_,
                            *lifted,
                            liftedSignature,
                            TupleType::create(std::vector<Type *>{})),
                        rt::kInvalidNodeRef,
                        true};
                    return true;
                };

                // Which writing a node is the view answers (`graph_view.h`). A place holding no
                // live node is its nothing -- where a removal lands -- and it has no reading in
                // the tier, so it is marked done and the arms run only where there is a kind.
                const std::optional<camel::graph::NodeKind> nodeKind =
                    function->view().kindOfNode(ref);
                if (!nodeKind) {
                    noteLifted(ref);
                    continue;
                }
                switch (*nodeKind) {
                case camel::graph::NodeKind::Port: {
                    if (lift_[ref].valid()) {
                        break;
                    }
                    if (const auto withAt = std::find(sourceWith.begin(), sourceWith.end(), ref);
                        withAt != sourceWith.end()) {
                        const size_t index = static_cast<size_t>(withAt - sourceWith.begin());
                        if (index >= withPort.size()) {
                            stopAt(
                                ref,
                                "a port",
                                "a captured variable",
                                "a variable the body captures and writes has no lifted value to "
                                "read");
                            complete = false;
                            break;
                        }
                        lift_[ref] = Lift{withPort[index]};
                        ++copiedKinds;
                        break;
                    }
                    if (captureSlot[ref] != static_cast<size_t>(-1)) {
                        const size_t at = captureSlot[ref];
                        if (captured_ == nullptr || at >= captured_->size()) {
                            stopAt(
                                ref,
                                "",
                                "a capture",
                                "the function value does not carry the value it captures");
                            complete = false;
                            break;
                        }
                        const slot_t value = captured_->get<slot_t>(at);
                        Type *type         = node->dataType();
                        bool lifted        = false;
                        if (type != nullptr && type->code() == TypeCode::Function) {
                            auto *fn = fromSlot<::Function *>(value);
                            lifted   = liftFunctionValue(
                                ref,
                                fn != nullptr ? fn->graph() : nullptr,
                                fn != nullptr ? fn->tuple() : nullptr,
                                fn != nullptr ? fn->envTable() : nullptr);
                        } else {
                            Lift out;
                            lifted = host_.liftConstant(*this, ref, type, value, out, why);
                            if (lifted) {
                                lift_[ref]          = out;
                                lift_[ref].constant = true;
                            } else if (stop.origin == camel::source::kInvalidOriginId) {
                                stopAt(ref, "", "a capture", why);
                            }
                        }
                        if (!lifted) {
                            complete = false;
                            break;
                        }
                        // The value as the source had it: a constant the walk can write again, so a
                        // node nothing of whose inputs varies can be built on it.
                        sourceValue[ref] =
                            SourceValue{SourceValue::Form::Static, value, GraphId{}, type};
                        ++copiedKinds;
                        break;
                    }
                    // A port the host lifts its own way: a repetition's element port, the slot its
                    // round number is counted in, and the state port a LOOP carries that the lifted
                    // repetition does not.
                    {
                        Lift special;
                        bool dropped = false;
                        if (host_.liftRegionPort(*this, ref, special, dropped)) {
                            if (!dropped) {
                                lift_[ref] = special;
                            }
                            ++copiedKinds;
                            break;
                        }
                    }
                    const auto parameter =
                        std::find(sourceParameters.begin(), sourceParameters.end(), ref);
                    if (parameter == sourceParameters.end() ||
                        static_cast<size_t>(parameter - sourceParameters.begin()) >=
                            batchPort.size()) {
                        stopAt(
                            ref,
                            "a port",
                            "a port",
                            "a port that is neither a parameter nor a capture of the function has "
                            "no "
                            "reading");
                        complete = false;
                        break;
                    }
                    lift_[ref] =
                        Lift{batchPort[static_cast<size_t>(parameter - sourceParameters.begin())]};
                    ++copiedKinds;
                    break;
                }
                case camel::graph::NodeKind::Gate:
                    // A gate only forwards; the walk reaches what it carries through the exit.
                    ++copiedKinds;
                    break;
                case camel::graph::NodeKind::Data: {
                    const std::optional<slot_t> constant = function->view().constantOf(ref);
                    if (!constant.has_value()) {
                        stopAt(ref, "", "a constant", "the slot of the constant is not readable");
                        complete = false;
                        break;
                    }
                    Type *const constantType = const_cast<Type *>(function->view().typeOf(ref));
                    if (constantType != nullptr && constantType->code() == TypeCode::Function) {
                        auto *fn = fromSlot<::Function *>(*constant);
                        if (!liftFunctionValue(
                                ref,
                                fn != nullptr ? fn->graph() : nullptr,
                                fn != nullptr ? fn->tuple() : nullptr,
                                fn != nullptr ? fn->envTable() : nullptr)) {
                            complete = false;
                            break;
                        }
                        sourceValue[ref] = SourceValue{
                            SourceValue::Form::Static,
                            *constant,
                            GraphId{},
                            constantType};
                        ++copiedKinds;
                        break;
                    }
                    if (constantType != nullptr && constantType->code() == TypeCode::Tuple) {
                        // A tuple constant is the template of a construction: the construction
                        // writes a template of its own, and a reader that wants the tuple as a
                        // value finds no lift.
                        ++copiedKinds;
                        break;
                    }
                    Lift out;
                    if (!host_.liftConstant(*this, ref, constantType, *constant, out, why)) {
                        if (stop.origin == camel::source::kInvalidOriginId) {
                            stopAt(ref, "", "a constant", why);
                        }
                        complete = false;
                        break;
                    }
                    lift_[ref]          = out;
                    lift_[ref].constant = true;
                    sourceValue[ref] =
                        SourceValue{SourceValue::Form::Static, *constant, GraphId{}, constantType};
                    ++copiedKinds;
                    break;
                }
                case camel::graph::NodeKind::Oper: {
                    // An operator nothing of whose inputs varies with the batch, answering a value
                    // the batch does not spread over: it is kept as the source wrote it -- the same
                    // operator, on the source's own values -- and the rule set is asked nothing
                    // about it (the same rule a call of a function that does not vary follows).
                    {
                        const Type *answerType = function->node(ref)->dataType();
                        const auto *body       = function->nodeBodyAs<rt::GCOperBody>(ref);
                        if (body != nullptr &&
                            host_.keepsAsSource(const_cast<Type *>(answerType)) &&
                            everyInputKept(ref)) {
                            std::vector<gc_node_ref_t> arguments;
                            std::vector<gc_node_ref_t> withArguments;
                            bool everyValue = true;
                            for (gc_node_ref_t input : function->normInputsOf(ref)) {
                                const gc_node_ref_t held = sourceOf(input);
                                everyValue = everyValue && held != rt::kInvalidNodeRef;
                                arguments.push_back(held);
                            }
                            for (gc_node_ref_t input : function->withInputsOf(ref)) {
                                const gc_node_ref_t held = sourceOf(input);
                                everyValue = everyValue && held != rt::kInvalidNodeRef;
                                withArguments.push_back(held);
                            }
                            if (everyValue) {
                                const gc_node_ref_t made = draft.addOperNode(
                                    const_cast<Type *>(answerType),
                                    nullptr,
                                    body->uri());
                                if (!arguments.empty()) {
                                    draft.setNormInputs(made, arguments);
                                }
                                if (!withArguments.empty()) {
                                    draft.setWithInputs(made, withArguments);
                                }
                                lift_[ref]       = Lift{made, rt::kInvalidNodeRef, true, true};
                                sourceChain[ref] = made;
                                ++copiedKinds;
                                break;
                            }
                        }
                    }
                    if (meetsKeptValue(ref)) {
                        stopAt(
                            ref,
                            "an operator",
                            function->nodeBodyAs<rt::GCOperBody>(ref) != nullptr
                                ? std::string(function->nodeBodyAs<rt::GCOperBody>(ref)->uri())
                                : std::string(),
                            "an operand does not vary with the batch and the walk kept it as the "
                            "source wrote it, while the operator itself is lifted: the batched "
                            "graph has no node that spreads one row over the caller's batch");
                        complete = false;
                        break;
                    }
                    Lift out;
                    if (!host_.liftPrimitive(*this, ref, out)) {
                        complete = false;
                        break;
                    }
                    lift_[ref] = out;
                    ++copiedKinds;
                    break;
                }
                case camel::graph::NodeKind::Func: {
                    Type *valueType = function->node(ref)->dataType();
                    // The callee graph the node names, where it names one.
                    const auto *named =
                        program->calleeOf(program->enclosingTable(*function), *function, ref);
                    // A node whose type is the callee's own function type is the source's value
                    // naming that function (a function value). A node of the callee's answer type
                    // is a call of the callee: a call answering a function is a call, read like any
                    // other -- it answers a function value when nothing of its inputs varies with
                    // the batch and the walk keeps it (`keepsAsSource`), not because its answer is
                    // a function.
                    const bool valueNode =
                        valueType != nullptr && valueType->code() == TypeCode::Function &&
                        (named == nullptr || valueType == named->funcType() ||
                         const_cast<Type *>(valueType)->equals(named->funcType()));
                    if (valueNode) {
                        if (named == nullptr ||
                            !named->view().ports(camel::graph::PortGroup::Capture).empty()) {
                            stopAt(
                                ref,
                                "",
                                "a function value",
                                named == nullptr
                                    ? "the node names no graph of the program"
                                    : "the function captures values the node does not carry");
                            complete = false;
                            break;
                        }
                        if (!liftFunctionValue(ref, named, nullptr, nullptr)) {
                            complete = false;
                            break;
                        }
                        sourceValue[ref] =
                            SourceValue{SourceValue::Form::Graph, 0, named->id(), valueType};
                        ++copiedKinds;
                        break;
                    }
                    // A call of a function of the program: the rule set is asked first, by the
                    // callee's name; a call it holds nothing for is a call of the callee lifted
                    // itself.
                    const auto *callee = named;
                    if (callee == nullptr) {
                        ++stop.asked;
                        stopAt(ref, "a call", "a call", "the call names no graph of the program");
                        complete = false;
                        break;
                    }
                    // A call nothing of whose inputs varies with the batch, answering a value the
                    // batch does not spread over: the call is kept as the source wrote it -- the
                    // same callee graph, on the source's own values -- and its body is not entered.
                    const Type *answerType = function->node(ref)->dataType();
                    if (host_.keepsAsSource(const_cast<Type *>(answerType)) &&
                        everyInputKept(ref)) {
                        std::vector<gc_node_ref_t> arguments;
                        std::vector<gc_node_ref_t> withArguments;
                        bool everyValue = true;
                        for (gc_node_ref_t input : function->normInputsOf(ref)) {
                            const gc_node_ref_t held = sourceOf(input);
                            everyValue               = everyValue && held != rt::kInvalidNodeRef;
                            arguments.push_back(held);
                        }
                        for (gc_node_ref_t input : function->withInputsOf(ref)) {
                            const gc_node_ref_t held = sourceOf(input);
                            everyValue               = everyValue && held != rt::kInvalidNodeRef;
                            withArguments.push_back(held);
                        }
                        if (everyValue) {
                            const gc_node_ref_t call =
                                draft.addFuncNode(callee->id(), const_cast<Type *>(answerType));
                            draft.addDependency(callee->id());
                            if (!arguments.empty()) {
                                draft.setNormInputs(call, arguments);
                            }
                            if (!withArguments.empty()) {
                                draft.setWithInputs(call, withArguments);
                            }
                            lift_[ref]       = Lift{call, rt::kInvalidNodeRef, true, true};
                            sourceChain[ref] = call;
                            ++copiedKinds;
                            break;
                        }
                    }
                    if (meetsKeptValue(ref)) {
                        stopAt(
                            ref,
                            "a call",
                            callee->name(),
                            "an argument does not vary with the batch and the walk kept it as the "
                            "source wrote it, while the call itself is lifted: the batched graph "
                            "has no node that spreads one row over the caller's batch");
                        complete = false;
                        break;
                    }
                    Lift out;
                    bool handled = false;
                    if (!host_.liftCallByRule(*this, ref, callee->name(), out, handled)) {
                        complete = false;
                        break;
                    }
                    if (handled) {
                        lift_[ref] = out;
                        ++copiedKinds;
                        break;
                    }
                    FunctionType *liftedSignature = nullptr;
                    std::string calleeWhy;
                    const std::optional<GraphId> lifted =
                        liftedFunction(*callee, callee->id(), nullptr, liftedSignature, calleeWhy);
                    if (!lifted.has_value()) {
                        if (stop.origin == camel::source::kInvalidOriginId) {
                            // The callee's body stopped without a place of its own (a graph a
                            // transform built at run time has no source): this call is the place,
                            // and the reason it gave is kept when the callee's lift left none.
                            const std::string bodyWhy = stop.why;
                            stopAt(
                                ref,
                                "a call",
                                callee->name(),
                                calleeWhy.empty() ? bodyWhy : calleeWhy);
                        }
                        complete = false;
                        break;
                    }
                    std::vector<gc_node_ref_t> arguments;
                    for (gc_node_ref_t input : function->normInputsOf(ref)) {
                        if (input >= function->nodeCount() || !lift_[input].valid()) {
                            stopAt(ref, "a call", callee->name(), "an argument was not lifted");
                            complete = false;
                            break;
                        }
                        arguments.push_back(lift_[input].chain);
                    }
                    std::vector<gc_node_ref_t> withArguments;
                    for (gc_node_ref_t input : function->withInputsOf(ref)) {
                        if (!complete) {
                            break;
                        }
                        if (input >= function->nodeCount() || !lift_[input].valid()) {
                            stopAt(
                                ref,
                                "a call",
                                callee->name(),
                                "a `with` argument was not lifted");
                            complete = false;
                            break;
                        }
                        withArguments.push_back(lift_[input].chain);
                    }
                    if (!complete) {
                        break;
                    }
                    Type *resultType         = host_.liftedType(function->node(ref)->dataType());
                    const gc_node_ref_t call = draft.addFuncNode(
                        *lifted,
                        resultType,
                        0,
                        draft.allocateRuntimeSlot(resultType));
                    draft.addDependency(*lifted);
                    if (!arguments.empty()) {
                        draft.setNormInputs(call, arguments);
                    }
                    if (!withArguments.empty()) {
                        draft.setWithInputs(call, withArguments);
                    }
                    lift_[ref] = Lift{call};
                    ++copiedKinds;
                    break;
                }
                case camel::graph::NodeKind::Call: {
                    // A call through a value nothing of whose inputs varies with the batch,
                    // answering a value the batch does not spread over: kept as the source wrote
                    // it, on the source's own callee value and arguments (the same rule the direct
                    // call and the operator follow).
                    {
                        const Type *answerType = function->node(ref)->dataType();
                        if (host_.keepsAsSource(const_cast<Type *>(answerType)) &&
                            everyInputKept(ref)) {
                            std::vector<gc_node_ref_t> withArguments;
                            std::vector<gc_node_ref_t> arguments;
                            bool everyValue = true;
                            for (gc_node_ref_t input : function->withInputsOf(ref)) {
                                const gc_node_ref_t held = sourceOf(input);
                                everyValue = everyValue && held != rt::kInvalidNodeRef;
                                withArguments.push_back(held);
                            }
                            for (gc_node_ref_t input : function->normInputsOf(ref)) {
                                const gc_node_ref_t held = sourceOf(input);
                                everyValue = everyValue && held != rt::kInvalidNodeRef;
                                arguments.push_back(held);
                            }
                            if (everyValue && !withArguments.empty()) {
                                const gc_node_ref_t made =
                                    draft.addCallNode(const_cast<Type *>(answerType));
                                if (!arguments.empty()) {
                                    draft.setNormInputs(made, arguments);
                                }
                                draft.setWithInputs(made, withArguments);
                                lift_[ref]       = Lift{made, rt::kInvalidNodeRef, true, true};
                                sourceChain[ref] = made;
                                ++copiedKinds;
                                break;
                            }
                        }
                    }
                    // The callee value is the first `with` input of a call through a value. One the
                    // walk kept as the source wrote it is a function value the batch does not
                    // spread over, and its code is the closure the source computed (the answer of
                    // another graph or operator): a call of it with arguments the batch carries
                    // lifts the value at run time -- the transform applied to the value itself,
                    // then a call through its answer. That is the shape jvp writes where the code
                    // of a callee value is the answer of another graph (`JvpLift::liftCall`,
                    // `transforms:jvp` on the closure value, then the call): the run time lifts
                    // the code the value's closure holds and binds its captures. The value is
                    // constant here, so its captures are constants of that lift (`vmap`: a
                    // capture is a constant of the batched body).
                    {
                        const auto withInputs = function->withInputsOf(ref);
                        const gc_node_ref_t callee =
                            withInputs.empty() ? rt::kInvalidNodeRef : withInputs.front();
                        const bool calleeKept = callee < function->nodeCount() &&
                                                lift_[callee].valid() && lift_[callee].unlifted;
                        if (calleeKept) {
                            const char *const operatorUri = host_.valueLiftOperator();
                            const gc_node_ref_t source    = sourceOf(callee);
                            const rt::GCNode *calleeNode  = function->node(callee);
                            const Type *const calleeValueType =
                                calleeNode != nullptr ? calleeNode->dataType() : nullptr;
                            FunctionType *const calleeType =
                                calleeValueType != nullptr &&
                                        calleeValueType->code() == TypeCode::Function
                                    ? tt::as_ptr<FunctionType>(const_cast<Type *>(calleeValueType))
                                    : nullptr;
                            FunctionType *const liftedCallee =
                                operatorUri != nullptr && calleeType != nullptr
                                    ? host_.liftedSignature(calleeType)
                                    : nullptr;
                            if (liftedCallee == nullptr || source == rt::kInvalidNodeRef) {
                                stopAt(
                                    ref,
                                    "a call",
                                    "a call through a value",
                                    "the callee value does not vary with the batch and the walk "
                                    "kept it as the source wrote it, while an argument does: the "
                                    "batched graph has no operator to apply to that value, or no "
                                    "lifted signature for its type, so the code its closure holds "
                                    "cannot be lifted at run time");
                                complete = false;
                                break;
                            }
                            // The arguments are the lifted ones the static call passes: a batch
                            // where the argument varies, a batch of one row where it does not.
                            // A value the walk kept as the source wrote it has no lifted form to
                            // pass, so an argument like that is refused by name below.
                            std::vector<gc_node_ref_t> liftedWith;
                            bool everyArgument = true;
                            for (size_t at = 1; at < withInputs.size() && everyArgument; ++at) {
                                const gc_node_ref_t input = withInputs[at];
                                everyArgument = input < function->nodeCount() &&
                                                lift_[input].valid() && !lift_[input].unlifted;
                                if (everyArgument) {
                                    liftedWith.push_back(lift_[input].chain);
                                }
                            }
                            std::vector<gc_node_ref_t> arguments;
                            for (const gc_node_ref_t input : function->normInputsOf(ref)) {
                                if (!everyArgument) {
                                    break;
                                }
                                everyArgument = input < function->nodeCount() &&
                                                lift_[input].valid() && !lift_[input].unlifted;
                                if (everyArgument) {
                                    arguments.push_back(lift_[input].chain);
                                }
                            }
                            if (!everyArgument) {
                                stopAt(
                                    ref,
                                    "a call",
                                    "a call through a value",
                                    "an argument does not vary with the batch and the walk kept "
                                    "it as the source wrote it, while the call itself is lifted: "
                                    "the batched graph has no node that spreads one row over the "
                                    "caller's batch");
                                complete = false;
                                break;
                            }
                            Type *const resultType = host_.liftedType(
                                const_cast<Type *>(function->node(ref)->dataType()));
                            if (resultType == nullptr) {
                                stopAt(
                                    ref,
                                    "a call",
                                    "a call through a value",
                                    "the rule set has no lifted type for the call's answer");
                                complete = false;
                                break;
                            }
                            const gc_node_ref_t liftedValue =
                                draft.addOperNode(liftedCallee, nullptr, operatorUri);
                            draft.setNormInputs(
                                liftedValue,
                                std::span<const gc_node_ref_t>(&source, 1));
                            // The call's first `with` input is the lifted callee (the operator's
                            // answer); the rest are the arguments the source call passed in the
                            // `with` list.
                            std::vector<gc_node_ref_t> withArguments;
                            withArguments.push_back(liftedValue);
                            withArguments.insert(
                                withArguments.end(),
                                liftedWith.begin(),
                                liftedWith.end());
                            const gc_node_ref_t call = draft.addCallNode(resultType);
                            if (!arguments.empty()) {
                                draft.setNormInputs(call, arguments);
                            }
                            draft.setWithInputs(call, withArguments);
                            lift_[ref] = Lift{call};
                            ++copiedKinds;
                            break;
                        }
                    }
                    if (meetsKeptValue(ref)) {
                        stopAt(
                            ref,
                            "a call",
                            "a call through a value",
                            "an argument does not vary with the batch and the walk kept it as "
                            "the source wrote it, while the call itself is lifted: the batched "
                            "graph has no node that spreads one row over the caller's batch");
                        complete = false;
                        break;
                    }
                    // A call through a value: the callee value is the first `with` input, and its
                    // lift is the lifted function; the call is a call of it with the lifted
                    // arguments.
                    std::vector<gc_node_ref_t> liftedWith;
                    bool lifted = function->withInputsOf(ref).size() > 0;
                    for (gc_node_ref_t input : function->withInputsOf(ref)) {
                        lifted = lifted && input < function->nodeCount() && lift_[input].valid();
                        if (lifted) {
                            liftedWith.push_back(lift_[input].chain);
                        }
                    }
                    std::vector<gc_node_ref_t> arguments;
                    for (gc_node_ref_t input : function->normInputsOf(ref)) {
                        lifted = lifted && input < function->nodeCount() && lift_[input].valid();
                        if (lifted) {
                            arguments.push_back(lift_[input].chain);
                        }
                    }
                    if (!lifted) {
                        ++stop.asked;
                        stopAt(
                            ref,
                            "a call",
                            "a call through a value",
                            "the callee value or an argument has no lift");
                        complete = false;
                        break;
                    }
                    Type *resultType         = host_.liftedType(function->node(ref)->dataType());
                    const gc_node_ref_t call = draft.addCallNode(resultType);
                    if (!arguments.empty()) {
                        draft.setNormInputs(call, arguments);
                    }
                    draft.setWithInputs(call, liftedWith);
                    lift_[ref] = Lift{call};
                    ++copiedKinds;
                    break;
                }
                case camel::graph::NodeKind::Pick: {
                    // A host that takes branches answers them; one that does not keeps the reading
                    // this tier has always given a body with a branch in it. A branch that is taken
                    // is closed as soon as its arms have yielded, which the sweep sees to after
                    // every node it lifts.
                    Lift branchOut;
                    if (!host_.liftBranch(*this, ref, branchOut)) {
                        stopAt(
                            ref,
                            "a branch",
                            "",
                            "the elementwise tier lifts straight-line bodies");
                        complete = false;
                        break;
                    }
                    takenBranches.push_back(TakenBranch{ref, branchOut, false});
                    ++copiedKinds;
                    break;
                }
                case camel::graph::NodeKind::Loop:
                    stopAt(ref, "a loop", "", "the elementwise tier lifts straight-line bodies");
                    complete = false;
                    break;
                case camel::graph::NodeKind::Bind: {
                    // A closure the body made: `Bind` names a static code graph and the values it
                    // closes it over. Skeleton 6.1: the code lifts to the code's handler lift with
                    // its capture ports typed by the lift, the captures lift like a tuple's
                    // members, and the closure becomes a bind of the lifted captures over that
                    // lifted code. The captures are this layer's own values, so each binds its
                    // lifted node; a capture the walk kept as the source wrote it has no lifted
                    // form, and the bind states no row to spread it with, so it stops by name.
                    const std::optional<rt::BindPayload> bound = rt::bindOf(*function, ref);
                    Type *const valueType                      = function->node(ref)->dataType();
                    Type *const liftedValueType =
                        valueType != nullptr && valueType->code() == TypeCode::Function
                            ? host_.liftedType(const_cast<Type *>(valueType))
                            : nullptr;
                    if (!bound.has_value() || bound->target == rt::kInvalidGraphId) {
                        stopAt(ref, "a closure", "", "the closure names no code graph");
                        complete = false;
                        break;
                    }
                    if (liftedValueType == nullptr ||
                        liftedValueType->code() != TypeCode::Function) {
                        stopAt(
                            ref,
                            "a closure",
                            "",
                            "the rule set has no lifted type for the closure");
                        complete = false;
                        break;
                    }
                    const rt::GCGraph *const code = program->graph(bound->target);
                    if (code == nullptr) {
                        stopAt(
                            ref,
                            "a closure",
                            "",
                            "the code graph the closure names is not in the program");
                        complete = false;
                        break;
                    }
                    FunctionType *liftedSignature = nullptr;
                    std::string closureWhy;
                    const std::optional<GraphId> liftedCode = liftedClosureCode(
                        *code,
                        bound->target,
                        liftedSignature,
                        closureWhy,
                        program);
                    if (!liftedCode.has_value()) {
                        if (stop.why.empty() && stop.construct.empty() && stop.uri.empty()) {
                            stopAt(ref, "a closure", "", closureWhy);
                        }
                        complete = false;
                        break;
                    }
                    if (liftedSignature == nullptr || !liftedValueType->equals(liftedSignature)) {
                        stopAt(
                            ref,
                            "a closure",
                            "",
                            "the lifted closure's type is not the lifted signature of its code "
                            "graph");
                        complete = false;
                        break;
                    }
                    std::vector<gc_node_ref_t> liftedCaptures;
                    liftedCaptures.reserve(bound->captures.size());
                    for (const gc_node_ref_t captured : bound->captures) {
                        if (captured >= function->nodeCount() || !lift_[captured].valid()) {
                            stopAt(ref, "a closure", "", "a capture of the closure was not lifted");
                            complete = false;
                            break;
                        }
                        if (lift_[captured].unlifted) {
                            stopAt(
                                ref,
                                "a closure",
                                "",
                                "a capture does not vary with the batch and the walk kept it as "
                                "the source wrote it: the lifted closure has no lifted capture to "
                                "bind");
                            complete = false;
                            break;
                        }
                        liftedCaptures.push_back(lift_[captured].chain);
                    }
                    if (!complete) {
                        break;
                    }
                    const gc_node_ref_t made =
                        draft.addBindNode(*liftedCode, liftedValueType, liftedCaptures);
                    draft.addDependency(*liftedCode);
                    lift_[ref] = Lift{made};
                    ++copiedKinds;
                    break;
                }
                default:
                    stopAt(
                        ref,
                        "a node of another kind",
                        "",
                        "node kind " + std::string(camel::graph::kindName(*nodeKind)) +
                            " has no reading in the elementwise tier");
                    complete = false;
                    break;
                }
                if (complete) {
                    noteLifted(ref);
                }
            }
        }
    }
    // A branch whose arms never yielded: closed here, so the stop names the branch the walk used to
    // name rather than stopping on nothing.
    closeReadyBranches(false);

    if (!complete) {
        host_.readStop(*this);
        return false;
    }
    // The value the lifted chain produces: the node the exit names, followed through the gates
    // that only forward it.
    const gc_node_ref_t out = rt::valueBehindGates(*function, function->exitNodeRef());
    if (out >= function->nodeCount() || !lift_[out].valid()) {
        stopAt(
            out < function->nodeCount() ? out : function->exitNodeRef(),
            "the exit",
            "",
            "the value of the body was not lifted");
        host_.readStop(*this);
        return false;
    }
    if (!host_.acceptsAnswer(*this, out, lift_[out])) {
        host_.readStop(*this);
        return false;
    }
    const gc_node_ref_t answer        = lift_[out].chain;
    const rt::DraftNodeHeader *header = draft.header(answer);
    if (header == nullptr || header->dataType == nullptr) {
        stopAt(out, "the exit", "", "the lifted value has no type");
        host_.readStop(*this);
        return false;
    }
    // The member declares the value it hands on. A body that answers one dimension of arrays of
    // the value it gives each row -- a repetition whose round's result is itself an array or a
    // struct, lifted as two repetitions -- answers a nested array, while the rows-of signature of
    // the source's result type names the flat array of the same elements. The member's result
    // type follows its answer there; every other lift's answer already is the signature's result.
    if (header->dataType != signature_->exitType()) {
        Type *const rows = flatRowsOfNested(header->dataType);
        if (rows != nullptr && (rows->equals(const_cast<Type *>(signature_->exitType())) ||
                                const_cast<Type *>(signature_->exitType())->assignableFrom(rows))) {
            if (FunctionType *const declared = signature_->withExitType(header->dataType)) {
                signature_ = declared;
                draft.setFuncType(declared);
            }
        }
    }
    draft.setExitNode(answer);
    draft.setOutputNode(answer);
    draft.setReturnNode(answer, rt::GCReturnKind::Self);
    host_.readMember(*this, member_, signature_, copiedKinds, seenKinds);
    return true;
}

} // namespace camel::transforms
