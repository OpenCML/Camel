// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "rule_expand.h"
#include "camel/runtime/branch_draft.h"
#include "camel/runtime/draft_types.h"
#include "jvp.h"

#include "camel/graph/graph_view.h"

#include "camel/runtime/node_operator_view.h"

#include "camel/core/derivative.h"
#include "camel/core/mm.h"
#include "camel/core/operator_table.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/base.h"
#include "camel/core/rtdata/equality.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/type/base.h"
#include "camel/core/type/composite/array.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/program.h"

#include <algorithm>
#include <cstring>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace camel::transforms {

using camel::runtime::gateWaitsOf;
using camel::runtime::valueBehindGates;

namespace rt = camel::runtime;
using camel::runtime::gc_node_ref_t;
using camel::runtime::GraphId;

std::vector<camel::core::type::Type *>
rulePortsOf(const camel::compile::gir::GenericRuleInstance &instance) {
    using camel::core::type::FunctionType;
    std::vector<camel::core::type::Type *> ports;
    const FunctionType *func = instance.lhs != nullptr ? instance.lhs->funcType() : nullptr;
    if (func == nullptr) {
        return ports;
    }
    ports.reserve(func->normTypesCount());
    for (size_t i = 0; i < func->normTypesCount(); ++i) {
        ports.push_back(func->normTypeAt(i));
    }
    return ports;
}

/// One `<>` value a law's own left side writes, with the type it was written at.
struct WrittenConstant {
    camel::core::type::Type *type = nullptr;
    slot_t value                  = 0;
};

/// The `<>` values a law's **own left side** writes: the `with` inputs of the operator node of
/// `instance.lhs`, each with the value that graph's static area holds for it.
///
/// `jvp_reshape`'s left side is `reshape<[2, 2]>(x)`, and the shape is written by the left side, so
/// it is no parameter of the rule -- it is one `<>` value, an `int[]` holding `2, 2`. Empty for a
/// law that names its configuration as a parameter instead (`(x, dims: int[])`), and for an
/// operator that takes none.
///
/// The left side's operator node is the first `Oper` node of the published left side.
std::vector<WrittenConstant>
leftSideConstantsOf(const camel::compile::gir::GenericRuleInstance &instance) {
    std::vector<WrittenConstant> written;
    if (instance.lhs == nullptr) {
        return written;
    }
    const std::span<const slot_t> slots = instance.lhs->staticSlots();
    for (camel::runtime::gc_node_ref_t ref = 1; ref <= instance.lhs->nodeCount(); ++ref) {
        const camel::runtime::GCNode *node = instance.lhs->node(ref);
        if (node == nullptr || node->kind != camel::runtime::GCNodeKind::Oper) {
            continue;
        }
        for (const gc_node_ref_t input : instance.lhs->withInputsOf(ref)) {
            const camel::runtime::GCNode *constant =
                input < instance.lhs->nodeCount() ? instance.lhs->node(input) : nullptr;
            // **Only a literal counts as a value the law wrote.** A `<>` slot of the left side is
            // one of two things, and the difference decides whether this function says anything at
            // all:
            //
            //   `reshape<[2, 2]>(x)`  -- a constant `Data` node in the left side's static area: the
            //                            law chose that configuration, so it answers only that one.
            //   `reshape<dims>(x)`    -- a `Port` node, i.e. the rule's own parameter: the law says
            //                            *nothing* about the configuration and takes the node's,
            //                            which the matcher already binds. Reading this as a written
            //                            value is the mistake this branch exists to not make: it
            //                            has no value to compare (`dataIndex` is not negative), and
            //                            comparing against the placeholder refused `jvp_reshape`
            //                            for every node in the tree (it refused with, verbatim
            //                            "writes 1 `<>` value(s) of its own ((int[])), and this
            //                            node's configuration is not that one ((float[...],
            //                            int[]))").
            if (constant == nullptr || constant->kind != camel::runtime::GCNodeKind::Data ||
                constant->dataIndex >= 0) {
                continue;
            }
            const auto index = static_cast<size_t>(-constant->dataIndex);
            if (index >= slots.size()) {
                continue;
            }
            WrittenConstant one;
            one.type  = constant->dataType();
            one.value = slots[index];
            written.push_back(one);
        }
        break;
    }
    return written;
}

/// Whether the `<>` values the law's own left side writes are the ones the node carries.
///
/// This is the half the fit was missing. A `<>` value is compared **by content** against the value
/// the node holds at that port -- `valuesEqualByContent`, the same relation `==` uses on the two
/// arrays -- because the type does not carry it: `reshape<[2, 2]>` and
/// `reshape<[2, 1, 2]>` are assignable to one another, so a type comparison lets the law through
/// and its right side then writes `[2, 2]` into the tangent of a rank-three reshape. A law written
/// for one configuration therefore answers only the node that carries that configuration, which is
/// the defect this closes: `reshape<[8, 2, 8]>` would match the law written for `[2, 2]` and the
/// run would die with `DimensionMismatch: [6] -> [2, 2]` (`probes/06_layout.cml`).
///
/// A law that writes **no** `<>` value is not asked about the node's configuration here: what such
/// a law says about it is nothing, and `namesTheNode` already settles how many ports it must name.
/// That leaves one hole open and it is written down rather than closed by guessing: `jvp_sum` names
/// one port and writes none, so it would fit the three ports of `sum<0, false>(xs)`. Today the
/// wider `jvp_sum_axis` wins on `fitting.size()` before the choice is made (`the `widest` step
/// below`); closing it here would mean comparing against a law that states nothing.
///
/// A caller that passes no `portValues` cannot answer the question, and a law that writes a `<>`
/// value is then **refused** rather than guessed: answering with the law's own constant is exactly
/// the wrong answer this function exists to stop.
bool lawConstantsFitNode(
    const camel::compile::gir::GenericRuleInstance &instance, size_t namedPorts,
    const std::vector<camel::core::type::Type *> &operandTypes,
    const std::vector<std::optional<slot_t>> *portValues) {
    const std::vector<WrittenConstant> written = leftSideConstantsOf(instance);
    if (written.empty()) {
        return true;
    }
    // The law's parameters are the node's first ports, so its own `<>` values are the ports after
    // them, in the order the left side wrote them.
    if (namedPorts + written.size() != operandTypes.size()) {
        return false;
    }
    if (portValues == nullptr || portValues->size() != operandTypes.size()) {
        return false;
    }
    for (size_t i = 0; i < written.size(); ++i) {
        const std::optional<slot_t> &nodePort = (*portValues)[namedPorts + i];
        if (!nodePort.has_value() || written[i].type == nullptr) {
            return false;
        }
        if (!camel::core::rtdata::valuesEqualByContent(
                written[i].value,
                *nodePort,
                written[i].type)) {
            return false;
        }
    }
    return true;
}

bool narrowerPortsThan(
    const std::vector<camel::core::type::Type *> &narrow,
    const std::vector<camel::core::type::Type *> &wide) {
    if (narrow.size() != wide.size() || narrow.empty()) {
        return false;
    }
    bool strict = false;
    for (size_t i = 0; i < narrow.size(); ++i) {
        if (narrow[i] == nullptr || wide[i] == nullptr) {
            return false;
        }
        if (!wide[i]->assignableFrom(narrow[i])) {
            return false;
        }
        if (!narrow[i]->assignableFrom(wide[i])) {
            strict = true;
        }
    }
    return strict;
}

std::optional<std::vector<int64_t>> statedShapeOf(const camel::core::type::Type *type) {
    if (type == nullptr || type->code() != camel::core::type::TypeCode::Array) {
        return std::nullopt;
    }
    const auto *array = static_cast<const camel::core::type::ArrayType *>(type);
    if (array == nullptr || array->elemType() == nullptr ||
        !camel::core::type::isFloatingScalar(array->elemType()->code())) {
        return std::nullopt;
    }
    const std::span<const camel::core::type::ExtentForm> stated = array->extents();
    if (stated.empty()) {
        // `T[..]`: the rank is the value's, so the type states no shape at all.
        return std::nullopt;
    }
    std::vector<int64_t> extents;
    extents.reserve(stated.size());
    for (const camel::core::type::ExtentForm &extent : stated) {
        const std::optional<int64_t> size = extent.evaluate({});
        if (!size.has_value() || *size < 0) {
            return std::nullopt;
        }
        extents.push_back(*size);
    }
    return extents;
}

namespace {

/// A type list as the reports write it: `(float[..], float)`, `()` when empty.
std::string typeTextOf(const std::vector<camel::core::type::Type *> &types) {
    std::string text;
    for (const camel::core::type::Type *type : types) {
        text += (text.empty() ? "(" : ", ");
        text += type != nullptr ? camel::core::type::typeToString(type) : std::string("?");
    }
    return text.empty() ? std::string("()") : text + ")";
}

} // namespace

RuleChoice chooseRuleAmong(
    camel::core::context::Context &context, const camel::runtime::Program *program,
    const std::vector<camel::core::RuleMatch> &candidates,
    const std::vector<camel::core::type::Type *> &instanceTypes,
    const std::vector<camel::core::type::Type *> &operandTypes, size_t dataOperandCount,
    const RuleChoiceWords &words, const std::vector<bool> *answered,
    const std::vector<std::optional<slot_t>> *portValues) {
    using camel::core::type::Type;
    RuleChoice choice;
    const auto &table = camel::compile::gir::genericRuleTable(context);
    // The most specific refusal wins: a candidate that fits the type but not the shape says more
    // than a later candidate whose condition simply does not hold here.
    std::string shapeWhy;
    // The same candidate's two type lists, kept beside the sentence so a family that writes its own
    // wording for a shape refusal (`transpose`'s `rule-shape`) does not have to re-instantiate the
    // law to read them again.
    std::vector<Type *> shapePorts;
    std::string lastWhy;
    // The most specific refusal there is: a candidate whose own left side writes a `<>` value. It
    // is more specific than a shape mismatch, because the law's types may well fit -- what it
    // cannot do is describe the node's configuration (see the check in the loop).
    std::string constantWhy;
    // Every candidate that instantiates and whose ports take the operands. A key can hold more than
    // one such law (`T[..]` and `T[]` both take a rank-one array), so the fit is collected first
    // and the choice made after it.
    struct Fit {
        const camel::compile::gir::GenericRuleInstance *instance = nullptr;
        camel::core::RuleObject rule;
        std::vector<Type *> ports;
    };
    std::vector<Fit> fitting;
    for (const camel::core::RuleMatch &candidate : candidates) {
        if (candidate.status != camel::core::RuleLookup::Found) {
            continue;
        }
        uint64_t ruleId = 0;
        for (size_t i = 0; i < table.size(); ++i) {
            if (table[i] != nullptr && table[i]->name == candidate.rule.name) {
                ruleId = static_cast<uint64_t>(i) + 1;
                break;
            }
        }
        if (ruleId == 0) {
            lastWhy = "the rule is named in the index but its templates are not registered";
            continue;
        }
        const size_t at =
            camel::compile::gir::genericRuleInstance(context, program, ruleId, instanceTypes, {});
        const auto *found =
            camel::compile::gir::genericRuleInstanceAt(context, program, ruleId, at);
        if (found == nullptr) {
            lastWhy = "no instance of the rule at " + typeTextOf(instanceTypes);
            continue;
        }
        const auto &instance = *found;
        if (!instance.made || instance.program == nullptr || instance.rhs == nullptr) {
            lastWhy = instance.why.empty()
                          ? "no instance of the rule at " + typeTextOf(instanceTypes)
                          : instance.why;
            continue;
        }
        // A law that writes a `<>` value of its own must find the node's configuration to be that
        // value. The fit below compares **types and counts**, and `namesTheNode` lets a law name
        // only some of the node's ports, so a law whose left side writes a constant would fit every
        // node of that operator however the node spelled its configuration -- and its right side
        // would then write the law's constant into the answer. For example `jvp_reshape`'s left
        // side is `reshape<[2, 2]>(x)`, a `reshape<[8, 2, 8]>` node matched it, and the tangent
        // came out as `[2, 2]` -- `DimensionMismatch: [6] -> [2, 2]`. Design principles 12.1:
        // the right derivative, or a refusal at compile time that names the operator; running and
        // answering a wrong value is not allowed.
        //
        // A law that names its configuration as a parameter (`(x: T[...], dims: int[])` reading
        // `reshape<dims>`) writes no `<>` value of its own and is not asked this question: what it
        // says about the configuration is nothing.
        // The shape first: a candidate whose ports are not the operands' own types cannot be built,
        // however well its condition holds at the element. Refusing here is what keeps a `float[]`
        // out of a `float` port -- the run that did it was killed by a signal, and a named refusal
        // is worth more than a silent death.
        //
        // A rule's parameters are the operator's **ports, in port order** -- the normal ones, then
        // the `<>` ones (`stdlib/rulesets/jvp.cml`, the paragraph above `jvp_sum`;
        // `stdlib/rulesets/vmap.cml` states the same protocol where it builds a call). So the
        // rule's `count` parameters line up with the node's first `count` ports, and a *rule* that
        // names fewer of them than the node has ports is not refusing anything: `jvp_reshape` is
        // `rule jvp_reshape::<T>(x: T[..])` over the node `reshape<[2, 2]>(x)`, whose second port
        // is the shape its own left side writes as a constant. That port is a static slot of the
        // operator, not a value the node passes as data -- `normInputsOf` does not answer it,
        // `withInputsOf` does -- and it is not a parameter of the rule, so counting it refused a
        // law for the shape of its own left side. What the count still has to say is that no *data*
        // input is left without a parameter to bind it: a rule that names fewer parameters than the
        // node has data inputs cannot describe the node, and one that names more parameters than
        // the node has ports cannot be filled.
        //
        // "Takes" is the relation a call site uses, not equality: an instance's ports are written
        // in the spelling the rule's left side uses, and that spelling does not shrink to the shape
        // of the operand it meets. `jvp_mul_tensor` is `mul_tensor(x: T[..], w: T[..])`, and a
        // `float[2, 2]` operand is a value that port takes -- an open rank is every rank, and the
        // operator walks whatever rank it is given (`stdlib/rulesets/vmap.cml` says the same about
        // the batch it hands a rule). Asking for equality refused it: `float[..]` and `float[2, 2]`
        // are not the same type, and the law was refused for the shape of the value it was written
        // for. The direction is the one a call checks -- the port takes the operand -- and it is
        // the direction that keeps the case this exists for refused: a `float` port still takes no
        // `float[]`, because a primitive takes its own type and nothing else
        // (`Type::assignableFrom`), so `:op/at od` is still stopped before a `float[]` reaches the
        // scalar law's port.
        std::vector<Type *> ports = rulePortsOf(instance);
        const bool namesTheNode =
            ports.size() <= operandTypes.size() && ports.size() >= dataOperandCount;
        bool takes = namesTheNode;
        for (size_t i = 0; takes && i < ports.size(); ++i) {
            // A port the walk answers no cotangent for is not a port the law is asked about, so its
            // shape cannot make the law wrong (`RuleChoice::answered`, and the doc in the header).
            // A family that passes no list asks about every port.
            if (answered != nullptr && i < answered->size() && !(*answered)[i]) {
                continue;
            }
            takes = ports[i] != nullptr && operandTypes[i] != nullptr &&
                    (ports[i]->assignableFrom(operandTypes[i]) ||
                     camel::core::type::entersImplicitly(ports[i], operandTypes[i]));
        }
        if (!takes) {
            shapeWhy = std::string("the ") + words.subject + " takes " + typeTextOf(ports) +
                       ", and the operator has " + typeTextOf(operandTypes);
            if (dataOperandCount > 0) {
                shapeWhy +=
                    " (of which " + std::to_string(dataOperandCount) + " is a data operand)";
            }
            shapePorts = ports;
            continue;
        }
        // The `<>` values the law wrote, against the configuration the node carries. This is a
        // refusal of its own kind: the law's types fit, and it is the value the left side spelled
        // that the node does not have. It is recorded separately so it can outrank a shape refusal
        // in the report -- it says more, because a law that nearly fitted on types is exactly the
        // case a reader needs named.
        if (!lawConstantsFitNode(instance, ports.size(), operandTypes, portValues)) {
            const std::vector<WrittenConstant> written = leftSideConstantsOf(instance);
            std::vector<camel::core::type::Type *> writtenTypes;
            writtenTypes.reserve(written.size());
            for (const WrittenConstant &one : written) {
                writtenTypes.push_back(one.type);
            }
            constantWhy = std::string("the ") + words.subject + " '" + candidate.rule.name +
                          "' writes " + std::to_string(written.size()) +
                          " `<>` value(s) of its own (" + typeTextOf(writtenTypes) +
                          "), and this node's configuration is not that one (" +
                          typeTextOf(operandTypes) + ")";
            continue;
        }
        fitting.push_back(Fit{&instance, candidate.rule, std::move(ports)});
    }
    if (fitting.empty()) {
        // Every candidate refused. The one that wrote its own configuration says the most, because
        // the law's types fit and only its hard-coded `<>` value is what stops it; then the shape
        // that nearly fitted.
        if (!constantWhy.empty()) {
            choice.why = constantWhy;
            return choice;
        }
        choice.why = !shapeWhy.empty() ? shapeWhy : lastWhy;
        if (!shapeWhy.empty()) {
            // A law was found and instantiated and its shape refused: that is `Shape`, not `NoLaw`,
            // and the two type lists travel with it.
            choice.refusal      = RuleRefusal::Shape;
            choice.lawPorts     = std::move(shapePorts);
            choice.operandTypes = operandTypes;
        }
        return choice;
    }
    // The narrowest fit, and only when it is one law. Two laws neither of which is narrower than
    // the other are two laws the declaration does not choose between -- the `two laws both
    // accept these arguments` case -- and it is reported rather than answered by filing order.
    //
    // A law that names more of the operator's ports is the narrower one, and that is settled before
    // the port types are compared: the axis reduction's law names the axis and the flag beside the
    // operand (`jvp_sum_axis::<T>(xs, axis, keepdims)`, for `sum<axis, keepdims>(xs)`), while the
    // whole reduction's law names the operand alone (`jvp_sum::<T>(xs)`, for `sum(xs)`) and does
    // not refuse the axis node's two extra ports, because `namesTheNode` takes a law that names
    // fewer ports than the node has -- the rest may be written as constants in the law's own left
    // side
    // (`reshape`'s shape). Both laws are filed under `sum` at the one operand the parentheses
    // carry, (a reduction over an axis has one name, the whole reduction's), so they are told apart
    // here: the law that names every port is the node's.
    size_t widest = 0;
    for (const Fit &fit : fitting) {
        widest = std::max(widest, fit.ports.size());
    }
    fitting.erase(
        std::remove_if(
            fitting.begin(),
            fitting.end(),
            [widest](const Fit &fit) { return fit.ports.size() != widest; }),
        fitting.end());
    std::vector<const Fit *> kept;
    for (const Fit &candidate : fitting) {
        bool outranked = false;
        for (const Fit &other : fitting) {
            if (&other == &candidate) {
                continue;
            }
            if (narrowerPortsThan(other.ports, candidate.ports)) {
                outranked = true;
                break;
            }
        }
        if (!outranked) {
            kept.push_back(&candidate);
        }
    }
    if (kept.size() > 1) {
        std::string names;
        for (size_t i = 0; i < kept.size(); ++i) {
            names += (i == 0 ? "'" : " and '");
            names += kept[i]->rule.name;
            names += "'";
        }
        choice.why = std::string("two laws both accept these ") + words.operands + ": " + names +
                     " (the operator has " + typeTextOf(operandTypes) + ")";
        return choice;
    }
    choice.instance = kept.front()->instance;
    choice.rule     = kept.front()->rule;
    choice.refusal  = RuleRefusal::None;
    return choice;
}

namespace {

/// The graph a rule's right side answers with, read from the right side itself.
///
/// The right side of `x * w => (dx, dw) => mul_tangent(x, w, dx, dw)` is a graph that builds the
/// closure `(dx, dw) => mul_tangent(x, w, dx, dw)` over the values the left side bound: its exit is
/// a BIND, which names the graph the closure runs, and whose inputs are the captured values, in
/// slot order. That inner graph is the body a call
/// of the closure would run, and its two port lists say what the call would pass:
///
///   `normPorts`    the parameters -- the tangents, `dx, dw`;
///   `closureNodes` the captures -- the values the left side bound, `x, w`.
///
/// Reading the body from here is what keeps the argument order out of C++: `mul_tangent(x, w, dx,
/// dw)` is the order the body's own call node already has, not a rule about how a right side is
/// written.
struct RuleRightSide {
    /// The body, a graph of the instance's own program.
    const camel::runtime::GCGraph *body = nullptr;
    /// The values the closure captures, as nodes of the right side's graph, in slot order.
    std::vector<gc_node_ref_t> captures;
};

/// Fills `found` from the instance's right side, or says in `why` what about it is not a function
/// of the tangents.
bool findRuleRightSide(
    const camel::compile::gir::GenericRuleInstance &instance, RuleRightSide &found,
    std::string &why) {
    const auto *rhs = instance.rhs;
    // The exit node is the graph's value-producing node; a gate may stand in front of it when the
    // value is carried out of a block.
    // The walk is camel::runtime::valueBehindGates (camel/runtime/graph.h): a gate's first input
    // is the value it carries, then its first context input, then nothing.
    const gc_node_ref_t exitRef = valueBehindGates(*rhs, rhs->exitNodeRef());
    const rt::GCNode *exit      = exitRef == rt::kInvalidNodeRef ? nullptr : rhs->node(exitRef);
    if (exit == nullptr) {
        why = "the rule's right side has no value to answer with";
        return false;
    }
    // A right side answers a *function of the tangents*, and there are two shapes of that answer.
    // One captures the operands: a BIND, which names the graph the closure runs and whose inputs
    // are the captured values. One captures nothing --
    // a rule whose answer is a function of the tangent alone -- and then there is nothing to carry
    // with the value, so the builder hands over the function value itself (`builder_calls.cpp`:
    // "if (hasClosure)"), a Data node over a static function slot. Same graph, no wrapper.
    gc_node_ref_t functionNode = rt::kInvalidNodeRef;
    if (const auto bound = bindOf(*rhs, exitRef)) {
        found.body = instance.program->graph(bound->target);
        if (found.body == nullptr) {
            why = "the rule's right side names no graph for the function it answers with";
            return false;
        }
        found.captures = bound->captures;
        return true;
    } else if (exit->kind == rt::GCNodeKind::Data && exit->dataIndex < 0) {
        functionNode = exitRef;
    } else {
        why = std::string("the rule's right side ends in a node of kind ") +
              std::to_string(static_cast<int>(exit->kind)) + ", not a function of the tangents";
        return false;
    }
    // The graph the answer runs is the static function value the Data node holds.
    const std::span<const slot_t> slots = rhs->staticSlots();
    const size_t at =
        static_cast<size_t>(-static_cast<std::ptrdiff_t>(rhs->node(functionNode)->dataIndex));
    if (at < slots.size()) {
        const auto *function = camel::core::rtdata::fromSlot<const ::Function *>(slots[at]);
        if (function != nullptr) {
            found.body = instance.program->graph(
                function->graph() != nullptr ? function->graph()->id()
                                             : camel::runtime::kInvalidGraphId);
            if (found.body != nullptr) {
                return true;
            }
        }
    }
    why = "the rule's right side names no graph for the function it answers with";
    return false;
}

/// Which of the body's ports some node of the body reads. A port nothing reads is a value the
/// expansion must not ask for: the right side names it nowhere, and a caller that has no value for
/// it is a caller the expansion can still serve.
///
/// `jvp` never needed this (it always has the operands' values); `transpose` does. The two operands
/// of `x * c` are not both available where a loop body's own state stands in one of them, while the
/// answer that position needs reads only the other -- the constant -- and the rule says so by
/// naming only that one.
std::vector<bool>
portsReadByBody(const camel::graph::GraphView &body, const std::vector<bool> &keep) {
    // The nodes of the view, in number order: a place that is not a node is skipped, exactly as the
    // walk skipped it. A joined PICK is not a node of the view either; what the stored join holds
    // is one ordinary input, the PICK node it joins (`builder_control.cpp#linkNodes`), and this map
    // is read only at a **port** (where a capture is bound, and where the copy enters a port), so
    // leaving the join out marks no port read that the stored graph marked read.
    std::vector<bool> read(body.nodeSlotCount(), false);
    for (const camel::graph::NodeRef ref : body.nodes()) {
        if (!keep.empty() && !keep[ref]) {
            continue;
        }
        for (const camel::graph::NodeRef input :
             body.inputs(ref, camel::graph::PortGroup::Normal)) {
            if (input < read.size()) {
                read[input] = true;
            }
        }
    }
    return read;
}

/// The operator a law names when it wants an operand's **shape** and not its value.
///
/// `tensor:shape` is the library's own name for the extents of an array
/// (`src/stdlib/tensor.cml#shape`), and it is the name a law has always had for this: `jvp_sum`
/// states a sum's extents by writing `sum_stated(dxs, shape(xs))`. What changes here is where the
/// numbers come from when the caller carries no value for `xs` -- a transposition has none for the
/// operand it differentiates -- so the rule layer answers the call from the type instead
/// (`expandRuleRightSide`).
constexpr std::string_view kShapeUri = "tensor:shape";

/// The extents as the value a law reads them as: a rank-one array of the numbers, of the type the
/// law's own `tensor:shape` node answers with (`int[]`).
///
/// This is the whole of the pathway: a shape
/// arrives at a law as a **known operand** -- a constant of the graph, built where the graph is
/// built -- instead of being read off the value of an operand the caller does not have. It is not a
/// zero standing in for a value (`transpose/walk.cpp#shapeCarrierOf` was one, and a law that
/// multiplied by it answered zeros); it is the extents themselves, and the only thing that reads
/// them is the shape (5.4: a shape is a fact about a type, and this is that fact written down).
gc_node_ref_t statedExtentsValue(
    camel::runtime::GraphDraft &draft, camel::core::type::Type *extentsType,
    const std::vector<int64_t> &extents) {
    if (extentsType == nullptr || extentsType->code() != camel::core::type::TypeCode::Array) {
        return rt::kInvalidNodeRef;
    }
    auto *arrayType      = static_cast<camel::core::type::ArrayType *>(extentsType);
    const int64_t length = static_cast<int64_t>(extents.size());
    ::Array *value       = ::Array::create(
        camel::core::mm::autoSpace(),
        arrayType,
        std::span<const int64_t>(&length, 1),
        /*zeroInit=*/true);
    if (value == nullptr) {
        return rt::kInvalidNodeRef;
    }
    // The storage follows the element type (`type::arrayStorageFor`): an `int[]` holds one
    // `int64_t` per element, and a shape that did not fit the array it was written into would be a
    // shape the graph reads half of. Refused rather than written short.
    if (value->byteSize() != static_cast<size_t>(length) * sizeof(int64_t)) {
        return rt::kInvalidNodeRef;
    }
    std::memcpy(value->rawData(), extents.data(), static_cast<size_t>(length) * sizeof(int64_t));
    return draft.materializeStaticValue(
        camel::core::rtdata::toSlot<::Array *>(value),
        extentsType,
        0);
}

} // namespace

namespace {

/// Whether the operator a body node names is a **product**: the entry the operator table holds for
/// it states that it distributes over a sum (`sem::BinaryLaw::distributesOver`,
/// `camel/core/operator_semantics.h`), which is what a multiplication is. A right side multiplies a
/// tangent by a coefficient with one of these, and a product is the only shape whose value is
/// decided by an input being zero: `where(x, dx, 0)` is not a product and its answer still depends
/// on `x`.
///
/// The answer is the operator's own declaration, not a list here and not the letters of its name:
/// the scalar `*` declares `distributesOver` for every width it has (so a width the language adds
/// is a product without a list here changing), the elementwise `tensor:multiply` declares it over
/// `tensor:add`, and a store (`:op/assn_*`, not a term) declares no binary law at
/// all. A product the table does not state is simply not collapsed -- no rule is made wrong by
/// being absent here, the term is just computed the way it was before.
bool isProduct(camel::core::OperId oper) {
    const camel::core::sem::OperatorSemantics *facts =
        camel::core::OperatorTable::instance().semantics(oper);
    if (facts == nullptr || !facts->binary.has_value()) {
        return false;
    }
    for (const camel::core::sem::BinaryLaw &law : facts->binary->laws) {
        if (!law.distributesOver.empty()) {
            return true;
        }
    }
    return false;
}

/// Whether a body node is a product this expansion can write as a zero instead of computing.
///
/// The type has to be one whose tangent space states its zero as a **constant**: such a zero is
/// one value this graph can write down while it is built, and which types those are is the
/// registry's answer (`zeroTangentConstantOf`, `camel/core/derivative.h` -- every float width it
/// knows), not a list of widths here. A type whose zero is an operator -- an array's
/// `:tangent/zeros_arr`, which needs the value whose shape it reads -- is left alone: the product
/// is computed and multiplied by a structural zero, the old behaviour, which is wrong only where
/// the coefficient has no real value at all (the scalar `log(x)` at a negative `x`, and its
/// elementwise form on an array, which this expansion cannot collapse for the same reason: the
/// zero it would have to write is the shape of a value).
bool isCollapsibleProduct(const camel::graph::GraphView &body, gc_node_ref_t ref) {
    // The kind and the type are the view's answers. `NodeKind::Oper` is also what it says for the
    // four kinds a conversion, a copy, a construction and a member read are built as -- and
    // `operatorOf` answers `kNoOper` for exactly those four (they carry no operator record), whose
    // entry declares no semantics. A node with no declaration is not a product, so the answer there
    // is the same `false` the stored-kind test gave.
    if (body.kindOf(ref) != camel::graph::NodeKind::Oper) {
        return false;
    }
    const camel::core::type::Type *type = body.typeOf(ref);
    if (type == nullptr) {
        return false;
    }
    if (!camel::core::zeroTangentConstantOf(const_cast<camel::core::type::Type *>(type))
             .has_value()) {
        return false;
    }
    return isProduct(body.operatorOf(ref));
}

/// The zero of a type, written into this graph: what a collapsed product answers with. The value
/// and the width are the tangent space's (`zeroTangentConstantOf`); a type it holds no constant
/// for is not a type `isCollapsibleProduct` accepts.
gc_node_ref_t staticZeroOf(camel::runtime::GraphDraft &draft, camel::core::type::Type *type) {
    const std::optional<slot_t> zero = camel::core::zeroTangentConstantOf(type);
    if (!zero.has_value()) {
        return rt::kInvalidNodeRef;
    }
    return draft.materializeStaticValue(*zero, type, 0);
}

/// Writes nodes into `region` while it is alive. A copy that walks a branch's arm writes that arm's
/// nodes into the region the branch made for it, and a copy that refuses does so from inside a
/// case; putting the draft's own insert region back on every way out keeps a refusal from leaving
/// the next node of some other copy in an arm it has nothing to do with.
class InsertRegionRestore {
  public:
    InsertRegionRestore(camel::runtime::GraphDraft &draft, uint32_t region)
        : draft_(draft), region_(region) {
        if (region_ != 0) {
            draft_.setInsertRegion(region_);
        }
    }
    InsertRegionRestore(const InsertRegionRestore &)            = delete;
    InsertRegionRestore &operator=(const InsertRegionRestore &) = delete;
    ~InsertRegionRestore() {
        if (region_ != 0) {
            draft_.setInsertRegion(0);
        }
    }

  private:
    camel::runtime::GraphDraft &draft_;
    uint32_t region_;
};

} // namespace

std::vector<camel::core::type::Type *>
ruleCotangentPortsOf(const camel::compile::gir::GenericRuleInstance &instance) {
    std::vector<camel::core::type::Type *> ports;
    RuleRightSide side;
    std::string why;
    if (!findRuleRightSide(instance, side, why) || side.body == nullptr) {
        return ports;
    }
    // The body's ordinary ports and each port's type: two answers of the view, so the reading
    // names no representation (`ports(Normal)` is the graph's `normPorts`, in the same order).
    for (const camel::graph::NodeRef port :
         side.body->view().ports(camel::graph::PortGroup::Normal)) {
        ports.push_back(
            const_cast<camel::core::type::Type *>(side.body->view().typeOf(port)));
    }
    return ports;
}

/// The helper variant of a call the rule's right side writes with at least one tangent argument:
/// the helper's value-only projection `F` (its ordinary parameters without the tangents), the tuple
/// `T` of the tangent types, and the graph that reads `F`'s values first and `T`'s members after
/// them from flat ports and calls the helper. The type is `JvpTangent<F, T>`; a second call with
/// the same helper, projection and tangent tuple reuses the one graph.
std::optional<std::pair<GraphId, camel::core::type::FunctionType *>> helperVariantOf(
    camel::runtime::GraphDraftGroup &group, HelperVariantCache &cache, GraphId helperId,
    const std::vector<gc_node_ref_t> &inputs, const std::vector<gc_node_ref_t> &tangents,
    std::string &why) {
    using camel::core::type::FunctionType;
    using camel::core::type::param_vec_t;
    using camel::core::type::TupleType;
    using camel::core::type::Type;
    const camel::runtime::Program *program = group.program();
    const camel::runtime::GCGraph *helper = program != nullptr ? program->graph(helperId) : nullptr;
    FunctionType *helperType              = helper != nullptr ? helper->funcType() : nullptr;
    if (helperType == nullptr) {
        why = "the helper variant's callee has no function type";
        return std::nullopt;
    }
    if (helperType->normTypesCount() != inputs.size()) {
        why = "the helper variant's call does not fill the helper's ordinary parameters";
        return std::nullopt;
    }
    std::vector<bool> linear(inputs.size(), false);
    for (size_t i = 0; i < inputs.size(); ++i) {
        linear[i] = std::find(tangents.begin(), tangents.end(), inputs[i]) != tangents.end();
    }
    param_vec_t valueParams;
    std::vector<Type *> tangentTypes;
    for (size_t i = 0; i < inputs.size(); ++i) {
        if (linear[i]) {
            Type *const tangent = camel::core::gradientTypeOf(helperType->normTypeAt(i));
            tangentTypes.push_back(tangent != nullptr ? tangent : TupleType::create());
        } else {
            valueParams.emplace_back(helperType->normTypeAt(i), false);
        }
    }
    if (tangentTypes.empty()) {
        why = "a helper variant was asked for a call with no linear argument";
        return std::nullopt;
    }
    param_vec_t withs;
    for (size_t i = 0; i < helperType->withTypesCount(); ++i) {
        withs.emplace_back(helperType->withTypeAt(i), false);
    }
    FunctionType *const projection =
        FunctionType::create(withs, valueParams, helperType->exitType())
            ->withResources(helperType->resources());
    Type *const tangentArgs         = TupleType::create(tangentTypes);
    FunctionType *const variantType = jvpTangentSignature(projection, tangentArgs);
    if (variantType == nullptr) {
        why = "the helper variant has no lifted signature";
        return std::nullopt;
    }
    // The variant's ports are the helper's inputs in their original order, split into values and
    // tangents by these positions. Two calls can give the same projection and the same tangent
    // tuple types while giving their tangents at different positions (two arguments of one type,
    // each linear at a different call); they need two variants, not one graph read two ways.
    std::string places;
    places.reserve(inputs.size());
    for (gc_node_ref_t input : inputs) {
        places.push_back(
            std::find(tangents.begin(), tangents.end(), input) != tangents.end() ? '1' : '0');
    }
    const std::string key = std::to_string(camel::runtime::toValue(helperId)) + ":" + places + ":" +
                            projection->toString() + ":" + tangentArgs->toString();
    if (const auto known = cache.find(key); known != cache.end()) {
        return known->second;
    }
    const std::string variantName =
        "jvp_tangent_of_" + std::string(helper->name()) + "_" + std::to_string(cache.size());
    const GraphId variantId = group.reserve(variantName, variantName, false);
    auto &draft             = group.transaction(variantId).edit();
    draft.setFuncType(variantType);
    std::vector<gc_node_ref_t> ports;
    for (size_t i = 0; i < variantType->normTypesCount(); ++i) {
        Type *const type = variantType->normTypeAt(i);
        ports.push_back(draft.addPortNode(type, draft.allocateRuntimeSlot(type)));
        draft.appendNormPort(ports.back());
    }
    std::vector<gc_node_ref_t> withPorts;
    for (size_t i = 0; i < variantType->withTypesCount(); ++i) {
        Type *const type = variantType->withTypeAt(i);
        withPorts.push_back(draft.addPortNode(type, draft.allocateRuntimeSlot(type)));
        draft.appendWithPort(withPorts.back());
    }
    std::vector<gc_node_ref_t> arguments;
    size_t valueIndex   = 0;
    size_t tangentIndex = 0;
    for (size_t i = 0; i < inputs.size(); ++i) {
        // The variant's ports are flat: a value parameter's port is the value itself and a linear
        // one's is the tangent itself, so the call reads the port, not a member of a tuple. (The
        // two-tuple adapter read its arguments out of two tuple ports; there is no tuple here.)
        const bool isLinear = linear[i];
        const size_t place  = isLinear ? valueParams.size() + tangentIndex++ : valueIndex++;
        arguments.push_back(ports[place]);
    }
    Type *const exitType = helperType->exitType();
    const gc_node_ref_t call =
        draft.addFuncNode(helperId, exitType, 0, draft.allocateRuntimeSlot(exitType));
    draft.setNormInputs(call, arguments);
    if (!withPorts.empty()) {
        draft.setWithInputs(call, withPorts);
    }
    draft.addDependency(helperId);
    draft.setExitNode(call);
    draft.setOutputNode(call);
    draft.setReturnNode(call, rt::GCReturnKind::Self);
    cache.emplace(key, std::pair<GraphId, FunctionType *>{variantId, variantType});
    return std::pair<GraphId, FunctionType *>{variantId, variantType};
}

/// The rule's right side expanded at the match site: the body of the closure it answers with is
/// copied into this graph, its captures bound to the operands and its parameters to the tangents,
/// and the copy's exit is the operator's derivative.
///
/// This is one lambda layer, not a general inliner. A body that is more than a straight line of
/// computations -- a region, an indirect call, a function value -- is refused by name, the way a
/// primitive with no rule is: the transform has no reading for it, and a copy that guessed would
/// compute something else.
gc_node_ref_t expandRuleRightSide(
    camel::runtime::GraphDraftGroup &group, camel::runtime::GraphTransaction &transaction,
    const camel::compile::gir::GenericRuleInstance &instance,
    const std::function<gc_node_ref_t(size_t)> &valueOf, const std::vector<gc_node_ref_t> &tangents,
    std::string &why, size_t position, const std::unordered_set<gc_node_ref_t> *structurallyZero,
    std::vector<std::string> *omitted, size_t *unboundOperand, HelperVariantCache *variants) {
    RuleRightSide right;
    if (!findRuleRightSide(instance, right, why)) {
        return rt::kInvalidNodeRef;
    }
    // The body's calls name graphs of the instance's own program, and a FUNC node reaches its
    // callee through this program's table: the graphs the rule was instantiated into belong to the
    // program this lift builds on, the way a callee the lifted function calls does.
    group.adopt(*instance.program);
    const auto *body = right.body;
    // Which node of the body is *this* answer. A rule's left side names N values, and its right
    // side answers N cotangents: a tuple, in the order the left side writes them. Position `i` is
    // that tuple's i-th component, and only the nodes that component needs are copied -- so a
    // position never asks for a value its own answer does not read (a loop body's own state, for
    // one, which has no forward value at all). A right side that answers one value answers position
    // 0 only.
    std::vector<bool> keep;
    gc_node_ref_t answerRef = body->exitNodeRef();
    if (position != kWholeAnswer) {
        answerRef              = valueBehindGates(*body, answerRef);
        const rt::GCNode *exit = answerRef == rt::kInvalidNodeRef ? nullptr : body->node(answerRef);
        if (exit == nullptr) {
            why = "the rule's right side has no value to answer with";
            return rt::kInvalidNodeRef;
        }
        if (nodeOperatorOf(*body, answerRef) == NodeOperator::Fill) {
            const auto fillBody = fillPayloadOf(*body, answerRef);
            if (fillBody && fillBody->fillKind == rt::GCFillKind::Tuple) {
                const std::vector<gc_node_ref_t> &components = fillBody->values;
                if (position >= components.size()) {
                    why = "the rule's right side answers " + std::to_string(components.size()) +
                          " name(s), and the position asked for is " + std::to_string(position);
                    return rt::kInvalidNodeRef;
                }
                answerRef = components[position];
            } else if (position != 0) {
                why = "the rule's right side answers one name, and the position asked for is " +
                      std::to_string(position);
                return rt::kInvalidNodeRef;
            }
        } else if (position != 0) {
            why = "the rule's right side answers one name, and the position asked for is " +
                  std::to_string(position);
            return rt::kInvalidNodeRef;
        }
        keep.assign(body->nodeCount(), false);
        std::vector<gc_node_ref_t> work{answerRef};
        while (!work.empty()) {
            const gc_node_ref_t ref = work.back();
            work.pop_back();
            if (ref >= keep.size() || keep[ref]) {
                continue;
            }
            keep[ref] = true;
            for (gc_node_ref_t input : body->normInputsOf(ref)) {
                work.push_back(input);
            }
            // An angle argument the answer names is part of what the answer is made of: it is
            // copied with the nodes that read it, not left behind for the copy to trip over.
            for (gc_node_ref_t input : body->withInputsOf(ref)) {
                work.push_back(input);
            }
        }
    }
    const auto capturePorts   = body->closureNodes();
    const auto parameterPorts = body->normPorts();
    if (capturePorts.size() != right.captures.size() || parameterPorts.size() != tangents.size()) {
        why = "the rule's right side does not take the values and tangents the rule binds";
        return rt::kInvalidNodeRef;
    }
    // ---- the term a structurally-zero tangent multiplies ----
    //
    // A right side hands the tangent of each operand to a product with the law's own coefficient,
    // and when the caller's tangent is **structurally** zero -- the zero a lift wrote for a value
    // that cannot move, or a constant zero a law's own body wrote -- that product is nothing. It is
    // nothing *before* the coefficient is evaluated, which is the whole point: `x^w * log(x) * dw`
    // with a structural zero `dw` is arithmetically zero only when `log(x)` has a value, and at
    // `x < 0` it is `NaN * 0` = `NaN`, so an ordinary `(-3.0) ^ 2.0` would answer `NaN` for a term
    // that is nothing. So the product is written as the zero of its own type and the nodes nothing
    // else reads -- the coefficient, and the calls it is made of -- are not copied at all.
    //
    // This is the rule that the zero of a tangent is a structural fact (a
    // constant has no tangent), not a value a law computes and branches on. Deciding it here, on
    // the graph, is what lets `pow_tangent`'s rule carry no `if dw == T(0)` and still answer -6.0.
    std::vector<bool> collapsed;
    bool anyCollapsed = false;
    if (structurallyZero != nullptr && !structurallyZero->empty()) {
        // A body node whose value is structurally zero: the tangent ports the caller handed a
        // structural zero for, and every product one of them is an input of.
        std::vector<bool> zeroValue(body->nodeCount(), false);
        for (size_t i = 0; i < parameterPorts.size(); ++i) {
            if (structurallyZero->count(tangents[i]) != 0) {
                zeroValue[parameterPorts[i]] = true;
            }
        }
        collapsed.assign(body->nodeCount(), false);
        // The body is a straight line, so one pass in node order would do; the fixed point is what
        // makes the answer independent of that, and it costs one more pass over a short body.
        bool grew = true;
        while (grew) {
            grew = false;
            // The places the view does not have -- a PICK's merge, a draft's placeholder, a
            // tombstone -- are not operators, carry no type and name no operator record, so
            // `isCollapsibleProduct` answers false for every one of them and no pass of this fixed
            // point could mark one. So the walk reads the nodes of the view, and the set it can
            // mark is the same one the numbering walk marked.
            for (const camel::graph::NodeRef ref : body->view().nodes()) {
                if (collapsed[ref] || !isCollapsibleProduct(body->view(), ref)) {
                    continue;
                }
                for (const gc_node_ref_t input :
                     body->view().inputs(ref, camel::graph::PortGroup::Normal)) {
                    if (input < zeroValue.size() && zeroValue[input]) {
                        collapsed[ref] = true;
                        zeroValue[ref] = true;
                        anyCollapsed   = true;
                        grew           = true;
                        break;
                    }
                }
            }
        }
    }
    if (anyCollapsed) {
        // What the answer is made of once the collapsed products stop being computations: the walk
        // that picks a position's nodes, done again with the collapsed nodes as leaves. Their
        // inputs are then not kept, which is what drops the coefficient and its calls.
        keep.assign(body->nodeCount(), false);
        std::vector<gc_node_ref_t> work{answerRef};
        while (!work.empty()) {
            const gc_node_ref_t ref = work.back();
            work.pop_back();
            if (ref >= keep.size() || keep[ref]) {
                continue;
            }
            keep[ref] = true;
            if (collapsed[ref]) {
                continue;
            }
            for (gc_node_ref_t input : body->normInputsOf(ref)) {
                work.push_back(input);
            }
            for (gc_node_ref_t input : body->withInputsOf(ref)) {
                work.push_back(input);
            }
        }
        if (omitted != nullptr) {
            // The reading: the places that fed only a collapsed product. Reported by uri, in body
            // order, deduplicated, so a case can print "these are not in the graph" and be counted.
            std::vector<gc_node_ref_t> work2;
            for (gc_node_ref_t ref = 0; ref < body->nodeCount(); ++ref) {
                if (!collapsed[ref]) {
                    continue;
                }
                for (const gc_node_ref_t input : body->normInputsOf(ref)) {
                    work2.push_back(input);
                }
                for (const gc_node_ref_t input : body->withInputsOf(ref)) {
                    work2.push_back(input);
                }
            }
            std::vector<bool> seen(body->nodeCount(), false);
            while (!work2.empty()) {
                const gc_node_ref_t ref = work2.back();
                work2.pop_back();
                if (ref >= seen.size() || seen[ref] || (ref < keep.size() && keep[ref])) {
                    continue;
                }
                seen[ref]              = true;
                const rt::GCNode *node = body->node(ref);
                if (node != nullptr && node->kind != rt::GCNodeKind::Port &&
                    node->kind != rt::GCNodeKind::Data) {
                    std::string uri;
                    if (const auto *oper = body->nodeBodyAs<rt::GCOperBody>(ref)) {
                        uri = oper->uri();
                    }
                    if (!uri.empty() &&
                        std::find(omitted->begin(), omitted->end(), uri) == omitted->end()) {
                        omitted->push_back(std::move(uri));
                    }
                }
                for (const gc_node_ref_t input : body->normInputsOf(ref)) {
                    work2.push_back(input);
                }
                for (const gc_node_ref_t input : body->withInputsOf(ref)) {
                    work2.push_back(input);
                }
            }
        }
    }
    // A capture is a port of the right side's graph, which is one of the arguments the rule is
    // called with: the operands, in the order the left side writes them. Only the captures the body
    // actually reads are bound: a right side that names one operand asks for that one only, and the
    // caller may have no value for the other (a transposed loop body's own state).
    const auto read     = portsReadByBody(body->view(), keep);
    const auto rhsPorts = instance.rhs->normPorts();
    // The law's own ports, in the order its left side writes them: the operand types the instance
    // was made at, which is where a stated shape lives (`statedShapeOf`).
    const std::vector<camel::core::type::Type *> ports = rulePortsOf(instance);
    // The body nodes this expansion answers with a stated shape instead of a call, and the captures
    // whose only reader is one of those calls. Filled below, read by the copy.
    std::unordered_map<gc_node_ref_t, std::vector<int64_t>> statedShapes;
    std::unordered_map<gc_node_ref_t, bool> answeredAsShape;
    // Whether the answer can have `capture`'s **shape** where it cannot have its value.
    //
    // The question is the rule that a shape reaches a transpose as
    // a known operand, never read off an operand's value; and the answer is yes exactly when two
    // facts hold:
    //
    //   * the law's port for that capture states its extents (`float[2, 3]` does, `float[..]` and a
    //     number do not). The instance is made at the node's own operand types
    //     (`expandRuleByName`, `transpose/walk.cpp#ruleCotangent`), so the port is the operand's
    //     type;
    //   * every place the answer reads that capture is a `tensor:shape` call. A body that read it
    //     anywhere else needs the value, and the value is the caller's to carry: substituting there
    //     would answer arithmetic with a shape, which is the silent zero this exists to remove.
    //
    // Both readings are refusals of the substitution, not of the expansion: a law that reads the
    // value and a caller that has none still meets the sentence it always met.
    const auto answerTheShapeOf = [&](gc_node_ref_t capture, size_t argument) -> bool {
        if (argument >= ports.size()) {
            return false;
        }
        const std::optional<std::vector<int64_t>> extents = statedShapeOf(ports[argument]);
        if (!extents.has_value()) {
            return false;
        }
        std::vector<gc_node_ref_t> readers;
        for (gc_node_ref_t ref = 0; ref < body->nodeCount(); ++ref) {
            if (body->node(ref) == nullptr || (!keep.empty() && !keep[ref])) {
                continue;
            }
            for (gc_node_ref_t input : body->normInputsOf(ref)) {
                if (input == capture) {
                    readers.push_back(ref);
                    break;
                }
            }
        }
        if (readers.empty()) {
            return false;
        }
        for (const gc_node_ref_t ref : readers) {
            const rt::GCNode *node = body->node(ref);
            if (node == nullptr || node->kind != rt::GCNodeKind::Oper) {
                return false;
            }
            const auto *oper  = body->nodeBodyAs<rt::GCOperBody>(ref);
            const auto inputs = body->normInputsOf(ref);
            if (oper == nullptr || oper->uri() != kShapeUri || inputs.size() != 1 ||
                inputs.front() != capture) {
                return false;
            }
        }
        for (const gc_node_ref_t ref : readers) {
            statedShapes.emplace(ref, *extents);
        }
        answeredAsShape.emplace(capture, true);
        if (!keep.empty()) {
            // Not part of the answer: the call that read it answers with the shape, so the
            // value is neither asked for nor copied.
            keep[capture] = false;
        }
        return true;
    };
    std::unordered_map<gc_node_ref_t, gc_node_ref_t> bound;
    // The bound is the captures the rule declares, and the index into `right.captures` uses that
    // same count: the body's closure list can be longer than the values the left side bound, since
    // a construction the right side writes is a call named through a function value and that value
    // is a closure node too. Those are not captured values of the rule, so they take no binding
    // here -- and a longer list used as this bound indexes past the declared captures.
    for (size_t i = 0; i < right.captures.size(); ++i) {
        const auto at = std::find(rhsPorts.begin(), rhsPorts.end(), right.captures[i]);
        if (at == rhsPorts.end()) {
            why = "a value the rule's right side captures is not one of its parameters";
            return rt::kInvalidNodeRef;
        }
        if (!keep.empty() && !keep[capturePorts[i]]) {
            // Not part of the answer this position asks for: it needs no value and asks for none.
            continue;
        }
        if (!read[capturePorts[i]]) {
            continue;
        }
        const size_t argument = static_cast<size_t>(at - rhsPorts.begin());
        // Asked before the value, not after it: a caller that has no value for this operand may
        // still have a *shape* for it, and that shape is answerable from the port's type whatever
        // the caller holds. Answering the shape from the type is the same answer in either case,
        // and it is the one the rule asks for: the extents the port states, written into the
        // graph where the call stood. A caller with no value *and* no stated shape gets no answer
        // here; the law then asks for the value, and a law whose forward half writes the extents as
        // operands of the node
        // (`stdlib/rulesets/jvp.cml#jvp_linear`, `#jvp_erf`) never asks at all.
        if (answerTheShapeOf(capturePorts[i], argument)) {
            continue;
        }
        const gc_node_ref_t value = valueOf == nullptr ? rt::kInvalidNodeRef : valueOf(argument);
        if (value == rt::kInvalidNodeRef) {
            why = "the rule's right side reads a value the caller does not carry";
            // Which operand it was, because the two answers are told apart by it and by nothing
            // else: an operand whose declaration states no extents is a shape to write down (the
            // caller names that cause and its repair), and one whose type is complete is a value to
            // carry some other way. `why` above is the same sentence for both, so a caller reading
            // it back would have to parse the law to learn what this one slot says.
            if (unboundOperand != nullptr) {
                *unboundOperand = argument;
            }
            return rt::kInvalidNodeRef;
        }
        bound[capturePorts[i]] = value;
    }
    for (size_t i = 0; i < parameterPorts.size(); ++i) {
        bound[parameterPorts[i]] = tangents[i];
    }

    auto &draft = transaction.edit();
    std::unordered_map<gc_node_ref_t, gc_node_ref_t> copied;
    // A branch is begun before the copy walks it and closed after its arms are copied: an arm
    // yields a value, the branch's value is the value of the arm taken, and the branch is wired to
    // the condition -- a value of the region the branch stands in, which the walk may not have
    // reached when it meets the Pick. A consumer of the branch's value may be reached before its
    // arms are, so the node exists from the start. The close checks the type, the condition and
    // the arm count.
    std::unordered_map<gc_node_ref_t, rt::BranchHandle<std::remove_reference_t<decltype(draft)>>>
        branchOfPick;
    for (gc_node_ref_t ref = 0; ref < body->nodeCount(); ++ref) {
        const rt::GCNode *pick = body->node(ref);
        if (pick == nullptr || pick->kind != rt::GCNodeKind::Pick) {
            continue;
        }
        if (!branchOfPick.contains(ref)) {
            branchOfPick.try_emplace(ref, rt::beginBranch(draft));
        }
    }
    // Every exit that leaves the walk with a branch begun and not closed has to give the branch up
    // (`discard`): the draft it was writing is dropped, so there is no branch to close.
    const auto discardBranches = [&]() {
        for (auto &entry : branchOfPick) {
            if (entry.second.state() == rt::BranchState::Open) {
                entry.second.discard();
            }
        }
    };
    // Where a node of a region is written: the region a branch made for its arm. A node of a region
    // no branch made waits for the branch that owns it, like a node whose input is not copied yet.
    std::unordered_map<uint32_t, uint32_t> dstRegionOf;
    // Arm `index` of branch `pick`, as the body's own region table records it: the region of kind
    // `Arm` this Pick owns whose index is the arm's number.
    const auto armRegionOfBody = [&](gc_node_ref_t pick, uint32_t index) -> uint32_t {
        for (uint32_t r = 1; r < body->regionCount(); ++r) {
            const rt::GCRegion *region = body->region(r);
            if (region != nullptr && region->kind == rt::GCRegionKind::Arm &&
                region->owner == pick && region->index == index) {
                return r;
            }
        }
        return 0;
    };
    // A rule's right side is copied in one pass because a node's inputs are written before it, and
    // that order is what makes the right side a straight line. An instance built at types the law
    // was written for is usually in that order; one built at other types is not always -- a
    // reduction whose answer type follows the *other* operand can end up written before the value
    // it reduces, while the graph is still a straight line. So the pass repeats while it makes
    // progress, and the complaint about order is kept for the pass that copies nothing.
    bool blocked  = false;
    bool progress = true;
    while (progress) {
        const size_t before = copied.size();
        blocked             = false;
        for (gc_node_ref_t ref = 0; ref < body->nodeCount(); ++ref) {
            if (copied.count(ref) != 0) {
                continue;
            }
            const rt::GCNode *node = body->node(ref);
            if (node == nullptr) {
                continue;
            }
            if (!keep.empty() && !keep[ref]) {
                continue;
            }
            if (ref < collapsed.size() && collapsed[ref]) {
                // A product of a structurally-zero tangent: nothing, written down. Its inputs are
                // not asked for, and the nodes that fed only it were dropped from `keep` above.
                copied[ref] = staticZeroOf(draft, node->dataType());
                if (copied[ref] == rt::kInvalidNodeRef) {
                    why = "the rule's right side multiplies a structurally-zero tangent and the "
                          "zero of "
                          "the product's type cannot be written";
                    discardBranches();
                    return rt::kInvalidNodeRef;
                }
                continue;
            }
            if (const auto stated = statedShapes.find(ref); stated != statedShapes.end()) {
                // The shape the caller could not carry, written down where the call stood: a
                // constant of this graph, built from the extents the law's own port states.
                // Everything the answer does with it is a shape (the call the law wrote is
                // `tensor:shape`), and nothing reads it as an operand's value.
                copied[ref] = statedExtentsValue(draft, node->dataType(), stated->second);
                if (copied[ref] == rt::kInvalidNodeRef) {
                    why = "the rule's right side asks for a shape this graph cannot write down";
                    discardBranches();
                    return rt::kInvalidNodeRef;
                }
                continue;
            }
            if (answeredAsShape.count(ref) != 0) {
                // A capture answered as a shape: it was removed from `keep` where the position was
                // picked, and a whole-answer expansion reaches it without that pass.
                continue;
            }
            // A node of a region is a node of an arm: the branch that owns the region made a region
            // of this graph for it, and the node is written there. Two facts about a branch are
            // asked in two places -- which region a node is in (here) and what kind of node it is
            // (the switch below) -- and neither answers for the other: a Pick is refused by its
            // kind, not by the region it stands in, and an arm's node is copied by the region it is
            // in, not by the kind the branch has.
            const uint32_t srcRegion = body->nodeRegion(ref);
            uint32_t dstRegion       = 0;
            if (srcRegion != 0) {
                const auto dest = dstRegionOf.find(srcRegion);
                if (dest == dstRegionOf.end()) {
                    blocked = true;
                    continue;
                }
                dstRegion = dest->second;
            }
            InsertRegionRestore insertRegion(draft, dstRegion);
            if (node->kind == rt::GCNodeKind::Port) {
                // A port of the body is a value the call passes: bound, never copied, so the copy
                // has no parameters of its own. A port nothing reads is neither bound nor copied.
                const auto at = bound.find(ref);
                if (at == bound.end()) {
                    if (!read[ref]) {
                        continue;
                    }
                    why = "the rule's right side reads a value that is neither a capture nor a "
                          "tangent";
                    discardBranches();
                    return rt::kInvalidNodeRef;
                }
                copied[ref] = at->second;
                continue;
            }
            if (node->kind == rt::GCNodeKind::Pick) {
                // A branch on the rule's right side. The choice of arm is not a value a derivative
                // flows through -- a branch chooses between two computations of the answer, and the
                // answer is what the copy carries -- so the branch is copied as it stands: the same
                // condition, one region per arm, and each arm's own value carried into it. The
                // condition is the branch's one ordinary input before the arms' values; it is a
                // value of the region the branch stands in, so it is copied before the branch and
                // read, never rewritten. The arms' values are written at the close, once each arm
                // has been copied.
                const auto branchAt = branchOfPick.find(ref);
                if (branchAt == branchOfPick.end()) {
                    why = "the rule's right side has a branch the transform cannot begin";
                    discardBranches();
                    return rt::kInvalidNodeRef;
                }
                const auto conditionInputs = body->normInputsOf(ref);
                if (conditionInputs.empty()) {
                    why = "the rule's right side has a branch that names no condition";
                    discardBranches();
                    return rt::kInvalidNodeRef;
                }
                const auto condition = copied.find(conditionInputs.front());
                if (condition == copied.end()) {
                    // Not an exit: the branch is still open and the walk comes back to it.
                    blocked = true;
                    continue;
                }
                copied[ref] = branchAt->second.pick();
                // Each arm is a region of the body, taken from the branch's own record of them: the
                // region this Pick owns whose index is the arm's number. The region is made here
                // and the arm's nodes are written into it where the walk meets them.
                for (uint32_t arm = 0; arm < body->view().armResultsOf(ref).size(); ++arm) {
                    const uint32_t srcArm = armRegionOfBody(ref, arm);
                    if (srcArm == 0) {
                        why = "the rule's right side has a branch whose arm " +
                              std::to_string(arm + 1) + " is no region of the rule";
                        discardBranches();
                        return rt::kInvalidNodeRef;
                    }
                    dstRegionOf[srcArm] = branchAt->second.addArm(0);
                }
                continue;
            }
            std::vector<gc_node_ref_t> inputs;
            bool missing = false;
            for (gc_node_ref_t input : body->normInputsOf(ref)) {
                const auto at = copied.find(input);
                if (at == copied.end()) {
                    why     = "the rule's right side uses a node written after it";
                    missing = true;
                    break;
                }
                inputs.push_back(at->second);
            }
            if (missing) {
                blocked = true;
                continue;
            }
            // What the rule's right side passes in angle brackets: `reshape<shape>(dx)` states, on
            // the right, the same shape the left side was written with, so the value is a constant
            // of the rule's own graph -- a `with` input like any other, copied the way an operand
            // is. A with input that is not a constant of the body would have to be the matched
            // node's own context argument, and the expansion carries the rule's values, not the
            // node's: that one is still refused by name, below.
            std::vector<gc_node_ref_t> withs;
            bool withMissing = false;
            for (gc_node_ref_t input : body->withInputsOf(ref)) {
                const auto at = copied.find(input);
                if (at == copied.end()) {
                    why = "the rule's right side passes a context argument it does not carry";
                    withMissing = true;
                    break;
                }
                withs.push_back(at->second);
            }
            if (withMissing) {
                blocked = true;
                continue;
            }
            const bool isFunctionValue =
                node->dataType() != nullptr &&
                node->dataType()->code() == camel::core::type::TypeCode::Function;
            // The four families read as ordinary operators are cases by operator; every other
            // kind is a case by its kind (`node_operator.h`).
            const NodeCase nodeCase = nodeCaseOf(*body, ref);
            switch (nodeCase) {
            case NodeCase::Data: {
                // A constant of the body: the same value, in this graph. A function value is not a
                // constant to copy -- it is the closure this expansion exists to avoid.
                if (isFunctionValue) {
                    why = "the rule's right side answers with a function value";
                    discardBranches();
                    return rt::kInvalidNodeRef;
                }
                // The value and its type are the two questions the face answers; the eligibility
                // test is the face's own condition (a DATA node whose slot is in the static area),
                // so a ref that is not one of the graph's constants answers `nullopt` here.
                const std::optional<slot_t> constant = body->view().constantOf(ref);
                if (!constant.has_value()) {
                    why = "the rule's right side reads a value that is not a constant of its graph";
                    discardBranches();
                    return rt::kInvalidNodeRef;
                }
                // The constant is the right-side graph's: the copy takes a count of its own.
                copied[ref] = draft.materializeBorrowedStaticValue(
                    *constant,
                    const_cast<camel::core::type::Type *>(body->view().typeOf(ref)),
                    0);
                break;
            }
            case NodeCase::Oper: {
                const auto *oper = body->nodeBodyAs<rt::GCOperBody>(ref);
                if (oper == nullptr) {
                    why = "the rule's right side has an operator node with no operator";
                    discardBranches();
                    return rt::kInvalidNodeRef;
                }
                const gc_node_ref_t made =
                    draft.addOperNode(node->dataType(), nullptr, oper->uri());
                if (!inputs.empty()) {
                    draft.setNormInputs(made, inputs);
                }
                if (!withs.empty()) {
                    draft.setWithInputs(made, withs);
                }
                // The type the body gave this node was inferred from the body's own symbolic
                // parameters. The inputs it has now are the caller's values, and the operator
                // record's inference is asked again with them: a lane mean whose axis and flag are
                // constants of the caller's graph answers the element, not an array of unknown
                // rank. Only a sharpening is taken, so a record that knows less keeps the body's
                // type.
                if (const auto sharper = rt::inferOperNodeType(draft, made);
                    sharper && *sharper && *sharper != node->dataType() &&
                    (node->dataType() == nullptr || node->dataType()->assignableFrom(*sharper))) {
                    draft.setNodeDataType(made, *sharper);
                }
                copied[ref] = made;
                break;
            }
            case NodeCase::Cast:
            case NodeCase::Copy: {
                // A cast is how the builder states a value of the same meaning in another written
                // type -- the mixed-type instance of a law uses one exactly where 5.4 says a
                // rank-zero array is the element (`float[..]` reduced to `float`). The rule's right
                // side is a straight line, so a cast is one input and one node: copy it with the
                // type the body gave it.
                if (inputs.size() != 1) {
                    why = "a cast on the rule's right side does not take one value";
                    discardBranches();
                    return rt::kInvalidNodeRef;
                }
                const gc_node_ref_t made = nodeCase == NodeCase::Cast
                                               ? draft.addOperNode(
                                                     node->dataType(),
                                                     nullptr,
                                                     camel::core::constructedOperators().cast)
                                               : draft.addOperNode(
                                                     node->dataType(),
                                                     nullptr,
                                                     camel::core::constructedOperators().copy);
                draft.setNormInputs(made, inputs);
                copied[ref] = made;
                break;
            }
            case NodeCase::Func: {
                // A call to a named function: what the rule's right side is for, and what stays a
                // call.
                if (isFunctionValue) {
                    why = "the rule's right side answers with a function value";
                    discardBranches();
                    return rt::kInvalidNodeRef;
                }
                const rt::GCGraph *named = group.program() != nullptr
                                               ? group.program()->calleeOf(
                                                     group.program()->enclosingTable(*body),
                                                     *body,
                                                     ref)
                                               : nullptr;
                const GraphId callee = named != nullptr ? named->id() : body->calleeIdOf(ref);
                if (!rt::isValid(callee)) {
                    why = "the rule's right side calls a function it does not name";
                    discardBranches();
                    return rt::kInvalidNodeRef;
                }
                // Which of the call's arguments are tangents -- the rule's own split. The right
                // side binds the values as its captures and takes the tangents as its own
                // parameters
                // (`x * w => (dx, dw) => mul_tangent(x, w, dx, dw)`), so an argument that is one of
                // this expansion's tangent ports is a tangent wherever the right side writes it:
                // `mul_tangent` ends with its two, `index_into(dxs, i)` begins with one and puts a
                // value last. A call with at least one tangent argument names a helper variant: the
                // flat `JvpTangent<F, T>` signature whose value segment is `F` and whose tangents
                // are `T`. A call with no tangent argument stays an ordinary flat call and is not
                // part of the variant set. The caller's arguments are reordered to the variant's
                // flat order: values first, tangents after.
                const bool hasTangents =
                    !tangents.empty() &&
                    std::any_of(inputs.begin(), inputs.end(), [&](gc_node_ref_t input) {
                        return std::find(tangents.begin(), tangents.end(), input) != tangents.end();
                    });
                GraphId callCallee                    = callee;
                std::vector<gc_node_ref_t> callInputs = inputs;
                if (hasTangents) {
                    if (variants == nullptr) {
                        why = "the rule's right side calls a helper with a tangent and no variant "
                              "builder was handed";
                        discardBranches();
                        return rt::kInvalidNodeRef;
                    }
                    const auto variant =
                        helperVariantOf(group, *variants, callee, inputs, tangents, why);
                    if (!variant.has_value()) {
                        discardBranches();
                        return rt::kInvalidNodeRef;
                    }
                    std::vector<gc_node_ref_t> values;
                    std::vector<gc_node_ref_t> linear;
                    for (gc_node_ref_t input : inputs) {
                        if (std::find(tangents.begin(), tangents.end(), input) != tangents.end()) {
                            linear.push_back(input);
                        } else {
                            values.push_back(input);
                        }
                    }
                    callCallee = variant->first;
                    callInputs.clear();
                    callInputs.insert(callInputs.end(), values.begin(), values.end());
                    callInputs.insert(callInputs.end(), linear.begin(), linear.end());
                }
                const gc_node_ref_t made = draft.addFuncNode(
                    callCallee,
                    node->dataType(),
                    0,
                    draft.allocateRuntimeSlot(node->dataType()));
                if (!callInputs.empty()) {
                    draft.setNormInputs(made, callInputs);
                }
                if (!withs.empty()) {
                    draft.setWithInputs(made, withs);
                }
                // The call reaches its callee through this node, so that graph is a dependency of
                // this one by the reference table's own rule (a FUNC node names its callee).
                draft.addDependency(callCallee);
                copied[ref] = made;
                break;
            }
            case NodeCase::Gate: {
                const gc_node_ref_t made = draft.addGateNode(
                    node->dataType(),
                    draft.allocateRuntimeSlot(node->dataType()));
                if (!inputs.empty()) {
                    draft.setNormInputs(made, inputs);
                }
                copied[ref] = made;
                break;
            }
            default:
                discardBranches();
                why = std::string(
                          "the rule's right side is not a straight line of computations: node ") +
                      std::to_string(ref) + " kind " +
                      std::to_string(static_cast<int>(node->kind)) + " of " +
                      std::to_string(body->nodeCount()) + ", answer ref " +
                      std::to_string(answerRef);
                discardBranches();
                return rt::kInvalidNodeRef;
            }
        } // the pass over the body's nodes
        // A branch whose arms have all been copied is closed: the arms' values are written into it
        // with the type, the condition and the arm count.
        for (auto &[pickRef, handle] : branchOfPick) {
            if (handle.state() != rt::BranchState::Open || copied.find(pickRef) == copied.end()) {
                continue;
            }
            const size_t armCount = body->view().armResultsOf(pickRef).size();
            std::vector<gc_node_ref_t> armResults;
            for (uint32_t arm = 0; arm < armCount; ++arm) {
                const uint32_t srcArm      = armRegionOfBody(pickRef, arm);
                const rt::GCRegion *region = srcArm == 0 ? nullptr : body->region(srcArm);
                const auto result = region == nullptr ? copied.end() : copied.find(region->result);
                if (result == copied.end()) {
                    break;
                }
                armResults.push_back(result->second);
            }
            if (armResults.size() != armCount) {
                continue;
            }
            for (uint32_t arm = 0; arm < armCount; ++arm) {
                const uint32_t srcArm = armRegionOfBody(pickRef, arm);
                const uint32_t dstArm = dstRegionOf[srcArm];
                GUARD(
                    dstArm != 0,
                    "the rule's right side has a branch whose arm has no region to close.");
                handle.setArmResult(dstArm, armResults[arm]);
            }
            const auto condition = copied.find(body->normInputsOf(pickRef).front());
            handle.finishBranch(body->node(pickRef)->dataType(), condition->second);
        }
        progress = copied.size() > before;
        if (!progress && blocked) {
            // A whole pass copied nothing and something was waiting for a node it never got: the
            // reason the last one was blocked is why this expansion cannot be built.
            discardBranches();
            return rt::kInvalidNodeRef;
        }
    }
    // Each arm yields the value its own region names as its exit: the region's record says which
    // node that is, so the copy reads it from there instead of guessing where an arm ends.
    for (const auto &[srcRegion, dstRegion] : dstRegionOf) {
        const rt::GCRegion *region = body->region(srcRegion);
        if (region == nullptr || region->result == rt::kInvalidNodeRef) {
            why = "the rule's right side has an arm that answers with no value";
            discardBranches();
            return rt::kInvalidNodeRef;
        }
        const auto result = copied.find(region->result);
        if (result == copied.end()) {
            why = "the rule's right side has an arm whose value the transform cannot read";
            discardBranches();
            return rt::kInvalidNodeRef;
        }
        draft.setRegionResult(dstRegion, result->second);
    }
    // The body's exit is the value the call of the closure would answer with; a gate in front of it
    // carries the same value. A position asks for one component of that value, which the gate walk
    // above has already found.
    gc_node_ref_t out = position == kWholeAnswer ? body->exitNodeRef() : answerRef;
    out               = valueBehindGates(*body, out);
    const auto at     = copied.find(out);
    if (at == copied.end()) {
        why = "the rule's right side has no exit the transform can read";
        discardBranches();
        return rt::kInvalidNodeRef;
    }
    // Every branch the walk met must have been closed once its arms were copied: a handle still
    // open here means the walk finished without reaching the end of an arm, and a branch without
    // its arms is not a branch. It is given up, and the transform refuses instead of handing it
    // on.
    for (auto &entry : branchOfPick) {
        if (entry.second.state() == rt::BranchState::Open) {
            why = "the rule's right side has a branch whose arms the transform cannot read";
            discardBranches();
            return rt::kInvalidNodeRef;
        }
    }
    return at->second;
}

gc_node_ref_t expandRuleByName(
    camel::core::context::Context &context, camel::runtime::GraphDraftGroup &group,
    camel::runtime::GraphTransaction &transaction, std::string_view ruleName,
    const std::function<gc_node_ref_t(size_t)> &valueOf, const std::vector<gc_node_ref_t> &tangents,
    size_t position, const std::vector<camel::core::type::Type *> &operandTypes, std::string &why,
    bool *noInstanceAtOperands, size_t *unboundOperand, HelperVariantCache *variants) {
    using camel::core::type::Type;
    if (noInstanceAtOperands != nullptr) {
        *noInstanceAtOperands = false;
    }
    // What the rule is instantiated at, and why it is the operands' own types: a law that covers
    // two shapes of one operator -- `tensor:multiply` on two arrays, and on an array and a number
    // -- names its parameters' types (`mul_tensor_t::<X, W>`), so the instance has to be built at
    // the types the operator really has. Instantiating at a single `float` made every `T[..]` read
    // `float[..]`, which is one type for every port: the number's cotangent was a member the
    // signature called `float` and the value called an array.
    //
    // A law whose type parameters are not one per operand (the scalar `mul_t` names `T` once for
    // two operands) still instantiates at the single type it always did, so the fallback keeps
    // every other law exactly where it was.
    std::vector<Type *> types;
    if (!operandTypes.empty()) {
        types = operandTypes;
    }
    const camel::compile::gir::GenericRuleInstance *instance =
        types.empty() ? nullptr
                      : camel::compile::gir::genericRuleInstanceByName(
                            context,
                            group.program(),
                            ruleName,
                            types,
                            {},
                            why);
    if (instance == nullptr) {
        // What the mixed instantiation said, kept: a second attempt that overwrote it would report
        // the fallback's complaint instead of the reason the law could not be built at these types.
        std::string firstWhy = why;
        types                = std::vector<Type *>{Type::Float64()};
        instance             = camel::compile::gir::genericRuleInstanceByName(
            context,
            group.program(),
            ruleName,
            types,
            {},
            why);
        why = firstWhy;
    }
    if (instance == nullptr) {
        // The law was named and would not be built at these types -- the second of the four ways in
        // the header. Recorded as a class and not as a reading of `why`, because `why` here is the
        // instantiation's own sentence about a call inside the law's body, and a caller that must
        // answer "which kind of refusal is this" would otherwise be parsing it back.
        if (noInstanceAtOperands != nullptr) {
            *noInstanceAtOperands = true;
        }
        return rt::kInvalidNodeRef;
    }
    RuleRightSide right;
    if (!findRuleRightSide(*instance, right, why)) {
        return rt::kInvalidNodeRef;
    }
    // Whether a value is asked for at all is `expandRuleRightSide`'s call, not this function's: it
    // knows which captures the answer reads -- after the position has picked one component -- and a
    // capture the answer does not read is never asked for, so no operand is invented for a slot the
    // answer does not use.
    return expandRuleRightSide(
        group,
        transaction,
        *instance,
        valueOf,
        tangents,
        why,
        position,
        nullptr,
        nullptr,
        unboundOperand,
        variants);
}

} // namespace camel::transforms
