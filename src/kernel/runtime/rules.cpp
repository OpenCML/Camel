// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/runtime/rules.h"
#include "camel/facts/chain_place.h"
#include "camel/runtime/graph_flags.h"
#include "camel/runtime/operator_instance.h"
#include "camel/runtime/resources.h"

#include "camel/core/context/context.h"
#include "camel/core/error/runtime.h"
#include "camel/core/operator.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/typevar.h"
#include "camel/execute/executor.h"
#include "camel/graph/graph_placement.h"
#include "camel/graph/graph_view.h"

#include <algorithm>
#include <format>
#include <limits>
#include <map>
#include <set>
#include <string>

namespace camel::runtime {

namespace {

using camel::core::type::Type;

/// Operator arguments backed by constants.
class StaticArgs final : public ArgsView {
  public:
    StaticArgs(std::vector<slot_t> slots, std::vector<Type *> types)
        : slots_(std::move(slots)), types_(std::move(types)) {}
    size_t size() const override { return slots_.size(); }
    slot_t slot(size_t index) const override { return slots_[index]; }
    void setSlot(size_t index, slot_t value) override { slots_[index] = value; }
    camel::core::type::TypeCode code(size_t index) const override {
        return types_[index]->code();
    }
    Type *type(size_t index) const override { return types_[index]; }

  private:
    std::vector<slot_t> slots_;
    std::vector<Type *> types_;
};

/// One side of a rule, read as a Pattern.
class SideReader {
  public:
    SideReader(
        camel::core::context::Context &context, const RuleSource &source, const GCGraph &graph,
        bool right)
        : context_(context), source_(source), graph_(graph), right_(right) {
        const auto ports = graph.normPorts();
        ports_.assign(ports.begin(), ports.end());
    }

    Pattern read() {
        // The side's result is the graph's exit: when the block's value is a pure value (a
        // parameter or a constant), the exit is the GATE that forwards it and waits on the
        // block's chain. The return node names the value itself and would not lead to the
        // statements written before it. For a value that is itself the last statement, the
        // exit gate waits on the value; its predecessor is the last statement before it.
        gc_node_ref_t tail = graph_.exitNodeRef();
        if (tail == kInvalidNodeRef) {
            tail = graph_.returnNodeRef();
        }
        if (tail == kInvalidNodeRef) {
            fail("has no result");
        }
        // A block whose value is pure and whose statements do not compute it reaches its result
        // through a GATE: the gate forwards the value and waits on the block's chain
        // (docs/design/graph-model/model.cn.md 5.3). The value's own node cannot name that chain,
        // so the side is read from the gate.
        while (graph_.view().kindOf(tail) == camel::graph::NodeKind::Gate &&
               graph_.view().predecessors(tail, camel::graph::EdgeKind::Sync).empty()) {
            const gc_node_ref_t forwarded = camel::runtime::forwardedInputOf(graph_, tail);
            if (forwarded == kInvalidNodeRef) {
                fail("has no result value");
            }
            tail = forwarded;
        }
        gc_node_ref_t valueNode = tail;
        gc_node_ref_t chainTail = kInvalidNodeRef;
        if (graph_.view().kindOf(tail) == camel::graph::NodeKind::Gate) {
            const auto waits = chainPredsOf(tail);
            if (waits.size() != 1) {
                fail("has a block value that waits for more than one statement");
            }
            valueNode = camel::runtime::forwardedInputOf(graph_, tail);
            if (valueNode == kInvalidNodeRef) {
                fail("has no result value");
            }
            chainTail = waits.front();
            if (chainTail == valueNode) {
                // The gate forwards the value the chain ends in: the value is the last
                // statement, so the statements before it end at its own sync predecessor.
                const auto prior = chainPredsOf(valueNode);
                if (prior.size() > 1) {
                    fail("has a block value that waits for more than one statement");
                }
                chainTail = prior.empty() ? kInvalidNodeRef : prior.front();
            }
        }
        const bool valueOnChain =
            graph_.view().kindOf(valueNode) == camel::graph::NodeKind::Oper &&
            !graph_.view().predecessors(valueNode, camel::graph::EdgeKind::Sync).empty();
        // A value that is not an operator of its own (a parameter, a constant) can still be the
        // value of a block: the statements before it wait for the chain to reach the value's
        // place. A side graph that hands the value on directly names that wait on the value's
        // own sync predecessor.
        if (chainTail == kInvalidNodeRef && !valueOnChain) {
            const auto waits = chainPredsOf(valueNode);
            if (waits.size() == 1) {
                chainTail = waits.front();
            } else if (waits.size() > 1) {
                fail("has a block value that waits for more than one statement");
            }
        }
        std::vector<gc_node_ref_t> statements;
        // The statements written before the value, in writing order. The chain is a prefix of the
        // block's statements ending at the value's place: for a pure value the gate's wait is the
        // last statement; for a value that is itself a statement the value's sync predecessor is.
        gc_node_ref_t cursor   = kInvalidNodeRef;
        bool cursorIsStatement = false;
        if (chainTail != kInvalidNodeRef) {
            cursor            = chainTail;
            cursorIsStatement = true;
        } else if (valueOnChain) {
            cursor            = valueNode;
            cursorIsStatement = false;
        }
        while (cursor != kInvalidNodeRef) {
            if (cursorIsStatement) {
                if (graph_.view().kindOf(cursor) != camel::graph::NodeKind::Oper) {
                    fail("has a statement that is not an operator");
                }
                statements.push_back(cursor);
            }
            const auto waits = chainPredsOf(cursor);
            if (waits.empty()) {
                break;
            }
            if (waits.size() != 1) {
                fail("has a statement that waits for more than one statement");
            }
            cursor            = waits.front();
            cursorIsStatement = true;
        }
        std::reverse(statements.begin(), statements.end());
        valueNode_      = valueNode;
        statementNodes_ = statements;
        Pattern value   = term(valueNode);
        value.accesses  = accessesOf(valueNode);
        if (statements.empty()) {
            if (!right_ && value.kind != Pattern::Kind::Op && value.kind != Pattern::Kind::Call) {
                fail("is not an operator applied to something, so it would match every value");
            }
            return value;
        }
        Pattern block;
        block.kind = Pattern::Kind::Segment;
        block.args.push_back(std::move(value));
        block.accesses = block.args[0].accesses;
        for (gc_node_ref_t statement : statements) {
            Pattern shape  = term(statement);
            shape.accesses = accessesOf(statement);
            block.statements.push_back(std::move(shape));
        }
        if (!right_ && block.args[0].kind != Pattern::Kind::Op &&
            block.args[0].kind != Pattern::Kind::Call) {
            fail("is not an operator applied to something, so it would match every value");
        }
        return block;
    }

    const std::set<uint32_t> &variables() const { return variables_; }
    /// The statements before the value, in writing order; empty for an expression rule.
    const std::vector<gc_node_ref_t> &statementNodes() const { return statementNodes_; }
    gc_node_ref_t valueNode() const { return valueNode_; }
    bool isBlock() const { return !statementNodes_.empty(); }

    /// The accesses of a side node as the side's own resources name them: the operand index of the
    /// resource handle and the access mode. Ambient and unknown-resource accesses are for the
    /// containment check, not for ordering, and are left out.
    std::vector<PatternAccess> accessesOf(gc_node_ref_t node) const {
        std::vector<PatternAccess> out;
        if (!source_.hasOwner) {
            return out;
        }
        const NodeResources resources = resourcesOf(source_.owner, graph_, node);
        for (const NodeAccess &access : resources.accesses) {
            if (access.anyValue || access.value == kInvalidNodeRef) {
                continue;
            }
            const auto port = portIndex(access.value);
            if (!port) {
                continue;
            }
            uint8_t mode = 1;
            if (access.mode == camel::core::sem::AccessMode::Write) {
                mode = 2;
            } else if (
                access.mode == camel::core::sem::AccessMode::ReadModifyWrite ||
                access.mode == camel::core::sem::AccessMode::AtomicUpdate) {
                mode = 3;
            }
            out.push_back(PatternAccess{*port, mode});
        }
        return out;
    }

    /// The effect map of a side node: every resource the node touches, with the access mode it
    /// touches it in. `alloc` and `external` are effects too; a right side may not add either.
    std::map<std::string, uint8_t> effectMap(gc_node_ref_t node) const {
        std::map<std::string, uint8_t> out;
        if (!source_.hasOwner) {
            return out;
        }
        const NodeResources resources = resourcesOf(source_.owner, graph_, node);
        const auto modeOf             = [](camel::core::sem::AccessMode mode) {
            switch (mode) {
            case camel::core::sem::AccessMode::Read:
                return uint8_t(1);
            case camel::core::sem::AccessMode::Write:
                return uint8_t(2);
            case camel::core::sem::AccessMode::ReadModifyWrite:
            case camel::core::sem::AccessMode::AtomicUpdate:
                return uint8_t(3);
            }
            return uint8_t(3);
        };
        for (const NodeAccess &access : resources.accesses) {
            std::string key;
            if (access.anyValue) {
                key = std::format("any:{:d}", static_cast<int>(access.resource.cls));
            } else if (access.value == kInvalidNodeRef) {
                key = "ambient:" + access.resource.name;
            } else if (const auto port = portIndex(access.value)) {
                key = std::format("port:{:d}", *port);
            } else {
                fail(
                    "names a resource by a value that is not a parameter, which its effects "
                    "cannot be compared with the other side");
            }
            key += std::format(
                ":{}:{:d}:{:d}",
                static_cast<int>(access.region.kind),
                static_cast<int>(access.region.map),
                static_cast<int>(access.region.operand));
            const uint8_t mode = modeOf(access.mode);
            auto found         = out.find(key);
            out[key] = found == out.end() ? mode : static_cast<uint8_t>(found->second | mode);
        }
        if (resources.allocates) {
            out["alloc:" + resources.allocates->name] = 2;
        }
        if (resources.external) {
            out["external"] = 3;
        }
        return out;
    }

  private:
    [[noreturn]] void fail(const std::string &what) const {
        throw RuleCompileError(
            std::format(
                "Rule '{}': the {} side {}.", source_.name, right_ ? "right" : "left", what));
    }

    bool isConstParam(uint32_t index) const {
        return index < source_.constParams.size() && source_.constParams[index] != 0;
    }

    std::optional<uint32_t> portIndex(gc_node_ref_t ref) const {
        const auto found = std::find(ports_.begin(), ports_.end(), ref);
        if (found == ports_.end()) {
            return std::nullopt;
        }
        return static_cast<uint32_t>(found - ports_.begin());
    }

    /// Only constants and `const` parameters below it (and at least one operator or constant).
    bool constantOnly(gc_node_ref_t ref) const {
        // `viewKindOf(Dead)` answers `Data`; a place the graph removed is asked about first, so it
        // cannot be taken for a constant by the `Data` arm below.
        if (!graph_.view().contains(ref)) {
            return false;
        }
        const GCNode *node = graph_.node(ref);
        switch (graph_.view().kindOf(ref)) {
        case camel::graph::NodeKind::Data:
            return node->dataIndex < 0;
        case camel::graph::NodeKind::Port: {
            const auto index = portIndex(ref);
            return index && isConstParam(*index);
        }
        case camel::graph::NodeKind::Oper: {
            const KernelArguments arguments = kernelArgumentsOf(graph_, ref);
            for (gc_node_ref_t in : arguments.norm) {
                if (!constantOnly(in)) {
                    return false;
                }
            }
            // A statement of a `sync` block is written after the one before it, and that is an
            // order the rule layer may not step over: the block's chain is that order, whether it
            // is named by a control edge or by the sync edge it is moving to
            // (docs/design/evaluation/evaluation.cn.md 2).
            // An operator that touches a resource is not a constant to fold: a rule side of a
            // statement block writes effects, and computing them at build time would lose the
            // statement.
            if (source_.hasOwner && !resourcesOf(source_.owner, graph_, ref).none()) {
                return false;
            }
            return arguments.with.empty() &&
                   graph_.view().predecessors(ref, camel::graph::EdgeKind::Sync).empty();
        }
        default:
            return false;
        }
    }

    Pattern term(gc_node_ref_t ref) {
        // Same fold as above: a removed place answers `Data` through `viewKindOf`, so it is turned
        // away before an arm can read it as a constant.
        if (!graph_.view().contains(ref)) {
            fail("has a term that is not an operator, a constant or a parameter");
        }
        const GCNode *node = graph_.node(ref);
        switch (graph_.view().kindOf(ref)) {
        case camel::graph::NodeKind::Port: {
            const auto index = portIndex(ref);
            if (!index) {
                fail("reads a port that is not a parameter");
            }
            variables_.insert(*index);
            // A `const` parameter is matched as a constant writing of the type it was declared
            // with (rewrite design 2 (second version) 1): the type check is the matcher's, so no
            // rule guards `isI32(c)` itself.
            return !right_ && isConstParam(*index) ? patConst(*index, node->dataType())
                                                   : patVar(*index, node->dataType());
        }
        case camel::graph::NodeKind::Data: {
            if (node->dataIndex >= 0) {
                fail("reads a value that is not a constant");
            }
            const auto index = static_cast<size_t>(-node->dataIndex);
            if (index >= graph_.staticSlots().size()) {
                fail("names a constant the graph does not have");
            }
            return patLiteral(graph_.staticSlots()[index], node->dataType());
        }
        case camel::graph::NodeKind::Oper: {
            // The arguments in kernel order: an operator that takes its with-arguments after the
            // ordinary ones (`softmax<axis>(x)`) is the pattern `softmax(x, axis)`.
            const KernelArguments arguments = kernelArgumentsOf(graph_, ref);
            if (!arguments.with.empty()) {
                fail("has an operator with a context argument");
            }
            const auto *body = graph_.nodeBodyAs<GCOperBody>(ref);
            std::vector<Pattern> args;
            for (gc_node_ref_t in : arguments.norm) {
                args.push_back(term(in));
            }
            if (right_ && constantOnly(ref)) {
                return computed(ref, *body, std::move(args));
            }
            return patOp(body->oper, std::move(args), node->dataType());
        }
        case camel::graph::NodeKind::Call: {
            // A call through a function value: `with` holds the callee, `norm` the arguments. The
            // callee is a value, not an operator, and the pattern binds it as one; a function
            // parameter is matched by whatever the target call's callee is (a function value, a
            // direct function, or an operator application), never by constant equality.
            const KernelArguments arguments = kernelArgumentsOf(graph_, ref);
            if (arguments.with.size() != 1) {
                fail("has a call with a context argument");
            }
            Pattern callee = term(arguments.with[0]);
            // A function value the rule template holds keeps its own function type: it is the
            // value the right side materializes as the call's callee, and its type is what makes
            // the collector trace (and relocate) the function graph behind it. A callee that is
            // a parameter is matched by what the target call holds, not by a type of the rule.
            if (callee.kind != Pattern::Kind::Constant) {
                callee.type = nullptr;
            }
            // A rule's right side may not hold a direct `static` call of a function that has an
            // effect or touches a resource: the call is a function value here (it is expanded
            // from the graph the value names when the rule is applied), so the effect is not
            // left to the call's own node and has to be refused as a rule error here. A call
            // through a parameter is not a direct callee: its effect belongs to the signature the
            // parameter is given, and the left side's containment still judges it.
            if (right_ && node->hasFlag(kGCNodeFlagStaticCall) &&
                callee.kind == Pattern::Kind::Constant &&
                (!source_.hasOwner || !resourcesOf(source_.owner, graph_, ref).none())) {
                fail("has a term that is not an operator, a constant or a parameter");
            }
            std::vector<Pattern> args;
            args.push_back(std::move(callee));
            for (gc_node_ref_t in : arguments.norm) {
                args.push_back(term(in));
            }
            return patCall(std::move(args), node->dataType(), node->hasFlag(kGCNodeFlagStaticCall));
        }
        case camel::graph::NodeKind::Bind: {
            // A closure: the function graph it closes over and its captures, in the order the
            // closure type names. A right side builds the same closure over the values it matched
            // or the constants the rule holds; a left side does not match one by its body.
            if (!right_) {
                fail("matches a function value on the left side, which a pattern does not read");
            }
            const GraphId target = graph_.calleeIdOf(ref);
            if (!isValid(target)) {
                fail("has a closure over no function");
            }
            std::vector<Pattern> captures;
            for (gc_node_ref_t in : graph_.withInputsOf(ref)) {
                captures.push_back(term(in));
            }
            const GCGraph *bindGraph = nullptr;
            if (source_.hasOwner && source_.owner.callee) {
                bindGraph = dynamic_cast<const GCGraph *>(source_.owner.callee(graph_, ref));
            }
            return patBind(target, bindGraph, std::move(captures), node->dataType());
        }
        default:
            fail("has a term that is not an operator, a constant or a parameter");
        }
    }

    /// A term of constants: evaluated by the operator when the rule is applied.
    Pattern computed(gc_node_ref_t ref, const GCOperBody &body, std::vector<Pattern> args) {
        const auto op = context_.execMgr().find(std::string(body.uri()));
        if (!op) {
            fail(std::format("uses the operator '{}', which has no implementation", body.uri()));
        }
        std::vector<Type *> types;
        for (gc_node_ref_t in : kernelArgumentsOf(graph_, ref).norm) {
            types.push_back(graph_.node(in)->dataType());
        }
        Type *resultType = graph_.node(ref)->dataType();
        auto *context    = &context_;
        const auto fn    = *op;
        return patCompute(
            resultType,
            [context, fn, types, resultType](std::span<const slot_t> values) -> slot_t {
                StaticArgs with({}, {});
                StaticArgs norm(std::vector<slot_t>(values.begin(), values.end()), types);
                with.setResultType(resultType);
                norm.setResultType(resultType);
                try {
                    return (*fn)(with, norm, *context);
                } catch (const camel::core::error::RuntimeFault &fault) {
                    // A fault the program's own `fail` raised says why this application is void:
                    // a rule's right side that cannot build a `static` step is such a fault, and
                    // its message is the wording of the refusal it stands for (reference graph
                    // 3.5). Any other fault of a constant is the rule's own constant failing.
                    if (!fault.kind().empty() && !fault.formatArgs().empty()) {
                        throw RuleSkipped(fault.formatArgs().front());
                    }
                    throw RuleSkipped("a constant of the rule faults");
                }
            },
            std::move(args));
    }

    camel::core::context::Context &context_;
    const RuleSource &source_;
    const GCGraph &graph_;
    bool right_;
    std::vector<gc_node_ref_t> ports_;
    std::set<uint32_t> variables_;
    std::vector<gc_node_ref_t> statementNodes_;
    gc_node_ref_t valueNode_ = kInvalidNodeRef;

    /// The sync predecessors of `node` that are its place in the chain: a sync edge that is not
    /// only a read's wait on a write (resources.cn.md 7). A statement of a `sync` side that reads
    /// the write of the statement before it has one edge for both; when every predecessor is such
    /// a wait, the place is the predecessor written directly before the node (the last one built),
    /// and a pure value has no place: every sync edge into it is a wait.
    std::vector<gc_node_ref_t> chainPredsOf(gc_node_ref_t node) const {
        std::vector<gc_node_ref_t> out;
        const auto preds = graph_.view().predecessors(node, camel::graph::EdgeKind::Sync);
        const bool nodeIsStatement =
            camel::facts::isChainStatement(graph_, node, camel::facts::ChainCalleeOf{});
        for (const gc_node_ref_t pred : preds) {
            if (!source_.hasOwner || !readsWaitOnWrite(source_.owner, graph_, pred, node)) {
                out.push_back(pred);
            }
        }
        if (!out.empty() || !nodeIsStatement || preds.empty()) {
            return out;
        }
        // Every sync predecessor is a read's wait on a write. When the read is the statement
        // written after the write it reads, that one edge is both its place and its wait
        // (resources.cn.md 7); the other waits are on writes written before the statement before
        // it. The graph keeps its side edges sorted, so the order they were written in says
        // nothing; the place is the last of those statements built, which is the one written
        // directly before this one (a rule side is built once, in writing order, and never
        // rewritten).
        gc_node_ref_t place = kInvalidNodeRef;
        for (const gc_node_ref_t pred : preds) {
            if (place != kInvalidNodeRef && pred < place) {
                continue;
            }
            const auto kind = graph_.view().kindOf(pred);
            if (kind == camel::graph::NodeKind::Gate || kind == camel::graph::NodeKind::Oper) {
                place = pred;
            }
        }
        if (place != kInvalidNodeRef) {
            out.push_back(place);
        }
        return out;
    }
};

/// Whether two statement patterns write the same statement: the same operators, constants and
/// parameters, in the same arrangement. This is the engine's reading of the principle's anchor
/// ("the same statement written on both sides", 9.11); two sides keep a statement as one node when
/// their patterns are the same shape.
bool samePattern(const Pattern &a, const Pattern &b) {
    if (a.kind != b.kind) {
        return false;
    }
    switch (a.kind) {
    case Pattern::Kind::Var:
        // `const` is a condition the left side puts on the writing it matches, not part of the
        // statement's identity: the right side's reference to the same parameter reads the same
        // binding, so it anchors to the left-side statement just as a plain one does.
        return a.var == b.var && a.type == b.type;
    case Pattern::Kind::Constant:
        return a.value == b.value && a.type == b.type;
    case Pattern::Kind::Op:
        if (a.oper != b.oper || a.args.size() != b.args.size()) {
            return false;
        }
        for (size_t i = 0; i < a.args.size(); ++i) {
            if (!samePattern(a.args[i], b.args[i])) {
                return false;
            }
        }
        return true;
    case Pattern::Kind::Call:
        if (a.staticCall != b.staticCall || a.args.size() != b.args.size()) {
            return false;
        }
        for (size_t i = 0; i < a.args.size(); ++i) {
            if (!samePattern(a.args[i], b.args[i])) {
                return false;
            }
        }
        return true;
    case Pattern::Kind::Bind:
        if (a.bindTarget != b.bindTarget || a.args.size() != b.args.size()) {
            return false;
        }
        for (size_t i = 0; i < a.args.size(); ++i) {
            if (!samePattern(a.args[i], b.args[i])) {
                return false;
            }
        }
        return true;
    case Pattern::Kind::Compute:
    case Pattern::Kind::Segment:
        return false;
    }
    return false;
}

/// The effect containment check of principle 11.2: what the right side does is within what the
/// left side does, resource by resource and mode by mode. A right side may not name a resource the
/// left side does not name (which would include a resource only the right side touches) and may not
/// read where the left side only writes or write where the left side only reads.
void checkEffects(const RuleSource &source, const SideReader &left, const SideReader &right) {
    std::map<std::string, uint8_t> leftEffects;
    std::map<std::string, uint8_t> rightEffects;
    const auto add = [](const SideReader &side, gc_node_ref_t node, auto &into) {
        for (const auto &[key, mode] : side.effectMap(node)) {
            auto found = into.find(key);
            into[key]  = found == into.end() ? mode : static_cast<uint8_t>(found->second | mode);
        }
    };
    add(left, left.valueNode(), leftEffects);
    for (gc_node_ref_t node : left.statementNodes()) {
        add(left, node, leftEffects);
    }
    add(right, right.valueNode(), rightEffects);
    for (gc_node_ref_t node : right.statementNodes()) {
        add(right, node, rightEffects);
    }
    for (const auto &[key, mode] : rightEffects) {
        const auto found = leftEffects.find(key);
        if (found == leftEffects.end() || (mode & ~found->second) != 0) {
            throw RuleCompileError(
                std::format(
                    "Rule '{}': the right side has an effect the left side does not cover ({}: "
                    "right mode {:d}, left {}), and a statement block's right side must stay "
                    "within its left side's resources and access modes.",
                    source.name,
                    key,
                    static_cast<int>(mode),
                    found == leftEffects.end() ? std::string("absent")
                                               : std::to_string(found->second)));
        }
    }
}

Rule compileDirection(
    camel::core::context::Context &context, const RuleSource &source, const GCGraph &pattern,
    const GCGraph &replacement, bool reversed) {
    SideReader left(context, source, pattern, false);
    SideReader right(context, source, replacement, true);
    Rule rule;
    rule.name  = reversed ? source.name + "_reversed" : source.name;
    rule.id    = source.id;
    rule.needs = source.needs;
    rule.lhs   = left.read();
    if (source.action && rule.lhs.kind == Pattern::Kind::Segment) {
        // A statement block pattern is read by the matcher as the statements before the value; an
        // action rule matches one operator applied to its operands (README 16.1: the left `let`
        // names the matched value, it is not a statement the match keeps). Refused rather than
        // matched half-way.
        throw RuleCompileError(
            std::format(
                "Rule '{}': an action rule matches one operator applied to its operands; a left "
                "side that writes statements before its value is not matched by one.",
                source.name));
    }
    // An action rule (graph-editing README 16): the right side is a block over the draft, not a
    // pattern the engine builds. Its graph is the block the engine runs, and the rule's right side
    // is left as the left side's own pattern -- nothing reads `rhs` for an action rule, and its
    // statements are the operations the block writes, not a writing the engine orders against the
    // pattern. The block's effects outside the draft were refused where the rule was written
    // (`EffectInRuleAction`), so the two sides' accesses are not compared.
    rule.rhs         = source.action ? rule.lhs : right.read();
    rule.when        = source.when;
    rule.action      = source.actionCallback;
    rule.twoWay = source.bidirectional;
    rule.generic     = source.generic;
    rule.constParams = source.constParams;
    rule.paramPorts  = source.paramPorts;
    if (const auto *functionType = pattern.funcType(); functionType != nullptr) {
        for (Type *type : functionType->normTypesSpan()) {
            rule.paramTypes.push_back(type);
        }
        if (functionType->hasArgNames() &&
            functionType->argNamesCount() ==
                functionType->withTypesCount() + functionType->normTypesCount()) {
            for (size_t i = 0; i < functionType->normTypesCount(); ++i) {
                rule.paramNames.emplace_back(
                    functionType->argNameAt(functionType->withTypesCount() + i));
            }
        }
    }
    if (!source.action && (left.isBlock() || right.isBlock())) {
        checkEffects(source, left, right);
    }
    if (rule.rhs.kind == Pattern::Kind::Segment) {
        // The statements both sides write, in the order the right side writes them: each right-side
        // statement that also appears on the left is an anchor if the left side still has that
        // statement in an order the right side keeps. A statement the right side repeats after all
        // its left-side occurrences are placed is new, not an anchor.
        const std::vector<Pattern> &leftStatements =
            rule.lhs.kind == Pattern::Kind::Segment ? rule.lhs.statements : rule.rhs.statements;
        std::vector<uint8_t> used(
            rule.lhs.kind == Pattern::Kind::Segment ? leftStatements.size() : 0,
            0);
        int32_t lastAnchor = -1;
        rule.rhs.anchorOf.assign(rule.rhs.statements.size(), -1);
        for (size_t i = 0; i < rule.rhs.statements.size(); ++i) {
            int32_t later   = -1;
            int32_t earlier = -1;
            if (rule.lhs.kind == Pattern::Kind::Segment) {
                for (size_t j = 0; j < leftStatements.size(); ++j) {
                    if (used[j] || !samePattern(rule.rhs.statements[i], leftStatements[j])) {
                        continue;
                    }
                    if (static_cast<int32_t>(j) > lastAnchor) {
                        later = static_cast<int32_t>(j);
                        break;
                    }
                    if (earlier < 0) {
                        earlier = static_cast<int32_t>(j);
                    }
                }
            }
            if (later >= 0) {
                rule.rhs.anchorOf[i] = later;
                used[later]          = 1;
                lastAnchor           = later;
            } else if (earlier >= 0) {
                throw RuleCompileError(
                    std::format(
                        "Rule '{}': its two sides keep the same statements, but the right side "
                        "writes them in a different order (left statement {}); anchors keep their "
                        "relative order, the statement timeline included (principle 11.2).",
                        source.name,
                        earlier));
            }
        }
    }
    for (uint32_t var : right.variables()) {
        if (!left.variables().contains(var)) {
            throw RuleCompileError(
                std::format(
                    "Rule '{}': the right side uses the parameter {}, which the left side does "
                    "not.",
                    source.name,
                    var));
        }
    }
    return rule;
}

} // namespace

std::vector<Rule> compileRule(camel::core::context::Context &context, const RuleSource &source) {
    const GCGraph *left = source.lhs;
    const auto *right   = source.rhs;
    if (left == nullptr || right == nullptr) {
        throw RuleCompileError(std::format("Rule '{}': its two sides are not in the program.", source.name));
    }
    // The engine's callers are rewrites: the rule's two sides are two writings of one value, so a
    // rule an engine runs must answer one result type. A rule set's sides answer a transform's
    // value and its derivative and are not run by these engines; handing one here is a mistake the
    // rule's name and both types say. An action rule's right side edits the draft instead of
    // answering a value, so it has no two results to compare.
    if (!source.action) {
        const auto *leftType  = left->funcType();
        const auto *rightType = right->funcType();
        if (leftType != nullptr && rightType != nullptr && leftType->hasExitType() &&
            rightType->hasExitType()) {
            auto *leftResult  = leftType->exitType();
            auto *rightResult = rightType->exitType();
            // A side that gives `never` hands on no value and meets the other side's result type:
            // a right side whose `static` step cannot be done is built as a fault (`fail`) of that
            // type, and the application is abandoned with its reason (reference graph 3.5).
            const bool noValue = leftResult->code() == camel::core::type::TypeCode::Never ||
                                 rightResult->code() == camel::core::type::TypeCode::Never;
            if (!noValue && !camel::core::type::containsTypeVar(leftResult) &&
                !camel::core::type::containsTypeVar(rightResult) &&
                !leftResult->equals(rightResult)) {
                throw RuleCompileError(
                    std::format(
                        "Rule '{}': its two sides give different result types ({} and {}).",
                        source.name,
                        leftResult->toString(),
                        rightResult->toString()));
            }
        }
    }
    // An action rule's block takes the rule's own parameters and, after them, the names the left
    // `let`s give the matched value (README 16.1): its ports are more than the left side's, and the
    // engine hands it those aliases from the match, not from the pattern's parameter list.
    if (!source.action && left->normPorts().size() != right->normPorts().size()) {
        throw RuleCompileError(
            std::format("Rule '{}': the two sides do not have the same parameters.", source.name));
    }
    if (source.action) {
        // An action rule's right side is a block the engine runs, not a pattern it builds: it
        // holds one way only, and the block it runs is what the source carries.
        if (source.bidirectional) {
            throw RuleCompileError(
                std::format(
                    "Rule '{}': an action rule cannot hold both ways (`<=>`).",
                    source.name));
        }
        if (!source.actionCallback) {
            throw RuleCompileError(
                std::format("Rule '{}': an action rule has no block to run.", source.name));
        }
    }
    if (source.when) {
        const size_t own = left->normPorts().size();
        size_t consts    = 0;
        for (size_t i = 0; i < own; ++i) {
            consts += source.constParams.size() > i && source.constParams[i] != 0 ? 1 : 0;
        }
        // The condition takes one parameter per rule parameter -- a pack parameter as the array of
        // the nodes its run matched, `Node[]` -- and then one hidden node parameter per `const`
        // parameter. The sides may take more ports than the rule has parameters, one per member of
        // a pack; `paramPorts` says how the ports group into the parameters.
        const size_t whenOwn = source.paramPorts.empty() ? own : source.paramPorts.size();
        if (source.whenNodesStart != whenOwn || source.whenArity != whenOwn + consts) {
            throw RuleCompileError(
                std::format(
                    "Rule '{}': its condition takes {} parameters, its sides {} ({} of them "
                    "`const`, which the condition reaches through `node_of`).",
                    source.name,
                    source.whenArity,
                    own,
                    consts));
        }
    }
    std::vector<Rule> rules;
    rules.push_back(compileDirection(context, source, *left, *right, false));
    if (source.bidirectional) {
        rules.push_back(compileDirection(context, source, *right, *left, true));
    }
    return rules;
}

} // namespace camel::runtime
