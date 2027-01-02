// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Pullback transform (see pullback.h).
 */

#include "pullback.h"

#include "../transforms/reverse_loop.h"

#include "camel/passes/opt/inline.h"

#include "rules.h"

#include "camel/core/context/context.h"
#include "camel/core/context/context_runtime_facts.h"
#include "camel/core/derivative.h"
#include "camel/core/error/runtime.h"
#include "camel/core/mm.h"
#include "camel/core/mm/root_handle.h"
#include "camel/core/operator_table.h"
#include "camel/core/resource_semantics.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/struct.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/source/manager.h"
#include "camel/core/type/collection.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/stream.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/enum.h"
#include "camel/core/type/text.h"
#include "camel/graph/graph_view.h"
#include "camel/graph/oper_shape.h"
#include "camel/runtime/draft.h"
#include "camel/runtime/draft_inline.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/each_body.h"
#include "camel/runtime/loop.h"
#include "camel/runtime/reachable.h"
#include "camel/runtime/terminal_readers.h"
#include "camel/utils/type.h"
// The two payload readings that answer both spellings of a construction and of a member read
// (`camel/runtime/node_operator_view.h`): a node built as one kind says it in its body, and the
// call the front end writes says it in its operands.
#include "camel/runtime/node_operator_view.h"

#include "camel/core/operator_names.h"
#include "camel/runtime/env_table.h"
#include <algorithm>
#include <atomic>
#include <deque>
#include <format>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace camel::autodiff {

namespace {

namespace mm  = camel::core::mm;
namespace rt  = camel::runtime;
namespace sem = camel::core::sem;
using ::Modifier;
using camel::core::aggregateElement;
using camel::core::aggregateSize;
using camel::core::DerivativeRegistry;
using camel::core::gradientElementIndex;
using camel::core::gradientTypeOf;
using camel::core::isAggregate;
using camel::core::machineryTangentElementIndex;
using camel::core::machineryTangentTypeOf;
using camel::core::TangentSpace;
using camel::core::vjp_node_t;
using camel::core::VjpBuilder;
using camel::core::VjpCall;
using camel::core::error::RuntimeDiag;
using camel::core::error::throwRuntimeFault;
using camel::core::rtdata::fromSlot;
using camel::core::rtdata::toSlot;
using camel::core::sem::ResourceSignature;
using rt::eachIsTheElement;
using rt::gc_node_ref_t;
using rt::GCGraph;
using rt::kInvalidNodeRef;
using rt::LoopView;
using type::ArrayType;
using type::asArrayType;
using type::asStreamType;
using type::FunctionType;
using type::FunctionTypeFactory;
using type::param_vec_t;
using type::StreamType;
using type::StructType;
using type::TupleType;
using type::Type;
using type::TypeCode;

/// The operators `tiles::compile` writes when it lowers a `#on(tiles::gpu(0))` body: the transfer
/// into a device block, a block's own execution, the transfer back out, and the retention of one. A
/// derivative never has a rule for any of them -- they are the lowering's nodes and not the
/// program's -- so a refusal that meets one is naming a missing pass rather than a missing rule.
/// The design asks for exactly that ordering: a scope's transforms are expanded by `std::macro`
/// before `tiles::compile` runs, and `tiles::compile` is that expansion's consumer, not its author
/// (`docs/design/targets/gpu/compile.cn.md` 1).
bool isDeviceBlockOfTilesCompile(std::string_view uri) {
    return uri == "tiles:upload_block" || uri == "tiles:download_block" ||
           uri == "tiles:exec_block" || uri == "tiles:retain_block";
}

/// The rule of the function graph `graph` that `program` keeps, for a reader the rewrite hands a
/// graph and its program (a call site's callee graph, a bind's target) and no value: a rule is
/// the rule of a function value (`ruleOf(const ::Function *, Context &)`), so the graph is asked
/// through the value it would be. The value carries the table the graph's names resolve in, chosen
/// the way the rule lookup chose it; the rule then comes from that value's closure like any other.
::Function *ruleOfGraph(
    const rt::Program *program, const rt::GCGraph *graph,
    const camel::runtime::EnvTable *valueTable = nullptr) {
    if (program == nullptr || graph == nullptr || !hasRule(program, graph)) {
        return nullptr;
    }
    // The first graph the declaration names is the rule (`#vjp(rule)` has one parameter); the
    // program answers a rule argument written by name in the table the graph reads its names in.
    const std::vector<rt::GCGraph *> rules = program->ruleGraphs(*graph);
    if (rules.empty() || rules.front() == nullptr) {
        return nullptr;
    }
    const camel::runtime::EnvTable *table = camel::runtime::holderTableOf(*program, graph);
    // A rule is a function of the program, not a closure: an empty closure layout.
    auto *closure     = TupleType::create(std::vector<Type *>{});
    ::Function *value =
        ::Function::create(const_cast<rt::GCGraph *>(graph), closure, mm::autoSpace(), table);
    mm::RootHandle valueRoot(mm::autoSpace(), value, graph->funcType(), "autodiff.rule");
    ::Function *rule = ruleOf(valueRoot.getAs<::Function>(), *program->context());
    // The value is made for this reading alone: the count it was made with is given back.
    valueRoot.getAs<::Function>()->releaseCount();
    return rule;
}

/// The type of a graph the transform built (the forward graph, a tape loop's body, the pullback,
/// the gradient itself). Its parameters carry the names of the source signature it was lifted
/// from where there is one -- a `with` parameter is bound by its name at a call site
/// (`f<m: v>(...)`), so the call sites' spelling has to keep working -- and their position
/// (`arg0`, `arg1`, ...) elsewhere. Nothing binds by a positional name; the point is only that a
/// signature recording no name at all is a fact several readers take as license to read nothing
/// (the ONNX export names a model's inputs from them), and asking such a type for a name it does
/// not have is not the program's fault.
FunctionType *rewrittenFunctionType(
    const param_vec_t &withParams, const param_vec_t &normParams, Type *exit,
    const FunctionType *namesFrom = nullptr) {
    FunctionTypeFactory factory;
    factory.setHasCompileInfo(true);
    factory.setExitType(exit);
    size_t position   = 0;
    const auto nameAt = [&]() -> std::string {
        const size_t index = position++;
        if (namesFrom != nullptr && namesFrom->hasArgNames() &&
            index < namesFrom->argNamesCount()) {
            return std::string(namesFrom->argNameAt(index));
        }
        return std::format("arg{}", index);
    };
    for (const type::param_t &param : withParams) {
        factory.addWithArg(nameAt(), param.first, param.second);
    }
    for (const type::param_t &param : normParams) {
        factory.addNormArg(nameAt(), param.first, param.second);
    }
    return factory.build();
}

/// Which of the two answers of the core's tangent query a node's tangent is built for. `Machinery`
/// is the tangent of a value the transform carries itself -- a loop's state, a captured tuple, an
/// aggregate on the reverse tape
/// -- and `User` is the gradient `grad`/`with_grad` hands back, which is the parameter's own
/// gradient type. The same program value is asked about for either audience; what differs is who
/// reads the answer, never the value's shape.
enum class TangentAudience { Machinery, User };

/// The type a tangent of `primal` is declared with, for `audience`.
Type *tangentTypeFor(Type *primal, TangentAudience audience) {
    return audience == TangentAudience::User ? gradientTypeOf(primal)
                                             : machineryTangentTypeOf(primal);
}

/// Position of element `index` of `aggregate` in the tangent built for `audience`, or nullopt
/// when that tangent does not keep the element.
std::optional<size_t> tangentPositionFor(Type *aggregate, size_t index, TangentAudience audience) {
    return audience == TangentAudience::User ? gradientElementIndex(aggregate, index)
                                             : machineryTangentElementIndex(aggregate, index);
}

[[noreturn]] void fail(const std::string &message) {
    throwRuntimeFault(RuntimeDiag::RuntimeError, "autodiff: " + message);
}

/// A refusal that belongs to one place of the program: the diagnostic is reported there, not at
/// the grad call that happened to run the transformation.
[[noreturn]] void failAt(uint64_t origin, const std::string &message) {
    throw camel::core::error::RuntimeFault(
        RuntimeDiag::RuntimeError,
        {"autodiff: " + message},
        "",
        nullptr,
        camel::core::error::ExecutionSiteHint{
            .cachedOrigin = static_cast<camel::source::origin_id_t>(origin)});
}

/// The same, for a pass that refused more than one place: the fault names the first in source
/// order and carries a report for each of them (see CarriedReport), so that a reader who reports
/// them all -- the macro evaluator -- reports each at its own call.
[[noreturn]] void failAtCarrying(
    uint64_t origin, const std::string &message,
    std::vector<camel::core::error::CarriedReport> carried) {
    throw camel::core::error::RuntimeFault(
        RuntimeDiag::RuntimeError,
        {"autodiff: " + message},
        "",
        nullptr,
        camel::core::error::ExecutionSiteHint{
            .cachedOrigin = static_cast<camel::source::origin_id_t>(origin)},
        camel::core::error::RuntimeFaultPolicy::AbortCurrentExecution,
        std::move(carried));
}

/// A gradient whose element type is not the differentiated value's (design principles 12.1). The
/// accumulator stores the node at the value's width, so a float64 gradient in an f32 parameter is
/// read as 0.0 and a float32 one in a float parameter as a denormal: both are numbers that are not
/// the derivative, and neither has a sign of it. Dropping the gradient is not an answer either --
/// the zero would be just as wrong -- so the build stops here, naming the value, the gradient's
/// element type and the operator or rule that produced it.
[[noreturn]] void failGradientType(
    uint64_t origin, const std::string &valueType, const std::string &elementType,
    const std::string &producer) {
    throw camel::core::error::RuntimeFault(
        RuntimeDiag::GradientElementTypeMismatch,
        {valueType, elementType, producer},
        "",
        nullptr,
        camel::core::error::ExecutionSiteHint{
            .cachedOrigin = static_cast<camel::source::origin_id_t>(origin)});
}

/// A differentiable value passed through an operator's `with` parameter that the backward pass
/// cannot carry (design principles 12.1). A `with` parameter is configuration by default (a flag,
/// a mode, a bound), so no gradient flows through it; an operator that takes a *value* this way
/// (`append`) says so by the value's type having a tangent, and its rule has to send the value its
/// gradient. A missing rule, or a rule that adds nothing for that value, is the silent omission
/// this diagnostic replaces, and it names the operator and the parameter.
[[noreturn]] void failValueWith(
    uint64_t origin, std::string_view uri, size_t index, Type *type, std::string_view why) {
    throw camel::core::error::RuntimeFault(
        RuntimeDiag::ValueWithNoDerivativeRule,
        {std::string(uri), std::to_string(index + 1), type->toString(), std::string(why)},
        "",
        nullptr,
        camel::core::error::ExecutionSiteHint{
            .cachedOrigin = static_cast<camel::source::origin_id_t>(origin)});
}

/// The source of the program being differentiated, to say where a refused node is.
thread_local camel::source::source_context_ptr_t currentSource;

/// The element type a tangent of `type` is made of: an array's innermost element type, or the type
/// itself. An array that states no element type (`Tensor`, the alias's transitional spelling) has
/// none to report: nothing there says which width a gradient must have, so the caller checks
/// nothing rather than refusing a gradient of a width the type never named.
Type *tangentElementType(Type *type) {
    Type *tangent = machineryTangentTypeOf(type);
    while (tangent != nullptr && tangent->code() == TypeCode::Array) {
        Type *elem = tt::as_ptr<ArrayType>(tangent)->elemType();
        if (elem == nullptr || elem->code() == TypeCode::Void) {
            return nullptr;
        }
        tangent = elem;
    }
    return tangent;
}

/// The place a refusal is about is carried by the diagnostic's own position and by its related
/// locations, never by the message: a reader's tool reads the fields, and the same place written
/// twice in one line would be redundant.
std::string whereIs(uint64_t) { return {}; }

/// A variable (`var`) is a cell; the graph passes the cell, not its content.
bool isCellType(Type *type) {
    return type != nullptr && type->code() == TypeCode::Tuple &&
           tt::as_ptr<TupleType>(type)->isCell();
}

// ---------------------------------------------------------------- draft helpers

Type *typeOf(const rt::GraphTransaction &transaction, gc_node_ref_t node) {
    const auto &draft  = transaction.graph();
    const auto *header = draft.header(node);
    if (header == nullptr) {
        fail(
            std::format(
                "internal error: the transformation reads a value the graph no longer has (node "
                "{}); report this program with the 'grad' call it contains.",
                static_cast<size_t>(node)));
    }
    return header->dataType;
}

/// A node's kind, asked of the graph's view: the one answer to "what kind is this node".
///
/// The view does not read the stored record's `kind` field: that field is the representation's
/// answer, and its numbers are not the kind's -- the stored enum keeps the numbers of the kinds it
/// has dropped, so `static_cast<int>` of it is a number no reader outside the representation may
/// compare or print. The view answers in `camel::graph::NodeKind` -- ten kinds, and the draft's
/// four-kind spelling of an operator node folded into `Oper` (`graph_view.h`, `kindOf`). It answers
/// `Data` for a place that holds a record but is not a node of the graph (`graph_view.h`,
/// `contains`), and a reader must not take that for "this is a DATA node": so the question is asked
/// only of a node, and a place that is not one keeps the loud diagnostic this helper has always
/// given.
camel::graph::NodeKind kindOf(const rt::GraphTransaction &transaction, gc_node_ref_t node) {
    const auto &draft = transaction.graph();
    if (!draft.view().contains(node)) {
        fail(
            std::format(
                "internal error: the transformation reads a value the graph no longer has (node "
                "{}); report this program with the 'grad' call it contains.",
                static_cast<size_t>(node)));
    }
    return draft.view().kindOf(node);
}

std::vector<gc_node_ref_t> copyOf(std::span<const gc_node_ref_t> refs) {
    return {refs.begin(), refs.end()};
}

/// A static value the node holds, where the graph is the one the transaction owns: the owner is
/// what a caller has, so the owner is what it passes.
///
/// One question of the view: `constantOf` is a DATA node's value where the graph was given it, and
/// `nullopt` for a node of another kind and for a DATA node on a runtime slot. The three steps this
/// spelled out -- the record, `dataIndex >= 0`, `staticSlots()[-dataIndex]` -- are the answer it
/// gives, and the read no longer names the representation (graph_view.h, `constantOf`).
std::optional<slot_t> staticValue(const rt::GraphTransaction &transaction, gc_node_ref_t node) {
    return transaction.graph().view().constantOf(node);
}

bool isFunctionType(Type *type) { return type != nullptr && type->code() == TypeCode::Function; }

/// Whether a value of `type` is, or holds, a function value (a closure, a tuple of closures).
bool holdsFunction(Type *type) {
    if (isFunctionType(type)) {
        return true;
    }
    if (type == nullptr || isCellType(type) || !isAggregate(type)) {
        return false;
    }
    for (size_t i = 0; i < aggregateSize(type); ++i) {
        if (holdsFunction(aggregateElement(type, i))) {
            return true;
        }
    }
    return false;
}

/// The value a chain of gates passes on: camel::runtime::ungated (camel/runtime/draft.h), the same
/// answer a comparison of two computations in the optimizer asks for.
using camel::runtime::ungated;

GCGraph *calleeOf(const rt::GraphTransaction &transaction, gc_node_ref_t node) {
    return transaction.graph().calleeGraphOf(node);
}

gc_node_ref_t
addAccs(rt::GraphTransaction &transaction, Type *type, gc_node_ref_t source, size_t index) {
    auto &draft              = transaction.edit();
    const gc_node_ref_t node = draft.addMemberReadNode(type, static_cast<uint32_t>(index));
    draft.setNormInputs(node, std::span<const gc_node_ref_t>(&source, 1));
    return node;
}

gc_node_ref_t
addField(rt::GraphTransaction &transaction, Type *aggregate, gc_node_ref_t source, size_t index) {
    auto &draft    = transaction.edit();
    Type *elemType = aggregateElement(aggregate, index);
    if (aggregate->code() == TypeCode::Struct) {
        const auto name          = tt::as_ptr<StructType>(aggregate)->fieldName(index);
        const gc_node_ref_t node = draft.addMemberReadNode(elemType, name);
        draft.setNormInputs(node, std::span<const gc_node_ref_t>(&source, 1));
        return node;
    }
    return addAccs(transaction, elemType, source, index);
}

gc_node_ref_t addOper(
    rt::GraphTransaction &transaction, Type *type, std::string_view uri,
    std::span<const gc_node_ref_t> in) {
    auto &draft              = transaction.edit();
    const gc_node_ref_t node = draft.addOperNode(type, nullptr, uri);
    draft.setNormInputs(node, in);
    return node;
}

gc_node_ref_t addCall(
    rt::GraphTransaction &transaction, Type *type, gc_node_ref_t callee,
    std::span<const gc_node_ref_t> args) {
    auto &draft              = transaction.edit();
    const gc_node_ref_t node = draft.addCallNode(type);
    draft.setWithInputs(node, std::span<const gc_node_ref_t>(&callee, 1));
    draft.setNormInputs(node, args);
    return node;
}

gc_node_ref_t addFill(
    rt::GraphTransaction &transaction, Type *type, gc_node_ref_t source,
    std::span<const gc_node_ref_t> values) {
    return transaction.edit().addConstruction(type, source, values);
}

/// A tuple or struct built from `values`, one per element in order.
gc_node_ref_t
addAggregate(rt::GraphTransaction &transaction, Type *type, std::span<const gc_node_ref_t> values) {
    auto &draft       = transaction.edit();
    const size_t size = aggregateSize(type);
    ASSERT(values.size() == size, "autodiff: aggregate element count mismatch.");
    camel::core::rtdata::Object *empty = nullptr;
    if (type->code() == TypeCode::Struct) {
        empty = ::Struct::create(size, mm::autoSpace());
    } else {
        empty = ::Tuple::create(size, mm::autoSpace());
    }
    const gc_node_ref_t source =
        draft.materializeStaticValue(toSlot<camel::core::rtdata::Object *>(empty), type);
    return addFill(transaction, type, source, values);
}

/// A closure of `graph` (a graph of the current group) capturing `captures`.
gc_node_ref_t addClosure(
    rt::GraphDraftGroup &group, rt::GraphTransaction &transaction, rt::GraphId graph,
    FunctionType *type, std::span<const gc_node_ref_t> captures) {
    (void)group;
    return transaction.edit().addBindNode(graph, type, captures);
}

gc_node_ref_t addPort(rt::GraphTransaction &transaction, Type *type) {
    auto &draft = transaction.edit();
    return draft.addPortNode(type, draft.allocateRuntimeSlot(type));
}

/// `value` read through a GATE that waits for `wait`, or `value` itself when the wait cannot be
/// written (a wait that is no statement of the value's region has no place to stand): a gate needs
/// a wait of its own, so one that could not be given it is not made.
rt::gc_node_ref_t
gateWaiting(rt::GraphTransaction &transaction, rt::gc_node_ref_t value, rt::gc_node_ref_t wait) {
    auto &draft                  = transaction.edit();
    const rt::gc_node_ref_t gate = draft.addGateNode(draft.header(value)->dataType);
    draft.setNormInputs(gate, std::span<const rt::gc_node_ref_t>(&value, 1));
    if (!draft.appendWait(gate, wait)) {
        draft.eraseNode(gate);
        return value;
    }
    return gate;
}

/// Makes `result` what the graph returns, keeping the effects the old exit waited for.
void setResult(rt::GraphTransaction &transaction, gc_node_ref_t result) {
    auto &draft                   = transaction.edit();
    const gc_node_ref_t oldExit   = draft.exitNode();
    const gc_node_ref_t oldOutput = draft.outputNode();
    gc_node_ref_t exit            = result;
    if (oldExit != kInvalidNodeRef && oldExit != oldOutput && oldExit != result) {
        exit = gateWaiting(transaction, result, oldExit);
    }
    draft.setOutputNode(exit);
    draft.setExitNode(exit);
    draft.setReturnNode(exit, rt::GCReturnKind::Self);
}

gc_node_ref_t valueNode(const rt::GraphTransaction &transaction) {
    const auto &draft    = transaction.graph();
    gc_node_ref_t output = draft.outputNode();
    if (output == kInvalidNodeRef) {
        output = draft.returnNode();
    }
    if (output == kInvalidNodeRef) {
        fail("function graph has no result");
    }
    return output;
}

/// Whether a node of region `r` belongs to the value graph of `region`: its own region, or an
/// INLINE/BLOCK region nested in it (those only say where code came from; their values are read
/// from outside, exactly like the code of the region itself). A control region (an arm, a loop
/// part) is a graph of its own and is not followed here.
bool regionMember(const rt::GraphTransaction &transaction, uint32_t r, uint32_t region) {
    const auto &draft = transaction.graph();
    while (true) {
        if (r == region) {
            return true;
        }
        if (r == 0 || r >= draft.regionCount()) {
            return false;
        }
        const rt::GCRegionKind kind = draft.region(r).kind;
        if (kind != rt::GCRegionKind::Inline && kind != rt::GCRegionKind::Block &&
            kind != rt::GCRegionKind::Atomic) {
            return false;
        }
        r = draft.region(r).parent;
    }
}

/// What a control node's regions read from around them; defined below with `externalInputsOf`.
std::vector<gc_node_ref_t>
regionReadsOf(const rt::GraphTransaction &transaction, gc_node_ref_t node);

/// Nodes the value of `root` depends on, inputs before users. Only nodes of `region` are
/// followed: a node of a nested region (a loop body, an arm) is run by that region, and the
/// values it reads outside are handled where the region is. `extra` adds edges a rewrite made
/// without a graph edge: the values a branch or a loop pullback returns gradients for.
std::vector<gc_node_ref_t> valueOrder(
    const rt::GraphTransaction &transaction, gc_node_ref_t root, uint32_t region = 0,
    const std::unordered_map<gc_node_ref_t, std::vector<gc_node_ref_t>> *extra = nullptr) {
    const auto &draft = transaction.graph();
    std::vector<gc_node_ref_t> order;
    std::unordered_set<gc_node_ref_t> seen;
    std::vector<std::pair<gc_node_ref_t, bool>> stack{{root, false}};
    while (!stack.empty()) {
        auto [node, expanded] = stack.back();
        stack.pop_back();
        if (expanded) {
            order.push_back(node);
            continue;
        }
        if (!seen.insert(node).second) {
            continue;
        }
        if (!regionMember(transaction, draft.nodeRegion(node), region)) {
            continue;
        }
        stack.emplace_back(node, true);
        // A loop's value depends on the values its regions read from around them: they are
        // dependencies of the node though not graph edges. Without them a read that the loop's
        // own inputs do not reach would not be visited, and its gradient would be lost at the
        // loop's site without a diagnostic.
        if (kindOf(transaction, node) == camel::graph::NodeKind::Loop ||
            kindOf(transaction, node) == camel::graph::NodeKind::Each ||
            kindOf(transaction, node) == camel::graph::NodeKind::Pick) {
            for (gc_node_ref_t read : regionReadsOf(transaction, node)) {
                if (!seen.contains(read) &&
                    regionMember(transaction, draft.nodeRegion(read), region)) {
                    stack.emplace_back(read, false);
                }
            }
        }
        if (extra != nullptr) {
            if (const auto it = extra->find(node); it != extra->end()) {
                for (gc_node_ref_t input : it->second) {
                    if (!seen.contains(input) &&
                        regionMember(transaction, draft.nodeRegion(input), region)) {
                        stack.emplace_back(input, false);
                    }
                }
            }
        }
        for (gc_node_ref_t input : draft.withInputsOf(node)) {
            if (!seen.contains(input) &&
                regionMember(transaction, draft.nodeRegion(input), region)) {
                stack.emplace_back(input, false);
            }
        }
        for (gc_node_ref_t input : draft.normInputsOf(node)) {
            if (!seen.contains(input) &&
                regionMember(transaction, draft.nodeRegion(input), region)) {
                stack.emplace_back(input, false);
            }
        }
    }
    return order;
}

/// The nodes outside `region` that its nodes read, in the order they are first read. The
/// constants are left out: a rule copies them, it does not capture them.
std::vector<gc_node_ref_t>
externalInputsOf(const rt::GraphTransaction &transaction, uint32_t region) {
    const auto &draft = transaction.graph();
    std::vector<gc_node_ref_t> nodes;
    for (gc_node_ref_t id = 0; id < draft.nodeSlotCount(); ++id) {
        if (draft.alive(id) && draft.regionWithin(draft.nodeRegion(id), region)) {
            nodes.push_back(id);
        }
    }
    std::unordered_set<gc_node_ref_t> seen(nodes.begin(), nodes.end());
    std::vector<gc_node_ref_t> externals;
    std::unordered_set<gc_node_ref_t> found;
    for (gc_node_ref_t id : nodes) {
        for (auto inputs : {draft.normInputsOf(id), draft.withInputsOf(id)}) {
            for (gc_node_ref_t input : inputs) {
                if (!seen.contains(input) &&
                    kindOf(transaction, input) != camel::graph::NodeKind::Data &&
                    found.insert(input).second) {
                    externals.push_back(input);
                }
            }
        }
    }
    std::sort(externals.begin(), externals.end());
    return externals;
}

/// What a control node's regions read from around them: dependencies of the node that are not
/// graph edges. A loop's condition and body and an each's body are regions of their own, and the
/// values they capture are read outside them; a gradient reaches them only through those reads.
std::vector<gc_node_ref_t>
regionReadsOf(const rt::GraphTransaction &transaction, gc_node_ref_t node) {
    const auto &draft = transaction.graph();
    if (kindOf(transaction, node) == camel::graph::NodeKind::Loop) {
        return rt::LoopView(draft, node).externalInputs(false);
    }
    std::vector<gc_node_ref_t> reads;
    if (kindOf(transaction, node) != camel::graph::NodeKind::Each &&
        kindOf(transaction, node) != camel::graph::NodeKind::Pick) {
        return reads;
    }
    for (uint32_t region : draft.view().regionsOwnedBy(node)) {
        for (gc_node_ref_t read : externalInputsOf(transaction, region)) {
            reads.push_back(read);
        }
    }
    return reads;
}

/// Whether anything `node` runs after is ordered (code with effects): the control input a
/// statement carries, or the sync edge of its block's chain.
bool hasOrdering(const rt::GraphTransaction &transaction, gc_node_ref_t node) {
    const auto &draft = transaction.graph();
    std::unordered_set<gc_node_ref_t> seen{node};
    std::vector<gc_node_ref_t> work{node};
    while (!work.empty()) {
        const gc_node_ref_t current = work.back();
        work.pop_back();
        // The order is written in two kinds while the move onto the sync edge is in progress, and
        // both are the wait a statement carries (docs/design/evaluation/evaluation.cn.md 2).
        // Reading only the control kind would answer "no order" for a statement its block's chain
        // holds, and the GATE that keeps a gradient behind the function's own effects would not be
        // built at all (below, where the gradient's result is waited on).
        if (draft.hasWaits(current)) {
            return true;
        }
        for (auto inputs : {draft.normInputsOf(current), draft.withInputsOf(current)}) {
            for (gc_node_ref_t input : inputs) {
                if (seen.insert(input).second) {
                    work.push_back(input);
                }
            }
        }
    }
    return false;
}

/// Erases the nodes the graph's result does not depend on (backward nodes computing gradients
/// of constants, forward values only the gradient needed not). The live set is the kernel's
/// (`liveNodesOf`): it roots ports, closure nodes, a loop's region ports and each control region's
/// result. A loop filter's test is read from its region rather than through an input of the LOOP,
/// so a walk over the value inputs alone would erase the test and leave the region naming a node
/// the graph does not have.
void pruneUnreachable(rt::GraphTransaction &transaction) {
    auto &draft = transaction.edit();
    const std::vector<gc_node_ref_t> live = rt::liveNodesOf(draft);
    std::vector<bool> liveBits(draft.nodeSlotCount(), false);
    for (gc_node_ref_t id : live) {
        liveBits[id] = true;
    }
    for (gc_node_ref_t id = 0; id < draft.nodeSlotCount(); ++id) {
        if (draft.alive(id) && !liveBits[id]) {
            draft.eraseNode(id);
        }
    }
}

std::vector<Type *> portTypesOf(FunctionType *type) {
    std::vector<Type *> types;
    for (size_t i = 0; i < type->withTypesCount(); ++i) {
        types.push_back(type->withTypeAt(i));
    }
    for (size_t i = 0; i < type->normTypesCount(); ++i) {
        types.push_back(type->normTypeAt(i));
    }
    return types;
}

/// The types of the ports of the graph a reader holds (with ports, then norm ports), read from the
/// port nodes through the graph's read-only face. The function type of a graph does not always
/// describe its ports: a branch arm takes what it reads as with ports under the type `() => T`,
/// and a copy specialized to constant arguments keeps the type of the function it was copied from
/// although the bound parameters are gone. Reading tangent positions off such a type drops
/// gradients without any error.
std::vector<Type *> portTypesOf(const camel::graph::GraphView &view) {
    std::vector<Type *> types;
    for (const camel::graph::PortGroup group :
         {camel::graph::PortGroup::Context, camel::graph::PortGroup::Normal}) {
        for (const camel::graph::NodeRef port : view.ports(group)) {
            // Interned types are shared, and the plan a pullback reserves takes them the way the
            // rest of this transform does: as the same objects, not as owned ones.
            types.push_back(const_cast<Type *>(view.typeOf(port)));
        }
    }
    return types;
}

/// The types of the inputs of a direct call to a graph, in the order the call passes them: the
/// declared `with` arguments, the graph's capture values, then the ordinary arguments.
std::vector<Type *> directCallPortTypesOf(const camel::graph::GraphView &view) {
    std::vector<Type *> types;
    for (const camel::graph::PortGroup group :
         {camel::graph::PortGroup::Context,
          camel::graph::PortGroup::Capture,
          camel::graph::PortGroup::Normal}) {
        for (const camel::graph::NodeRef port : view.ports(group)) {
            types.push_back(const_cast<Type *>(view.typeOf(port)));
        }
    }
    return types;
}

/// Refuse a function value a differentiated region reads as an ordinary value. A function has no
/// tangent type, so its contribution to the derivative would otherwise be dropped silently when
/// the region's pullback is given its ports. Passing the function to a formal parameter that
/// expects a function (and calling it there) is not a read as data: that value is a function
/// throughout. The branch arm and loop body collect what they read from outside themselves here.
void refuseFunctionValuesReadAsData(
    const rt::GraphTransaction &transaction, uint32_t region,
    std::span<const gc_node_ref_t> externals) {
    const auto &draft   = transaction.graph();
    const auto external = [&](gc_node_ref_t id) {
        return std::find(externals.begin(), externals.end(), id) != externals.end();
    };
    const auto readAsData = [&](gc_node_ref_t consumer, bool norm, size_t index) {
        const camel::graph::NodeKind kind = kindOf(transaction, consumer);
        if (kind == camel::graph::NodeKind::Oper) {
            return norm;
        }
        if (kind == camel::graph::NodeKind::Pick) {
            return !isFunctionType(typeOf(transaction, consumer));
        }
        if (kind == camel::graph::NodeKind::Func) {
            GCGraph *const callee = calleeOf(transaction, consumer);
            if (callee == nullptr) {
                return false;
            }
            // A direct call hands the callee's declared `with` arguments, then its captures as
            // trailing context arguments; ordinary arguments land on the ordinary ports.
            const auto withPorts = callee->view().ports(camel::graph::PortGroup::Context);
            const auto captures  = callee->view().ports(camel::graph::PortGroup::Capture);
            const auto normPorts = callee->view().ports(camel::graph::PortGroup::Normal);
            const camel::graph::NodeRef port =
                norm ? (index < normPorts.size() ? normPorts[index] : camel::graph::kNoNode)
                : index < withPorts.size() ? withPorts[index]
                                           : (index - withPorts.size() < captures.size()
                                                  ? captures[index - withPorts.size()]
                                                  : camel::graph::kNoNode);
            // A recursive call's callee graph can be a stub whose ports are not there yet; that is
            // not evidence that the argument is read as a number. Refuse only a formal port that is
            // present and is not a function.
            if (port == camel::graph::kNoNode) {
                return false;
            }
            const Type *const formal = callee->view().typeOf(port);
            return formal != nullptr && !isFunctionType(const_cast<Type *>(formal));
        }
        return false;
    };
    for (gc_node_ref_t id = 0; id < draft.nodeSlotCount(); ++id) {
        if (!draft.alive(id) || !draft.regionWithin(draft.nodeRegion(id), region)) {
            continue;
        }
        for (const bool norm : {true, false}) {
            const auto inputs = norm ? draft.normInputsOf(id) : draft.withInputsOf(id);
            for (size_t index = 0; index < inputs.size(); ++index) {
                const gc_node_ref_t input = inputs[index];
                if (!external(input) || !isFunctionType(typeOf(transaction, input)) ||
                    !readAsData(id, norm, index)) {
                    continue;
                }
                failAt(
                    draft.nodeOrigin(id),
                    "a differentiated region reads a function value as an ordinary value; a "
                    "function has no gradient channel, so its contribution would be dropped "
                    "silently. Read the call's result where a value is wanted, or call the "
                    "function here");
            }
        }
    }
}

std::vector<gc_node_ref_t> portsOf(const rt::GraphTransaction &transaction) {
    const auto &draft                = transaction.graph();
    std::vector<gc_node_ref_t> ports = copyOf(draft.withPorts());
    for (gc_node_ref_t port : draft.normPorts()) {
        ports.push_back(port);
    }
    return ports;
}

bool anyTangent(std::span<Type *const> types) {
    for (Type *t : types) {
        if (machineryTangentTypeOf(t) != nullptr) {
            return true;
        }
    }
    return false;
}

std::string uniqueSuffix() {
    static std::atomic<size_t> next{0};
    return std::format("${}", next.fetch_add(1, std::memory_order_relaxed));
}

// ---------------------------------------------------------------- plans

/// Which ports a plan makes room for: a gradient of an aggregate or array of such values, or of a
/// type the derivative registry describes. An array's tangent is the array of its elements'
/// tangents (design principles 12.1), so a loop carries an array's gradient in a tangent array; an
/// array whose elements have no tangent has none, and a loop that iterates or captures one while
/// it depends on a differentiated value is refused instead (see Backward::run).
bool carriesGradient(Type *type) { return camel::core::carriesGradient(type); }

/// The rule a plan follows for "this port gets a gradient": every type that has a tangent, except
/// in a loop, where only the types a gradient can be carried in do (carriesGradient).
using TangentEligibility = bool (*)(Type *);

bool hasTangentType(Type *type) { return machineryTangentTypeOf(type) != nullptr; }

/// The slots of the pair a differentiated call's forward graph hands back: the value the call's
/// users keep naming, and the closure the gradient runs (design principles 12.1). One name for a
/// contract every reader relies on: it takes the pair apart by these, so that a shape carrying
/// more than the two -- a value the pullback's forward graph hands back for a tape -- makes the
/// compiler find the readers that were left behind. `firstResidualSlot` is where such a slot would
/// start; nothing fills it, so the pair is exactly two slots wide.
struct PairShape {
    static constexpr size_t valueSlot         = 0;
    static constexpr size_t pullbackSlot      = 1;
    static constexpr size_t firstResidualSlot = 2;
};
/// The graphs differentiating one function: its forward graph returning (value, pullback) and
/// the pullback graph, with their types. Tangents are ordered like the function's ports (with
/// ports, then norm ports), skipping ports without a tangent.
struct PullbackPlan {
    rt::GraphId forward  = rt::kInvalidGraphId; // a graph of the group
    rt::GraphId pullback = rt::kInvalidGraphId; // a graph of the group
    std::vector<Type *> portTypes;
    Type *valueType             = nullptr;
    TupleType *tangentsType     = nullptr;
    FunctionType *pullbackType  = nullptr;
    TupleType *forwardValueType = nullptr;
    /// The clause the function being differentiated publishes, when it has one, for the forward
    /// graph to publish in turn (same parameters, same body, so nothing is renumbered). The
    /// pullback does not take it: it publishes `pure`, because the effect skeleton went into the
    /// forward half
    /// (`pureClause`). Kept by value: a plan outlives the draft its source was read from.
    std::optional<sem::ResourceSignature> sourceClause;
    TangentEligibility eligible = hasTangentType;

    /// Position of port `index` in the tangents, or nullopt.
    std::optional<size_t> tangentIndex(size_t index) const {
        if (!eligible(portTypes[index])) {
            return std::nullopt;
        }
        size_t position = 0;
        for (size_t i = 0; i < index; ++i) {
            position += eligible(portTypes[i]) ? 1 : 0;
        }
        return position;
    }
};

/// `pure`: Concrete and touching nothing. The reverse half publishes it (design principles 12.1):
/// the effect skeleton goes into the forward half, and the reverse half only
/// computes the transposed rules over the values the forward recorded, so it has no skeleton of its
/// own. A reverse half that did touch a resource would be refused where a graph's body is compared
/// with the clause its type declares (`effectBeyondDeclaration`), and that refusal -- not a
/// widening of this line -- is the reading to take if such a case is ever met.
sem::ResourceSignature pureClause() {
    sem::ResourceSignature clause;
    clause.mode = sem::ResourceSignature::Mode::Concrete;
    return clause;
}

PullbackPlan makePlanTypes(
    std::vector<Type *> portTypes, Type *valueType, TangentEligibility eligible = hasTangentType,
    const sem::ResourceSignature *clause = nullptr) {
    PullbackPlan plan;
    std::vector<Type *> tangents;
    for (Type *t : portTypes) {
        if (eligible(t)) {
            tangents.push_back(machineryTangentTypeOf(t));
        }
    }
    Type *const dyType = eligible(valueType) ? machineryTangentTypeOf(valueType) : nullptr;
    plan.portTypes     = std::move(portTypes);
    plan.valueType     = valueType;
    plan.eligible      = eligible;
    plan.sourceClause =
        clause != nullptr ? std::optional<sem::ResourceSignature>(*clause) : std::nullopt;
    plan.tangentsType = TupleType::create(std::move(tangents));
    plan.pullbackType =
        FunctionType::create(param_vec_t{}, param_vec_t{{dyType, false}}, plan.tangentsType);
    // What the pullback publishes, and therefore what the function value the forward hands out
    // declares: `pure` (see `pureClause`). A call of a differentiated function is read by walking
    // the pullback's body when its type says nothing, and that body calls the pullbacks of the
    // body's own calls through values whose types said nothing too: the walk then ends in "may
    // touch anything", and two such calls in one region are refused as unordered although neither
    // writes (design principles 3.3: a direct call and a call through a function value read one
    // type).
    plan.pullbackType     = plan.pullbackType->withResources(pureClause());
    std::vector<Type *> pairSlots(PairShape::firstResidualSlot);
    pairSlots[PairShape::valueSlot]    = valueType;
    pairSlots[PairShape::pullbackSlot] = plan.pullbackType;
    plan.forwardValueType              = TupleType::create(std::move(pairSlots));
    return plan;
}

/// A differentiable call in a forward graph: its value, the pullback it returned, and the
/// inputs the pullback's tangents belong to.
struct CallSite {
    gc_node_ref_t pullback = kInvalidNodeRef;
    std::vector<gc_node_ref_t> inputs;
    PullbackPlan plan;
    /// The call whose (value, pullback) pair the site's pullback was projected out of, and the
    /// node that projection makes the call's value: a tape that rebuilds the pullback's closure
    /// supplies the values it captures out of the call.
    gc_node_ref_t call  = kInvalidNodeRef;
    gc_node_ref_t value = kInvalidNodeRef;
    /// A call of a function carrying a custom rule (see rules.h): the rule replaces the pullback.
    ::Function *rule = nullptr;
};

/// The edges a rewrite made without a graph edge: the values a call's pullback returns
/// gradients for must be visited (their own pullbacks run) before the call's value.
std::unordered_map<gc_node_ref_t, std::vector<gc_node_ref_t>>
siteEdges(const std::unordered_map<gc_node_ref_t, CallSite> &sites) {
    std::unordered_map<gc_node_ref_t, std::vector<gc_node_ref_t>> edges;
    for (const auto &[value, site] : sites) {
        edges.emplace(value, site.inputs);
    }
    return edges;
}

/// What a graph being differentiated is to the differentiated function: the reason a function
/// value is not evident in it depends on that.
enum class GraphRole { Differentiated, Callee, BranchArm, LoopBody };

/// Where a graph being differentiated stands.
struct GraphScope {
    GraphRole role = GraphRole::Differentiated;
    /// The functions this graph is inside a branch arm of, after their bodies were brought
    /// into a graph to follow a function value. A call of one of them from here is that
    /// function's recursion: it is not followed again (it would be without end), it stays a
    /// call.
    std::unordered_set<GCGraph *> enclosing;
    /// Set when this graph is (an arm of) a function whose recursive call was left that way.
    std::string recursive;
};

class Engine;

/// What the builder's record says one collection slot of a loop holds: the value a round gives
/// the slot, read as a construction of the round's state values -- each state in its own place,
/// a state the builder kept whole as one part of the construction. `paths[j]` is where the run
/// element's tangent keeps state `j`'s part, the path `addField` walks from the run's last
/// element; a state whose tangent drops a member keeps no place (and a place is asked about it
/// only when its tangent keeps one). `holds` is false when a round gives the slot a value that is
/// not built from the states in their places: the record then says nothing about what the slot
/// holds. The record is the construction (a `FillPayload`), not a comparison of types -- two
/// separately declared float states and a pair of two float values are the same types and not the
/// same value.
struct RunRecord {
    /// Whether the walk found a state's value in the round's row at all: the record says which
    /// states the run holds. A run whose record says nothing is refused where its last round is
    /// read; a run no reader reads (or only the round count) is never refused.
    bool holds = false;
    /// For each state the record matched: where the run element's tangent keeps that state's part
    /// (`paths[j]` empty: the element is that state's value whole). A state the record did not
    /// match holds nothing of the run.
    std::vector<std::vector<size_t>> paths;
    std::vector<bool> matched;
};

/// The two graphs a differentiated loop body needs (design principles 12.1):
///
///   body.fwd  : the body's inputs => (the next state, each residual the body's pullback reads)
///   body.pb   : (the gradient of the next state, the residuals) => the tangents
///
/// The forward loop collects what body.fwd returns after the state, one array per residual; the
/// reverse loop runs body.pb once per round, backward, handing it that round's collected values.
/// The residuals are values, not closures, so the tape is ordinary arrays of the residual types.
/// Built when the loop that uses the body is rewritten, because its caller has to know how many
/// slots the tape has and of what types.
/// The tape plan of an EACH whose body computes: the body pullback (dy and the residual values
/// of one round), and the values that make up the tape one round collects. There is no state:
/// the element is the body's only state-like port.
struct EachBodyPlan {
    PullbackPlan graphs;
    std::string name;
    bool nameComesFromSource = false;
    std::vector<Type *> captureTypes;
    std::vector<gc_node_ref_t> captureValues;
    std::vector<Type *> elementTypes; // the body region's ports
    std::vector<gc_node_ref_t> elementPorts;
    std::vector<Type *> residualTypes;
    std::vector<gc_node_ref_t> residualValues;
    /// captures, then the element ports: the ports of the body pullback.
    std::vector<Type *> portTypes;
    /// The body's result and its tangent: the element value the EACH hands out per round.
    Type *valueType = nullptr;
    Type *dyType    = nullptr;
    /// The tape's element: (value, residuals...), or (value, 1) when there are no residuals.
    Type *tapeElementType = nullptr;
    bool roundCounter     = false;
};

struct LoopBodyPlan {
    PullbackPlan graphs; // forward = body.fwd, pullback = body.pb
    /// The name the two graphs were reserved under (`<body>.tape`), so that the graphs of the
    /// reverse pass are named after the same name; a reserved graph is not a graph yet, and its
    /// own name must not be read before the group encodes it.
    std::string name;
    /// Whether that name traces to a source spelling (`GraphView::nameComesFromSource`). A tape
    /// body is `loop<N>.tape`, which no source wrote, so the name travels with the plan: the
    /// reverse pass's graph is reserved under `name + ".reverse"` and there is no graph to inherit
    /// the answer from -- a reserved graph is not a graph yet.
    bool nameComesFromSource = false;
    std::vector<Type *> captureTypes;  // the body's capture ports (With), in order
    /// The values read from around the body that those ports stand for, in the same order, read
    /// before the body is rewritten: the site passes these, so they have to be the list the ports
    /// were reserved from.
    std::vector<gc_node_ref_t> captureValues;
    std::vector<Type *> stateTypes;    // k, the types of the state
    std::vector<Type *> residualTypes; // r, the values the loop collects each round
    std::vector<Type *> portTypes;     // captures, then states: the ports of the call site
    /// The element type of an iterated array whose gradient the loop sends back (a `for` over
    /// an array that takes part in the gradient). It is one more port of body.pb, after the
    /// captures and the states; null when the loop does not iterate, or when the array cannot
    /// carry a gradient (then the array itself is a site port, see the loop's reverse pass).
    Type *elementType = nullptr; // e
    /// The body's result: the state alone for k = 1, the k-tuple otherwise.
    Type *stateValueType = nullptr;
    /// The tangent of stateValueType: the gradient body.pb is seeded with.
    Type *dyType = nullptr;
    /// The tangents of portTypes, skipping the ports without one (the site's pullback result).
    TupleType *tangentsType = nullptr;
    /// One collection slot per residual. A body whose pullback reads no residual still gets one
    /// slot, collecting a constant 1 per round, so the reverse loop knows how many rounds ran.
    std::vector<Type *> collectionTypes;
    std::vector<Type *> collectionElemTypes;
    /// Slots the builder already gave the loop (an empty-array state appended to in place,
    /// Builder::collectLoopAppends): they come before the tape and are not residuals of this
    /// pullback. The tape is what the reverse pass reads.
    std::vector<Type *> existingCollectionTypes;
    /// Whether this plan adds the run of the states as a collection of its own: a loop whose value
    /// is a stream and whose value has a reader other than the compiler's terminal read. The
    /// builder collects nothing for a stream-delivering loop (Builder::collectLoopAppends), so the
    /// run is the plan's own slot, before the tape; the readers then read a stream over it.
    bool runCollection = false;
    /// The value one round's run entry holds (the loop's value element, which the sequence readers
    /// read) and how many leading states it covers. The carried names are terminal-only and are not
    /// part of a stream's positions, so a run entry is the declared state prefix, not always the
    /// whole state tuple.
    Type *runElementType = nullptr;
    size_t runStateCount = 0;
    std::vector<Type *> existingCollectionElemTypes;
    /// For each slot the builder already gave the loop: the builder's record of what it holds
    /// (the round's value for the slot, read against the round's state values).
    std::vector<RunRecord> existingCollectionRuns;
    std::vector<Type *> tapeCollectionTypes;
    /// For each state with no tangent: whether the value the body gives it depends on an
    /// active port. That is a gradient the loop would drop silently (design principles 12.1),
    /// so the loop is refused when it is rewritten.
    std::vector<bool> stateNextTainted;
    bool roundCounter = false;
};

// ---------------------------------------------------------------- loop rounds

/// What the builder's record says a run holds: the value a round gives the collection slot,
/// walked as a construction of the round's state values in their places. The walk reads the
/// construction the round gives the slot (`FillPayload`: the record the builder left), not the
/// types: a state whose value is the slot's value, or a construction whose parts are the states
/// in order, says what each part is; anything else -- the body's own value, a pair of values the
/// states are not -- leaves the record saying nothing. `paths[j]` is where the run element's
/// tangent keeps state `j`'s part; a state the tangent drops keeps no place, and the walk reads
/// it for the record all the same.
RunRecord runRecordOf(
    rt::GraphTransaction &transaction, gc_node_ref_t row,
    const std::vector<gc_node_ref_t> &roundStates) {
    RunRecord record;
    record.paths.resize(roundStates.size());
    record.matched.assign(roundStates.size(), false);
    Type *const rowType = typeOf(transaction, row);
    if (roundStates.empty() || rowType == nullptr || machineryTangentTypeOf(rowType) == nullptr) {
        return record;
    }
    std::vector<size_t> path;
    const auto walk = [&](const auto &self, gc_node_ref_t node, Type *primal) -> void {
        // A node that is the round's value for a state: the builder handed this state's value
        // itself, and the run element's tangent keeps it where the path walked so far says. The
        // first state not yet placed whose value it is: a value two states share (a `var` the
        // body wrote beside the state it names) is placed once, at the state in front.
        for (size_t j = 0; j < roundStates.size(); ++j) {
            if (!record.matched[j] && roundStates[j] == node) {
                record.paths[j]   = path;
                record.matched[j] = true;
                record.holds      = true;
                return;
            }
        }
        // The round's construction of the value: its parts are the states in their places (a
        // member the tangent drops -- a discrete one -- keeps no step in the path, and the walk
        // descends for the record of the states under it all the same).
        if (const auto fill = transforms::fillPayloadOf(transaction.graph(), node);
            fill.has_value() && fill->fillKind != rt::GCFillKind::Array && isAggregate(primal)) {
            for (size_t k = 0; k < fill->size(); ++k) {
                const size_t slot = fill->slotOf(k);
                Type *const child = aggregateElement(primal, slot);
                if (child == nullptr) {
                    continue;
                }
                const auto place = tangentPositionFor(primal, slot, TangentAudience::Machinery);
                if (place.has_value()) {
                    path.push_back(*place);
                }
                self(self, fill->values[k], child);
                if (place.has_value()) {
                    path.pop_back();
                }
            }
            return;
        }
        // A round whose construction the record reads off in another shape -- a call, a merge, a
        // value the body hands on: the round's values for the states are the members the builder
        // reads off that value, one member read of it per state. The read is the record: the
        // member it names is where the state's part sits in the run element, and the type only
        // says where that member's tangent keeps its place.
        if (!isAggregate(primal)) {
            return;
        }
        for (size_t j = 0; j < roundStates.size(); ++j) {
            if (record.matched[j]) {
                continue;
            }
            const auto read = camel::runtime::memberReadOf(transaction.graph(), roundStates[j]);
            if (!read.has_value() || read->value != node) {
                continue;
            }
            size_t index = read->place;
            if (read->kind == rt::MemberKind::StructKey) {
                const auto field = tt::as_ptr<StructType>(primal)->findField(read->key);
                if (!field.has_value()) {
                    continue;
                }
                index = *field;
            }
            if (index >= aggregateSize(primal)) {
                continue;
            }
            const auto place = tangentPositionFor(primal, index, TangentAudience::Machinery);
            if (!place.has_value()) {
                // The member the tangent drops: the state under it carries no gradient and the
                // seed skips it by its state slot, so it keeps no path.
                record.holds = true;
                continue;
            }
            record.paths[j] = path;
            record.paths[j].push_back(*place);
            record.matched[j] = true;
            record.holds      = true;
        }
    };
    walk(walk, row, rowType);
    return record;
}

// ---------------------------------------------------------------- forward rewrite

/// Rewrites a graph so that each differentiable call also returns its pullback.
class ForwardRewrite {
  public:
    ForwardRewrite(
        Engine &engine, rt::GraphTransaction &transaction, const GraphScope &scope,
        uint32_t part = 0)
        : engine_(engine), transaction_(transaction), scope_(scope), part_(part) {}

    void run();

    /// A loop left alone because its value has no gradient channel: a gradient that reaches what it
    /// reads must be refused, not dropped.
    const std::unordered_set<gc_node_ref_t> &untapedLoops() const { return untaped_; }
    /// An EACH whose body hands out the element itself: its transpose is the identity.
    const std::unordered_set<gc_node_ref_t> &identityEaches() const { return identityEaches_; }

    /// Call sites keyed by the node carrying the call's value.
    const std::unordered_map<gc_node_ref_t, CallSite> &sites() const { return sites_; }

  private:
    /// The graph this rewrite edits: what its transaction hands out. A method that builds asks
    /// the transaction for it, the way a free function binds it at the top of its body.
    auto &draft() const { return transaction_.edit(); }

    /// Whether `node` is a direct member of the region being rewritten. A nested region's nodes
    /// are rewritten when the node that owns it is; an INLINE/BLOCK region is not a graph of its
    /// own (it only records where the code came from), so its nodes belong to the region it is
    /// nested in and are rewritten with it.
    bool member(gc_node_ref_t node) const {
        return regionMember(transaction_, draft().nodeRegion(node), part_);
    }

    // The five readers below ask this rewrite's own graph, so they are members: a free function
    // that took the draft as its first parameter was taking something the object already knows,
    // and every caller passed exactly `draft()`.

    /// Whether `node` reads a version a call handed on: a member read that takes a component past
    /// the callee's value. The read is a call of `:op/access`, whose place is a
    /// `with` argument (a constant the builder put there, `Builder::memberReadNodeOf`).
    bool readsCallVersion(gc_node_ref_t node) const {
        const std::optional<uint32_t> place = operAccessPlaceOf(node);
        return place.has_value() && *place >= 1;
    }

    /// The place a member read takes, when `node` is `:op/access` by a constant place: the
    /// constant the builder linked as the call's `with` argument. nullopt for any other node, for
    /// a read by name, and for a place the program computes.
    std::optional<uint32_t> operAccessPlaceOf(gc_node_ref_t node) const {
        const auto read = camel::runtime::memberReadOf(draft(), node);
        if (!read || read->kind != rt::MemberKind::TupleIndex) {
            return std::nullopt;
        }
        return read->place;
    }

    /// The component a projection of a value reads: the member read by place (`:op/access`, the
    /// URI prelude.cml declares for the read the programme wrote). nullopt for anything else,
    /// including a read by name -- which names a field of a struct and never a component of a
    /// tuple.
    std::optional<uint32_t> projectedComponentOf(gc_node_ref_t user) const {
        return operAccessPlaceOf(user);
    }

    /// The projection of `node`'s value: the access node that takes component `index` of it, or
    /// `kInvalidNodeRef` when nothing projects that component. A call has at most one of them per
    /// component (the builder caches the access node it makes for a call's value).
    gc_node_ref_t componentProjectionOf(gc_node_ref_t node, uint32_t index) const {
        for (gc_node_ref_t user : draft().normUsersOf(node)) {
            const std::optional<uint32_t> component = projectedComponentOf(user);
            if (component && *component == index) {
                return user;
            }
        }
        return kInvalidNodeRef;
    }

    /// What `node` and the gates it passes through wait for, the gated value's own ordering
    /// included. A wait is read in either kind: a node of a `sync` block waits through the sync
    /// edge of the block's chain as well as through the control edge beside it
    /// (docs/design/evaluation/evaluation.cn.md 2).
    ///
    /// Which input a gate forwards is not decided here: `camel::runtime::forwardedInputOf`
    /// (camel/runtime/graph.h) answers it, and this walk asks it once per gate because the waits
    /// of every gate on the chain are collected, not only the last one's.
    std::vector<gc_node_ref_t> orderingOf(gc_node_ref_t node) const {
        std::vector<gc_node_ref_t> ctrl;
        while (true) {
            for (gc_node_ref_t before : draft().waitsToInheritFrom(node)) {
                if (std::find(ctrl.begin(), ctrl.end(), before) == ctrl.end()) {
                    ctrl.push_back(before);
                }
            }
            const gc_node_ref_t forwarded = camel::runtime::forwardedInputOf(draft(), node);
            if (forwarded == kInvalidNodeRef) {
                return ctrl;
            }
            node = forwarded;
        }
    }

    /// A node that stands for another takes the chain place of the one it replaces as well: a
    /// statement of a `sync` block is written after the statement before it through the sync
    /// edge, and a clone or a direct call that keeps only the control edge beside it leaves the
    /// block's chain broken (docs/design/evaluation/evaluation.cn.md 2).
    void takeSyncPlace(gc_node_ref_t from, gc_node_ref_t to) const {
        draft().takeStatementPlace(from, to);
    }

    /// A direct call that stands in for a call of a closure takes the closure value's waits in the
    /// block it stands in, and only those: a closure value made outside a region can wait for an
    /// outer effect, and that wait is the region owner's. Propagating it into the region would
    /// make `appendWait` fall back to an order edge from outside the region (draft.cpp), which a
    /// region forbids. This is the one place the decision is made, for both the static and the
    /// closure call rewrites.
    void inheritBlockWaits(gc_node_ref_t to, gc_node_ref_t closureValue) const {
        const uint32_t region = draft().nodeRegion(to);
        for (gc_node_ref_t before : orderingOf(closureValue)) {
            if (draft().nodeRegion(before) != region) {
                continue;
            }
            (void)draft().appendWait(to, before);
        }
    }

    /// The function a function value is, where the graph itself says so: a constant function, or a
    /// closure built in this graph (a construction over a constant function). Nothing for anything
    /// else (a port, the result of a branch or of a call, an element of a container).
    ///
    /// A bind names a graph; no function value stands for it. A value made only to name the graph
    /// would hold the program it names with a count no one gives back, so the graph itself is the
    /// answer (`value` is null and `closureType` is the layout of the captures the bind fills).
    struct EvidentFunction {
        GCGraph *graph                                  = nullptr;
        const ::Function *value                         = nullptr;
        const camel::core::type::TupleType *closureType = nullptr;
    };

    /// The graph a bind names, taken into the engine's session: the graphs it calls are read from
    /// now on, as they are for a function value `Engine::graphOf` is handed. The program the graph
    /// belongs to is the draft's, and the table its names resolve in is the one a value over that
    /// graph would carry; no function value is made to carry it. Defined after `Engine`.
    GCGraph *takeBindGraph(GCGraph *graph) const;

    /// The graph an evident function names, taken into the engine's session: a value is adopted as
    /// `Engine::graphOf` adopts a function value's graphs, a bind as its graph's program is.
    GCGraph *takeEvident(const EvidentFunction &evident) const;

    EvidentFunction evidentFunction(gc_node_ref_t node) const {
        node = ungated(draft(), node);
        if (!isFunctionType(typeOf(transaction_, node))) {
            return {};
        }
        // A closure built in this graph is a bind: it names the graph, and the graph itself says
        // which function it is.
        if (const auto bound = rt::bindOf(draft(), node); bound.has_value()) {
            const rt::Program *program = draft().program();
            GCGraph *target = program != nullptr ? program->graph(bound->target) : nullptr;
            if (target == nullptr) {
                return {};
            }
            return EvidentFunction{target, nullptr, target->closureTupleType()};
        }
        const auto value = staticValue(transaction_, node);
        auto *function   = value ? fromSlot<::Function *>(*value) : nullptr;
        if (function == nullptr || function->graph() == nullptr) {
            return {};
        }
        return EvidentFunction{function->graph(), function, function->tupleType()};
    }
    /// Brings the functions that function values stand for into this graph, so that the calls
    /// of those values become calls of closures built here (see the definition).
    void followFunctionValues();
    /// Turns a direct call of an `#impl` function into a call of that function's semantic body
    /// (design principles 8.8). The call is one OPER of the kernel, and the kernel is only the
    /// execution; the meaning is the Camel body the tag kept, which names the kernel it
    /// implements. A kernel that is a real primitive operator (a core arithmetic operator, a
    /// tensor kernel) names no body and keeps the derivative rule of its own.
    void expandKernelBodies();
    bool carriesFunctionValue(gc_node_ref_t call) const;
    void rewriteBranch(gc_node_ref_t join);
    void rewriteCall(gc_node_ref_t call);
    /// Calls of function values whose callee is evident in the graph: records custom-rule call
    /// sites, turns calls of capture-free static functions into direct calls (returned), and
    /// differentiates calls of closures (a function with captured values) through the
    /// function's graph with the captures as arguments.
    std::optional<gc_node_ref_t> rewriteIndirectCall(gc_node_ref_t call);
    /// A call of the closure `function` with `captures` (caller nodes, in closure order).
    void rewriteClosureCall(
        gc_node_ref_t call, GCGraph *graph, std::vector<gc_node_ref_t> captures,
        gc_node_ref_t calleeValue);
    /// The function `callee` computes when it applies one of this module's own macros (`grad`,
    /// `with_grad`, and their `has_aux` forms) to a static function, else nullptr. `vjp` is not one
    /// of them: it is a function of `stdlib/vjp.cml`, built out of `jvp`, `split` and `transpose`,
    /// so a call of it inside a differentiated graph has no OPER of this module to resolve and the
    /// pullback it hands out is a value the graph cannot name.
    ::Function *macroCallee(gc_node_ref_t callee);
    /// Makes `node` return `plan`'s (value, pullback) and splits the pair for its users.
    void split(
        gc_node_ref_t node, const PullbackPlan &plan, std::vector<gc_node_ref_t> inputs,
        size_t versions = 0);
    /// What the reverse pass's seed can read of a loop's delivered sequence: whether every reader
    /// of the rounds asks the last round or the round count (`last`, `last_or`, the count), and
    /// whether any reader reads the last round at all -- the two questions the seed at the run's
    /// last round asks (`terminal_readers.h`). A count reader answers from the round count and
    /// places no cotangent on the rounds, and a sequence nobody reads places none either, so
    /// neither gives the seed a last round to read; taking one anyway would read the last element
    /// of a run of no rounds and fault for a gradient nobody asked for.
    struct LoopReaders {
        bool lastRoundOrCount = false; // every reader asks the last round or the round count
        bool readsLastRound   = false; // some reader reads the last round (`last`, `last_or`)
    };
    /// Asks the reader question of every loop this pass rewrites, in the draft before any call is
    /// rewritten (`askLoopReaders`).
    void askLoopReaders();
    /// Gives a LOOP node collection slots for what its body's pullback reads, and records it as a
    /// call site whose pullback is the synthesized reverse loop (design principles 4.3, 12.1).
    void rewriteLoop(gc_node_ref_t loop);
    /// Gives an EACH whose body computes a tape and records the projection of its value as a
    /// call site whose pullback is the synthesized reverse EACH.
    void rewriteEach(gc_node_ref_t each);
    /// Whether a Keep- or Arrived-joined EACH iterates one array or stream that carries a gradient
    /// and reads a differentiated value: no positional gradient rule covers such a space.
    bool filteredOrArrivedOverGradientSpace(gc_node_ref_t each);
    /// Refuses such an EACH by name. `rewriteEach` asks it of a computing body, and `run` asks it
    /// at the identity classification of a body that hands out the element itself: the identity
    /// transpose moves an array's cotangent to the space's own, which a space whose rounds a
    /// filter drops or arrival order renumbers does not keep.
    void refuseFilteredOrArrivedEach(gc_node_ref_t each);
    /// Whether a gradient reaches a value an EACH iterates: some normal input's type carries a
    /// tangent and the input reads a differentiated value. `rewriteEach` asks it of a computing
    /// body and `run` of an identity body, and the shapes neither rule covers are the same.
    bool eachSpaceOverGradient(gc_node_ref_t each);
    /// Whether an EACH iterates exactly one array or stream in array form: the one space its
    /// positional rules (the identity transpose and the tape of a computing body) place rounds on.
    bool walksOneArrayOrStream(gc_node_ref_t each);
    /// An EACH's body region and the two shapes that read it: `EachKey` regions make it keyed, and
    /// a body region whose exit is not `Value` hands out a run. `rewriteEach` and the identity
    /// classification ask the same question of the same node, so the refusal of a computing body
    /// and the refusal of an identity body name the same shape.
    struct EachShape {
        uint32_t bodyRegion = camel::graph::kNoRegion;
        bool keyed          = false;
        bool spreads        = false;
    };
    EachShape eachShapeOf(gc_node_ref_t each);
    /// The refusals of the shapes no positional rule covers, one sentence and one place each.
    /// `rewriteEach` refuses a computing body with them; `run` refuses an identity body of the
    /// same shape, which `eachIsTheElement` admits because the body hands out a port of the
    /// region's own: a keyed EACH's value is a Map with no tangent (and its keys are not the
    /// space), a round that hands out a run flattens the space, and a space of several sequences
    /// is not one array or stream whose element the copy would be.
    void refuseKeyedEach(gc_node_ref_t each);
    void refuseSpreadEach(gc_node_ref_t each);
    void refuseSeveralSequencesEach(gc_node_ref_t each);
    /// Whether a value depends, through the graph's data and control edges, on a port that
    /// carries a tangent. A loop over an array that does not can never need the array's
    /// gradient: nothing differentiated flows into it, so its reverse pass does not carry one
    /// (a loop over a literal array is not made more expensive by arrays having tangents). This
    /// is a structural over-approximation of the backward pass's activity analysis, not that
    /// analysis; over-approximating is always safe.
    bool dependsOnTangentPort(gc_node_ref_t node);
    /// The bookkeeping split needs: the users of `node`'s value read `value` instead, and the
    /// graph's own result is `value` where it was `node`. Shared with rewriteLoop, which makes
    /// the loop's value the state alone (the tapes are not part of what its users see).
    void redirectValue(gc_node_ref_t node, gc_node_ref_t value);
    /// `redirectValue` for a call whose value is the pair followed by the new versions of the
    /// captured variables it wrote: the users that named the callee's value name `pair`, whose
    /// first component is that value, and a user that read one of the versions keeps reading it
    /// on the call, where component k is still version k.
    void redirectCallValue(gc_node_ref_t call, gc_node_ref_t pair, gc_node_ref_t value);
    /// The part of `redirectValue` that moves the graph's own anchors (its result, exit, return,
    /// the regions that ended in the node) and the site records from `node` to `value`.
    void redirectAnchors(gc_node_ref_t node, gc_node_ref_t value);
    /// Points `func` at the forward graph of `plan` and returns the number of new versions of
    /// captured variables the call hands on after its value (0 when it writes none of them).
    size_t retarget(gc_node_ref_t func, const PullbackPlan &plan);

    Engine &engine_;
    rt::GraphTransaction &transaction_;
    const GraphScope &scope_;
    uint32_t part_;
    std::unordered_map<gc_node_ref_t, CallSite> sites_;
    std::unordered_map<gc_node_ref_t, LoopReaders> loopReaders_; // see askLoopReaders
    std::unordered_set<gc_node_ref_t> untaped_;
    std::unordered_set<gc_node_ref_t> identityEaches_;
    std::unordered_set<gc_node_ref_t> reach_; // see dependsOnTangentPort
    /// The draft's mutation count `reach_` was read at (`draft.h`, `mutations`). The rewrite
    /// changes the graph by rewiring edges as well as by adding nodes (`redirectValue`,
    /// `replaceInput`), and a rewired edge leaves the node count -- and the draft's revision,
    /// which moves only on a node added, erased, rewritten in place or on a changed dependency or
    /// region -- where it was. Every mutating call advances `mutations`, so a reading kept across
    /// one is a reading of a graph that may differ from the one it names.
    std::optional<uint64_t> reachMutations_;
    std::deque<mm::RootHandle> roots_;
};

// ---------------------------------------------------------------- backward emission

/// Gradient accumulated for one value. Aggregates (structs, tuples) are kept element by element,
/// so reading one field of a model never materializes gradients for the others.
struct Tangent {
    gc_node_ref_t value = kInvalidNodeRef;
    std::map<size_t, Tangent> elements;
    gc_node_ref_t materialized = kInvalidNodeRef;

    bool empty() const {
        if (value != kInvalidNodeRef) {
            return false;
        }
        for (const auto &[index, element] : elements) {
            if (!element.empty()) {
                return false;
            }
        }
        return true;
    }
};

/// A call of a function value that the gradient has to pass and cannot.
struct Refusal {
    uint64_t origin = 0;
    /// Where the function value the call calls was chosen: the branch that chose it, the
    /// parameter or captured value it came from, the container it was read out of, the value it
    /// was computed from. The report attaches it as related information, because the call alone
    /// does not say how the value got there -- the reason says which of those it is, and this
    /// says where it stands. 0 when the call names the function itself, which is evident where
    /// it is called.
    uint64_t chosen = 0;
    std::string reason;
};

/// Emits the backward pass of a forward graph into a target graph: the forward graph itself
/// (grad of the top-level function), or a separate pullback graph that captures the primal
/// values it reads.
///
/// In the tape mode the pullback takes the residuals as ordinary parameters instead of capturing
/// them, and hands them back in the order it first read them: that is how a loop's body pullback
/// runs over one round's collected values (design principles 12.1).
class Backward final : public VjpBuilder {
  public:
    /// The graph the pass reads, and the one it writes.
    auto &forward() const { return forwardTransaction_.graph(); }
    auto &target() const { return targetTransaction_.edit(); }
    /// `differentiated` are the forward ports whose gradient this pass computes: the parameter
    /// of a `grad`/`with_grad` call, or every port a pullback returns a tangent for. A port that
    /// merely has a tangent (an ordinary tensor argument used as data) is not one, and neither
    /// is anything derived from it: no gradient is being computed there, so nothing can be lost.
    /// `forward` is the graph this pass reads and `target` the one it writes. They are two
    /// transactions even when they are the same graph: the call site that passes one transaction
    /// twice says so, and nothing here has to ask whether reusing one is allowed.
    Backward(
        Engine &engine, rt::GraphTransaction &forward, rt::GraphTransaction &target,
        const std::unordered_map<gc_node_ref_t, CallSite> &sites, const GraphScope &scope,
        std::vector<Refusal> &refusals, std::vector<gc_node_ref_t> differentiated,
        bool residualPorts = false, std::unordered_set<gc_node_ref_t> boundary = {},
        std::unordered_set<gc_node_ref_t> untaped        = {},
        std::unordered_set<gc_node_ref_t> identityEaches = {})
        : engine_(engine), forwardTransaction_(forward), targetTransaction_(target), sites_(sites),
          inPlace_(&forward == &target), scope_(scope), refusals_(refusals),
          differentiated_(differentiated.begin(), differentiated.end()),
          residualPorts_(residualPorts), boundary_(std::move(boundary)),
          untapedLoops_(std::move(untaped)), identityEaches_(std::move(identityEaches)) {}

    /// Target-graph node holding the primal value `primal`.
    gc_node_ref_t ref(gc_node_ref_t primal);

    /// The call site whose pullback `node` is, where the graph projects one out of a call's
    /// (value, pullback) pair.
    const CallSite *siteOfPullback(gc_node_ref_t node);
    /// The closure of a site's pullback, built in the pullback graph out of the values a tape can
    /// supply: the call's arguments and the call's value, in the order the pullback first read
    /// them (`Engine::pullbackCapturePorts`). kInvalidNodeRef when no layout was kept, which
    /// leaves the function value to be carried like any other residual.
    gc_node_ref_t siteClosure(const CallSite *site);

    /// The gradient of the differentiated result. Aggregate results are split element-wise, as
    /// accumulateInto does for every other whole-value gradient — otherwise visitFill, which
    /// distributes elements, would find none and the seed would stop at the result node.
    void seed(gc_node_ref_t primal, gc_node_ref_t gradient) {
        accumulateInto(gradients_[primal], typeOf(forwardTransaction_, primal), gradient, primal);
    }
    /// Propagates gradients through the forward nodes `order` (inputs before users).
    void run(const std::vector<gc_node_ref_t> &order);
    /// Full gradient of a primal value; zero when none reached it.
    gc_node_ref_t gradient(gc_node_ref_t primal);
    /// The gradient `grad`/`with_grad` hands back for the differentiated parameter `primal`: the
    /// same tangent, built with the *user*'s rule (`gradientTypeOf`), so its type is the
    /// parameter's own gradient type. See `materialize` for the two audiences.
    gc_node_ref_t userGradient(gc_node_ref_t primal);

    /// Whether `node` is a value that depends on a differentiated parameter but has no
    /// gradient channel of its own (design principles 12.1). Such a value may be carried as an
    /// aggregate element and read later, but using it as data would drop the parameter's
    /// contribution silently, so the backward pass refuses that use (see run).
    bool tainted(gc_node_ref_t node) const { return tainted_.contains(node); }

    /// Primal nodes captured by the target graph, in closure order, after dropping unused ones.
    std::vector<gc_node_ref_t> finishCaptures();
    /// The primal values the target graph reads, in the order its pullback takes them as
    /// parameters. Only in the tape mode (residualPorts).
    const std::vector<gc_node_ref_t> &residuals() const { return captures_; }

    // VjpBuilder
    Type *nodeType(vjp_node_t node) const override { return typeOf(targetTransaction_, node); }
    std::optional<slot_t> staticValueOf(vjp_node_t node) const override {
        return staticValue(targetTransaction_, node);
    }
    vjp_node_t addStatic(slot_t value, Type *type) override {
        return target().materializeStaticValue(value, type);
    }
    vjp_node_t
    addOper(Type *type, std::string_view uri, std::span<const vjp_node_t> normInputs) override {
        return autodiff::addOper(targetTransaction_, type, uri, normInputs);
    }
    vjp_node_t addOper(
        Type *type, std::string_view uri, std::span<const vjp_node_t> normInputs,
        camel::core::attr::AttrSetId attrs) override {
        const vjp_node_t node = autodiff::addOper(targetTransaction_, type, uri, normInputs);
        if (attrs != camel::core::attr::kNoAttrs) {
            target().setNodeAttrs(node, attrs);
        }
        return node;
    }
    void markFusionGroup(
        camel::core::attr::AttrKey key, std::string_view name,
        std::span<const vjp_node_t> members) override {
        if (key == camel::core::attr::kNoKey || members.empty()) {
            return;
        }
        const camel::core::attr::AttrValueId value = camel::core::attr::symbol(name);
        const camel::core::attr::AttrSetId attrs   = camel::core::attr::single(key, value);
        for (vjp_node_t node : members) {
            target().setNodeAttrs(node, camel::core::attr::unite(target().nodeAttrs(node), attrs));
        }
    }
    vjp_node_t addAccess(vjp_node_t aggregate, size_t index) override {
        return autodiff::addField(
            targetTransaction_,
            typeOf(targetTransaction_, aggregate),
            aggregate,
            index);
    }
    vjp_node_t addBranch(
        Type *type, vjp_node_t condition, size_t armCount,
        const std::function<vjp_node_t(size_t)> &armValue) override {
        if (condition == rt::kInvalidNodeRef || armCount == 0 || type == nullptr) {
            return rt::kInvalidNodeRef;
        }
        auto &draft = target();
        // The condition is a value of the region the branch stands in, not an arm's input: every
        // arm reads the same value, which is what makes the pick agree whichever arm runs. The
        // pick is the branch: an arm that answers no value refuses the whole branch.
        const uint32_t outer = draft.insertRegion();
        return targetTransaction_.pick(
            rt::At{.region = outer},
            condition,
            armCount,
            [&](size_t arm, const rt::At &) -> gc_node_ref_t { return armValue(arm); },
            type);
    }
    std::optional<vjp_node_t> gradientOf(vjp_node_t node) const override;
    void accumulateGradient(vjp_node_t node, vjp_node_t gradient) override;
    bool accumulateMemberGradient(vjp_node_t node, size_t index, vjp_node_t gradient) override;
    bool isActive(vjp_node_t node) const override;

  private:
    std::optional<gc_node_ref_t> primalOf(gc_node_ref_t target) const;
    void accumulate(gc_node_ref_t primal, gc_node_ref_t gradient);
    void accumulateInto(
        Tangent &tangent, Type *primalType, gc_node_ref_t gradient,
        gc_node_ref_t at = kInvalidNodeRef);
    void mergeInto(
        Tangent &tangent, Type *primalType, Tangent &&other, gc_node_ref_t at = kInvalidNodeRef);
    /// Refuses a gradient whose element type is not the differentiated value's (design principles
    /// 12.1). `at` is the forward node whose gradient it is, for a location when no rule is
    /// running.
    void checkGradientType(Type *primalType, gc_node_ref_t gradient, gc_node_ref_t at);
    /// What produced `gradient` (an operator of the derivative rule, a constant, a rule call), for
    /// the message of checkGradientType.
    std::string producerOf(gc_node_ref_t gradient) const;
    /// Builds the gradient of `primal` out of the parts that reached it, for one of the two
    /// audiences `computeGradientType` answers for: the machinery's own tangent, or the gradient
    /// `grad`/`with_grad` hands back (see `gradient` and `userGradient`).
    gc_node_ref_t
    materialize(Tangent &tangent, Type *primalType, gc_node_ref_t primal, TangentAudience audience);
    gc_node_ref_t zero(Type *primalType, gc_node_ref_t primal, TangentAudience audience);
    gc_node_ref_t add(Type *primalType, gc_node_ref_t lhs, gc_node_ref_t rhs);

    void visit(gc_node_ref_t node);
    void visitCallSite(gc_node_ref_t node, const CallSite &site);
    void visitRuleSite(gc_node_ref_t node, const CallSite &site);
    void visitOper(gc_node_ref_t node);
    void visitAccs(gc_node_ref_t node);
    void visitFill(gc_node_ref_t node);
    void visitForward(gc_node_ref_t node, bool convert);
    /// Refuses `node` when it is a Map or a Set of differentiable values built from an
    /// active value.
    void refuseActiveCollection(gc_node_ref_t node, Type *type);
    /// Refuses `node` when it is an enum built from an active value (see refuseActiveEnum).
    void refuseActiveEnum(gc_node_ref_t node, Type *type);
    /// Refuses `node` when one of its inputs is active: `what` is the place a gradient cannot
    /// pass through, and `remedy` says what to do instead.
    void refuseWhenActive(gc_node_ref_t node, Type *type, const char *what, const char *remedy);
    camel::core::OperId operId(gc_node_ref_t node) const;
    /// Why the gradient cannot pass the call `call` (a CALL, or a FUNC left alone).
    std::string refusalReason(gc_node_ref_t call) const;
    /// Why the function the value `function` is is not known here.
    std::string whyNotEvident(gc_node_ref_t function) const;
    /// An input of `call` (for a closure call, a captured value as well) that is a function
    /// value carrying an active value, or kInvalidNodeRef.
    gc_node_ref_t activeFunctionInput(gc_node_ref_t call) const;
    /// The node the function a refused `call` calls was chosen at, or kInvalidNodeRef when the
    /// call names it: the same choice refusalReason's words describe, as a place.
    gc_node_ref_t chosenFunction(gc_node_ref_t call) const;
    void reportRefusals(const std::vector<gc_node_ref_t> &order);

    Engine &engine_; // the `#impl` bodies this pass must not confuse with their kernels
    rt::GraphTransaction &forwardTransaction_;
    rt::GraphTransaction &targetTransaction_;
    const std::unordered_map<gc_node_ref_t, CallSite> &sites_;
    const bool inPlace_;
    const GraphScope &scope_;
    std::vector<Refusal> &refusals_;
    std::vector<gc_node_ref_t> refused_;
    std::unordered_set<gc_node_ref_t> primals_;
    /// The ports whose gradient this pass computes; activity starts here, not at every port
    /// that happens to have a tangent.
    std::unordered_set<gc_node_ref_t> differentiated_;
    std::unordered_set<gc_node_ref_t> active_;
    /// Values that depend on a differentiated parameter but have no tangent of their own: the
    /// contribution of that parameter cannot be carried through them (design principles 12.1).
    std::unordered_set<gc_node_ref_t> tainted_;
    mutable std::unordered_map<gc_node_ref_t, Tangent> gradients_;
    /// How many gradient contributions each primal value has received. A rule that is given an
    /// active value through a `with` parameter must add one to it (visitOper checks the count
    /// after the rule runs); without the count, a rule that forgot the value would leave the
    /// gradient silently absent.
    std::unordered_map<gc_node_ref_t, uint64_t> contributions_;
    std::unordered_map<gc_node_ref_t, gc_node_ref_t> toTarget_;
    std::unordered_map<gc_node_ref_t, gc_node_ref_t> toPrimal_;
    std::vector<gc_node_ref_t> captures_;
    /// The target graph takes its residuals as parameters instead of capturing them.
    const bool residualPorts_;
    /// Values of a region being differentiated that the region reads but does not compute
    /// (its state and the values around it): they start activity and their gradient stops at
    /// them, so they are never visited.
    std::unordered_set<gc_node_ref_t> boundary_;
    /// Loops whose value has no gradient channel and that were therefore left alone.
    std::unordered_set<gc_node_ref_t> untapedLoops_;
    std::unordered_set<gc_node_ref_t> identityEaches_;
    /// The forward node whose rule is producing gradients right now (an operator's rule or a
    /// custom rule call), for the location of a refused accumulation; kInvalidNodeRef outside.
    gc_node_ref_t producing_ = kInvalidNodeRef;
    /// The pullback projection of each call site, read the first time a function value has to be
    /// materialized: the sites are keyed by the call's value, and a tape asks by the projection.
    std::unordered_map<gc_node_ref_t, const CallSite *> pullbackSites_;
    bool pullbackSitesBuilt_ = false;
};

// ---------------------------------------------------------------- engine

class Engine {
  public:
    Engine(
        const camel::core::context::context_ptr_t &context, rt::GraphDraftGroup &base,
        GCGraph *function)
        : context_(context), base_(base), function_(function), group_(context, base.program()),
          inlining_(context, base.program(), function), outerSource_(currentSource) {
        currentSource = context ? context->sourceContext() : nullptr;
    }
    ~Engine() { currentSource = outerSource_; }

    GCGraph *gradient(GCGraph *function, bool withValue, bool hasAux);
    /// The tape plan of an EACH whose body computes; built once per (draft, node).
    EachBodyPlan &eachBodyPlanFor(rt::GraphTransaction &transaction, gc_node_ref_t each);

    /// The gradient of a function that declares its own derivative (`#vjp(rule)`): the derived
    /// graph calls the rule instead of differentiating the body (see the definition).
    GCGraph *gradientFromRule(
        GCGraph *function, ::Function *rule, const GradientSignature &signature, bool withValue,
        bool hasAux);
    /// Reserves, defines and encodes a derived graph: what both ways of deriving a function -- its
    /// body and its rule -- end with.
    GCGraph *publishGradient(GCGraph *function, std::unique_ptr<rt::GraphTransaction> transaction);

    /// The origin of the call being differentiated, recorded so that the pullback reserved for it
    /// can name a position: a pullback's nodes are made here rather than parsed, so none of them
    /// carries an origin of its own, and the call is the one place a refusal inside the graph can
    /// point at.
    void noteCallOrigin(camel::source::origin_id_t origin) { callOrigin_ = origin; }
    const camel::core::context::context_ptr_t &context() const { return context_; }
    /// The program the differentiated function belongs to: the base group's, the one over the
    /// function value's graph and table.
    const rt::Program *program() const { return base_.program(); }
    GCGraph *function() const { return function_; }

    /// The session the inlining helpers of the runtime layer work in. Nothing is committed
    /// through it: it only holds the lifted copies of closure graphs they make on the way.
    rt::RuntimeGraphDraftSession &inlining() { return inlining_; }
    /// The graph of a function value, which may have been made in another program (the
    /// gradient a nested grad built): the graphs it calls are read from now on.
    GCGraph *graphOf(const ::Function *function) {
        inlining_.adoptFunction(*function);
        return function->graph();
    }
    /// The graphs a value over `graph` reaches named by a bind: the graph and the table its names
    /// resolve in, taken in as `graphOf` takes a function value's graphs. No function value stands
    /// for the bind; the pair names the closure the adoption reads.
    void adoptGraph(GCGraph *graph, const camel::runtime::EnvTable *table) {
        inlining_.adoptClosure(graph, table);
    }
    /// Whether one more call may be brought into a graph to follow a function value. The bound
    /// is on the whole transformation, so following ends for a recursion that passes on
    /// function values without end.
    bool mayFollow() {
        if (followed_ >= kMaxFollowedCalls) {
            return false;
        }
        ++followed_;
        return true;
    }
    bool followingExhausted() const { return followed_ >= kMaxFollowedCalls; }
    static constexpr size_t kMaxFollowedCalls = 256;

    /// The semantic bodies of the program's `#impl` functions by the kernel URI they implement
    /// (see the definition for what names the kernel and what two bodies on one kernel mean).
    /// ForwardRewrite expands a call of the function into a call of its body from this, and the
    /// reverse pass refuses an OPER of such a kernel that reached it unexpanded.
    const std::unordered_map<std::string, std::vector<GCGraph *>> &implBodiesByKernel();
    const std::unordered_set<std::string> &implBodyKernelUris();

    /// The plan differentiating calls of `callee` (memoized; recursion reuses the plan).
    const PullbackPlan &planFor(GCGraph *callee);
    /// A plan for a synthesized graph (a branch arm) with the given types.
    PullbackPlan planForDraft(
        std::unique_ptr<rt::GraphTransaction> source, const std::string &name,
        const PullbackPlan &types, GraphScope scope);

    /// The functions whose bodies, brought into an arm region, the arm came with. The key is the
    /// transaction that owns the draft, not the draft: a draft is reached through its owner, so
    /// naming the storage here would make this bookkeeping depend on where the storage lives.
    const std::unordered_set<GCGraph *> &
    ownersOf(const rt::GraphTransaction *transaction, uint32_t region) const {
        static const std::unordered_set<GCGraph *> none;
        auto it = regionOwners_.find({transaction, region});
        return it == regionOwners_.end() ? none : it->second;
    }
    void noteArmOwner(const rt::GraphTransaction *transaction, uint32_t region, GCGraph *owner) {
        regionOwners_[{transaction, region}].insert(owner);
    }
    void noteArmOwner(GCGraph *arm, GCGraph *owner) { armOwners_[arm].insert(owner); }
    const std::unordered_set<GCGraph *> &ownersOf(GCGraph *arm) const {
        static const std::unordered_set<GCGraph *> none;
        auto it = armOwners_.find(arm);
        return it == armOwners_.end() ? none : it->second;
    }
    /// `function` called itself from one of its own arms while it was being followed.
    void noteRecursion(GCGraph *function) { recursions_.insert(function); }
    /// Whether `function` called itself from one of its own arms (see noteRecursion).
    bool isRecursive(GCGraph *function) const { return recursions_.contains(function); }
    /// The plan for calls of a closure over `graph`: the graph with its captured values turned
    /// into trailing norm ports (memoized, so two calls of one lambda share the derivative).
    const PullbackPlan &planForClosure(GCGraph *graph);
    /// The tape plan of a loop `body` region (memoized by the draft and the loop node). Built at
    /// once, not left pending: the loop's caller needs the shape of the tape to rewrite its node.
    /// `stateCount` and `iterates` are what the LOOP node says the body's ports are;
    /// `arrayGradient` says whether the reverse pass also carries the iterated array's gradient
    /// (so the body pullback takes the element as one more port).
    const LoopBodyPlan &loopBodyPlanFor(
        rt::GraphTransaction &transaction, gc_node_ref_t loop, size_t stateCount, bool iterates,
        bool arrayGradient, bool runCollection, Type *deliveredElementType);
    /// The group of graphs this transformation adds to the program.
    rt::GraphDraftGroup &group() { return group_; }
    /// Where the forward graph of the pullback `graph` holds the values that pullback captures, in
    /// the order the closure carries them (see pullbackCapturePorts_); null when no plan recorded
    /// them. A tape that cannot carry the closure rebuilds it from these (design principles 12.1).
    const std::vector<size_t> *pullbackCapturePorts(rt::GraphId graph) const {
        const auto it = pullbackCapturePorts_.find(graph);
        return it == pullbackCapturePorts_.end() ? nullptr : &it->second;
    }
    /// The refusals collected so far: a region differentiated in place reports its own.
    std::vector<Refusal> &refusals() { return refusals_; }
    /// Reserves a pullback graph for a region differentiated in place (its forward is the
    /// region itself).
    PullbackPlan reserveRegionPullback(
        const std::string &name, const PullbackPlan &types, bool nameComesFromSource) {
        return reservePullback(name, types, nameComesFromSource);
    }

  private:
    struct Pending {
        PullbackPlan plan;
        std::unique_ptr<rt::GraphTransaction> source;
        GraphScope scope;
        GCGraph *graph = nullptr; // the function this is the graph of, for a callee
    };
    [[noreturn]] void refuse();

    PullbackPlan
    reserve(const std::string &name, const PullbackPlan &types, bool nameComesFromSource);
    /// A plan whose only graph is the pullback (a region's forward is the region itself).
    PullbackPlan
    reservePullback(const std::string &name, const PullbackPlan &types, bool nameComesFromSource);
    void build(Pending &pending);
    LoopBodyPlan buildLoopBody(
        rt::GraphTransaction &transaction, gc_node_ref_t loop, size_t stateCount, bool iterates,
        bool arrayGradient, bool runCollection, Type *deliveredElementType);
    EachBodyPlan buildEachBody(rt::GraphTransaction &transaction, gc_node_ref_t each);

    camel::core::context::context_ptr_t context_;
    /// The draft group the differentiated function's value was opened over: its program and table
    /// are what the gradient is made over and the base the facts reader reads, and the function's
    /// graph is where the gradient is written. A reader question about a loop's rounds is asked in
    /// the graph the loop is in: the graph the rewrite's draft was decoded from (a callee's or a
    /// closure's for a derivative built for a call of it), or this function's graph when the draft
    /// was not decoded from one.
    rt::GraphDraftGroup &base_;
    GCGraph *function_;
    rt::GraphDraftGroup group_;
    std::unordered_map<GCGraph *, PullbackPlan> plans_;
    std::unordered_map<GCGraph *, PullbackPlan> closurePlans_;
    /// The values a pullback captures, by where the forward graph holds them: the position of one
    /// of its ports, or `kCapturedValue` for the function's own value. This is the order the
    /// closure the forward graph builds carries them in -- the order the pullback first read them
    /// -- and it is what a tape, which cannot carry that closure, has to supply again in the same
    /// order (design principles 12.1). The pullback graph's own `closureType` is the
    /// types of the same slots, in the same order.
    std::unordered_map<rt::GraphId, std::vector<size_t>> pullbackCapturePorts_;
    std::map<std::pair<const rt::GraphTransaction *, gc_node_ref_t>, LoopBodyPlan> loopBodyPlans_;
    std::set<std::pair<const rt::GraphTransaction *, gc_node_ref_t>> loopBodiesBeingBuilt_;
    std::map<std::pair<const rt::GraphTransaction *, gc_node_ref_t>, EachBodyPlan> eachBodyPlans_;
    std::deque<Pending> pending_;
    rt::RuntimeGraphDraftSession inlining_;
    size_t followed_ = 0;
    std::unordered_map<GCGraph *, std::unordered_set<GCGraph *>> armOwners_;
    std::map<std::pair<const rt::GraphTransaction *, uint32_t>, std::unordered_set<GCGraph *>>
        regionOwners_;
    std::unordered_set<GCGraph *> recursions_;
    std::vector<Refusal> refusals_;
    // The semantic bodies of the program's `#impl` functions (see implBodiesByKernel), read
    // once: the whole transformation asks for them, the forward rewrite to expand a call into
    // the body and the reverse pass to refuse a kernel OPER that reached it unexpanded.
    std::unordered_map<std::string, std::vector<GCGraph *>> implBodies_;
    std::unordered_set<std::string> implKernelUris_;
    bool implBodiesBuilt_     = false;
    bool implKernelUrisBuilt_ = false;
    camel::source::source_context_ptr_t outerSource_;
    /// The origin the pullback reserved for the call the reverse pass is at is reported at, and
    /// the fallback for a reserve made outside a call (see noteCallOrigin).
    camel::source::origin_id_t callOrigin_ = camel::source::kInvalidOriginId;
    camel::source::origin_id_t reportOrigin() const {
        if (callOrigin_ != camel::source::kInvalidOriginId) {
            return callOrigin_;
        }
        return currentSource ? currentSource->currentRuntimeOrigin()
                             : camel::source::kInvalidOriginId;
    }
    /// The origin each reserved pullback is reported at: the node that was running when the
    /// pullback was reserved -- the call that asked for the derivative. A pullback's nodes are
    /// made here rather than parsed, so none of them carries an origin of its own, and this is the
    /// one place a refusal inside the graph can point at.
    std::vector<std::pair<rt::GraphId, camel::source::origin_id_t>> pullbackOrigins_;
};

// ---------------------------------------------------------------- forward rewrite impl

// A function value is followed to the function it stands for by bringing the code between the
// two into this graph: the body of a function that receives an evident function value (as an
// argument or as a captured value), and the body of a function that returns a function value.
// Afterwards a call of such a value is a call of a closure built in this graph, which
// rewriteIndirectCall differentiates; a value that is still not evident (it is chosen by a
// branch, read from a container, a parameter of the differentiated function) is refused at
// its call as before. Inlining is std::cxx::inline's own (camel/passes/opt/inline.h), so the order
// and the effects of the inlined body are kept by the same code as everywhere else.
//
// Bounded: only calls that carry function values are inlined, and a branch arm is never
// inlined: it is a graph of its own, differentiated on its own (rewriteBranch), which knows
// the functions whose bodies it came with (GraphScope::enclosing). A call of one of those from
// inside the arm is the recursion of that function and is left a call, so a recursive function
// is followed into once. Besides, the transformation as a whole follows at most
// Engine::kMaxFollowedCalls calls.
void ForwardRewrite::followFunctionValues() {
    std::unordered_set<gc_node_ref_t> left; // calls that could not be inlined
    bool changed = true;
    while (changed) {
        changed = false;
        std::unordered_set<gc_node_ref_t> arms;
        for (gc_node_ref_t id = 0; id < draft().nodeSlotCount(); ++id) {
            if (draft().alive(id) && member(id) && draft().view().isBranchValue(id)) {
                const auto armResults = draft().view().armResultsOf(id);
                arms.insert(armResults.begin(), armResults.end());
            }
        }
        for (gc_node_ref_t id = 0; id < draft().nodeSlotCount(); ++id) {
            if (!draft().alive(id) || !member(id) || left.contains(id) || arms.contains(id)) {
                continue;
            }
            const camel::graph::NodeKind kind = kindOf(transaction_, id);
            if ((kind != camel::graph::NodeKind::Func && kind != camel::graph::NodeKind::Call) ||
                !carriesFunctionValue(id)) {
                continue;
            }
            // The function whose body would come in (for a closure, the function it closes).
            GCGraph *const function =
                kind == camel::graph::NodeKind::Func
                    ? calleeOf(transaction_, id)
                    : takeEvident(evidentFunction(draft().withInputsOf(id).front()));
            if (scope_.enclosing.contains(function)) {
                engine_.noteRecursion(function);
                left.insert(id);
                continue;
            }
            if (!engine_.mayFollow()) {
                return;
            }
            const auto armGraphs = [&] {
                std::unordered_set<GCGraph *> graphs;
                for (gc_node_ref_t join = 0; join < draft().nodeSlotCount(); ++join) {
                    if (draft().alive(join) && draft().view().isBranchValue(join)) {
                        for (gc_node_ref_t arm : draft().view().armResultsOf(join)) {
                            if (kindOf(transaction_, arm) == camel::graph::NodeKind::Func) {
                                graphs.insert(calleeOf(transaction_, arm));
                            }
                        }
                    }
                }
                return graphs;
            };
            const auto armsBefore = armGraphs();
            // A closure call first becomes a direct call of the closure's graph with the
            // captured values as arguments. Should the inlining then fail, that direct call
            // is an ordinary call and is differentiated as one.
            const uint32_t savedRegion = draft().insertRegion();
            if (part_ != 0) {
                draft().setInsertRegion(part_);
            }
            const auto restoreRegion = [&] {
                if (part_ != 0) {
                    draft().setInsertRegion(savedRegion);
                }
            };
            if (kind == camel::graph::NodeKind::Call &&
                !rt::devirtualizeStaticCallInDraft(engine_.inlining(), transaction_, id, true)) {
                restoreRegion();
                left.insert(id);
                continue;
            }
            if (camel::passes::opt::inlineCallInOrder(engine_.inlining(), transaction_, id)) {
                changed = true;
                for (auto *arm : armGraphs()) {
                    if (!armsBefore.contains(arm)) {
                        engine_.noteArmOwner(arm, function);
                    }
                }
                // The body came into this region; a function it calls from here that calls
                // itself is this function's recursion.
                if (part_ != 0 && draft().region(part_).kind == rt::GCRegionKind::Arm) {
                    engine_.noteArmOwner(&transaction_, part_, function);
                }
            } else {
                left.insert(id);
            }
            restoreRegion();
        }
    }
}

GCGraph *ForwardRewrite::takeBindGraph(GCGraph *graph) const {
    if (graph == nullptr) {
        return nullptr;
    }
    const rt::Program *program = draft().program();
    if (program == nullptr) {
        return graph;
    }
    // The table a value over the graph would carry (what `functionOfGraph` gave the value it
    // made, before no value is made): the table of the graph that holds it.
    engine_.adoptGraph(graph, camel::runtime::holderTableOf(*program, graph));
    return graph;
}

GCGraph *ForwardRewrite::takeEvident(const EvidentFunction &evident) const {
    if (evident.value != nullptr) {
        return engine_.graphOf(evident.value);
    }
    return takeBindGraph(evident.graph);
}

/// Whether a call (FUNC, or CALL of an evident function) passes an evident function value to
/// its callee, as an argument or a captured value, or gets a function value back from it.
bool ForwardRewrite::carriesFunctionValue(gc_node_ref_t call) const {
    const auto evident = [&](gc_node_ref_t node) { return evidentFunction(node).graph != nullptr; };
    // A macro, and a function with a derivative rule of its own, are not differentiated
    // through their bodies.
    const auto opaque = [this](const auto *graph) {
        return graph == nullptr || graph->isMacro() || hasRule(draft().program(), graph);
    };
    GCGraph *graph  = nullptr;
    auto withInputs = draft().withInputsOf(call);
    if (kindOf(transaction_, call) == camel::graph::NodeKind::Func) {
        graph = calleeOf(transaction_, call);
        if (opaque(graph)) {
            return false;
        }
    } else {
        if (withInputs.empty()) {
            return false;
        }
        const EvidentFunction function = evidentFunction(withInputs.front());
        if (function.graph == nullptr || opaque(function.graph)) {
            return false;
        }
        graph = takeEvident(function);
        // Captured values: those the function value holds, and those filled in here.
        if (const auto *held = function.closureType) {
            for (size_t i = 0; i < held->size(); ++i) {
                if (isFunctionType(held->typeAt(i))) {
                    return true;
                }
            }
        }
        const gc_node_ref_t closure = ungated(draft(), withInputs.front());
        if (transforms::fillPayloadOf(draft(), closure).has_value() &&
            std::ranges::any_of(draft().withInputsOf(closure), evident)) {
            return true;
        }
        withInputs = withInputs.subspan(1);
    }
    return isFunctionType(graph->funcType()->exitType()) ||
           std::ranges::any_of(withInputs, evident) ||
           std::ranges::any_of(draft().normInputsOf(call), evident);
}

/// The semantic bodies of the program's `#impl` functions, by the kernel URI a direct call of
/// the function is compiled to. The body graph is kept in the program for exactly this
/// (design principles 8.8: "the tag leaves expansion to autodiff, fusion, export and rules as
/// they need it"), and it names its kernel, so a call site that only shows the kernel OPER can
/// still reach the meaning. Two bodies may name one kernel; expandKernelBodies tells what is
/// done then.
const std::unordered_map<std::string, std::vector<GCGraph *>> &Engine::implBodiesByKernel() {
    if (implBodiesBuilt_) {
        return implBodies_;
    }
    implBodiesBuilt_           = true;
    const rt::Program *program = &inlining_.work();
    // A body that is built on its own kernel (the scalar `exp` at `float` is `T(exp_kernel(x))`,
    // and the kernel of that instance is the very `math:exp_d` the body calls) has no meaning
    // beyond the atom: the kernel is the primitive operator there, and keeps its rule. Expanding
    // such a call would expand the body's own call again.
    // The body is read through its view: the nodes it has (`nodes()`, which skips the places that
    // are not nodes -- a merge, a placeholder, a tombstone), the kind of each, and the operator it
    // names. Every question here is one the view answers, and the places it skips cannot be an
    // OPER node (a merge is a merge point, a tombstone is not a node), so the set of nodes this
    // predicate can answer for is the same one the numbering walk asked about.
    const auto callsItsKernel = [](const camel::graph::GraphView &body, const std::string &uri) {
        for (const camel::graph::NodeRef id : body.nodes()) {
            if (body.kindOf(id) != camel::graph::NodeKind::Oper) {
                continue;
            }
            // The URI of an OPER node is its operator id's, read out of the table that stores it
            // once per operator (`GCOperBody::uri()` asks the same table).
            if (camel::core::OperatorTable::instance().uri(body.operatorOf(id)) == uri) {
                return true;
            }
        }
        return false;
    };
    for (auto *body : program->implBodies()) {
        const std::string &uri = body->implKernelUri();
        if (!uri.empty() && !callsItsKernel(body->view(), uri)) {
            implBodies_[uri].push_back(body);
        }
    }
    return implBodies_;
}

/// The kernel URIs of those bodies, for a place that only has the OPER's URI in hand.
const std::unordered_set<std::string> &Engine::implBodyKernelUris() {
    if (!implKernelUrisBuilt_) {
        implKernelUrisBuilt_ = true;
        for (const auto &[uri, bodies] : implBodiesByKernel()) {
            implKernelUris_.insert(uri);
        }
    }
    return implKernelUris_;
}

/// A direct call of an `#impl` function is one OPER of its kernel, and the kernel carries no
/// meaning (design principles 8.8: the body is the semantics and the kernel is the execution).
/// This turns each such OPER into a direct call of the body, which the ordinary call machinery
/// then differentiates like any other call of a Camel function; the kernel's registered
/// derivative rule is never consulted for it. A kernel that is a real primitive operator
/// (`:op/add_d`, a tensor kernel) implements no Camel body and keeps its rule.
void ForwardRewrite::expandKernelBodies() {
    const auto &bodies = engine_.implBodiesByKernel();
    if (bodies.empty()) {
        return;
    }
    for (gc_node_ref_t id = 0; id < draft().nodeSlotCount(); ++id) {
        if (!draft().alive(id) || !member(id) ||
            kindOf(transaction_, id) != camel::graph::NodeKind::Oper) {
            continue;
        }
        const auto payload = draft().payloadOf(id);
        const auto *body   = reinterpret_cast<const rt::GCOperBody *>(payload.data());
        const auto found   = bodies.find(std::string(body->uri()));
        if (found == bodies.end()) {
            continue;
        }
        auto *const semantic = found->second.front();
        if (found->second.size() > 1) {
            // Two `#impl` functions of the program name this one kernel, and a call site shows
            // only the kernel: which of their bodies the call means is not in the graph. Taking
            // one would be a semantic choice this pass may not make, and taking the kernel's
            // own rule is what design principles 8.8 forbids. Stop and name both functions.
            std::string named;
            for (auto *implementing : found->second) {
                named += named.empty() ? "" : ", ";
                named += "'" + implementing->name() + "'";
            }
            failAt(
                draft().nodeOrigin(id),
                std::format(
                    "the call of an '#impl' function is one OPER of the '{}' kernel, and {} "
                    "semantic bodies of this program implement that kernel ({}); which one the "
                    "call means is not in the graph. A kernel implements one function: give the "
                    "functions different kernels{}",
                    body->uri(),
                    found->second.size(),
                    named,
                    whereIs(draft().nodeOrigin(id))));
        }
        const std::vector<gc_node_ref_t> withInputs = copyOf(draft().withInputsOf(id));
        const std::vector<gc_node_ref_t> normInputs = copyOf(draft().normInputsOf(id));
        const auto portTypes                        = portTypesOf(semantic->view());
        if (withInputs.size() + normInputs.size() != portTypes.size()) {
            // Not reachable through `#impl` today: the builder compares the kernel's signature
            // with the function's, `with` and ordinary parameters apart
            // (SemanticDiag::ImplSignatureMismatch). Kept because this is the one place that
            // builds a call of the body out of the OPER's own inputs, and a call built from the
            // wrong argument list would be a wrong number: name the call instead.
            failAt(
                draft().nodeOrigin(id),
                std::format(
                    "the '{}' kernel of an '#impl' function is called with {} argument(s), but "
                    "the semantic body of that function has {} port(s): the kernel does not "
                    "implement the body's signature (design principles 8.8){}",
                    body->uri(),
                    withInputs.size() + normInputs.size(),
                    portTypes.size(),
                    whereIs(draft().nodeOrigin(id))));
        }
        const uint32_t savedInsert = draft().insertRegion();
        if (part_ != 0) {
            draft().setInsertRegion(part_);
        }
        // A direct call of the body: the with-inputs of the OPER are the with-arguments of the
        // function and its ordinary inputs the ordinary ones, which is the order the body's
        // ports are in (with ports, then norm ports). The node is a call, so its value is the
        // body's lowered exit, not the function value. A caller that reads the call before
        // rewriteCall (a branch arm collecting the values it reads from outside, for one) must
        // see the value a tangent belongs to; a function type has none. The ordinary call
        // builder types a call the same way (`DraftGraphBuilder::addFuncNode`).
        Type *const callType       = semantic->funcType()->loweredExitType();
        const gc_node_ref_t direct = draft().addFuncNode(semantic->id(), callType, 0, 0);
        draft().setNodeOrigin(direct, draft().nodeOrigin(id));
        draft().setWithInputs(direct, withInputs);
        draft().setNormInputs(direct, normInputs);
        takeSyncPlace(id, direct);
        draft().replaceAllValueUses(id, direct);
        if (draft().outputNode() == id) {
            draft().setOutputNode(direct);
        }
        if (draft().exitNode() == id) {
            draft().setExitNode(direct);
        }
        if (draft().returnNode() == id) {
            draft().setReturnNode(direct, draft().returnKind());
        }
        for (uint32_t r = 0; r < draft().regionCount(); ++r) {
            if (draft().region(r).result == id) {
                draft().setRegionResult(r, direct);
            }
        }
        draft().eraseNode(id);
        if (part_ != 0) {
            draft().setInsertRegion(savedInsert);
        }
    }
    // The rewritten calls are left for the ordinary rewrite pass: the node scan of run() finds
    // them as FUNC nodes and rewriteCall records them as call sites there, exactly as it does
    // for a direct call of a function the program always had.
}

/// The reader question of the reverse pass's seed, asked once for each loop of this pass's part:
/// in the draft, which is the graph the loops and their readers are in -- the loop may have come
/// into the draft with an inlined function value, whose readers are the draft's and not the
/// decoded graph's -- after the calls that carry a function value are inlined (so a reader a
/// closure reads is a reader of this draft) and before any call is rewritten (a rewritten call
/// names the forward half this derivation built, which is not the function whose
/// `core.sequenceUse` the program's facts state). The facts are scoped from the graph the draft
/// was decoded from, or from the function being derived: those are the graphs whose callee edges
/// reach the reader functions. Without either graph the question cannot be asked, and the loop
/// is refused where its last round would be read.
void ForwardRewrite::askLoopReaders() {
    const GCGraph *factsRoot =
        draft().baseGraph() != nullptr ? draft().baseGraph() : engine_.function();
    std::optional<rt::terminal_readers_detail::SequenceFactReader> facts;
    if (factsRoot != nullptr) {
        facts.emplace(factsRoot, engine_.program(), &engine_.context()->factsStore());
    }
    const rt::DraftGateReader readers{&draft()};
    const auto calleeOf =
        [&draft = draft()](const rt::DraftGateReader &, gc_node_ref_t call) -> const GCGraph * {
        return draft.calleeGraphOf(call);
    };
    for (gc_node_ref_t loop = 0; loop < draft().nodeSlotCount(); ++loop) {
        if (!draft().alive(loop) || !member(loop) ||
            kindOf(transaction_, loop) != camel::graph::NodeKind::Loop) {
            continue;
        }
        LoopReaders answer;
        if (facts) {
            answer.lastRoundOrCount =
                rt::terminal_readers_detail::loopDeliveredSequenceAsksLastOrCountWith(
                    readers,
                    calleeOf,
                    *facts,
                    loop);
            answer.readsLastRound =
                rt::terminal_readers_detail::loopDeliveredSequenceIsReadAtLastWith(
                    readers,
                    calleeOf,
                    *facts,
                    loop);
        }
        loopReaders_[loop] = answer;
    }
}

void ForwardRewrite::run() {
    expandKernelBodies();
    followFunctionValues();
    askLoopReaders();
    std::vector<gc_node_ref_t> joins;
    std::vector<gc_node_ref_t> calls;
    std::vector<gc_node_ref_t> indirect;
    std::vector<gc_node_ref_t> loops;
    std::vector<gc_node_ref_t> eaches;
    for (gc_node_ref_t id = 0; id < draft().nodeSlotCount(); ++id) {
        if (!draft().alive(id) || !member(id)) {
            continue;
        }
        switch (kindOf(transaction_, id)) {
        case camel::graph::NodeKind::Pick:
            joins.push_back(id);
            break;
        case camel::graph::NodeKind::Func:
            calls.push_back(id);
            break;
        case camel::graph::NodeKind::Call:
            indirect.push_back(id);
            break;
        case camel::graph::NodeKind::Loop:
            // A LOOP, and only a LOOP: an EACH owns regions the way a loop does, but `rewriteLoop`
            // reads a node through `LoopView`, which takes a LOOP node and refuses anything else
            // (runtime/loop.cpp), so an EACH is taped by `rewriteEach` instead, in its own pass
            // after the loops and calls it reads have been rewritten.
            loops.push_back(id);
            break;
        case camel::graph::NodeKind::Each:
            // An EACH whose body is the element itself copies its space into an array; its
            // transpose is the identity, recorded here for the backward pass. A computing EACH is
            // taped after the loops and calls it reads have been rewritten, so its captures name
            // the values those sites recorded.
            eaches.push_back(id);
            break;
        case camel::graph::NodeKind::Data:
        case camel::graph::NodeKind::Port:
        case camel::graph::NodeKind::Oper:
        case camel::graph::NodeKind::Bind:
        case camel::graph::NodeKind::Gate:
        case camel::graph::NodeKind::Join:
            break;
        }
    }
    for (gc_node_ref_t each : eaches) {

        if (eachIsTheElement(draft().view(), each)) {
            // A body that hands out the element itself is the identity only when its space is one
            // array or stream and its rounds are that space's positions in order. A Keep- or
            // Arrived-joined EACH drops or renumbers positions; a keyed EACH's value is a Map (no
            // tangent, and its keys are not the space); a round that hands out a run flattens the
            // space; and a space of several sequences is not the array or stream the copy would
            // be. `rewriteEach` refuses a computing body of each shape over a gradient-carrying
            // space by name; the identity path is not where `rewriteEach` runs, so the same
            // refusals are made here and the EACH is not entered as an identity.
            const bool spaceOverGradient = eachSpaceOverGradient(each);
            const EachShape shape        = eachShapeOf(each);
            if (shape.keyed && spaceOverGradient) {
                refuseKeyedEach(each);
            }
            if (shape.spreads && spaceOverGradient) {
                refuseSpreadEach(each);
            }
            if (!walksOneArrayOrStream(each) && spaceOverGradient) {
                refuseSeveralSequencesEach(each);
            }
            if (filteredOrArrivedOverGradientSpace(each)) {
                refuseFilteredOrArrivedEach(each);
            }
            identityEaches_.insert(each);
        }
    }
    for (gc_node_ref_t call : indirect) {
        if (auto direct = rewriteIndirectCall(call)) {
            calls.push_back(*direct);
        }
    }
    // Calls first: an arm can hand on, as its whole value, a call made before the branch. That
    // call's site is what carries its gradient back, and the branch's pullback hands the arm's
    // cotangent to the call's value. Rewriting it only after the branch left the arm's cotangent
    // on a value that had no site, and the call was taken for a constant.
    for (gc_node_ref_t call : calls) {
        rewriteCall(call);
    }
    for (gc_node_ref_t join : joins) {
        rewriteBranch(join);
    }
    // Loops last: the values they read have then been split already, so the site's inputs are
    // the values the call sites recorded.
    for (gc_node_ref_t loop : loops) {
        rewriteLoop(loop);
    }
    // An EACH that computes in its body is taped after the loops and calls it reads have been
    // rewritten, so its captures are the values the sites of those calls name.
    for (gc_node_ref_t each : eaches) {
        if (!eachIsTheElement(draft().view(), each)) {
            rewriteEach(each);
        }
    }
}

size_t ForwardRewrite::retarget(gc_node_ref_t func, const PullbackPlan &plan) {
    Type *valueType = plan.forwardValueType;
    draft().setCalleeGraph(func, plan.forward);
    draft().setNodeDataType(func, valueType);
    draft().setNodeDataIndex(func, draft().allocateRuntimeSlot(valueType));
    return 0;
}

void ForwardRewrite::redirectValue(gc_node_ref_t node, gc_node_ref_t value) {
    draft().replaceAllValueUses(node, value);
    redirectAnchors(node, value);
}

void ForwardRewrite::redirectCallValue(
    gc_node_ref_t call, gc_node_ref_t pair, gc_node_ref_t value) {
    // A read of a version keeps naming the call: component k of the call's value is still
    // version k, since only the callee's value before the versions became the pair. Every other
    // use of the call's value named that value, and a call that hands versions on has a tuple
    // value: its users project it, and the projection takes the pair now, whose component 0 is
    // the value it named.
    for (gc_node_ref_t user : copyOf(draft().normUsersOf(call))) {
        if (!readsCallVersion(user)) {
            draft().replaceInput(rt::DraftEdgeKind::Data, user, call, pair, rt::PortRole::Normal);
        }
    }
    for (gc_node_ref_t user : copyOf(draft().withUsersOf(call))) {
        if (!readsCallVersion(user)) {
            draft().replaceInput(rt::DraftEdgeKind::Data, user, call, pair, rt::PortRole::Context);
        }
    }
    redirectAnchors(call, value);
}

void ForwardRewrite::redirectAnchors(gc_node_ref_t node, gc_node_ref_t value) {
    // Call sites recorded earlier name their inputs by node. A site whose input is this call
    // (a call rewritten before the call that produces its argument: closure calls are, and a
    // direct call may be) must follow the value to the new node, or the gradient it sends
    // back would be accumulated on the (value, pullback) pair and never reach this call.
    for (auto &[site, recorded] : sites_) {
        for (gc_node_ref_t &input : recorded.inputs) {
            if (input == node) {
                input = value;
            }
        }
    }
    if (draft().outputNode() == node) {
        draft().setOutputNode(value);
    }
    if (draft().exitNode() == node) {
        draft().setExitNode(value);
    }
    if (draft().returnNode() == node) {
        draft().setReturnNode(value, draft().returnKind());
    }
    // A region that ended in this node now ends in its value: a call in a loop body or an arm
    // that is the region's result returns the (value, pullback) pair after the rewrite.
    for (uint32_t r = 0; r < draft().regionCount(); ++r) {
        if (draft().region(r).result == node) {
            draft().setRegionResult(r, value);
        }
    }
}

void ForwardRewrite::split(
    gc_node_ref_t node, const PullbackPlan &plan, std::vector<gc_node_ref_t> inputs,
    size_t versions) {
    if (part_ != 0) {
        draft().setInsertRegion(part_);
    }
    // The call's value is the (value, pullback) pair, then the new version of each captured
    // variable it wrote. The pair is what the gradient reads; the users of the call keep naming
    // the callee's value, which is the pair's first component, and the versions keep their
    // places after it.
    gc_node_ref_t pair = node;
    gc_node_ref_t value;
    if (versions == 0) {
        value = draft().addMemberReadNode(plan.valueType, PairShape::valueSlot);
        redirectValue(node, value);
        draft().setNormInputs(value, std::span<const gc_node_ref_t>(&node, 1));
    } else {
        // The tangent of the call's value accumulates on the node that projects it, and a fresh
        // node holding the same value would take none of it: the projection the graph already
        // has becomes the value node.
        value = componentProjectionOf(node, 0);
        if (value == kInvalidNodeRef) {
            value = draft().addMemberReadNode(plan.valueType, PairShape::valueSlot);
        }
        pair = draft().addMemberReadNode(plan.forwardValueType, 0u);
        redirectCallValue(node, pair, value);
        draft().setNormInputs(pair, std::span<const gc_node_ref_t>(&node, 1));
        draft().setNormInputs(value, std::span<const gc_node_ref_t>(&pair, 1));
    }
    const gc_node_ref_t pullback =
        addAccs(transaction_, plan.pullbackType, pair, PairShape::pullbackSlot);
    if (part_ != 0) {
        draft().setInsertRegion(0);
    }
    sites_.emplace(
        value,
        CallSite{
            .pullback = pullback,
            .inputs   = std::move(inputs),
            .plan     = plan,
            .call     = node,
            .value    = value});
}

// ---------------------------------------------------------------- the tape of a loop

// A differentiated loop keeps its round-wise data in the loop's own collection slots (design
// principles 4.3, 12.1): the forward loop collects, for each residual its body's pullback reads,
// the value that pullback will read again in that round. The tape is therefore the collected
// arrays themselves: the executor appends to them in place, no round copies an array, and
// nothing is kept outside the loop's value. The reverse pass is one loop over those arrays, last
// index first, carrying the gradients of the state and of the captured values; each round runs
// the body's pullback (whose residual ports are that round's collected values) and adds what it
// sends back to the running gradients.
//
// Nothing here writes a second loop driver: the reverse pass is an ordinary LOOP node, so every
// scheduler runs it the way it runs any other loop, and its graphs come from the same builders
// (addPort/addAccs/addOper/addAggregate) as the rest of the pullback.

/// A value without a gradient has no component in the reverse loop's state.
constexpr size_t kNoSlot = static_cast<size_t>(-1);

/// A captured value that is the function's own value rather than one of its ports.
constexpr size_t kCapturedValue = static_cast<size_t>(-1);

/// What the three synthesized graphs of a reverse loop need to know.
struct ReverseLoop {
    std::vector<Type *> stateTypes;      // k: the forward loop's state
    std::vector<Type *> captureTypes;    // m: the forward loop's captures
    std::vector<Type *> residualTypes;   // r: what one round collects
    std::vector<Type *> collectionTypes; // Array<residual>, one per collection slot
    Type *stateValueType    = nullptr;   // what the body returns: the state (the k-tuple if k > 1)
    Type *dyType            = nullptr;   // the tangent of stateValueType
    TupleType *tangentsType = nullptr;   // the tangents of the site's ports, in port order
    rt::GraphId bodyPullback =
        rt::kInvalidGraphId; // the forward body's pullback, run once per round
    uint64_t origin = 0;
    /// The position of a state's / a capture's gradient in the body pullback's result, if it
    /// has one.
    std::vector<std::optional<size_t>> stateTangent;
    std::vector<std::optional<size_t>> captureTangent;
    /// The component of the reverse loop's state a state's / a capture's gradient travels in.
    std::vector<size_t> stateSlot;
    std::vector<size_t> captureSlot;
    /// The component of the state tuple's tangent a state's gradient is.
    std::vector<size_t> statePart;
    /// The place of the run of the states in the loop value's tuple. A loop's value is the states,
    /// then one array per collection, and the run is the first of those arrays (`1042`): a reader
    /// of the run answers at this place, so the state's gradient is read here and not from the
    /// state's own place, which no reader writes.
    size_t runPart = 0;
    /// The builder's record of what the run holds: for each state the record matched, the path to
    /// the state's part in the run element's tangent. Decided once, where the loop is rewritten.
    RunRecord run;
    /// Whether a reader reads the run's last round (`last`, `last_or`) at all. Decided once, where
    /// the loop is rewritten: the seed adds the run's last round to a state's gradient only where a
    /// reader reads it, so a run nobody read -- or one only the round count read -- contributes
    /// nothing, and the last of a run of no rounds is never taken for a reader the loop does not
    /// have. The reader's presence is not enough for the read: the seed is guarded by the run's
    /// length, so a reader the loop has but no round reaches its last place contributes the zero
    /// tangent of the state. The forward rewrite refuses a loop whose run is read there and whose
    /// record says nothing about what it holds.
    bool runReadAtLast = false;
    /// The element type of the run's collection, and how many leading states it covers: the run
    /// of a stream-delivered loop holds the declared states the sequence hands out (the carried
    /// names are terminal-only), while a builder collection of one state covers that state alone.
    Type *runElementType = nullptr;
    size_t runStates     = 0;
    /// The array a `for` iterates, when its gradient is carried: the primal type (so the zero
    /// tangent of the array can be taken from it), the component of the reverse state the array's
    /// gradient travels in, its position in the site's tangents, and the position of one round's
    /// element gradient in the body pullback's result.
    Type *iterableType = nullptr;
    /// The array of the iterable's tangent (the tangent of a stream is the array of its
    /// positions' tangents); the zero the array gradient starts from has this type.
    Type *iterableTangentType = nullptr;
    /// The array whose length the zero tangent of the iterable is taken from: the primal array
    /// for an array iterable, or an array of the same length for a stream (the run of the states,
    /// the array under a `stream(xs)`, or the tape when only its length is known).
    Type *iterableBaseType = nullptr;
    size_t arraySlot   = kNoSlot;
    std::optional<size_t> arrayTangent;
    std::optional<size_t> elementTangent;
    TupleType *bodyTangentsType = nullptr; // the result type of body.pb
};

/// The array of per-round run cotangents, when the value's gradient has a run the reverse loop
/// must read one place at a time. The reverse loop carries it as a state: inside the body the
/// reader's place is a state port, so a gradient computed outside the loop (or inlined to the
/// loop's own node) is not read from inside the region. A run whose element is not the array's
/// tangent, or a loop with no run, has no such state.
Type *reverseRunGradientType(const ReverseLoop &loop) {
    if (loop.runPart == kNoSlot || loop.dyType == nullptr ||
        loop.dyType->code() != TypeCode::Tuple) {
        return nullptr;
    }
    Type *const runTangent   = tt::as_ptr<TupleType>(loop.dyType)->typeAt(loop.runPart);
    Type *const stateTangent = machineryTangentTypeOf(loop.stateValueType);
    if (runTangent == nullptr || runTangent->code() != TypeCode::Array || stateTangent == nullptr ||
        loop.runElementType == nullptr || loop.runStates == 0) {
        return nullptr;
    }
    Type *const runElement        = tt::as_ptr<ArrayType>(runTangent)->elemType();
    Type *const runElementTangent = machineryTangentTypeOf(loop.runElementType);
    return runElementTangent != nullptr && typeEquals(runElement, runElementTangent) ? runTangent
                                                                                     : nullptr;
}

gc_node_ref_t addLoopInt(rt::GraphTransaction &transaction, int64_t value) {
    auto &draft = transaction.edit();
    return draft.materializeStaticValue(toSlot<int64_t>(value), Type::Int64());
}

/// Where the loop is written is stamped on everything the reverse pass runs, so that a diagnostic
/// from inside it (a memory exhaustion, an operator's error) points at the loop.
void stampLoopOrigin(rt::GraphTransaction &transaction, uint64_t origin) {
    auto &draft = transaction.edit();
    if (origin == 0) {
        return;
    }
    for (gc_node_ref_t id = 0; id < draft.nodeSlotCount(); ++id) {
        if (draft.alive(id)) {
            draft.setNodeOrigin(id, origin);
        }
    }
}

/// The state of a reverse loop: the round index, then the gradients it carries, states first,
/// then captures, then the iterated array, then (when a sequence reader adds a run cotangent) the
/// run's gradient array, as the body pullback's result names them. A value without a tangent has
/// no component: its gradient is never needed.
std::vector<Type *> reverseStateTypes(const ReverseLoop &loop) {
    std::vector<Type *> types{Type::Int64()};
    for (size_t j = 0; j < loop.stateTypes.size(); ++j) {
        if (loop.stateTangent[j]) {
            types.push_back(loop.tangentsType->typeAt(*loop.stateTangent[j]));
        }
    }
    for (size_t c = 0; c < loop.captureTypes.size(); ++c) {
        if (loop.captureTangent[c]) {
            types.push_back(loop.tangentsType->typeAt(*loop.captureTangent[c]));
        }
    }
    if (loop.arrayTangent) {
        types.push_back(loop.tangentsType->typeAt(*loop.arrayTangent));
    }
    if (Type *const runGradient = reverseRunGradientType(loop)) {
        types.push_back(runGradient);
    }
    return types;
}

/// A tuple of `values`, or the value itself when there is only one (the loop's value is not
/// wrapped when neither the state nor the collection count wraps it).
gc_node_ref_t packState(
    rt::GraphTransaction &transaction, const std::vector<Type *> &types,
    std::span<const gc_node_ref_t> values) {
    ASSERT(types.size() == values.size(), "autodiff: state component count mismatch.");
    if (types.size() == 1) {
        return values.front();
    }
    return addAggregate(transaction, TupleType::create(types), values);
}

/// The type a node the machinery builds is declared with: the value's tangent type when it has one,
/// and the value's own type when it has none. The machinery's tangent keeps only the members that
/// need a gradient (`machineryTangentTypeOf`), so this is asked about one such node, not about a
/// whole parameter tree.
Type *tangentNodeType(Type *primal) {
    Type *tangent = machineryTangentTypeOf(primal);
    return tangent != nullptr ? tangent : primal;
}

/// The zero of a discrete scalar is the core's answer, not a table kept here: the forward lift
/// writes the same zero for a result the walk could not give a tangent to, and two tables that can
/// disagree is worse than one that is missing (`camel::core::discreteZeroSlot`,
/// `camel/core/derivative.h`).
using camel::core::discreteZeroSlot;

/// The zero of `primal`'s tangent; `primalValue` is the primal value (a tensor's zero is taken
/// from it).
gc_node_ref_t
addZeroTangent(rt::GraphTransaction &transaction, Type *primal, gc_node_ref_t primalValue) {
    auto &draft = transaction.edit();
    if (isAggregate(primal)) {
        std::vector<gc_node_ref_t> zeros;
        for (size_t i = 0; i < aggregateSize(primal); ++i) {
            if (!machineryTangentElementIndex(primal, i)) {
                continue;
            }
            Type *element = aggregateElement(primal, i);
            zeros.push_back(addZeroTangent(
                transaction,
                element,
                addField(transaction, primal, primalValue, i)));
        }
        return addAggregate(transaction, machineryTangentTypeOf(primal), zeros);
    }
    const TangentSpace *space = DerivativeRegistry::instance().findTangentSpace(primal);
    if (space == nullptr) {
        // A discrete scalar has no tangent space: its zero is the constant of its own type, which
        // is what a discrete member of the user's gradient is (a zero of the member's own shape and
        // element type, so the parameter tree and the gradient tree pair).
        if (const auto discrete = discreteZeroSlot(primal)) {
            return draft.materializeStaticValue(*discrete, primal);
        }
        fail(std::format("no zero gradient for type '{}'", primal->toString()));
    }
    if (space->zero) {
        return draft.materializeStaticValue(*space->zero, tangentNodeType(primal));
    }
    const std::array<gc_node_ref_t, 1> input{primalValue};
    return addOper(transaction, tangentNodeType(primal), space->zerosLikeUri, input);
}

/// Whether `addZeroTangent` reads the primal value of `primal` to make its zero: a scalar whose
/// tangent space states a constant (or a discrete scalar, whose zero is its own kind's) reads
/// nothing, and everything else does -- a tensor's or an array's zero is an operator over the
/// value's shape and length, and an aggregate's zero is read member by member from the value.
/// Asked before a closure is built, to know whether the initial state has to be captured for the
/// zero a seed falls back to where a run has no round.
bool zeroTangentNeedsValue(Type *primal) {
    if (isAggregate(primal)) {
        return true;
    }
    return !camel::core::zeroTangentConstantOf(primal).has_value() &&
           !camel::core::discreteZeroSlot(primal).has_value();
}

/// `lhs + rhs` of the tangents of `primal`, element-wise for an aggregate (a state or a captured
/// value may be a tuple, a struct or a model).
gc_node_ref_t addTangentSum(
    rt::GraphTransaction &transaction, Type *primal, gc_node_ref_t lhs, gc_node_ref_t rhs) {
    auto &draft = transaction.edit();
    if (isAggregate(primal)) {
        Type *tangent = machineryTangentTypeOf(primal);
        std::vector<gc_node_ref_t> sums;
        for (size_t i = 0; i < aggregateSize(primal); ++i) {
            const auto position = machineryTangentElementIndex(primal, i);
            if (!position) {
                continue;
            }
            Type *element = aggregateElement(primal, i);
            sums.push_back(addTangentSum(
                transaction,
                element,
                addField(transaction, tangent, lhs, *position),
                addField(transaction, tangent, rhs, *position)));
        }
        return addAggregate(transaction, tangent, sums);
    }
    const TangentSpace *space = DerivativeRegistry::instance().findTangentSpace(primal);
    if (space == nullptr || space->addUri.empty()) {
        // A discrete scalar carries no gradient: two zeros add to the zero of its own type. It is
        // here for the same reason as the zero above.
        if (const auto discrete = discreteZeroSlot(primal)) {
            return draft.materializeStaticValue(*discrete, primal);
        }
        fail(std::format("cannot add gradients of type '{}'", primal->toString()));
    }
    const std::array<gc_node_ref_t, 2> inputs{lhs, rhs};
    return addOper(transaction, tangentNodeType(primal), space->addUri, inputs);
}

/// Whether the reverse loop goes on: one more round while the index is not negative. The
/// condition is a region of the reverse pass's own graph, like every loop a program has. The
/// states are the loop's own (the round index first), so a caller that carries the same shape
/// states the same condition through `buildReverseCondRegion` (reverse_loop.h of the transforms
/// module, used by the transpose of a loop as well).
void buildReverseCond(const ReverseLoop &loop, rt::GraphTransaction &transaction, uint32_t region) {
    camel::transforms::buildReverseCondRegion(transaction, region, reverseStateTypes(loop));
}

/// One round of the reverse pass: read the round's residuals off the tape, run the body's
/// pullback on the gradient of the state this round produced, and add what it sends back to the
/// gradients the loop carries. A state's gradient is what the previous round gets; a capture's
/// gradient accumulates over the rounds.
void buildReverseBody(
    const ReverseLoop &loop, rt::GraphTransaction &transaction, uint32_t region,
    std::span<const gc_node_ref_t> tapePorts) {
    auto &draft                          = transaction.edit();
    const std::vector<Type *> stateTypes = reverseStateTypes(loop);
    draft.setInsertRegion(region);
    std::vector<gc_node_ref_t> ports;
    for (Type *type : stateTypes) {
        ports.push_back(addPort(transaction, type));
    }
    draft.setRegionPorts(region, ports);
    // The gradient of the state this round produced, one component per state that carries one.
    std::vector<gc_node_ref_t> stateGradients(loop.stateTypes.size(), kInvalidNodeRef);
    for (size_t j = 0; j < loop.stateTypes.size(); ++j) {
        if (loop.stateSlot[j] != kNoSlot) {
            stateGradients[j] = ports[loop.stateSlot[j]];
        }
    }
    // The sequence reader's cotangent for this round: the run's t-th place is the state after
    // round t. Add it to the state's cotangent before transposing that round; both a terminal
    // reader (which seeded the state place) and a sequence reader therefore add naturally, and a
    // loop with no reader of either kind has zeros everywhere. A run whose element is the whole
    // state value is the one a sequence reader reads; a run of the declared state prefix (a
    // stream's positions exclude the carried names) sends each component to its own state. The
    // run's gradient is the reverse loop's last state, passed in as a port by the closure: a
    // gradient of the loop's own value read directly inside this region would order it after the
    // forward loop from inside the region, which the graph does not allow.
    gc_node_ref_t wholeRoundGradient = kInvalidNodeRef;
    if (Type *const runTangent = reverseRunGradientType(loop)) {
        Type *const stateTangent = machineryTangentTypeOf(loop.stateValueType);
        Type *const runElement   = tt::as_ptr<ArrayType>(runTangent)->elemType();
        const gc_node_ref_t run  = ports.back();
        const std::array<gc_node_ref_t, 2> at{run, ports.front()};
        const gc_node_ref_t roundGradient =
            addOper(transaction, runElement, camel::core::uri::IndexArr, at);
        if (loop.runStates == loop.stateTypes.size() && stateTangent != nullptr &&
            typeEquals(runElement, stateTangent)) {
            wholeRoundGradient = roundGradient;
        } else if (loop.runStates <= loop.stateTypes.size()) {
            for (size_t j = 0; j < loop.runStates; ++j) {
                if (stateGradients[j] == kInvalidNodeRef) {
                    continue;
                }
                gc_node_ref_t component = roundGradient;
                if (loop.runStates > 1) {
                    const auto position = machineryTangentElementIndex(loop.runElementType, j);
                    if (!position) {
                        continue;
                    }
                    component = addAccs(transaction, runElement, roundGradient, *position);
                }
                if (machineryTangentTypeOf(loop.stateTypes[j]) == nullptr) {
                    continue;
                }
                stateGradients[j] =
                    addTangentSum(transaction, loop.stateTypes[j], stateGradients[j], component);
            }
        }
    }
    gc_node_ref_t dy = kInvalidNodeRef;
    if (loop.stateTypes.size() == 1) {
        dy = stateGradients.front();
    } else {
        std::vector<gc_node_ref_t> components;
        for (size_t j = 0; j < loop.stateTypes.size(); ++j) {
            if (stateGradients[j] != kInvalidNodeRef) {
                components.push_back(stateGradients[j]);
            }
        }
        dy = addAggregate(transaction, machineryTangentTypeOf(loop.stateValueType), components);
    }
    if (wholeRoundGradient != kInvalidNodeRef) {
        dy = addTangentSum(transaction, loop.stateValueType, dy, wholeRoundGradient);
    }
    std::vector<gc_node_ref_t> args{dy};
    for (size_t c = 0; c < loop.residualTypes.size(); ++c) {
        const std::array<gc_node_ref_t, 2> at{tapePorts[c], ports.front()};
        args.push_back(addOper(transaction, loop.residualTypes[c], camel::core::uri::IndexArr, at));
    }
    const gc_node_ref_t pullback = draft.addFuncNode(loop.bodyPullback, loop.bodyTangentsType);
    draft.setNormInputs(pullback, args);
    const std::array<gc_node_ref_t, 2> step{ports.front(), addLoopInt(transaction, 1)};
    std::vector<gc_node_ref_t> next{
        addOper(transaction, Type::Int64(), camel::core::uri::SubInt64, step)};
    for (size_t j = 0; j < loop.stateTypes.size(); ++j) {
        if (loop.stateSlot[j] == kNoSlot) {
            continue;
        }
        next.push_back(addAccs(
            transaction,
            loop.bodyTangentsType->typeAt(*loop.stateTangent[j]),
            pullback,
            *loop.stateTangent[j]));
    }
    for (size_t c = 0; c < loop.captureTypes.size(); ++c) {
        if (loop.captureSlot[c] == kNoSlot) {
            continue;
        }
        next.push_back(addTangentSum(
            transaction,
            loop.captureTypes[c],
            ports[loop.captureSlot[c]],
            addAccs(
                transaction,
                loop.bodyTangentsType->typeAt(*loop.captureTangent[c]),
                pullback,
                *loop.captureTangent[c])));
    }
    if (loop.arrayTangent) {
        // The reverse of `for x in xs`: this round read element `ports.front()`, so the element
        // gradient body.pb sends back goes into the array's gradient at that index
        // (design principles 12.1: the reverse of a read by index is a scatter-add).
        const gc_node_ref_t element = addAccs(
            transaction,
            loop.bodyTangentsType->typeAt(*loop.elementTangent),
            pullback,
            *loop.elementTangent);
        const std::array<gc_node_ref_t, 3> scatter{ports[loop.arraySlot], ports.front(), element};
        // Which scatter takes that element's gradient back is the iterated value's own kind's
        // answer, not one hard-wired operator: the registry states it beside the kind's add and
        // zero (`TangentSpace::scatterUri`). An array whose elements the core holds one slot each
        // scatters a slot (`:tangent/scatter_add_arr`), a tensor scatters a row of its own dtype
        // (`tensor:row_add_at`), and the two are not interchangeable -- a row's gradient written
        // as one slot is the garbage the rank-2 loop printed
        // (test/cases/modules/autodiff/loop_grad_refuse_slice_iterable.cml). The registry is keyed
        // by the type code, and a tensor and an array of records share the array code until the
        // ownership predicate tells the two apart, so the numeric-array test is that question asked
        // here, where the iterated value's own type is in hand.
        Type *const gradientArrayType =
            loop.iterableTangentType != nullptr ? loop.iterableTangentType : loop.iterableType;
        const TangentSpace *const space =
            DerivativeRegistry::instance().findTangentSpace(gradientArrayType);
        const std::string scatterUri = (isNumericArrayType(gradientArrayType) &&
                                        machineryTangentTypeOf(gradientArrayType) != nullptr &&
                                        space != nullptr && !space->scatterUri.empty())
                                           ? std::string(space->scatterUri)
                                           : std::string(camel::core::uri::TangentScatterAddArr);
        next.push_back(addOper(
            transaction,
            loop.tangentsType->typeAt(*loop.arrayTangent),
            scatterUri,
            scatter));
    }
    if (reverseRunGradientType(loop) != nullptr) {
        // The run's gradient is the same array every round; it is a state only to reach the body
        // as a port, and the next round reads the same places.
        next.push_back(ports.back());
    }
    draft.setRegionResult(region, packState(transaction, stateTypes, next));
    draft.setInsertRegion(0);
}

/// The reverse pass as one function: given the gradient of the loop's value, start at the last
/// round of the tape with that gradient on the initial state and the zeros of the captures, run
/// the reverse loop, and return the gradients of the site's ports (captures, then states). A loop
/// that ran no round leaves the state's gradient as it came and every capture's zero, which is
/// what a sum over no round contributes.
void buildReverseClosure(
    rt::GraphTransaction &transaction, const ReverseLoop &loop,
    std::span<const gc_node_ref_t> captures) {
    const std::vector<Type *> stateTypes = reverseStateTypes(loop);
    auto &draft                          = transaction.edit();
    draft.setFuncType(
        FunctionType::create(param_vec_t{}, param_vec_t{{loop.dyType, false}}, loop.tangentsType));
    const gc_node_ref_t dy = addPort(transaction, loop.dyType);
    draft.appendNormPort(dy);
    // What the reverse pass reads from outside: the tape, one array per collection slot, and the
    // captures whose gradient starts at zero (a tensor's zero is taken from the primal).
    std::vector<gc_node_ref_t> tapePorts;
    for (Type *type : loop.collectionTypes) {
        const gc_node_ref_t tape = addPort(transaction, type);
        draft.appendClosureNode(tape);
        tapePorts.push_back(tape);
    }
    std::vector<gc_node_ref_t> capturePorts(loop.captureTypes.size(), kInvalidNodeRef);
    for (size_t c = 0; c < loop.captureTypes.size(); ++c) {
        if (loop.captureSlot[c] == kNoSlot) {
            continue;
        }
        capturePorts[c] = addPort(transaction, loop.captureTypes[c]);
        draft.appendClosureNode(capturePorts[c]);
    }
    // The iterated array itself, when its gradient is carried: the zero tangent starts at the
    // primal's length and shape (a `float[]` taken from the array the forward loop walked).
    gc_node_ref_t iterablePort = kInvalidNodeRef;
    if (loop.arrayTangent) {
        iterablePort = addPort(transaction, loop.iterableType);
        draft.appendClosureNode(iterablePort);
    }
    // The run's seed adds the state's part of the run's last round to the state's own place, and
    // where the run has no round there is no last place to read: the seed from the run is then the
    // zero tangent of the state, and the closure reads that zero off the initial state where the
    // zero's operator needs a value (a tensor's shape, an array's length). The captures are the
    // ones the seed names, in state order; a state whose zero is a constant is not captured.
    std::vector<gc_node_ref_t> seedStatePorts(loop.stateTypes.size(), kInvalidNodeRef);
    if (loop.runPart != kNoSlot && loop.runReadAtLast) {
        for (size_t j = 0; j < loop.stateTypes.size(); ++j) {
            if (loop.stateSlot[j] == kNoSlot || !loop.run.matched[j] ||
                !zeroTangentNeedsValue(loop.stateTypes[j])) {
                continue;
            }
            seedStatePorts[j] = addPort(transaction, loop.stateTypes[j]);
            draft.appendClosureNode(seedStatePorts[j]);
        }
    }
    ASSERT(
        captures.size() == draft.closureNodes().size(),
        "autodiff: reverse loop capture count mismatch.");
    // The cond and the body are regions of this graph; the loop node names them by owning them,
    // and its With inputs are their results and the round port.
    const uint32_t condRegion = draft.addRegion(rt::GCRegionKind::LoopCond, 0);
    const uint32_t bodyRegion = draft.addRegion(rt::GCRegionKind::LoopBody, 0);
    buildReverseCond(loop, transaction, condRegion);
    buildReverseBody(loop, transaction, bodyRegion, tapePorts);
    // The last round of the tape, and the gradients the first reverse round gets. How many rounds
    // there were is the pullback's reading of the count: the residuals, one per round.
    const camel::transforms::ReverseRoundCount rounds{
        .source = camel::transforms::ReverseRoundCount::Source::TapeLength,
        .tape   = tapePorts.front()};
    const gc_node_ref_t firstRound = camel::transforms::reverseFirstRound(transaction, rounds);
    // The site's cotangent is the loop value's tuple: the states first, then one array per
    // collection. A state's gradient reaches it from two places there: the state's own place in
    // the tuple's tangent (a reader of that place, or of the value itself), and the run's last
    // place (a reader that asked the last round -- `1042`: a loop's value is the run of its
    // states, and the run is a collection of the value, so the place the run's reader answered is
    // the run's, not the state's). The seed of a state is the sum of both: a place no reader
    // filled carries a zero cotangent, so neither source may stand for the other.
    Type *const stateTangent =
        loop.stateValueType == nullptr ? nullptr : machineryTangentTypeOf(loop.stateValueType);
    // Whether the site's cotangent is the state value's own tangent (a loop whose value is the
    // state alone, with no collection beside it) or the value tuple's (the states, then one array
    // per collection): the two are read differently, and only the first is already the vector of
    // the states' gradients.
    const bool dyIsTheStateValue = typeOf(transaction, dy) == stateTangent;
    // The state a reverse round starts from is the one the last round left, and the run holds the
    // state after each round: the program reads the run, not the states' own places of the value
    // tuple, so the last round's state is the last place of the run. `last`'s adjoint is a write
    // of one place (design principles 12.1), so the reduction is a read of the run's cotangent at
    // its last place -- `tangent/last_arr`, the tangent-space half of `append`'s reverse. A sum or
    // a mean here would send one round's gradient to every round. The read is guarded by the run
    // having a place: a loop that made no round has no last round to seed from, so the run
    // contributes the zero tangent of the state and the reverse loop (which runs no round) hands
    // that zero on.
    //
    // The state's own place in the value tuple's tangent and the run's last place are two outputs
    // of the same value: a reader of the state's place writes the first, a reader of the last
    // round writes the second, and both are the state the loop leaves with. Each state's seed
    // therefore adds the two, a place no reader filled carrying zero: neither source stands for
    // the other, and a reader that writes one must not lose the other.
    //
    // What the run holds is the builder's record: the element built out of the states in their
    // places, with the path each state's part keeps in the run element's tangent. A run whose
    // record says nothing is never seeded: the forward rewrite refused the loop where its last
    // round is read. Only a value that carries a run has one: a loop that collected nothing
    // before this rewrite hands back the states alone, its cotangent is the state value's own
    // tangent, and the states' gradients are its places. What the read is typed with is the run's
    // own place in the value's tangent (the tape's element is not the run's, and only the value's
    // type says which member a place holds); the access is typed with the member (an array), not
    // with what the reduction returns, because reading a member through its element type would
    // read the wrong slot.
    Type *runTangent = nullptr;
    Type *runElement = nullptr;
    if (loop.runPart != kNoSlot) {
        ASSERT(
            loop.dyType != nullptr && loop.dyType->code() == TypeCode::Tuple,
            "autodiff: a loop value with a run is a tuple whose tangent keeps a place for it.");
        runTangent = tt::as_ptr<TupleType>(loop.dyType)->typeAt(loop.runPart);
        if (runTangent != nullptr && runTangent->code() == TypeCode::Array) {
            runElement = tt::as_ptr<ArrayType>(runTangent)->elemType();
        }
    }
    gc_node_ref_t runCotangent = kInvalidNodeRef;
    gc_node_ref_t runEmpty     = kInvalidNodeRef;
    Type *runSeedType          = nullptr;
    if (loop.runPart != kNoSlot && loop.runReadAtLast) {
        // Only a reader of the run's last round writes a cotangent at its last place: a run no
        // reader read, or one only the round count read, contributes nothing to the seed.
        GUARD(
            loop.run.holds,
            "autodiff: a loop's run was recorded without holding its states; the reverse pass "
            "cannot seed a state from its last round.");
        runSeedType = machineryTangentTypeOf(runElement);
        GUARD(
            runSeedType != nullptr,
            "autodiff: a loop's run element has no tangent; the reverse pass cannot seed the "
            "states from the last round.");
        runCotangent = addAccs(transaction, runTangent, dy, loop.runPart);
        // A reader of the run's last round is in the graph even where the loop makes no round:
        // `last_or` reads `last` in the arm it takes only for a run that has one, and a `last` of
        // a run of no rounds is not taken. The run's last place is read only where the run has
        // one; the seed from the run is then the zero tangent of the state, and the reverse loop
        // (which runs no round) hands that zero on. The run's cotangent has one place per round --
        // the reader writes a place of an array as long as the run -- so its length says whether
        // there is a last round to read.
        const std::array<gc_node_ref_t, 1> lenInput{runCotangent};
        const gc_node_ref_t rounds =
            addOper(transaction, Type::Int64(), camel::core::uri::StructLenArr, lenInput);
        const std::array<gc_node_ref_t, 2> absent{rounds, addLoopInt(transaction, 0)};
        runEmpty = addOper(transaction, Type::Bool(), camel::core::uri::EqualsInt64, absent);
    }
    std::vector<gc_node_ref_t> initial{firstRound};
    for (size_t j = 0; j < loop.stateTypes.size(); ++j) {
        if (loop.stateSlot[j] == kNoSlot) {
            continue;
        }
        // `statePart` is the state's place among the ones the tangent keeps, which is the place it
        // holds in the state value and in the value tuple alike (the states come first in both).
        Type *const stateType = loop.tangentsType->typeAt(*loop.stateTangent[j]);
        const gc_node_ref_t fromPlace =
            (dyIsTheStateValue && loop.stateTypes.size() == 1)
                ? dy
                : addAccs(transaction, stateType, dy, loop.statePart[j]);
        if (runCotangent == kInvalidNodeRef || !loop.run.matched[j]) {
            initial.push_back(fromPlace);
            continue;
        }
        // The state's part of the run's last element, along the path the builder's record gave:
        // a part the record keeps whole counts as one place in the run element's tangent, a
        // discrete member none. The state's own place and the run's last place are two outputs
        // of the same value, so the seed is their sum: neither one stands for the other. Where
        // the run has no round there is no last place, and the run's contribution is the zero of
        // the state's tangent: the branch reads the last place only for a run that has one.
        const uint32_t seedOuter = draft.insertRegion();
        const gc_node_ref_t seed = transaction.pick(
            rt::At{.region = seedOuter},
            runEmpty,
            2,
            [&](size_t arm, const rt::At &) -> gc_node_ref_t {
                if (arm == 0) {
                    return addZeroTangent(transaction, loop.stateTypes[j], seedStatePorts[j]);
                }
                const std::array<gc_node_ref_t, 1> places{runCotangent};
                gc_node_ref_t fromRun =
                    addOper(transaction, runSeedType, camel::core::uri::TangentLastArr, places);
                Type *current = runSeedType;
                for (const size_t step : loop.run.paths[j]) {
                    fromRun = addField(transaction, current, fromRun, step);
                    current = aggregateElement(current, step);
                }
                return fromRun;
            },
            stateType);
        initial.push_back(addTangentSum(transaction, loop.stateTypes[j], fromPlace, seed));
    }
    for (size_t c = 0; c < loop.captureTypes.size(); ++c) {
        if (loop.captureSlot[c] == kNoSlot) {
            continue;
        }
        initial.push_back(addZeroTangent(transaction, loop.captureTypes[c], capturePorts[c]));
    }
    if (loop.arrayTangent) {
        const std::array<gc_node_ref_t, 1> shape{iterablePort};
        const gc_node_ref_t zero = addOper(
            transaction,
            loop.tangentsType->typeAt(*loop.arrayTangent),
            camel::core::uri::TangentZerosArr,
            shape);
        draft.setNodeOrigin(zero, loop.origin);
        initial.push_back(zero);
    }
    // The run cotangent is a state of the reverse loop: its body reads the round's place from
    // the state port, and the value's gradient is read here, outside the region. The closure's
    // argument is a port; after inlining it can be the loop's own value, which a region must not
    // read directly (a state carries it in).
    if (Type *const runTangent = reverseRunGradientType(loop)) {
        initial.push_back(addAccs(transaction, runTangent, dy, loop.runPart));
    }
    const Type *valueType =
        stateTypes.size() == 1 ? stateTypes.front() : TupleType::create(stateTypes);
    const rt::GCLoopBody payload{.kind = camel::core::LoopKind::While, .collectionCount = 0};
    const gc_node_ref_t round    = addPort(transaction, Type::Int64());
    const gc_node_ref_t loopNode = draft.addLoopNode(payload, const_cast<Type *>(valueType));
    draft.setNormInputs(loopNode, initial);
    const std::array<gc_node_ref_t, 3> parts{
        draft.region(bodyRegion).result,
        draft.region(condRegion).result,
        round};
    draft.setWithInputs(loopNode, parts);
    draft.setRegionOwner(condRegion, loopNode, 0);
    draft.setRegionOwner(bodyRegion, loopNode, 1);
    draft.setNodeOrigin(loopNode, loop.origin);
    // The gradients the loop ends with, in the order the site's ports are in.
    std::vector<gc_node_ref_t> stateValues;
    if (stateTypes.size() == 1) {
        stateValues.push_back(loopNode);
    } else {
        for (size_t i = 0; i < stateTypes.size(); ++i) {
            stateValues.push_back(addAccs(transaction, stateTypes[i], loopNode, i));
        }
    }
    std::vector<gc_node_ref_t> tangents;
    for (size_t c = 0; c < loop.captureTypes.size(); ++c) {
        if (loop.captureSlot[c] != kNoSlot) {
            tangents.push_back(stateValues[loop.captureSlot[c]]);
        }
    }
    for (size_t j = 0; j < loop.stateTypes.size(); ++j) {
        if (loop.stateSlot[j] != kNoSlot) {
            tangents.push_back(stateValues[loop.stateSlot[j]]);
        }
    }
    if (loop.arrayTangent) {
        tangents.push_back(stateValues[loop.arraySlot]);
    }
    setResult(transaction, addAggregate(transaction, loop.tangentsType, tangents));
    stampLoopOrigin(transaction, loop.origin);
}

bool ForwardRewrite::dependsOnTangentPort(gc_node_ref_t node) {
    // The rewrite adds nodes as it goes: the tape and the projection an EACH is rewritten into are
    // users of the values the rounds read, and a later rewrite (a loop over the EACH's value, a
    // later EACH over it) asks about them. A reading kept from before they existed would say the
    // value does not depend on a parameter, and its site would carry no gradient at all. It also
    // rewires edges as it goes -- a reader redirected onto another node is a new user of what that
    // node reads -- and a rewired edge is a change no count of the nodes can see.
    const uint64_t mutations = draft().mutations();
    if (reachMutations_ != mutations) {
        reach_.clear();
        std::vector<gc_node_ref_t> work;
        for (gc_node_ref_t id = 0; id < draft().nodeSlotCount(); ++id) {
            if (draft().alive(id) && kindOf(transaction_, id) == camel::graph::NodeKind::Port &&
                hasTangentType(typeOf(transaction_, id))) {
                reach_.insert(id);
                work.push_back(id);
            }
        }
        while (!work.empty()) {
            const gc_node_ref_t value = work.back();
            work.pop_back();
            for (const std::span<const gc_node_ref_t> users :
                 {draft().normUsersOf(value),
                  draft().withUsersOf(value),
                  draft().syncUsersOf(value)}) {
                for (gc_node_ref_t user : users) {
                    if (reach_.insert(user).second) {
                        work.push_back(user);
                    }
                }
            }
        }
        reachMutations_ = mutations;
    }
    return reach_.contains(node);
}

/// An EACH's With inputs are the result of its body region and the slot its rounds are counted in.
/// A constructed EACH without them leaves the body region's result unread, and the back end then
/// refuses the graph ("a region's result is not a node the exit depends on").
void bindEachWithInputs(
    rt::GraphTransaction &transaction, gc_node_ref_t each, gc_node_ref_t bodyResult,
    uint32_t parentRegion) {
    auto &draft          = transaction.edit();
    const uint32_t saved = draft.insertRegion();
    draft.setInsertRegion(parentRegion);
    const gc_node_ref_t countPort = addPort(transaction, Type::Int64());
    draft.setInsertRegion(saved);
    const std::array<gc_node_ref_t, 2> with{bodyResult, countPort};
    draft.setWithInputs(each, with);
}
/// One component of each tuple of an array as an array of that component. The projection is an
/// EACH of its own: the tape holds the value first and the residuals after it, and a user of the
/// EACH names the value, not the tape.
gc_node_ref_t addProjectionEach(
    rt::GraphTransaction &transaction, gc_node_ref_t source, uint32_t parentRegion, Type *elemType,
    size_t component) {
    auto &draft              = transaction.edit();
    Type *const sourceType   = typeOf(transaction, source);
    Type *const tupleType    = sourceType != nullptr && sourceType->code() == TypeCode::Array
                                   ? tt::as_ptr<ArrayType>(sourceType)->elemType()
                                   : sourceType;
    const gc_node_ref_t node = draft.addEachNode(
        rt::GCEachBody{.join = rt::EachJoin::Collect, .spaceForm = 0},
        ArrayType::create(elemType));
    const uint32_t region = draft.addRegion(rt::GCRegionKind::EachBody, parentRegion, node, 0);
    const uint32_t saved  = draft.insertRegion();
    draft.setInsertRegion(region);
    const gc_node_ref_t port = addPort(transaction, tupleType);
    const std::array<gc_node_ref_t, 1> ports{port};
    draft.setRegionPorts(region, ports);
    draft.setRegionParams(
        region,
        rewrittenFunctionType(param_vec_t{}, param_vec_t{{tupleType, false}}, Type::Void()));
    const gc_node_ref_t value = addAccs(transaction, elemType, port, component);
    draft.setRegionResult(region, value);
    draft.setInsertRegion(saved);
    const std::array<gc_node_ref_t, 1> inputs{source};
    draft.setNormInputs(node, inputs);
    bindEachWithInputs(transaction, node, value, parentRegion);
    return node;
}

/// The sum of an array of capture gradients, as the tangent of the captured value. The sum is the
/// tree `pairwise_fold` fixes by the round count (design principles 4.2): while the layer holds
/// more than one part, adjacent pairs are summed in parallel and an odd last part is carried to the
/// next layer; the top is the sum. An empty array has no rounds and sums to zero.
gc_node_ref_t sumGradientArray(
    rt::GraphTransaction &transaction, gc_node_ref_t array, Type *captureType,
    gc_node_ref_t capturePrimal) {
    auto &draft                      = transaction.edit();
    Type *const arrayType            = typeOf(transaction, array);
    const ArrayType *const arrayInfo = asArrayType(arrayType);
    GUARD(arrayInfo != nullptr, "autodiff: an EACH's capture gradient is not an array.");
    Type *const elemType          = arrayInfo->elemType();
    const gc_node_ref_t zeroIndex = addLoopInt(transaction, 0);
    const gc_node_ref_t one       = addLoopInt(transaction, 1);
    const gc_node_ref_t two       = addLoopInt(transaction, 2);
    const std::array<gc_node_ref_t, 1> lenInput{array};
    const gc_node_ref_t len =
        addOper(transaction, Type::Int64(), camel::core::uri::StructLenArr, lenInput);
    const std::array<gc_node_ref_t, 2> emptyInput{len, zeroIndex};
    const gc_node_ref_t empty =
        addOper(transaction, Type::Bool(), camel::core::uri::EqualsInt64, emptyInput);
    const gc_node_ref_t zero = addZeroTangent(transaction, captureType, capturePrimal);
    const uint32_t outer     = draft.insertRegion();
    return transaction.pick(
        rt::At{.region = outer},
        empty,
        2,
        [&](size_t arm, const rt::At &armAt) -> gc_node_ref_t {
            if (arm == 0) {
                return zero;
            }
            const uint32_t treeArm = armAt.region;
            draft.setInsertRegion(treeArm);
            const gc_node_ref_t round = addPort(transaction, Type::Int64());
            const gc_node_ref_t loop  = draft.addLoopNode(
                rt::GCLoopBody{.kind = camel::core::LoopKind::While, .collectionCount = 0},
                arrayType);
            const std::array<gc_node_ref_t, 1> loopInputs{array};
            draft.setNormInputs(loop, loopInputs);
            const uint32_t condRegion =
                draft.addRegion(rt::GCRegionKind::LoopCond, treeArm, loop, 0);
            const uint32_t bodyRegion =
                draft.addRegion(rt::GCRegionKind::LoopBody, treeArm, loop, 1);
            draft.setInsertRegion(condRegion);
            const gc_node_ref_t condLayer = addPort(transaction, arrayType);
            const std::array<gc_node_ref_t, 1> condPorts{condLayer};
            draft.setRegionPorts(condRegion, condPorts);
            draft.setRegionParams(
                condRegion,
                rewrittenFunctionType(
                    param_vec_t{},
                    param_vec_t{{arrayType, false}},
                    Type::Void()));
            const std::array<gc_node_ref_t, 1> condLenInput{condLayer};
            const gc_node_ref_t condLen =
                addOper(transaction, Type::Int64(), camel::core::uri::StructLenArr, condLenInput);
            const std::array<gc_node_ref_t, 2> condInput{condLen, two};
            const gc_node_ref_t cond = addOper(
                transaction,
                Type::Bool(),
                camel::core::uri::GreaterThanOrEqualInt64,
                condInput);
            draft.setRegionResult(condRegion, cond);
            draft.setInsertRegion(bodyRegion);
            const gc_node_ref_t bodyLayer = addPort(transaction, arrayType);
            const std::array<gc_node_ref_t, 1> bodyPorts{bodyLayer};
            draft.setRegionPorts(bodyRegion, bodyPorts);
            draft.setRegionParams(
                bodyRegion,
                rewrittenFunctionType(
                    param_vec_t{},
                    param_vec_t{{arrayType, false}},
                    Type::Void()));
            const std::array<gc_node_ref_t, 1> bodyLenInput{bodyLayer};
            const gc_node_ref_t bodyLen =
                addOper(transaction, Type::Int64(), camel::core::uri::StructLenArr, bodyLenInput);
            const std::array<gc_node_ref_t, 2> halfInput{bodyLen, two};
            const gc_node_ref_t half =
                addOper(transaction, Type::Int64(), camel::core::uri::DivideInt64, halfInput);
            const std::array<gc_node_ref_t, 3> indexInput{zeroIndex, half, one};
            const gc_node_ref_t indices = addOper(
                transaction,
                ArrayType::create(Type::Int64()),
                camel::core::uri::RangeInts,
                indexInput);
            const gc_node_ref_t pairs = draft.addEachNode(
                rt::GCEachBody{.join = rt::EachJoin::Collect, .spaceForm = 0},
                ArrayType::create(elemType));
            const std::array<gc_node_ref_t, 1> eachInputs{indices};
            draft.setNormInputs(pairs, eachInputs);
            const uint32_t eachRegion =
                draft.addRegion(rt::GCRegionKind::EachBody, bodyRegion, pairs, 0);
            draft.setInsertRegion(eachRegion);
            const gc_node_ref_t roundPort = addPort(transaction, Type::Int64());
            const std::array<gc_node_ref_t, 1> eachPorts{roundPort};
            draft.setRegionPorts(eachRegion, eachPorts);
            draft.setRegionParams(
                eachRegion,
                rewrittenFunctionType(
                    param_vec_t{},
                    param_vec_t{{Type::Int64(), false}},
                    Type::Void()));
            const std::array<gc_node_ref_t, 2> twiceInput{roundPort, two};
            const gc_node_ref_t twice =
                addOper(transaction, Type::Int64(), camel::core::uri::MultiplyInt64, twiceInput);
            const std::array<gc_node_ref_t, 2> lhsAt{bodyLayer, twice};
            const gc_node_ref_t lhs =
                addOper(transaction, elemType, camel::core::uri::IndexArr, lhsAt);
            const std::array<gc_node_ref_t, 2> rhsIndexInput{twice, one};
            const gc_node_ref_t rhsIndex =
                addOper(transaction, Type::Int64(), camel::core::uri::AddInt64, rhsIndexInput);
            const std::array<gc_node_ref_t, 2> rhsAt{bodyLayer, rhsIndex};
            const gc_node_ref_t rhs =
                addOper(transaction, elemType, camel::core::uri::IndexArr, rhsAt);
            const gc_node_ref_t part = addTangentSum(transaction, captureType, lhs, rhs);
            draft.setRegionResult(eachRegion, part);
            bindEachWithInputs(transaction, pairs, part, bodyRegion);
            draft.setInsertRegion(bodyRegion);
            const std::array<gc_node_ref_t, 2> remInput{bodyLen, two};
            const gc_node_ref_t rem =
                addOper(transaction, Type::Int64(), camel::core::uri::ModuloInt64, remInput);
            const std::array<gc_node_ref_t, 2> oddInput{rem, one};
            const gc_node_ref_t odd =
                addOper(transaction, Type::Bool(), camel::core::uri::EqualsInt64, oddInput);
            const std::array<gc_node_ref_t, 2> lastIndexInput{bodyLen, one};
            const gc_node_ref_t lastIndex =
                addOper(transaction, Type::Int64(), camel::core::uri::SubInt64, lastIndexInput);
            const std::array<gc_node_ref_t, 2> lastAt{bodyLayer, lastIndex};
            const gc_node_ref_t last =
                addOper(transaction, elemType, camel::core::uri::IndexArr, lastAt);
            // `append` takes the array as its norm input and the value to add as its `with` input
            // (prelude: `with <value: T> ... append(xs)`), the way the builder writes a repeated
            // append.
            const std::array<gc_node_ref_t, 1> appendInput{pairs};
            const gc_node_ref_t appended =
                addOper(transaction, arrayType, camel::core::uri::StructAppendArr, appendInput);
            const std::array<gc_node_ref_t, 1> appendValue{last};
            draft.setWithInputs(appended, appendValue);
            const uint32_t oddOuter  = draft.insertRegion();
            const gc_node_ref_t next = transaction.pick(
                rt::At{.region = oddOuter},
                odd,
                2,
                [&](size_t arm, const rt::At &) -> gc_node_ref_t {
                    return arm == 0 ? appended : pairs;
                },
                arrayType);
            draft.setInsertRegion(bodyRegion);
            draft.setRegionResult(bodyRegion, next);
            const std::array<gc_node_ref_t, 3> with{
                draft.region(bodyRegion).result,
                draft.region(condRegion).result,
                round};
            draft.setWithInputs(loop, with);
            draft.setInsertRegion(treeArm);
            const std::array<gc_node_ref_t, 2> topAt{loop, zeroIndex};
            const gc_node_ref_t top =
                addOper(transaction, elemType, camel::core::uri::IndexArr, topAt);
            draft.setInsertRegion(outer);
            return top;
        },
        elemType);
}

/// The reverse pass of a computed EACH as one function: the tape of each round and the cotangent
/// of the array the EACH handed out give the gradients of the site's inputs. Every round is
/// posed separately by an EACH over the tape and the cotangent; a capture's per-round gradients
/// are summed, and the element gradients are the array the iterated array's gradient receives.
void buildEachReverseClosure(
    rt::GraphTransaction &transaction, const EachBodyPlan &plan, TupleType *siteTangents,
    Type *dyType, bool carryArray) {
    auto &draft = transaction.edit();
    draft.setFuncType(
        rewrittenFunctionType(param_vec_t{}, param_vec_t{{dyType, false}}, siteTangents));
    const gc_node_ref_t dy = addPort(transaction, dyType);
    draft.appendNormPort(dy);
    const gc_node_ref_t tape = addPort(transaction, ArrayType::create(plan.tapeElementType));
    draft.appendClosureNode(tape);
    std::vector<gc_node_ref_t> capturePorts(plan.captureTypes.size(), kInvalidNodeRef);
    for (size_t c = 0; c < plan.captureTypes.size(); ++c) {
        if (!plan.graphs.tangentIndex(c)) {
            continue;
        }
        capturePorts[c] = addPort(transaction, plan.captureTypes[c]);
        draft.appendClosureNode(capturePorts[c]);
    }
    const ArrayType *const dyArrayType = asArrayType(dyType);
    GUARD(dyArrayType != nullptr, "autodiff: the EACH cotangent is not an array.");
    Type *const dyElemType = dyArrayType->elemType();
    const std::array<gc_node_ref_t, 1> lenInput{tape};
    const gc_node_ref_t len =
        addOper(transaction, Type::Int64(), camel::core::uri::StructLenArr, lenInput);
    const gc_node_ref_t zeroIndex = addLoopInt(transaction, 0);
    const gc_node_ref_t oneIndex  = addLoopInt(transaction, 1);
    const std::array<gc_node_ref_t, 3> indexArgs{zeroIndex, len, oneIndex};
    const gc_node_ref_t indices = addOper(
        transaction,
        ArrayType::create(Type::Int64()),
        camel::core::uri::RangeInts,
        indexArgs);
    // The reverse EACH's value is the rounds' tangents: each round's body pullback answers one
    // tangent per body port (its captures, then its elements), and the closure reads one component
    // of that tuple per site port.
    const gc_node_ref_t reverseEach = draft.addEachNode(
        rt::GCEachBody{.join = rt::EachJoin::Collect, .spaceForm = 0},
        ArrayType::create(plan.graphs.tangentsType));
    const std::array<gc_node_ref_t, 1> eachInputs{indices};
    draft.setNormInputs(reverseEach, eachInputs);
    const uint32_t bodyRegion = draft.addRegion(rt::GCRegionKind::EachBody, 0, reverseEach, 0);
    const uint32_t saved      = draft.insertRegion();
    draft.setInsertRegion(bodyRegion);
    const gc_node_ref_t roundPort = addPort(transaction, Type::Int64());
    const std::array<gc_node_ref_t, 1> bodyPorts{roundPort};
    draft.setRegionPorts(bodyRegion, bodyPorts);
    draft.setRegionParams(
        bodyRegion,
        rewrittenFunctionType(param_vec_t{}, param_vec_t{{Type::Int64(), false}}, Type::Void()));
    const std::array<gc_node_ref_t, 2> tapeAt{tape, roundPort};
    const gc_node_ref_t tapeElem =
        addOper(transaction, plan.tapeElementType, camel::core::uri::IndexArr, tapeAt);
    const std::array<gc_node_ref_t, 2> dyAt{dy, roundPort};
    const gc_node_ref_t dyElem = addOper(transaction, dyElemType, camel::core::uri::IndexArr, dyAt);
    std::vector<gc_node_ref_t> args{dyElem};
    for (size_t c = 0; c < plan.residualTypes.size(); ++c) {
        args.push_back(addAccs(transaction, plan.residualTypes[c], tapeElem, c + 1));
    }
    const gc_node_ref_t pb = draft.addFuncNode(plan.graphs.pullback, plan.graphs.tangentsType);
    draft.setNormInputs(pb, args);
    draft.setRegionResult(bodyRegion, pb);
    draft.setInsertRegion(saved);
    bindEachWithInputs(transaction, reverseEach, pb, draft.nodeRegion(reverseEach));
    std::vector<gc_node_ref_t> results;
    for (size_t c = 0; c < plan.captureTypes.size(); ++c) {
        if (!plan.graphs.tangentIndex(c)) {
            continue;
        }
        const size_t position = *plan.graphs.tangentIndex(c);
        Type *const elemType  = plan.graphs.tangentsType->typeAt(position);
        const gc_node_ref_t projected =
            addProjectionEach(transaction, reverseEach, 0, elemType, position);
        results.push_back(
            sumGradientArray(transaction, projected, plan.captureTypes[c], capturePorts[c]));
    }
    if (carryArray) {
        GUARD(
            plan.elementTypes.size() == 1,
            "autodiff: an EACH over a tuple space has no array gradient rule.");
        const auto position = plan.graphs.tangentIndex(plan.captureTypes.size());
        GUARD(position.has_value(), "autodiff: an iterated array's element has no gradient.");
        Type *const elemType = plan.graphs.tangentsType->typeAt(*position);
        results.push_back(addProjectionEach(transaction, reverseEach, 0, elemType, *position));
    }
    ASSERT(
        results.size() == siteTangents->size(),
        "autodiff: an EACH reverse pass does not return one gradient per site port.");
    setResult(transaction, addAggregate(transaction, siteTangents, results));
}

bool ForwardRewrite::eachSpaceOverGradient(gc_node_ref_t each) {
    for (gc_node_ref_t input : copyOf(draft().normInputsOf(each))) {
        if (carriesGradient(typeOf(transaction_, input)) && dependsOnTangentPort(input)) {
            return true;
        }
    }
    return false;
}

bool ForwardRewrite::walksOneArrayOrStream(gc_node_ref_t each) {
    const auto payload = draft().eachBodyOf(each);
    if (payload.spaceForm != 0) {
        return false;
    }
    const std::vector<gc_node_ref_t> normInputs = copyOf(draft().normInputsOf(each));
    if (normInputs.size() != 1) {
        return false;
    }
    Type *const spaceType = typeOf(transaction_, normInputs.front());
    return spaceType != nullptr &&
           (spaceType->code() == TypeCode::Array || spaceType->code() == TypeCode::Stream);
}

ForwardRewrite::EachShape ForwardRewrite::eachShapeOf(gc_node_ref_t each) {
    EachShape shape;
    for (const uint32_t region : draft().view().regionsOwnedBy(each)) {
        const auto record = draft().view().region(region);
        if (record.kind == camel::graph::RegionKind::EachBody) {
            shape.bodyRegion = region;
            shape.spreads    = record.exit != camel::graph::RegionExit::Value;
        }
        if (record.kind == camel::graph::RegionKind::EachKey) {
            shape.keyed = true;
        }
    }
    return shape;
}

void ForwardRewrite::refuseKeyedEach(gc_node_ref_t each) {
    failAt(draft().nodeOrigin(each), "a keyed 'each' has no derivative rule");
}

void ForwardRewrite::refuseSpreadEach(gc_node_ref_t each) {
    failAt(
        draft().nodeOrigin(each),
        "an 'each' whose round hands out a run has no derivative rule");
}

void ForwardRewrite::refuseSeveralSequencesEach(gc_node_ref_t each) {
    failAt(
        draft().nodeOrigin(each),
        "an 'each' whose iterated space is not one array or stream and whose elements can "
        "carry a gradient has no derivative rule");
}

bool ForwardRewrite::filteredOrArrivedOverGradientSpace(gc_node_ref_t each) {
    const auto payload = draft().eachBodyOf(each);
    if (payload.join == rt::EachJoin::Collect) {
        return false;
    }
    return walksOneArrayOrStream(each) && eachSpaceOverGradient(each);
}

void ForwardRewrite::refuseFilteredOrArrivedEach(gc_node_ref_t each) {
    failAt(
        draft().nodeOrigin(each),
        "an 'each' that filters or collects its rounds in arrival order and whose iterated "
        "array or stream carries a gradient has no rule for that gradient yet");
}

void ForwardRewrite::rewriteEach(gc_node_ref_t each) {
    EachBodyPlan &plan = engine_.eachBodyPlanFor(transaction_, each);
    if (plan.dyType == nullptr || plan.tapeElementType == nullptr) {
        return;
    }
    auto &draft                                 = transaction_.edit();
    Type *const oldType                         = typeOf(transaction_, each);
    const std::vector<gc_node_ref_t> normInputs = copyOf(draft.normInputsOf(each));
    std::optional<gc_node_ref_t> iterable;
    Type *iterableType = nullptr;
    if (!normInputs.empty()) {
        iterable     = normInputs.front();
        iterableType = typeOf(transaction_, *iterable);
    }
    // What of the EACH's space a gradient reaches: the rule carries one array or stream, one
    // round per element, each round's element cotangent going back to the element's position. A
    // space of several sequences, a keyed EACH, a round that hands out a run, and a filter or
    // arrival-order join over an active sequence have no such positional rule: each is refused by
    // name here -- and at the identity classification of the same shape in `run` -- rather than
    // losing the gradient it cannot place.
    const bool spaceOverGradient  = eachSpaceOverGradient(each);
    const bool spaceIsOneSequence = walksOneArrayOrStream(each);
    const bool carryArray         = spaceIsOneSequence && spaceOverGradient;
    const EachShape shape         = eachShapeOf(each);
    const uint32_t bodyRegion     = shape.bodyRegion;
    GUARD(
        bodyRegion != camel::graph::kNoRegion,
        "autodiff: an EACH has no body region to rewrite.");
    if (shape.keyed) {
        refuseKeyedEach(each);
    }
    if (shape.spreads) {
        refuseSpreadEach(each);
    }
    if (!carryArray && spaceOverGradient) {
        refuseSeveralSequencesEach(each);
    }
    if (filteredOrArrivedOverGradientSpace(each)) {
        refuseFilteredOrArrivedEach(each);
    }
    std::vector<Type *> tapeTypes{plan.valueType};
    tapeTypes.insert(tapeTypes.end(), plan.residualTypes.begin(), plan.residualTypes.end());
    if (plan.roundCounter) {
        tapeTypes.push_back(Type::Int64());
    }
    Type *const tapeElem = TupleType::create(tapeTypes);
    // The tape is an ARRAY of the rounds' residuals whatever the EACH hands its users (a loop's
    // tape is its collection slot, an array, over a stream as over an array; design `skeleton`
    // 4, table row EACH). A stream-space EACH that delivers a stream therefore collects its tape
    // here, and the projection below hands the users the stream again, read off the tape.
    if (oldType == nullptr ||
        (oldType->code() != TypeCode::Array && oldType->code() != TypeCode::Stream)) {
        failAt(
            draft.nodeOrigin(each),
            "an 'each' whose result is not an array or a stream has no derivative rule");
    }
    Type *const newType           = ArrayType::create(tapeElem);
    const gc_node_ref_t oldResult = draft.region(bodyRegion).result;
    // The tape is built inside the body region: a region's result has to be a node of that region,
    // and a tuple (or the gate that waits for the old result) made in the parent would be refused
    // by the back end as a result that is not a node the region holds.
    const uint32_t tapeInsert = draft.insertRegion();
    draft.setInsertRegion(bodyRegion);
    std::vector<gc_node_ref_t> components{oldResult};
    components.insert(components.end(), plan.residualValues.begin(), plan.residualValues.end());
    if (plan.roundCounter) {
        components.push_back(addLoopInt(transaction_, 1));
    }
    const gc_node_ref_t fill = addAggregate(transaction_, TupleType::create(tapeTypes), components);
    gc_node_ref_t bodyResult = fill;
    if (oldResult != kInvalidNodeRef && oldResult != fill) {
        bodyResult = gateWaiting(transaction_, fill, oldResult);
    }
    draft.setRegionResult(bodyRegion, bodyResult);
    // The body's result is the EACH's first With input, and that input is what keeps the region's
    // result live: the region now hands out the tape, so the node names the tape from here on.
    std::vector<gc_node_ref_t> eachWith = copyOf(draft.withInputsOf(each));
    if (eachWith.empty()) {
        eachWith.push_back(bodyResult);
    } else {
        eachWith.front() = bodyResult;
    }
    draft.setWithInputs(each, eachWith);
    draft.setInsertRegion(tapeInsert);
    // The node's value changed shape, so its frame slot changes with it: the slot type is the
    // type the frame was laid out with, and a type written only into the header leaves the old
    // shape in the layout (the taped array would be built as the old element type and every
    // reader of the tape would read the wrong tuple). A fresh slot carries the new type; the
    // old one is simply no longer read.
    draft.setNodeDataType(each, newType);
    draft.setNodeDataIndex(each, draft.allocateRuntimeSlot(newType));

    // The projection the users of the EACH now name: the value member of the tape's tuple.
    const gc_node_ref_t projection =
        draft.addEachNode(rt::GCEachBody{.join = rt::EachJoin::Collect, .spaceForm = 0}, oldType);
    const uint32_t projectionRegion =
        draft.addRegion(rt::GCRegionKind::EachBody, draft.nodeRegion(each), projection, 0);
    const uint32_t saved = draft.insertRegion();
    draft.setInsertRegion(projectionRegion);
    const gc_node_ref_t port = addPort(transaction_, tapeElem);
    const std::array<gc_node_ref_t, 1> ports{port};
    draft.setRegionPorts(projectionRegion, ports);
    draft.setRegionParams(
        projectionRegion,
        rewrittenFunctionType(param_vec_t{}, param_vec_t{{tapeElem, false}}, Type::Void()));
    const gc_node_ref_t projectedValue = addAccs(transaction_, plan.valueType, port, 0);
    draft.setRegionResult(projectionRegion, projectedValue);
    draft.setInsertRegion(saved);
    // The projection reads the taped EACH only after the old users have been moved to it; a
    // redirect after the input was written would make the projection read itself.
    redirectValue(each, projection);
    const std::array<gc_node_ref_t, 1> projectionInput{each};
    draft.setNormInputs(projection, projectionInput);
    bindEachWithInputs(transaction_, projection, projectedValue, draft.nodeRegion(projection));

    std::vector<gc_node_ref_t> siteValues = plan.captureValues;
    std::vector<Type *> siteTypes         = plan.captureTypes;
    if (carryArray) {
        siteValues.push_back(*iterable);
        siteTypes.push_back(iterableType);
    }
    const PullbackPlan site = makePlanTypes(siteTypes, oldType, carriesGradient);
    const std::string key   = plan.name + ".reverse";
    const rt::GraphId closureKey =
        engine_.group().reserve("autodiff.each/" + key, key, plan.nameComesFromSource);
    // The reverse closure reads the tape and the captured values the body's rules read. It never
    // reads the iterated array or stream itself: its per-round element gradients are the round's
    // element tangent, projected out of the tape. An iterated stream therefore stays out of the
    // closure's captures (a closure does not capture a stream) while still being the site port the
    // array of those element gradients belongs to.
    std::vector<gc_node_ref_t> closureValues{each};
    for (size_t c = 0; c < plan.captureTypes.size(); ++c) {
        if (plan.graphs.tangentIndex(c)) {
            closureValues.push_back(plan.captureValues[c]);
        }
    }
    auto closure = rt::GraphTransaction::open(closureKey);
    buildEachReverseClosure(
        *closure,
        plan,
        site.tangentsType,
        site.pullbackType->normTypeAt(0),
        carryArray);
    engine_.group().define(closureKey, std::move(closure));
    const gc_node_ref_t pullback = addClosure(
        engine_.group(),
        transaction_,
        closureKey,
        site.pullbackType,
        closureValues);
    CallSite recorded;
    recorded.pullback = pullback;
    recorded.inputs   = std::move(siteValues);
    recorded.plan     = site;
    sites_.emplace(projection, std::move(recorded));
}

void ForwardRewrite::rewriteLoop(gc_node_ref_t loop) {
    const LoopView view(draft(), loop);
    // A `for` over an array: when the array depends on a differentiated value, the loop's reverse
    // pass sends each round's element gradient back into an array gradient carried alongside the
    // state gradients (the reverse of a read by index is a scatter-add, design principles 12.1).
    // The array is then one more site port, after the states, and the body pullback takes one
    // port more, after the captures and the states. An array that no port reaches (a literal) is
    // left out: nothing that can carry a gradient flows into it.
    const auto iterable      = view.iterable();
    Type *const iterableType = iterable ? typeOf(transaction_, *iterable) : nullptr;
    // An array and a stream iterate by position for the reverse here: the stream's tangent is the
    // array of its positions' tangents, so both take the array's element-gradient path below.
    // The element of a tensor iterated by its first axis is a slice; iterating it goes through
    // that kind's own operator and is not a gradient this loop carries.
    const bool streamIterable = iterableType != nullptr && iterableType->code() == TypeCode::Stream;
    const bool carryArray     = iterableType != nullptr &&
                                (iterableType->code() == TypeCode::Array || streamIterable) &&
                                carriesGradient(iterableType) && dependsOnTangentPort(*iterable);
    // The builder may already have given the loop collection slots (an empty-array state whose
    // only use is `append`, Builder::collectLoopAppends). They are part of the loop's value,
    // before the tape, and are preserved here.
    const size_t existingCollections = view.collectionCount();
    // A loop whose value is a stream delivered nothing the builder collected (a delivering loop
    // collects nothing: Builder::collectLoopAppends). Its readers read the sequence of its states
    // after each round -- the stream it hands on -- and an empty run is an empty sequence there.
    // The compiler's own terminal read (`ending`, which every state read after the loop uses) is
    // the one reader that reads the terminal state instead. When the value has any other reader,
    // the plan collects the state after every round into a run of its own, before the tape, and
    // the readers read a stream over that run; when only `ending` reads it, no run is made: no one
    // reads an earlier round, so there is nothing to keep (design principles 3.1). The decision is
    // the reader kind's, never a name's.
    Type *const loopValueType = typeOf(transaction_, loop);
    const bool streamDelivered =
        loopValueType != nullptr && loopValueType->code() == TypeCode::Stream;
    const camel::core::OperId endingOper =
        camel::core::OperatorTable::instance().intern(camel::core::kEndingOperatorUri);
    const auto isEnding = [&](gc_node_ref_t user) {
        const std::span<const std::byte> payload = draft().payloadOf(user);
        return payload.size() >= sizeof(rt::GCOperBody) &&
               reinterpret_cast<const rt::GCOperBody *>(payload.data())->oper == endingOper;
    };
    bool sequenceReader = false;
    if (streamDelivered) {
        for (gc_node_ref_t user : draft().normUsersOf(loop)) {
            if (!isEnding(user)) {
                sequenceReader = true;
                break;
            }
        }
        if (!sequenceReader) {
            for (gc_node_ref_t user : draft().withUsersOf(loop)) {
                if (!isEnding(user)) {
                    sequenceReader = true;
                    break;
                }
            }
        }
    }
    const bool runCollection     = streamDelivered && sequenceReader;
    Type *const deliveredElement = runCollection && asStreamType(loopValueType) != nullptr
                                       ? asStreamType(loopValueType)->elemType()
                                       : nullptr;
    const LoopBodyPlan &bodyPlan = engine_.loopBodyPlanFor(
        transaction_,
        loop,
        view.stateCount(),
        view.iterable().has_value(),
        carryArray,
        runCollection,
        deliveredElement);
    const size_t k = bodyPlan.stateTypes.size();
    const size_t m = bodyPlan.captureTypes.size();
    // A state with no tangent whose next value depends on an active value loses that value's
    // gradient at the round boundary. The body knows which states those are; refuse the loop
    // here, where the source loop is, rather than let the tape skip it (9.9).
    for (size_t j = 0; j < k; ++j) {
        if (!carriesGradient(bodyPlan.stateTypes[j]) && j < bodyPlan.stateNextTainted.size() &&
            bodyPlan.stateNextTainted[j]) {
            failAt(
                draft().nodeOrigin(loop),
                std::format(
                    "a 'loop' state of type '{}' has no gradient channel, but its next value "
                    "depends on a differentiated parameter{}; the loop would drop that "
                    "parameter's contribution without a diagnostic. Make the state carry a "
                    "gradient (a float, or an aggregate of floats), or stop depending on the "
                    "differentiated value",
                    bodyPlan.stateTypes[j]->toString(),
                    whereIs(draft().nodeOrigin(loop))));
        }
    }
    // A loop whose value has no tangent cannot carry a gradient, and one none of whose ports has
    // a tangent has nothing to send back: leave it alone (its captures get no gradient, which is
    // right: they cannot influence the value). Such a plan was not given a tape at all, so it
    // has no collection slots; the count is checked once there is a plan to run.
    if (bodyPlan.dyType == nullptr) {
        // The value has no gradient channel: if anything the loop reads is differentiated, the
        // backward pass refuses it at the loop (it cannot see the body region from here).
        untaped_.insert(loop);
        return;
    }
    // The site's ports: the values the body reads from around it, then the initial states, then
    // the iterated array when its gradient is carried.
    std::vector<Type *> sitePorts = bodyPlan.portTypes;
    if (carryArray) {
        sitePorts.push_back(iterableType);
    }
    bool anyPort = false;
    for (Type *type : sitePorts) {
        anyPort |= carriesGradient(type);
    }
    if (!anyPort) {
        return;
    }
    RunRecord runRecord;
    bool runReadAtLast = false;
    if (!bodyPlan.existingCollectionElemTypes.empty()) {
        // What the run holds is the builder's record of the value a round gives its slot, read
        // against the round's state values: the states in their places, or nothing the record can
        // tell. A run whose record says nothing is never seeded from its last round, and is
        // refused where its last round is read. The record is not the element's type: two float
        // states and a pair of floats are the same types and not the same value.
        runRecord = bodyPlan.existingCollectionRuns.front();
        // The seed reads the last round's place of the run and the state's own place of the loop's
        // value. A reader that takes the rounds whole, hands them on, or asks a round the seed does
        // not read -- the first, or one in the middle -- sends its gradient to a place the seed
        // does not read, where it would be dropped without a diagnostic: refuse that reader here.
        // The reader question was asked where the loop's readers are, in this draft, before any
        // call was rewritten (`askLoopReaders`); the loop may have come into the draft with an
        // inlined function value, so the graph the draft was decoded from does not hold every loop
        // and every reader.
        const auto asked = loopReaders_.find(loop);
        ASSERT(asked != loopReaders_.end(), "autodiff: a rewritten loop was not asked its readers");
        const LoopReaders readers = asked != loopReaders_.end() ? asked->second : LoopReaders{};
        if (!readers.lastRoundOrCount) {
            failAt(
                draft().nodeOrigin(loop),
                std::format(
                    "a 'loop' value is read other than by its last round or its round count{}; "
                    "the reverse pass seeds each state from the run's last round alone, so a "
                    "reader "
                    "of the rounds whole, of the first round, or of a round other than the "
                    "last "
                    "would have its gradient dropped without a diagnostic. Read the last round "
                    "or the round count; a gradient injected at each round is not implemented "
                    "yet",
                    whereIs(draft().nodeOrigin(loop))));
        }
        // A reader of the run's last round is the only one that writes a cotangent at the run's
        // last place: the seed adds the last round to a state's gradient only there. A run nobody
        // read, or one only the round count read, contributes nothing, so the last of a run of no
        // rounds is never taken for a reader the loop does not have.
        runReadAtLast = readers.readsLastRound;
        if (runReadAtLast && !runRecord.holds) {
            failAt(
                draft().nodeOrigin(loop),
                std::format(
                    "a 'loop' hands its rounds back as '{}', and the record of what a round gives "
                    "the run is not built from its states '{}'{}; a reader of the run's last round "
                    "would have its gradient dropped without a diagnostic. Read the state value "
                    "instead of the run's last round",
                    bodyPlan.existingCollectionElemTypes.front()->toString(),
                    bodyPlan.stateValueType->toString(),
                    whereIs(draft().nodeOrigin(loop))));
        }
    }
    ASSERT(
        bodyPlan.existingCollectionTypes.size() == existingCollections,
        "autodiff: a loop's existing collection slots do not match its body's.");
    [[maybe_unused]] const size_t r = bodyPlan.residualTypes.size();

    ASSERT(
        bodyPlan.tapeCollectionTypes.size() == (r == 0 ? 1u : r),
        "autodiff: a loop body's tape slots do not match the values its round collects.");
    // The loop's value becomes (the states..., one array per collection slot): the tape is part of
    // it, collected in place by the executor. It is also what the site's gradient is about: a
    // gradient that arrives at the loop arrives as this tuple's cotangent -- a reader of one place
    // (`->last` reads the first collection) has its adjoint filled in at that place and zeros
    // elsewhere, so the tuple, not one state, is the site's value (`1042`: a loop's value is the
    // run of its states, and the run is one of those collections).
    std::vector<Type *> valueTypes = bodyPlan.stateTypes;
    valueTypes.insert(
        valueTypes.end(),
        bodyPlan.collectionTypes.begin(),
        bodyPlan.collectionTypes.end());
    Type *const valueType   = TupleType::create(valueTypes);
    const PullbackPlan site = makePlanTypes(sitePorts, valueType, carriesGradient);
    // The site's inputs: the values the body reads from around it (the node's captures), then the
    // first values of the state (its Norm inputs), then the iterated array, the order
    // visitCallSite reads them in. The captures are the ones the plan reserved its first ports
    // from, not a fresh reading of the body: building the plan rewrote the body (its calls were
    // differentiated in place), and a node the rewrite added there may read a value from around
    // the loop that the body did not read before. A capture list read now could therefore be
    // longer than the plan's port list, and the site would index past its own ports.
    std::vector<gc_node_ref_t> inputs = bodyPlan.captureValues;
    for (size_t j = 0; j < k; ++j) {
        inputs.push_back(view.initialState(j));
    }
    if (carryArray) {
        inputs.push_back(*iterable);
    }
    // One value per site port, or the backward pass reads a tangent the plan never declared.
    GUARD(
        inputs.size() == site.portTypes.size(),
        std::format(
            "differentiating a 'loop' passes {} values to {} ports of its body's pullback",
            inputs.size(),
            site.portTypes.size()));
    draft().setLoopCollectionCount(loop, static_cast<uint32_t>(bodyPlan.collectionTypes.size()));
    draft().setNodeDataType(loop, valueType);
    draft().setNodeDataIndex(loop, draft().allocateRuntimeSlot(valueType));
    // The loop's users see the state alone; the tapes are read through the node below. A loop that
    // already handed back a tuple -- the states, then the collections it collected before this
    // rewrite -- keeps the readers it has: component 0 is still the state, so a projection of it
    // still names the state, and redirecting it again would make it project its own projection
    // (`:op/access` of an array, which is no read at all). Only a loop that handed back the state
    // itself has readers naming the value, and those take the projection added below.
    const bool valueWasTheState = k == 1 && bodyPlan.existingCollectionTypes.empty();
    const uint64_t origin       = draft().nodeOrigin(loop);
    gc_node_ref_t state         = kInvalidNodeRef;
    // A stream-delivering loop's sequence is the run this plan collects: the reader sees a stream
    // made from that array, on the element type the loop handed on. A reader that reads the whole
    // sequence (a call, a return, an exit) reads this stream; the compiler's own terminal read
    // reads the terminal state instead, and is answered below.
    gc_node_ref_t runArray      = kInvalidNodeRef;
    gc_node_ref_t sequenceValue = kInvalidNodeRef;
    if (bodyPlan.runCollection) {
        runArray = addAccs(
            transaction_,
            bodyPlan.collectionTypes[existingCollections],
            loop,
            static_cast<uint32_t>(k + existingCollections));
        draft().setNodeOrigin(runArray, origin);
        const std::array<gc_node_ref_t, 1> streamArgs{runArray};
        sequenceValue =
            addOper(transaction_, loopValueType, camel::core::kStreamOperatorUri, streamArgs);
        draft().setNodeOrigin(sequenceValue, origin);
    }
    if (k > 1) {
        // More than one state: the value was a tuple of them and stays one, so the readers it has
        // already project it, and the fill that gathers the first k components is the state.
        for (gc_node_ref_t user : draft().normUsersOf(loop)) {
            if (transforms::fillPayloadOf(draft(), user).has_value() &&
                typeOf(transaction_, user) == bodyPlan.stateValueType) {
                state = user;
                break;
            }
        }
    } else if (!valueWasTheState) {
        // One state, and the value was already a tuple (the loop collected before this rewrite):
        // component 0 is still the state, so the projection the programme's own reads use still
        // names it. Reusing that read keeps them where they are; adding a second projection and
        // redirecting onto it would put a read of a read in their place -- `:op/access` of an
        // array, which `__access_value__` refuses because an array has no members.
        state = componentProjectionOf(loop, 0u);
    }
    if (state == kInvalidNodeRef) {
        if (k == 1) {
            state = draft().addMemberReadNode(bodyPlan.stateTypes.front(), 0u);
        } else {
            // The components are added below, once the loop's readers point at this value.
            auto *const empty          = ::Tuple::create(k, mm::autoSpace());
            const gc_node_ref_t source = draft().materializeStaticValue(
                toSlot<camel::core::rtdata::Object *>(empty),
                bodyPlan.stateValueType);
            state = draft().addConstruction(bodyPlan.stateValueType, source, {});
        }
        draft().setNodeOrigin(state, origin);
        // A reader that projects the loop's value keeps naming the loop: the places are the same on
        // the value it hands now -- the states first, then one array per collection, so a
        // collection's place is still that collection -- and only a reader that named the value
        // itself takes the state read. Retargeting a projection makes its source the state read,
        // whose type is one state: an `:op/access` of a scalar is no read at all, and the executor
        // refuses it (`ACCS source node must be composite`). `redirectCallValue` skips a version
        // read for this same reason (`readsCallVersion`).
        // The compiler's terminal read is answered after the tapes are read; it is not a sequence
        // reader and is not redirected here. A stream-delivering loop has no projection of its
        // value (a stream is not composite), so every other reader takes the stream over the run.
        const gc_node_ref_t readers = sequenceValue != kInvalidNodeRef ? sequenceValue : state;
        for (gc_node_ref_t user : copyOf(draft().normUsersOf(loop))) {
            if (isEnding(user) || operAccessPlaceOf(user).has_value()) {
                continue;
            }
            draft()
                .replaceInput(rt::DraftEdgeKind::Data, user, loop, readers, rt::PortRole::Normal);
        }
        for (gc_node_ref_t user : copyOf(draft().withUsersOf(loop))) {
            if (isEnding(user) || operAccessPlaceOf(user).has_value()) {
                continue;
            }
            draft()
                .replaceInput(rt::DraftEdgeKind::Data, user, loop, readers, rt::PortRole::Context);
        }
        redirectAnchors(loop, readers);
        if (k == 1) {
            draft().setNormInputs(state, std::span<const gc_node_ref_t>(&loop, 1));
        } else {
            std::vector<gc_node_ref_t> components;
            for (size_t j = 0; j < k; ++j) {
                const gc_node_ref_t component =
                    addAccs(transaction_, bodyPlan.stateTypes[j], loop, j);
                draft().setNodeOrigin(component, origin);
                components.push_back(component);
            }
            for (const gc_node_ref_t component : components) {
                draft().appendInput(rt::DraftEdgeKind::Data, state, component);
            }
        }
    } else {
        draft().setNodeOrigin(state, origin);
    }
    std::vector<gc_node_ref_t> tapes;
    const size_t runOffset = bodyPlan.runCollection ? 1u : 0u;
    for (size_t c = 0; c < bodyPlan.tapeCollectionTypes.size(); ++c) {
        const gc_node_ref_t tape = addAccs(
            transaction_,
            bodyPlan.tapeCollectionTypes[c],
            loop,
            static_cast<uint32_t>(k + existingCollections + runOffset + c));
        draft().setNodeOrigin(tape, origin);
        tapes.push_back(tape);
    }
    // The compiler's terminal read (`ending`) is the one reader that reads the terminal state and
    // not the sequence: every state read after a loop is built through it. Its result is the pair
    // `(terminal, rounds)`, so give its users that pair assembled from the state the loop left and
    // the number of rounds; zero rounds leave the initial state, which is exactly the terminal a
    // loop that ran no round hands over, and the count is the run's length (or the tape's, when
    // only the terminal is read and no run was collected).
    if (streamDelivered) {
        const gc_node_ref_t roundSource =
            bodyPlan.runCollection ? runArray : (tapes.empty() ? kInvalidNodeRef : tapes.front());
        if (roundSource != kInvalidNodeRef) {
            const std::array<gc_node_ref_t, 1> lenArgs{roundSource};
            const gc_node_ref_t rounds =
                addOper(transaction_, Type::Int64(), camel::core::uri::StructLenArr, lenArgs);
            draft().setNodeOrigin(rounds, origin);
            for (gc_node_ref_t reader : copyOf(draft().normUsersOf(loop))) {
                if (!isEnding(reader)) {
                    continue;
                }
                const std::vector<gc_node_ref_t> pair{state, rounds};
                Type *const pairType      = typeOf(transaction_, reader);
                const gc_node_ref_t value = addAggregate(transaction_, pairType, pair);
                draft().setNodeOrigin(value, origin);
                for (gc_node_ref_t user : copyOf(draft().normUsersOf(reader))) {
                    draft().replaceInput(
                        rt::DraftEdgeKind::Data,
                        user,
                        reader,
                        value,
                        rt::PortRole::Normal);
                }
                for (gc_node_ref_t user : copyOf(draft().withUsersOf(reader))) {
                    draft().replaceInput(
                        rt::DraftEdgeKind::Data,
                        user,
                        reader,
                        value,
                        rt::PortRole::Context);
                }
                redirectAnchors(reader, value);
            }
        }
    }
    // How the reverse pass sees the loop: one slot per gradient it carries, and where in the
    // body pullback's result each comes from.
    ReverseLoop reverse;
    reverse.stateTypes      = bodyPlan.stateTypes;
    reverse.captureTypes    = bodyPlan.captureTypes;
    reverse.residualTypes   = bodyPlan.residualTypes;
    reverse.collectionTypes = bodyPlan.tapeCollectionTypes;
    reverse.stateValueType  = bodyPlan.stateValueType;
    // The run of the states is the collection the builder made for it
    // (`Builder::collectLoopAppends`), or -- for a stream-delivering loop -- the run this plan
    // adds before the tape (see `runCollection` above). Either way the run comes before the tape
    // in the value: the builder's collections first, then this plan's run. A loop with neither
    // has no run at all -- the tape is not one -- and the place the run's cotangent holds is a
    // place in the value's *tangent*, which drops the members it carries nothing for (a discrete
    // state of a tuple state), so it is not the value's place `k`. The type answers that index,
    // the same way it answers the seed's per-state places.
    const size_t runPlace = bodyPlan.runCollection
                                ? k + existingCollections
                                : (bodyPlan.existingCollectionTypes.empty() ? kNoSlot : k);
    reverse.runPart =
        runPlace == kNoSlot
            ? kNoSlot
            : machineryTangentElementIndex(site.valueType, runPlace).value_or(kNoSlot);
    reverse.run           = runRecord;
    reverse.runReadAtLast = runReadAtLast;
    // The run cotangent state belongs to the plan's run of a stream-delivered loop: its element
    // is the delivered states (the declared prefix), and the reverse body adds each round's run
    // cotangent to the states. A builder run is seeded by the additive seed above, from the
    // state's own place and the run's last place; it gets no such state here.
    if (bodyPlan.runCollection) {
        ASSERT(
            bodyPlan.runStateCount <= k,
            "autodiff: a loop's run states do not fit the loop's states.");
        reverse.runElementType = bodyPlan.runElementType;
        reverse.runStates      = bodyPlan.runStateCount;
    }
    // The reverse loop's cotangent is the loop value's own: the tuple the site is about. Its first
    // place is what seeds a state (see the seed below), not a shrunken declaration here.
    reverse.dyType =
        carriesGradient(site.valueType) ? machineryTangentTypeOf(site.valueType) : nullptr;
    reverse.tangentsType    = site.tangentsType;
    reverse.bodyPullback    = bodyPlan.graphs.pullback;
    reverse.origin          = origin;
    reverse.stateTangent.resize(k);
    reverse.captureTangent.resize(m);
    reverse.stateSlot.resize(k, kNoSlot);
    reverse.captureSlot.resize(m, kNoSlot);
    reverse.statePart.resize(k, 0);
    reverse.bodyTangentsType = bodyPlan.graphs.tangentsType;
    // The reverse loop's array gradient starts at zero of the iterable's length. For an array
    // that length comes from the array itself; for a stream it comes from an array of the same
    // length -- the array under `stream(xs)`, the run of the states when its element is the
    // stream's element, or the tape (its length is the number of rounds). The stream's tangent is
    // the array of its positions' tangents, exactly like the array's.
    gc_node_ref_t iterableCapture = iterable ? *iterable : kInvalidNodeRef;
    if (carryArray) {
        reverse.iterableTangentType = machineryTangentTypeOf(iterableType);
        if (streamIterable) {
            const StreamType *const stream = asStreamType(iterableType);
            Type *const element            = stream == nullptr ? nullptr : stream->elemType();
            gc_node_ref_t base             = kInvalidNodeRef;
            const auto isElementArray      = [&](gc_node_ref_t value) {
                const auto *array = asArrayType(typeOf(transaction_, value));
                return element != nullptr && array != nullptr &&
                       typeEquals(array->elemType(), element);
            };
            // The array under `stream(xs)`: the exact primal positions the stream reads.
            const gc_node_ref_t source = ungated(draft(), *iterable);
            if (kindOf(transaction_, source) == camel::graph::NodeKind::Oper) {
                const std::span<const std::byte> payload = draft().payloadOf(source);
                if (payload.size() >= sizeof(rt::GCOperBody) &&
                    reinterpret_cast<const rt::GCOperBody *>(payload.data())->uri() ==
                        camel::core::kStreamOperatorUri) {
                    const std::span<const gc_node_ref_t> streamInputs =
                        draft().normInputsOf(source);
                    if (streamInputs.size() == 1 && isElementArray(streamInputs.front())) {
                        base = streamInputs.front();
                    }
                }
            }
            // A state that is the run of elements (the collector `last` and `collect` read through,
            // and any reader whose state holds the elements themselves): its length is the rounds
            // and its elements are the shapes the zero takes.
            if (base == kInvalidNodeRef) {
                for (size_t j = 0; j < k; ++j) {
                    if (asArrayType(bodyPlan.stateTypes[j]) == nullptr) {
                        continue;
                    }
                    const gc_node_ref_t stateArray = addAccs(
                        transaction_,
                        bodyPlan.stateTypes[j],
                        loop,
                        static_cast<uint32_t>(j));
                    if (isElementArray(stateArray)) {
                        base = stateArray;
                        break;
                    }
                }
            }
            // A tape that collected the elements themselves (the primal an element's pullback
            // reads again, as `fold` does when its combiner computes with the element): its length
            // is the rounds and its elements are the same primal positions.
            if (base == kInvalidNodeRef) {
                for (size_t c = 0; c < tapes.size(); ++c) {
                    if (isElementArray(tapes[c])) {
                        base = tapes[c];
                        break;
                    }
                }
            }
            // The run of a loop that itself delivers a stream: its element is the stream element
            // when the state is what the loop hands on.
            if (base == kInvalidNodeRef && runArray != kInvalidNodeRef &&
                isElementArray(runArray)) {
                base = runArray;
            }
            // No array of the stream's elements exists (a consumer whose state and tapes hold only
            // sums): for an element whose zero is a constant (a scalar) the positions can be made
            // from the round count alone. The zero array this makes is already a cotangent, so the
            // reverse closure's zero of it is that same zero.
            if (base == kInvalidNodeRef && !tapes.empty() && element != nullptr) {
                if (const auto zero = camel::core::zeroTangentConstantOf(element)) {
                    const gc_node_ref_t witness = draft().materializeStaticValue(*zero, element);
                    const std::array<gc_node_ref_t, 1> lenArgs{tapes.front()};
                    const gc_node_ref_t rounds = addOper(
                        transaction_,
                        Type::Int64(),
                        camel::core::uri::StructLenArr,
                        lenArgs);
                    const std::array<gc_node_ref_t, 2> zeroArgs{witness, rounds};
                    base = addOper(
                        transaction_,
                        reverse.iterableTangentType,
                        camel::core::uri::TangentZerosN,
                        zeroArgs);
                }
            }
            if (base == kInvalidNodeRef) {
                failAt(
                    origin,
                    "a loop over a stream whose elements can carry a gradient needs an array of "
                    "the same length to give the stream's gradient: pass the stream as "
                    "'stream(xs)' (or have it delivered by a loop), or stop depending on the "
                    "differentiated value");
            }
            iterableCapture      = base;
            reverse.iterableType = typeOf(transaction_, base);
        } else {
            reverse.iterableType = iterableType;
        }
        reverse.iterableBaseType = reverse.iterableType;
        reverse.arrayTangent   = site.tangentIndex(m + k);
        reverse.elementTangent = bodyPlan.graphs.tangentIndex(m + k);
        ASSERT(
            reverse.arrayTangent && reverse.elementTangent,
            "autodiff: an iterated array with a tangent is a site port and an element port.");
    }
    size_t slot = 1;
    size_t part = 0;
    for (size_t j = 0; j < k; ++j) {
        if (const auto position = site.tangentIndex(m + j)) {
            reverse.stateTangent[j] = position;
            reverse.stateSlot[j]    = slot++;
            reverse.statePart[j]    = part++;
        }
    }

    for (size_t c = 0; c < m; ++c) {
        if (const auto position = site.tangentIndex(c)) {
            reverse.captureTangent[c] = position;
            reverse.captureSlot[c]    = slot++;
        }
    }
    if (carryArray) {
        reverse.arraySlot = slot++;
    }
    // The reverse pass's graph: its condition and body are regions of it, as a program's loops are.
    // It is reserved (not encoded) now; the group re-points the graph references its payload holds
    // when it encodes it, as it does for every member the transformation adds.
    const std::string key        = bodyPlan.name + ".reverse";
    const rt::GraphId closureKey =
        engine_.group().reserve("autodiff.loop/" + key, key, bodyPlan.nameComesFromSource);
    // What the reverse pass captures, in order: the tape, then the captures whose gradient it
    // starts from zero.
    std::vector<gc_node_ref_t> captures;
    for (gc_node_ref_t tape : tapes) {
        captures.push_back(tape);
    }
    for (size_t c = 0; c < m; ++c) {
        if (reverse.captureSlot[c] != kNoSlot) {
            captures.push_back(bodyPlan.captureValues[c]);
        }
    }
    // The array whose length the iterable's zero tangent is taken from (the array itself, or the
    // array standing for a stream's positions).
    if (carryArray) {
        captures.push_back(iterableCapture);
    }
    // The initial states whose zero the run's seed falls back to where the run has no round: the
    // seed reads the state's zero off that value where the zero's operator needs one (a tensor's
    // shape, an array's length), so those states are captured here, in state order -- the same
    // order the reverse closure reads them in. The zero of a scalar is a constant and is not
    // captured.
    if (reverse.runPart != kNoSlot && reverse.runReadAtLast) {
        for (size_t j = 0; j < k; ++j) {
            if (reverse.stateSlot[j] == kNoSlot || !reverse.run.matched[j] ||
                !zeroTangentNeedsValue(reverse.stateTypes[j])) {
                continue;
            }
            captures.push_back(inputs[m + j]);
        }
    }
    auto closure = rt::GraphTransaction::open(closureKey);
    buildReverseClosure(*closure, reverse, captures);
    engine_.group().define(closureKey, std::move(closure));
    const gc_node_ref_t pullback = addClosure(
        engine_.group(),
        transaction_,
        closureKey,
        site.pullbackType,
        captures);
    // The site: the loop's value is `state`; its gradient is the gradient of the loop's value.
    CallSite recorded;
    recorded.pullback = pullback;
    recorded.inputs   = std::move(inputs);
    recorded.plan     = site;
    // The site is keyed by the node that carries the value: the loop itself. A reader of one place
    // is a member read, and `memberReadVjp` accumulates its adjoint on the read's source, so the
    // loop is the node the gradient arrives at; keying the site by a projection would leave that
    // gradient arriving at a node no site answers for.
    sites_.emplace(loop, std::move(recorded));
}

std::optional<gc_node_ref_t> ForwardRewrite::rewriteIndirectCall(gc_node_ref_t call) {
    const std::vector<gc_node_ref_t> withInputs = copyOf(draft().withInputsOf(call));
    if (withInputs.empty()) {
        return std::nullopt;
    }
    // The callee value, behind the gates that order it.
    const gc_node_ref_t fill = ungated(draft(), withInputs.front());
    auto calleeValue         = staticValue(transaction_, fill);
    auto *function           = calleeValue ? fromSlot<::Function *>(*calleeValue) : nullptr;
    // A closure built in this graph: a construction of a function value with the captured values.
    // The bind names a graph; no function value is made for it (see `EvidentFunction`).
    std::vector<gc_node_ref_t> filled; // captured values by closure slot, where filled here
    bool builtHere = false;
    GCGraph *boundGraph = nullptr;
    if (function == nullptr) {
        if (const auto bound = rt::bindOf(draft(), fill); bound.has_value()) {
            const rt::Program *program = draft().program();
            boundGraph = program != nullptr ? program->graph(bound->target) : nullptr;
            if (boundGraph != nullptr) {
                takeBindGraph(boundGraph);
                const size_t n = boundGraph->closureNodes().size();
                filled.assign(n, kInvalidNodeRef);
                builtHere = bound->captures.size() <= n;
                for (size_t k = 0; builtHere && k < bound->captures.size(); ++k) {
                    filled[k] = bound->captures[k];
                }
            }
        }
    }
    if (function == nullptr && !builtHere) {
        // grad(f) and with_grad(f) of static functions that std::macro has not expanded
        // (autodiff applied inside a function being differentiated).
        function = macroCallee(fill);
    }
    GCGraph *graph = nullptr;
    if (function != nullptr && function->graph() != nullptr) {
        graph = engine_.graphOf(function);
    } else if (builtHere) {
        graph = boundGraph;
    }
    if (graph != nullptr) {
        std::vector<gc_node_ref_t> inputs(withInputs.begin() + 1, withInputs.end());
        for (gc_node_ref_t input : draft().normInputsOf(call)) {
            inputs.push_back(input);
        }
        const rt::Program *home = draft().program();
        if (hasRule(home, graph)) {
            FunctionType *type = graph->funcType();
            // A bind's rule is the rule of the graph it names: no function value stands for the
            // bind, so the graph is asked through the value it would be.
            ::Function *rule = function != nullptr && home != nullptr && home->context() != nullptr
                                   ? ruleOf(function, *home->context())
                                   : ruleOfGraph(
                                         home,
                                         graph,
                                         function != nullptr ? function->envTable() : nullptr);
            if (rule == nullptr) {
                failAt(
                    draft().nodeOrigin(call),
                    "a 'vjp' rule of this function is not part of the program being "
                    "differentiated; the rule must be a function the program keeps");
            }
            sites_.emplace(
                call,
                CallSite{
                    .inputs = std::move(inputs),
                    .plan   = makePlanTypes(portTypesOf(type), type->loweredExitType()),
                    .rule   = rule,
                });
            return std::nullopt;
        }
        const size_t captureCount = graph->closureNodes().size();
        if (captureCount != 0 || builtHere) {
            // A closure. Its captured values are inputs of the call like any other: those
            // filled here are the nodes that were captured, the rest are the constants the
            // function value already holds.
            std::vector<gc_node_ref_t> captures(captureCount, kInvalidNodeRef);
            // The constants only the value the graph holds carries: a bind fills its captures
            // here, and has no value to read them from.
            const ::Tuple *held = function != nullptr ? function->tuple() : nullptr;
            for (size_t i = 0; i < captureCount; ++i) {
                if (i < filled.size() && filled[i] != kInvalidNodeRef) {
                    captures[i] = filled[i];
                } else if (held != nullptr && i < held->size()) {
                    // The function value keeps its closure's count; the pullback's slot takes
                    // its own.
                    captures[i] = draft().materializeBorrowedStaticValue(
                        held->get<slot_t>(i),
                        graph->node(graph->closureNodes()[i])->dataType());
                } else {
                    return std::nullopt; // a capture with no value: left to the refusal
                }
            }
            rewriteClosureCall(call, graph, std::move(captures), withInputs.front());
            return std::nullopt;
        }
    } else {
        return std::nullopt; // a function computed at run time
    }
    // A static capture-free function: call its graph directly.
    const uint32_t savedInsert = draft().insertRegion();
    if (part_ != 0) {
        draft().setInsertRegion(part_);
    }
    const gc_node_ref_t direct = draft().addFuncNode(graph->id(), typeOf(transaction_, call));
    // The call it replaces may stand in an arm or in a spliced body's region: the direct call
    // keeps the call's own region, or a wait the body's effect carried beside the caller's chain
    // becomes a second statement following the chain's previous one.
    draft().setNodeRegion(direct, draft().nodeRegion(call));
    draft().setWithInputs(direct, std::span(withInputs).subspan(1));
    draft().setNormInputs(direct, copyOf(draft().normInputsOf(call)));
    // The call ran after its callee value was there; keep what that value waited for.
    takeSyncPlace(call, direct);
    inheritBlockWaits(direct, withInputs.front());
    draft().replaceAllValueUses(call, direct);
    if (draft().outputNode() == call) {
        draft().setOutputNode(direct);
    }
    if (draft().exitNode() == call) {
        draft().setExitNode(direct);
    }
    if (draft().returnNode() == call) {
        draft().setReturnNode(direct, draft().returnKind());
    }
    draft().eraseNode(call);
    // The call may have been a region's result (an arm whose value is the call): the region now
    // ends in the direct call.
    for (uint32_t r = 0; r < draft().regionCount(); ++r) {
        if (draft().region(r).result == call) {
            draft().setRegionResult(r, direct);
        }
    }
    if (part_ != 0) {
        draft().setInsertRegion(savedInsert);
    }
    return direct;
}

void ForwardRewrite::rewriteClosureCall(
    gc_node_ref_t call, GCGraph *graph, std::vector<gc_node_ref_t> captures,
    gc_node_ref_t calleeValue) {
    FunctionType *type            = graph->funcType();
    std::vector<Type *> portTypes = portTypesOf(graph->view());
    for (gc_node_ref_t capture : graph->closureNodes()) {
        portTypes.push_back(graph->node(capture)->dataType());
    }
    const bool carriesFlow =
        machineryTangentTypeOf(type->loweredExitType()) != nullptr && anyTangent(portTypes);
    if (!carriesFlow || graph->isMacro()) {
        return; // nothing to differentiate: the call stays, a constant to the reverse pass
    }
    const std::vector<gc_node_ref_t> withInputs = copyOf(draft().withInputsOf(call));
    std::vector<gc_node_ref_t> norm             = copyOf(draft().normInputsOf(call));
    norm.insert(norm.end(), captures.begin(), captures.end());
    std::vector<gc_node_ref_t> inputs(withInputs.begin() + 1, withInputs.end());
    inputs.insert(inputs.end(), norm.begin(), norm.end());
    if (inputs.size() != portTypes.size()) {
        fail(
            std::format(
                "call of a closure passes {} values to {} ports and captures{}",
                inputs.size(),
                portTypes.size(),
                whereIs(draft().nodeOrigin(call))));
    }
    const PullbackPlan &plan = engine_.planForClosure(graph);

    // The call being replaced belongs to the region being rewritten; every node that replaces it
    // must stay in that region (an arm's call must not end up between the PICK and its merge).
    const uint32_t savedInsert = draft().insertRegion();
    if (part_ != 0) {
        draft().setInsertRegion(part_);
    }
    const gc_node_ref_t direct = draft().addFuncNode(graph->id(), typeOf(transaction_, call));
    draft().setNodeOrigin(direct, draft().nodeOrigin(call));
    // The call it replaces may stand in an arm or in a spliced body's region: the direct call
    // keeps the call's own region, or a wait the body's effect carried beside the caller's chain
    // becomes a second statement following the chain's previous one.
    draft().setNodeRegion(direct, draft().nodeRegion(call));
    draft().setWithInputs(direct, std::span(withInputs).subspan(1));
    draft().setNormInputs(direct, norm);
    // The call ran after the closure was built; keep what the closure waited for.
    takeSyncPlace(call, direct);
    inheritBlockWaits(direct, calleeValue);
    // Everything that named the call names the direct call now: its users, the site records that
    // already read its value, the graph's own result, and the region whose result it is (a loop
    // body or an arm whose value is the closure call). `split` then carries the same uses to the
    // value half of the pair.
    redirectValue(call, direct);
    draft().eraseNode(call);
    const size_t versions = retarget(direct, plan);
    split(direct, plan, std::move(inputs), versions);
    if (part_ != 0) {
        draft().setInsertRegion(savedInsert);
    }
}

::Function *ForwardRewrite::macroCallee(gc_node_ref_t callee) {
    if (kindOf(transaction_, callee) != camel::graph::NodeKind::Oper) {
        return nullptr;
    }
    const auto *body = reinterpret_cast<const rt::GCOperBody *>(draft().payloadOf(callee).data());
    // The operators of this module that take a function, recognised by id. (A custom rule
    // is a declaration tag now, `#vjp(rule)`: it is not a call of an operator.) The `has_aux`
    // forms are the same transforms over a function whose result is the pair `(value, aux)`.
    static const camel::core::OperId kGrad =
        camel::core::OperatorTable::instance().intern("autodiff:grad");
    static const camel::core::OperId kValueAndGrad =
        camel::core::OperatorTable::instance().intern("autodiff:with_grad");
    static const camel::core::OperId kGradAux =
        camel::core::OperatorTable::instance().intern("autodiff:grad_aux");
    static const camel::core::OperId kValueAndGradAux =
        camel::core::OperatorTable::instance().intern("autodiff:with_grad_aux");
    const camel::core::OperId oper = body->oper;
    const auto staticFunction      = [&](gc_node_ref_t node) -> ::Function      *{
        const auto value = staticValue(transaction_, node);
        auto *function   = value ? fromSlot<::Function *>(*value) : nullptr;
        return function && function->graph() ? function : nullptr;
    };
    const auto norm          = draft().normInputsOf(callee);
    ::Function *result       = nullptr;
    const bool withValue     = oper == kValueAndGrad || oper == kValueAndGradAux;
    const bool hasAux        = oper == kGradAux || oper == kValueAndGradAux;
    const bool takesFunction = oper == kGrad || oper == kValueAndGrad || hasAux;
    if (takesFunction && norm.size() == (hasAux ? 2u : 1u)) {
        ::Function *function = staticFunction(norm.front());
        if (function == nullptr) {
            return nullptr;
        }
        const GradientGraph gradient =
            buildGradientGraph(engine_.context(), function, withValue, hasAux);
        // The gradient reads the same captured values as f and keeps its table: the names its calls
        // use are the ones the value it was made from resolved them in.
        result = ::Function::create(
            gradient.graph,
            function->tupleType(),
            mm::autoSpace(),
            function->envTable());
        if (::Tuple *closure = function->tuple()) {
            for (size_t i = 0; i < closure->size(); ++i) {
                result->tuple()->set<slot_t>(i, closure->get<slot_t>(i), function->tupleType());
            }
        }
    } else {
        return nullptr;
    }
    // Kept alive while the transformation runs; it may allocate.
    roots_.emplace_back(mm::autoSpace(), result, result->graph()->funcType(), "autodiff.macro");
    return result;
}

void ForwardRewrite::rewriteCall(gc_node_ref_t call) {
    auto *callee = calleeOf(transaction_, call);
    if (callee == nullptr) {
        fail("found a call without a callee graph");
    }
    FunctionType *type     = callee->funcType();
    const auto portTypes   = directCallPortTypesOf(callee->view());
    // What a call of the callee is worth: its declared result and, beside it, the final value of
    // each `var` parameter (FunctionType::loweredExitType), which flows to the caller's names.
    Type *valueType        = type->loweredExitType();
    const bool carriesFlow = machineryTangentTypeOf(valueType) != nullptr && anyTangent(portTypes);
    if (!carriesFlow || callee->isMacro()) {
        return;
    }
    if (hasRule(draft().program(), callee)) {
        // The declaration has a custom rule (`#vjp(rule)`): the call computes its ordinary
        // value as it is, and the rule, not the body, gives the gradient. The call is a site
        // the backward pass replaces (visitRuleSite), as a call through a function value is.
        ::Function *rule = ruleOfGraph(draft().program(), callee);
        if (rule == nullptr) {
            failAt(
                draft().nodeOrigin(call),
                std::format(
                    "the 'vjp' rule of '{}' is not part of the program being differentiated; "
                    "the rule must be a function the program keeps",
                    callee->name()));
        }
        std::vector<gc_node_ref_t> siteInputs = copyOf(draft().withInputsOf(call));
        for (gc_node_ref_t input : draft().normInputsOf(call)) {
            siteInputs.push_back(input);
        }
        if (siteInputs.size() != portTypes.size()) {
            fail(
                std::format(
                    "call of '{}' passes {} arguments to {} ports",
                    callee->name(),
                    siteInputs.size(),
                    portTypes.size()));
        }
        sites_.emplace(
            call,
            CallSite{
                .inputs = std::move(siteInputs),
                .plan   = makePlanTypes(portTypes, valueType),
                .rule   = rule,
            });
        return;
    }
    std::vector<gc_node_ref_t> inputs = copyOf(draft().withInputsOf(call));
    for (gc_node_ref_t input : draft().normInputsOf(call)) {
        inputs.push_back(input);
    }
    if (inputs.size() != portTypes.size()) {
        fail(
            std::format(
                "call of '{}' passes {} arguments to {} ports",
                callee->name(),
                inputs.size(),
                portTypes.size()));
    }
    engine_.noteCallOrigin(static_cast<camel::source::origin_id_t>(draft().nodeOrigin(call)));
    const PullbackPlan &plan = engine_.planFor(callee);
    const size_t versions    = retarget(call, plan);
    split(call, plan, std::move(inputs), versions);
}

void ForwardRewrite::rewriteBranch(gc_node_ref_t join) {
    Type *valueType = typeOf(transaction_, join);
    if (machineryTangentTypeOf(valueType) == nullptr) {
        return;
    }
    const std::vector<gc_node_ref_t> arms = copyOf(draft().view().armResultsOf(join));
    if (arms.empty()) {
        return;
    }
    // The branch node is the value and owns the arms, which are regions of this graph.
    const gc_node_ref_t pick = join;
    // Each arm is a region of this graph; the values the arms read from outside them are the
    // ports of the pullback the branch returns. An arm's rewrite can introduce new reads (a
    // closure called inside the arm reads what it captured, which the arm did not read before),
    // so the arms are rewritten first and the ports are collected afterwards.
    std::vector<uint32_t> regions;
    for (size_t i = 0; i < arms.size(); ++i) {
        const uint32_t region = draft().armRegionOf(pick, i);
        if (region == 0) {
            fail("a branch arm is not a region of the graph; differentiate before lowering it");
        }
        if (!draft().regionPortsOf(region).empty()) {
            fail("a branch arm with ports is not supported; differentiate before inlining it");
        }
        regions.push_back(region);
    }
    struct ArmRewrite {
        GraphScope scope;
        std::unique_ptr<ForwardRewrite> rewrite;
        gc_node_ref_t value = kInvalidNodeRef;
    };
    std::vector<ArmRewrite> rewritten(regions.size());
    for (size_t i = 0; i < regions.size(); ++i) {
        const uint32_t region = regions[i];
        ArmRewrite &arm       = rewritten[i];
        arm.scope             = GraphScope{
            .role      = GraphRole::BranchArm,
            .enclosing = engine_.ownersOf(&transaction_, region),
            .recursive = scope_.recursive,
        };
        // The function whose graph holds the arm: a call of it from the arm is its recursion.
        arm.scope.enclosing.insert(scope_.enclosing.begin(), scope_.enclosing.end());
        // An arm brought into this graph by inlining a function's body is still that function's
        // arm: the INLINE regions around it name the functions it came from.
        for (uint32_t r = draft().region(region).parent;; r = draft().region(r).parent) {
            const auto &parent = draft().region(r);
            if (parent.kind == rt::GCRegionKind::Inline && parent.inlineOf != rt::kInvalidGraphId &&
                draft().program() != nullptr) {
                if (auto *function = draft().program()->graph(parent.inlineOf)) {
                    arm.scope.enclosing.insert(function);
                }
            }
            if (r == 0) {
                break;
            }
        }
        arm.rewrite = std::make_unique<ForwardRewrite>(engine_, transaction_, arm.scope, region);
        arm.rewrite->run();
        // A recursive call found while this arm was rewritten names the function the arm is
        // inside of: a refusal in the arm then says the function is a parameter of it, rather
        // than that the value comes from outside the arm.
        if (arm.scope.recursive.empty()) {
            for (auto *function : arm.scope.enclosing) {
                if (engine_.isRecursive(function)) {
                    arm.scope.recursive = function->name();
                    break;
                }
            }
        }
    }
    // The merge may have been given new arm values by the rewrites.
    const std::vector<gc_node_ref_t> armValues = copyOf(draft().view().armResultsOf(join));
    std::vector<gc_node_ref_t> shared;
    for (size_t i = 0; i < regions.size(); ++i) {
        std::vector<gc_node_ref_t> externals = externalInputsOf(transaction_, regions[i]);
        // An arm that hands a value from outside itself out whole -- `if c then w else ...` with
        // `w` a parameter or another value the body already computed -- reads that value and passes
        // it on, and the value is held by none of the arm's own nodes, so `externalInputsOf` does
        // not name it. The arm's own result does: a value the arm hands out is one of the values
        // this pullback returns a tangent for, and without it that arm's tangent is a zero the
        // caller never asked for (design principles 12.1: the derivative of handing a value out is
        // the identity, not nothing).
        const gc_node_ref_t armValue = i < armValues.size() ? armValues[i] : kInvalidNodeRef;
        if (armValue != kInvalidNodeRef && draft().alive(armValue) &&
            std::find(externals.begin(), externals.end(), armValue) == externals.end() &&
            !regionMember(transaction_, draft().nodeRegion(armValue), regions[i])) {
            externals.push_back(armValue);
        }
        refuseFunctionValuesReadAsData(transaction_, regions[i], externals);
        for (gc_node_ref_t input : externals) {
            if (std::find(shared.begin(), shared.end(), input) == shared.end()) {
                shared.push_back(input);
            }
        }
        gc_node_ref_t value = draft().region(regions[i]).result;
        if (value != kInvalidNodeRef && !draft().alive(value)) {
            value = kInvalidNodeRef;
        }
        if (value == kInvalidNodeRef) {
            // The optimizer may hoist an arm's value out of the arm (a constant arm becomes a
            // DATA node in the body), leaving the region without a result. The value the merge is
            // passed is the arm's value all the same.
            value = i < armValues.size() ? armValues[i] : kInvalidNodeRef;
            if (value != kInvalidNodeRef && !draft().alive(value)) {
                value = kInvalidNodeRef;
            }
        }
        if (value == kInvalidNodeRef) {
            fail("a branch arm has no result");
        }
        rewritten[i].value = value;
    }
    std::vector<Type *> sharedTypes;
    for (gc_node_ref_t input : shared) {
        sharedTypes.push_back(typeOf(transaction_, input));
    }
    const PullbackPlan types = makePlanTypes(sharedTypes, valueType);
    const std::unordered_set<gc_node_ref_t> boundary(shared.begin(), shared.end());
    std::vector<gc_node_ref_t> armResults;

    for (size_t i = 0; i < regions.size(); ++i) {
        const uint32_t region     = regions[i];
        ArmRewrite &arm           = rewritten[i];
        const gc_node_ref_t value = arm.value;
        // The identity is the one the arm's plan reserves below; define() stamps it.
        auto pullbackOwner = rt::GraphTransaction::open(rt::kInvalidGraphId);
        auto &pullback     = pullbackOwner->edit();
        pullback.setFuncType(types.pullbackType);
        const gc_node_ref_t dy = addPort(*pullbackOwner, machineryTangentTypeOf(valueType));
        pullback.appendNormPort(dy);
        std::vector<gc_node_ref_t> differentiated;
        for (gc_node_ref_t input : shared) {
            differentiated.push_back(input);
        }
        Backward backward(
            engine_,
            transaction_,
            *pullbackOwner,
            arm.rewrite->sites(),
            arm.scope,
            engine_.refusals(),
            std::move(differentiated),
            /*residualPorts=*/false,
            boundary,
            arm.rewrite->untapedLoops(),
            arm.rewrite->identityEaches());
        backward.seed(value, dy);
        std::vector<gc_node_ref_t> order = valueOrder(transaction_, value, region);
        order.insert(order.begin(), shared.begin(), shared.end());
        backward.run(order);
        std::vector<gc_node_ref_t> tangents;
        for (size_t p = 0; p < shared.size(); ++p) {
            if (types.tangentIndex(p)) {
                tangents.push_back(backward.gradient(shared[p]));
            }
        }
        setResult(*pullbackOwner, addAggregate(*pullbackOwner, types.tangentsType, tangents));
        pruneUnreachable(*pullbackOwner);
        const std::vector<gc_node_ref_t> captured = backward.finishCaptures();
        const PullbackPlan armPlan = engine_.reserveRegionPullback(
            std::format("arm{}.{}", static_cast<size_t>(region), i),
            types,
            false);
        const uint32_t savedRegion = draft().insertRegion();
        draft().setInsertRegion(region);
        const gc_node_ref_t closure = addClosure(
            engine_.group(),
            transaction_,
            armPlan.pullback,
            types.pullbackType,
            captured);
        const std::array<gc_node_ref_t, 2> pair{value, closure};
        const gc_node_ref_t result    = addAggregate(transaction_, types.forwardValueType, pair);
        const gc_node_ref_t oldResult = draft().region(region).result;
        gc_node_ref_t armResult       = result;
        if (oldResult != kInvalidNodeRef && oldResult != result) {
            armResult = gateWaiting(transaction_, result, oldResult);
        }
        draft().setRegionResult(region, armResult);
        armResults.push_back(armResult);
        draft().setInsertRegion(savedRegion);
        engine_.group().define(armPlan.pullback, std::move(pullbackOwner));
    }
    // The branch reads its selector, then the value each arm hands on.
    std::vector<gc_node_ref_t> branchInputs{draft().normInputsOf(join).front()};
    branchInputs.insert(branchInputs.end(), armResults.begin(), armResults.end());
    draft().setNormInputs(join, branchInputs);
    draft().setNodeDataType(join, types.forwardValueType);
    draft().setNodeDataIndex(join, draft().allocateRuntimeSlot(types.forwardValueType));
    split(join, types, shared);
}

// ---------------------------------------------------------------- backward impl

gc_node_ref_t Backward::ref(gc_node_ref_t primal) {
    if (inPlace_) {
        return primal;
    }
    if (auto it = toTarget_.find(primal); it != toTarget_.end()) {
        return it->second;
    }
    gc_node_ref_t node = kInvalidNodeRef;
    if (auto value = staticValue(forwardTransaction_, primal)) {
        // Constants are copied rather than captured. The forward graph keeps its count; the
        // pullback's slot takes its own.
        node = target().materializeBorrowedStaticValue(*value, typeOf(forwardTransaction_, primal));
    } else if (residualPorts_) {
        // The tape mode: the residual is a parameter of the pullback, in the order it is first
        // read, so a loop can hand each round's collected value to the same graph. A function
        // value is not one of those values (design principles 12.1: the residuals are values, not
        // closures): a site's pullback is a known graph, so the pullback graph builds that
        // closure here out of the very values the tape does carry -- the call's arguments and the
        // call's value, in the order the pullback first read them -- and the reverse pass calls
        // it with the tape's residuals.
        if (const CallSite *const site = siteOfPullback(primal); site != nullptr) {
            node = siteClosure(site);
        }
        if (node == kInvalidNodeRef) {
            node = addPort(targetTransaction_, typeOf(forwardTransaction_, primal));
            target().appendNormPort(node);
            captures_.push_back(primal);
        }
    } else {
        node = addPort(targetTransaction_, typeOf(forwardTransaction_, primal));
        target().appendClosureNode(node);
        captures_.push_back(primal);
    }
    toTarget_.emplace(primal, node);
    toPrimal_.emplace(node, primal);
    return node;
}

const CallSite *Backward::siteOfPullback(gc_node_ref_t node) {
    if (!pullbackSitesBuilt_) {
        pullbackSitesBuilt_ = true;
        for (const auto &[value, site] : sites_) {
            pullbackSites_.emplace(site.pullback, &site);
        }
    }
    const auto it = pullbackSites_.find(node);
    return it == pullbackSites_.end() ? nullptr : it->second;
}

gc_node_ref_t Backward::siteClosure(const CallSite *const site) {
    const std::vector<size_t> *const layout = engine_.pullbackCapturePorts(site->plan.pullback);
    if (layout == nullptr || site->call == kInvalidNodeRef || site->value == kInvalidNodeRef) {
        return kInvalidNodeRef;
    }
    const auto args = forward().normInputsOf(site->call);
    std::vector<gc_node_ref_t> captures;
    captures.reserve(layout->size());
    for (const size_t position : *layout) {
        const gc_node_ref_t captured = position == kCapturedValue ? site->value
                                       : position < args.size()   ? args[position]
                                                                  : kInvalidNodeRef;
        if (captured == kInvalidNodeRef) {
            return kInvalidNodeRef;
        }
        captures.push_back(ref(captured));
    }
    return addClosure(
        engine_.group(),
        targetTransaction_,
        site->plan.pullback,
        site->plan.pullbackType,
        captures);
}

std::optional<gc_node_ref_t> Backward::primalOf(gc_node_ref_t target) const {
    if (inPlace_) {
        return primals_.contains(target) ? std::optional(target) : std::nullopt;
    }
    if (auto it = toPrimal_.find(target); it != toPrimal_.end()) {
        return it->second;
    }
    return std::nullopt;
}

std::optional<vjp_node_t> Backward::gradientOf(vjp_node_t node) const {
    const auto primal = primalOf(node);
    if (!primal) {
        return std::nullopt;
    }
    auto it = gradients_.find(*primal);
    if (it == gradients_.end() || it->second.empty()) {
        return std::nullopt;
    }
    return const_cast<Backward *>(this)->gradient(*primal);
}

void Backward::accumulateGradient(vjp_node_t node, vjp_node_t gradient) {
    if (const auto primal = primalOf(node)) {
        accumulate(*primal, gradient);
    }
}

// The member-wise half of `accumulateGradient`, and the shape the accumulator already keeps
// (`Tangent::elements`): one field's gradient goes into that field's own slot, and the fields
// nobody wrote stay empty until `materialize` reads the whole gradient and puts the zero of each
// of them in its place -- the same value the caller would have built member by member, with the
// zero of every *other* member built once instead of once per read.
bool Backward::accumulateMemberGradient(gc_node_ref_t node, size_t index, gc_node_ref_t gradient) {
    const auto primal = primalOf(node);
    if (!primal) {
        return false;
    }
    Type *type = typeOf(forwardTransaction_, *primal);
    if (!isAggregate(type) || index >= aggregateSize(type)) {
        return false;
    }
    if (!active_.contains(*primal)) {
        return true; // a value no parameter flows into: `accumulate` drops the gradient too
    }
    ++contributions_[*primal];
    accumulateInto(
        gradients_[*primal].elements[index],
        aggregateElement(type, index),
        gradient,
        *primal);
    return true;
}

bool Backward::isActive(vjp_node_t node) const {
    const auto primal = primalOf(node);
    return primal && active_.contains(*primal);
}

void Backward::accumulate(gc_node_ref_t primal, gc_node_ref_t gradient) {
    if (!active_.contains(primal)) {
        return; // a constant, or a value no parameter flows into
    }
    ++contributions_[primal];
    accumulateInto(gradients_[primal], typeOf(forwardTransaction_, primal), gradient, primal);
}

void Backward::accumulateInto(
    Tangent &tangent, Type *primalType, gc_node_ref_t gradient, gc_node_ref_t at) {
    ASSERT(tangent.materialized == kInvalidNodeRef, "autodiff: gradient changed after use.");
    if (isAggregate(primalType)) {
        // Keep aggregates element-wise: split a whole-value gradient into its elements.
        Type *tangentType = machineryTangentTypeOf(primalType);
        for (size_t i = 0; i < aggregateSize(primalType); ++i) {
            const auto position = machineryTangentElementIndex(primalType, i);
            if (!position) {
                continue;
            }
            const gc_node_ref_t element =
                addField(targetTransaction_, tangentType, gradient, *position);
            accumulateInto(tangent.elements[i], aggregateElement(primalType, i), element, at);
        }
        return;
    }
    checkGradientType(primalType, gradient, at);
    tangent.value =
        tangent.value == kInvalidNodeRef ? gradient : add(primalType, tangent.value, gradient);
}

/// The element type of a gradient has to be the element type of the value it is the gradient of:
/// the accumulator stores the node where the value is read at its own width, so a gradient of
/// another width is a wrong number with no sign of it (design principles 12.1). This is not the
/// place to decide that a gradient may be *dropped*: a rule that stops a gradient adds none at all
/// (`noGradient`, for a discrete input), and what is missing is materialized as the zero of the
/// right type -- not a converted gradient.
void Backward::checkGradientType(Type *primalType, gc_node_ref_t gradient, gc_node_ref_t at) {
    Type *expected = tangentElementType(primalType);
    Type *given    = tangentElementType(typeOf(targetTransaction_, gradient));
    if (expected == nullptr || given == nullptr || expected->code() == given->code()) {
        return;
    }
    const gc_node_ref_t where = producing_ != kInvalidNodeRef ? producing_ : at;
    const uint64_t origin     = where != kInvalidNodeRef ? forward().nodeOrigin(where) : 0;
    failGradientType(
        origin,
        primalType->toString(),
        given->toString(),
        std::format("{} produced it{}", producerOf(gradient), whereIs(origin)));
}

/// What produced the gradient node `gradient`, for the refusal that names it: the derivative rule's
/// operator (the usual case), or the kind of value the rule handed over.
std::string Backward::producerOf(gc_node_ref_t gradient) const {
    switch (kindOf(targetTransaction_, gradient)) {
    case camel::graph::NodeKind::Oper: {
        const auto payload = target().payloadOf(gradient);
        if (payload.size() >= sizeof(rt::GCOperBody)) {
            const auto *body = reinterpret_cast<const rt::GCOperBody *>(payload.data());
            return std::format("operator '{}'", body->uri());
        }
        return "an operator of the derivative rule";
    }
    case camel::graph::NodeKind::Data:
        return "a constant of the derivative rule";
    case camel::graph::NodeKind::Port:
        return "an argument of the derivative rule";
    case camel::graph::NodeKind::Call:
        return "the derivative rule";
    case camel::graph::NodeKind::Bind:
        return "a closure of the derivative rule";
    case camel::graph::NodeKind::Func:
    case camel::graph::NodeKind::Pick:
    case camel::graph::NodeKind::Loop:
    case camel::graph::NodeKind::Gate:
    case camel::graph::NodeKind::Each:
    case camel::graph::NodeKind::Join:
        return "the derivative rule";
    }
}

void Backward::mergeInto(Tangent &tangent, Type *primalType, Tangent &&other, gc_node_ref_t at) {
    if (other.value != kInvalidNodeRef) {
        accumulateInto(tangent, primalType, other.value, at);
    }
    for (auto &[index, element] : other.elements) {
        mergeInto(
            tangent.elements[index],
            aggregateElement(primalType, index),
            std::move(element),
            at);
    }
}

gc_node_ref_t Backward::add(Type *primalType, gc_node_ref_t lhs, gc_node_ref_t rhs) {
    const TangentSpace *space = DerivativeRegistry::instance().findTangentSpace(primalType);
    if (space == nullptr || space->addUri.empty()) {
        if (const auto discrete = discreteZeroSlot(primalType)) {
            // Two zeros of a discrete value add to the zero of its own type (design principles
            // 12.1): it carries no gradient, and the user's gradient keeps such a member in its
            // place, at its own type.
            return target().materializeStaticValue(*discrete, primalType);
        }
        fail(std::format("cannot add gradients of type '{}'", primalType->toString()));
    }
    const std::array<gc_node_ref_t, 2> inputs{lhs, rhs};
    return autodiff::addOper(
        targetTransaction_,
        tangentNodeType(primalType),
        space->addUri,
        inputs);
}

gc_node_ref_t Backward::zero(Type *primalType, gc_node_ref_t primal, TangentAudience audience) {
    if (isAggregate(primalType)) {
        Tangent none;
        return materialize(none, primalType, primal, audience);
    }
    const TangentSpace *space = DerivativeRegistry::instance().findTangentSpace(primalType);
    if (space == nullptr) {
        if (const auto discrete = discreteZeroSlot(primalType)) {
            // The zero of a discrete scalar, at its own type: the user's gradient keeps such a
            // member at the zero of its own type and shape (`gradientTypeOf` would have given the
            // parameter no gradient at all if it stood alone, and the machinery drops it).
            return target().materializeStaticValue(*discrete, primalType);
        }
        fail(std::format("no zero gradient for type '{}'", primalType->toString()));
    }
    if (space->zero) {
        return target().materializeStaticValue(*space->zero, tangentNodeType(primalType));
    }
    const gc_node_ref_t value = primal;
    return autodiff::addOper(
        targetTransaction_,
        tangentNodeType(primalType),
        space->zerosLikeUri,
        std::span<const gc_node_ref_t>(&value, 1));
}

// `primal` is the target-graph node of the primal value, used for zeros only.
gc_node_ref_t Backward::materialize(
    Tangent &tangent, Type *primalType, gc_node_ref_t primal, TangentAudience audience) {
    if (tangent.materialized != kInvalidNodeRef) {
        return tangent.materialized;
    }
    if (!isAggregate(primalType)) {
        tangent.materialized =
            tangent.value != kInvalidNodeRef ? tangent.value : zero(primalType, primal, audience);
        return tangent.materialized;
    }
    std::vector<gc_node_ref_t> values;
    for (size_t i = 0; i < aggregateSize(primalType); ++i) {
        // Which elements the tangent keeps is the audience's answer: the machinery's tangent drops
        // the members that need no gradient, the user's gradient keeps every member of a parameter
        // that has one (a discrete member included, at the zero of its own type).
        if (!tangentPositionFor(primalType, i, audience)) {
            continue;
        }
        Type *elementType = aggregateElement(primalType, i);
        auto it           = tangent.elements.find(i);
        const bool needsPrimal =
            it == tangent.elements.end() || it->second.empty() || isAggregate(elementType);
        const gc_node_ref_t element =
            needsPrimal ? addField(targetTransaction_, primalType, primal, i) : kInvalidNodeRef;
        if (it == tangent.elements.end()) {
            values.push_back(zero(elementType, element, audience));
        } else {
            values.push_back(materialize(it->second, elementType, element, audience));
        }
    }
    tangent.materialized =
        addAggregate(targetTransaction_, tangentTypeFor(primalType, audience), values);
    return tangent.materialized;
}

gc_node_ref_t Backward::gradient(gc_node_ref_t primal) {
    Type *type       = typeOf(forwardTransaction_, primal);
    Tangent &tangent = gradients_[primal];
    if (tangent.materialized != kInvalidNodeRef) {
        return tangent.materialized;
    }
    // The primal value is only read for zeros; avoid capturing it otherwise.
    const bool needsPrimal = tangent.empty() || isAggregate(type);
    return materialize(
        tangent,
        type,
        needsPrimal ? ref(primal) : kInvalidNodeRef,
        TangentAudience::Machinery);
}

gc_node_ref_t Backward::userGradient(gc_node_ref_t primal) {
    Type *type       = typeOf(forwardTransaction_, primal);
    Tangent &tangent = gradients_[primal];
    // The gradient the user is handed is built for the *user*'s question, not the tape's: it has
    // the parameter's own gradient type (`gradientTypeOf`), a discrete member included. Whatever
    // the tape materialized for the same node is a different value of a different type, so this
    // builds its own.
    tangent.materialized = kInvalidNodeRef;
    return materialize(tangent, type, ref(primal), TangentAudience::User);
}

// A Map or a Set has no tangent, so activity would end at one, and what is read back out of
// it would be taken for a constant: a wrong gradient without a word. A collection that holds
// differentiable values and is built from an active value is refused instead, where it is
// built. One that does not depend on a parameter is a constant like any other.
void Backward::refuseActiveCollection(gc_node_ref_t node, Type *type) {
    const type::CollectionType *coll = type::asCollectionType(type);
    if (coll == nullptr) {
        return;
    }
    const bool differentiable =
        machineryTangentTypeOf(coll->keyType()) != nullptr ||
        (coll->valueType() != nullptr && machineryTangentTypeOf(coll->valueType()) != nullptr);
    if (!differentiable) {
        return;
    }
    refuseWhenActive(node, type, "a Map or a Set", "Keep the differentiated values outside it");
}

// An enum has no tangent either: activity would end at the value built, and the field read out
// of it in a match would be taken for a constant, which is a wrong gradient without a word. An
// enum that is built from an active value is refused, where it is built.
void Backward::refuseActiveEnum(gc_node_ref_t node, Type *type) {
    if (type::asEnumType(type) == nullptr) {
        return;
    }
    refuseWhenActive(node, type, "an enum", "Keep the differentiated values out of it");
}

void Backward::refuseWhenActive(
    gc_node_ref_t node, Type *type, const char *what, const char *remedy) {
    for (auto inputs : {forward().normInputsOf(node), forward().withInputsOf(node)}) {
        for (gc_node_ref_t input : inputs) {
            if (active_.contains(input)) {
                failAt(
                    forward().nodeOrigin(node),
                    "a value that depends on a differentiated parameter is put into " +
                        std::string(what) + " '" + type->toString() +
                        "'. Gradients do not flow through it: there is no derivative rule for "
                        "its operators. " +
                        std::string(remedy));
            }
        }
    }
}

void Backward::run(const std::vector<gc_node_ref_t> &order) {
    // The graph this pass walks: the transaction it reads hands out a const view, so every use
    // below is a read by construction. A `forward()` call would say no less, but it would say it
    // once, for the whole body; this says it at each of the sites that rely on it.
    const auto &forward = forwardTransaction_.graph();
    primals_.insert(order.begin(), order.end());
    // The differentiated ports are active from the start: a port may be read after the node whose
    // region reads it (a loop's body reads it outside the value order of the node), and it does
    // not become differentiated by being visited.
    for (gc_node_ref_t id : differentiated_) {
        if (machineryTangentTypeOf(typeOf(forwardTransaction_, id)) != nullptr) {
            active_.insert(id);
        }
    }
    // Activity analysis: a value is active when it has a tangent and depends on a port whose
    // gradient is being computed. An ordinary argument (a tensor of labels, a scale) can have a
    // tangent type and still be data: it is not in `differentiated_`, so nothing derived from it
    // is active and no gradient can be lost through it. Gradients only flow between active
    // values, so values derived from constants or integers need no rule and cost nothing.
    //
    // A function value has no tangent, but a closure carries the values it captured: one that
    // captured an active value is active too, as a carrier. No gradient is ever accumulated
    // on it; it only makes what is computed from it active, so that a call it is passed to is
    // not mistaken for a constant (see visit, FUNC).
    // An aggregate that has a tangent carries its differentiable elements; a non-differentiable
    // element it was built from (an `int` field of a struct that also has `float` fields) is
    // not a loss as long as nobody reads it as data. Reads of such a field taint the access
    // instead (visitAccs seeds it from its source). A loop with a tangent is the same: its
    // differentiable state can be read, and a read of a state with no channel is the loss.
    const auto structural = [&](gc_node_ref_t node, Type *type) {
        if (!transforms::fillPayloadOf(forward, node).has_value()) {
            return false;
        }
        return (type->code() == TypeCode::Tuple || type->code() == TypeCode::Struct) &&
               machineryTangentTypeOf(type) != nullptr;
    };
    // A branch's condition, its arm selector, and a `where`'s mask are control: the value
    // chooses which data is read, and the reader's gradient flows through the chosen data, not
    // through the choice. Those inputs are exempt from the taint check; reading the condition
    // as data (a cast to float, arithmetic) is not.
    const auto controlInput = [&](gc_node_ref_t node, gc_node_ref_t input) {
        const camel::graph::NodeKind kind = kindOf(forwardTransaction_, node);
        const Type *inputType             = typeOf(forwardTransaction_, input);
        if (kind == camel::graph::NodeKind::Pick) {
            // The selector and the values the cases compare with; the other inputs are the values
            // the arms hand on, which are data.
            const auto norm = forward.normInputsOf(node);
            const auto with = forward.withInputsOf(node);
            return (!norm.empty() && input == norm.front()) ||
                   std::find(with.begin(), with.end(), input) != with.end();
        }
        if (kind == camel::graph::NodeKind::Oper) {
            const auto payload = forward.payloadOf(node);
            if (payload.size() >= sizeof(rt::GCOperBody)) {
                const std::string uri(
                    reinterpret_cast<const rt::GCOperBody *>(payload.data())->uri());
                if (uri == "tensor:where") {
                    const auto norm = forward.normInputsOf(node);
                    return !norm.empty() && input == norm.front();
                }
                if (inputType->code() == TypeCode::Bool) {
                    return false;
                }
            }
        }
        return false;
    };
    // A shape or a length is a discrete property of a value, not data whose gradient could
    // flow: using it to reshape or index is control, and differentiating through it is not
    // defined. Such a value is not tainted even when its input is active.
    const auto metadataOper = [&](gc_node_ref_t node) {
        if (kindOf(forwardTransaction_, node) != camel::graph::NodeKind::Oper) {
            return false;
        }
        const auto payload = forward.payloadOf(node);
        if (payload.size() < sizeof(rt::GCOperBody)) {
            return false;
        }
        const std::string_view uri =
            reinterpret_cast<const rt::GCOperBody *>(payload.data())->uri();
        // A shape fact belongs to the operator a name stands for: the two struct lengths answer
        // through their own entries, and `shape`/`numel` are the tensor module's.
        return uri == "tensor:shape" || uri == camel::core::uri::StructLenArr ||
               uri == camel::core::uri::StructLenStr || uri == "tensor:numel";
    };
    // A discrete value: an integer or a boolean. Its derivative is zero by definition (design
    // principles 12.1), so it is never tainted and never refused, whatever it was computed from.
    // The registry knows the module types too (an integer tensor is discrete by its element
    // type), so an argmax result or a comparison mask converted back to float is zero, not a
    // refusal.
    const auto discreteType = [](const Type *type) {
        return camel::core::DerivativeRegistry::instance().isDiscrete(type);
    };
    // A branch's arms and a loop's condition and body are regions, not values the control node is
    // passed: what the node depends on is what its regions read from around them. Without this,
    // a branch or a loop whose value is used after it would be taken for a constant, and the
    // gradient of the arm or of the state would be dropped silently.
    const auto readsActive = [&](gc_node_ref_t read, const auto &self) -> bool {
        if (active_.contains(read) || tainted_.contains(read)) {
            return true;
        }
        if (forward.view().isBranchValue(read)) {
            const gc_node_ref_t pick = forward.view().branchOf(read);
            for (size_t i = 0; i < forward.view().armResultsOf(read).size(); ++i) {
                const uint32_t region = forward.armRegionOf(pick, i);
                if (region == 0) {
                    continue;
                }
                for (gc_node_ref_t inner : externalInputsOf(forwardTransaction_, region)) {
                    if (self(inner, self)) {
                        return true;
                    }
                }
            }
            return false;
        }
        if (kindOf(forwardTransaction_, read) == camel::graph::NodeKind::Loop ||
            kindOf(forwardTransaction_, read) == camel::graph::NodeKind::Each) {
            for (gc_node_ref_t inner : regionReadsOf(forwardTransaction_, read)) {
                if (self(inner, self)) {
                    return true;
                }
            }
        }
        return false;
    };
    for (gc_node_ref_t node : order) {
        // A `for` over an array sends each round's element gradient back into the array's
        // gradient by a scatter-add (design principles 12.1). When the array has no tangent, the
        // element can have none either, so a differentiated value the array is computed from
        // would be dropped without a sign: refuse the loop here, naming the array and its
        // element type. An array of discrete elements is not tainted, so it is not refused (its
        // derivative is zero by definition). Every other iterable is materialized by the
        // iteration operator of its kind (`tensor:iter` and the like), which is refused by the
        // rule lookup when the value takes part in the gradient.
        if (kindOf(forwardTransaction_, node) == camel::graph::NodeKind::Loop) {
            const auto iterable = rt::LoopView(forward, node).iterable();
            if (iterable.has_value() &&
                (active_.contains(*iterable) || tainted_.contains(*iterable))) {
                Type *const iterableType = typeOf(forwardTransaction_, *iterable);
                if (iterableType->code() == TypeCode::Array &&
                    machineryTangentTypeOf(iterableType) == nullptr) {
                    Type *const elementType = tt::as_ptr<type::ArrayType>(iterableType)->elemType();
                    failAt(
                        forward.nodeOrigin(node),
                        std::format(
                            "a 'loop' iterates over an array of type '{}'{} that depends on a "
                            "differentiated parameter, but the array has no tangent: its element "
                            "type '{}' has none, so each round's element gradient could not be "
                            "scattered back into it. Use an array whose elements carry a gradient "
                            "(a float, or a struct or tuple of them), or stop depending on the "
                            "differentiated value",
                            iterableType->toString(),
                            whereIs(forward.nodeOrigin(*iterable)),
                            elementType->toString()));
                }
                // A round of a loop over an array whose elements are themselves arrays (a rank-2
                // or higher numeric array, whose rounds are its slices) cannot be reversed yet:
                // such an array's tangent is the array of its *elements'* tangents, one rank short
                // of the value (src/kernel/core/derivative.cpp, the Array case of
                // `computeTangent`), so both the zero tangent the reverse loop starts from and its
                // per-round scatter-add are typed one rank short of the array they accumulate into.
                // `std::macro std::jgir` prints them, `tensor:zeros_like` and
                // `:tangent/scatter_add_arr` both of type `f32[]`, while the array is `f32[2, 3]`;
                // the rounds' slices then landed in a container nothing filled, and the gradient
                // came back as uninitialized memory
                // -- two garbage floats where the hand adjoint has six ones
                // (test/cases/modules/autodiff/loop_grad_tensor_iterable.cml, `shape(d) = [2]`).
                // Refuse the loop by name until an array's tangent is the array itself.
                else if (iterableType->code() == TypeCode::Array) {
                    // What a round gives is the array's element along its first dimension
                    // (design principles 7.4): a slice one dimension shorter, not `elemType`,
                    // which is the scalar of a flat rank-2 array. A numeric array's slice is a row
                    // of the tensor, and the tensor's own scatter takes it back
                    // (`tensor:row_add_at`, `TangentSpace::scatterUri`). An array whose rounds are
                    // arrays *as values* -- a nested array, whose elements are not numbers but
                    // arrays -- has no such scatter yet, and its rounds would be written into a
                    // gradient nothing has the shape of, so the loop is refused by name instead.
                    Type *const roundType =
                        tt::as_ptr<type::ArrayType>(iterableType)->firstDimensionElement();
                    const bool slicedValues =
                        roundType != nullptr && roundType->code() == TypeCode::Array;
                    if (slicedValues && !isNumericArrayType(iterableType)) {
                        failAt(
                            forward.nodeOrigin(node),
                            std::format(
                                "a 'loop' iterates over an array of type '{}'{} whose rounds are "
                                "its slices: a round of that array is itself an array, and the "
                                "reverse pass cannot scatter the gradient of a slice back into "
                                "it yet (an array's tangent is the array of its elements' "
                                "tangents, one rank short of the value). Iterate an array whose "
                                "rounds are numbers or records, or take the slices' gradient "
                                "another way",
                                iterableType->toString(),
                                whereIs(forward.nodeOrigin(*iterable))));
                    }
                }
            }
        }
        Type *const type   = typeOf(forwardTransaction_, node);
        const bool carrier = holdsFunction(type);
        bool inputActive   = false;
        bool inputTainted  = false;
        for (auto inputs : {forward.normInputsOf(node), forward.withInputsOf(node)}) {
            for (gc_node_ref_t input : inputs) {
                inputActive |= active_.contains(input);
                if (!controlInput(node, input)) {
                    inputTainted |= tainted_.contains(input);
                }
            }
        }
        // A member read of an aggregate that carries a gradient as a whole depends on the member's
        // own producer, not on the aggregate: reading a field that has no channel from a record
        // whose other fields are active loses nothing the field did not already carry.
        if (const auto read = transforms::memberReadOf(forward, node);
            read.has_value() && structural(read->value, typeOf(forwardTransaction_, read->value))) {
            const auto built = transforms::fillPayloadOf(forward, read->value);
            const auto at    = built.has_value() ? std::find(
                                                       built->slots.begin(),
                                                       built->slots.end(),
                                                       static_cast<rt::gc_slot_idx_t>(read->place))
                                                 : std::vector<rt::gc_slot_idx_t>::const_iterator{};
            if (built.has_value() && at != built->slots.end() &&
                static_cast<size_t>(at - built->slots.begin()) < built->values.size()) {
                const gc_node_ref_t member =
                    built->values[static_cast<size_t>(at - built->slots.begin())];
                inputActive  = active_.contains(member);
                inputTainted = tainted_.contains(member);
            }
        }
        if (forward.view().isBranchValue(node)) {
            const gc_node_ref_t pick = forward.view().branchOf(node);
            for (size_t i = 0; i < forward.view().armResultsOf(node).size(); ++i) {
                const uint32_t region = forward.armRegionOf(pick, i);
                if (region == 0) {
                    continue;
                }
                for (gc_node_ref_t read : externalInputsOf(forwardTransaction_, region)) {
                    if (readsActive(read, readsActive)) {
                        inputActive = true;
                        break;
                    }
                }
                if (inputActive) {
                    break;
                }
            }
        }
        // A loop's value may be an aggregate, read after the loop through a projection
        // (Fill/Accs). The projection only passes its gradient on when the loop counts as
        // active, so the loop must see what its regions read: otherwise the gradient of a
        // composite state is dropped at the projection without a diagnostic. An EACH's body is
        // the same: a value it captures in every round (a weight the rounds multiply by) reaches
        // the node through the body region, not through the node's inputs, which are the space
        // and the tape the body's result was rewritten into.
        if ((kindOf(forwardTransaction_, node) == camel::graph::NodeKind::Loop ||
             kindOf(forwardTransaction_, node) == camel::graph::NodeKind::Each) &&
            !inputActive) {
            for (gc_node_ref_t read : regionReadsOf(forwardTransaction_, node)) {
                if (readsActive(read, readsActive)) {
                    inputActive = true;
                    break;
                }
            }
        }
        // A loop whose value has no gradient channel cannot be given a tape: no gradient can flow
        // through the value. It must not be skipped silently when it reads a differentiated
        // value, because that value's contribution would be dropped without a sign of it.
        if (kindOf(forwardTransaction_, node) == camel::graph::NodeKind::Loop &&
            untapedLoops_.contains(node)) {
            // The condition and the body are regions: what the loop depends on is what they read
            // from around them, not only what the node itself is passed.
            std::vector<gc_node_ref_t> reads{
                forward.normInputsOf(node).begin(),
                forward.normInputsOf(node).end()};
            reads.insert(
                reads.end(),
                forward.withInputsOf(node).begin(),
                forward.withInputsOf(node).end());
            for (gc_node_ref_t read : rt::LoopView(forward, node).externalInputs(false)) {
                reads.push_back(read);
            }
            for (gc_node_ref_t input : reads) {
                if (active_.contains(input) || tainted_.contains(input)) {
                    failAt(
                        forward.nodeOrigin(node),
                        std::format(
                            "a 'loop' depends on a differentiated parameter, but its "
                            "value of type '{}' has no gradient channel. Gradients cannot "
                            "flow through a loop whose value has no tangent{}; make the "
                            "loop's value, or the value it reads, something that can carry "
                            "a gradient",
                            type->toString(),
                            whereIs(forward.nodeOrigin(node))));
                }
            }
        }
        // A variable is state, not a differentiable input: its cell is never active, and a
        // read of it (checked above) is a constant of the call.
        if ((machineryTangentTypeOf(type) == nullptr && !carrier) || isCellType(type)) {
            refuseActiveCollection(node, type);
            refuseActiveEnum(node, type);
            // A value that cannot carry a gradient but is computed from one is tainted: it may
            // still be stored, but using it as data is the silent loss design principles 12.1
            // forbids. An aggregate with a tangent is not tainted as a whole; its field read is.
            // A discrete value is not: its derivative is zero by definition (9.9), so an integer
            // or a boolean computed from a parameter -- a loop counter, a label cast back to
            // float -- carries no gradient and drops nothing.
            if (!discreteType(type) && !structural(node, type) && !metadataOper(node) &&
                (inputActive || inputTainted)) {
                tainted_.insert(node);
            }
            continue;
        }
        // A function passed in from outside is given: it does not depend on a parameter.
        bool active = differentiated_.contains(node) && machineryTangentTypeOf(type) != nullptr;
        active |= inputActive || inputTainted;
        if (!active) {
            continue;
        }
        // The value has a gradient channel, but a data input that has none means the gradient
        // stops here without a diagnostic. Refuse the use rather than return a partial answer.
        if (!structural(node, type) && inputTainted) {
            const gc_node_ref_t source = [&] {
                for (auto inputs : {forward.normInputsOf(node), forward.withInputsOf(node)}) {
                    for (gc_node_ref_t input : inputs) {
                        if (tainted_.contains(input)) {
                            return input;
                        }
                    }
                }
                return kInvalidNodeRef;
            }();
            failAt(
                forward.nodeOrigin(node),
                std::format(
                    "a value of type '{}' depends on a differentiated parameter but has no "
                    "gradient channel, and it is used as data here{}; the parameter's "
                    "contribution would be dropped without a diagnostic. Use a value that can "
                    "carry a gradient (a float, or an aggregate of floats){}",
                    typeOf(forwardTransaction_, source)->toString(),
                    whereIs(forward.nodeOrigin(node)),
                    source == kInvalidNodeRef ? std::string()
                                              : std::format(
                                                    "; the value with no channel comes from {}",
                                                    whereIs(forward.nodeOrigin(source)))));
        }
        active_.insert(node);
    }
    for (auto it = order.rbegin(); it != order.rend(); ++it) {
        if (boundary_.contains(*it)) {
            continue; // its gradient stops here
        }
        auto found = gradients_.find(*it);
        if (found != gradients_.end() && !found->second.empty()) {
            visit(*it);
        }
    }
    reportRefusals(order);
}

// The gradient stops at a call it cannot pass, so the calls before it on the same path are
// never reached, although they are refused for the same reason: they are reported with it, and
// the engine names the first in source order.
void Backward::reportRefusals(const std::vector<gc_node_ref_t> &order) {
    if (refused_.empty()) {
        return;
    }
    std::unordered_set<gc_node_ref_t> before(refused_.begin(), refused_.end());
    std::vector<gc_node_ref_t> work = refused_;
    while (!work.empty()) {
        const gc_node_ref_t node = work.back();
        work.pop_back();
        for (auto inputs : {forward().normInputsOf(node), forward().withInputsOf(node)}) {
            for (gc_node_ref_t input : inputs) {
                if (before.insert(input).second) {
                    work.push_back(input);
                }
            }
        }
    }
    const std::unordered_set<gc_node_ref_t> met(refused_.begin(), refused_.end());
    for (gc_node_ref_t node : order) {
        const bool unreached = before.contains(node) && active_.contains(node) &&
                               kindOf(forwardTransaction_, node) == camel::graph::NodeKind::Call &&
                               !sites_.contains(node) &&
                               machineryTangentTypeOf(typeOf(forwardTransaction_, node)) != nullptr;
        if (met.contains(node) || unreached) {
            const gc_node_ref_t chosen = chosenFunction(node);
            refusals_.push_back(
                Refusal{
                    .origin = forward().nodeOrigin(node),
                    .chosen = chosen == kInvalidNodeRef ? 0 : forward().nodeOrigin(chosen),
                    .reason = refusalReason(node)});
        }
    }
}

gc_node_ref_t Backward::activeFunctionInput(gc_node_ref_t call) const {
    const auto carries = [&](gc_node_ref_t node) {
        return holdsFunction(typeOf(forwardTransaction_, node)) && active_.contains(node);
    };
    auto withInputs = forward().withInputsOf(call);
    if (kindOf(forwardTransaction_, call) == camel::graph::NodeKind::Call && !withInputs.empty()) {
        const gc_node_ref_t closure = ungated(forward(), withInputs.front());
        if (transforms::fillPayloadOf(forward(), closure).has_value()) {
            for (gc_node_ref_t captured : forward().withInputsOf(closure)) {
                if (carries(captured)) {
                    return captured;
                }
            }
        }
        withInputs = withInputs.subspan(1);
    }
    for (auto inputs : {withInputs, forward().normInputsOf(call)}) {
        for (gc_node_ref_t input : inputs) {
            if (carries(input)) {
                return input;
            }
        }
    }
    return kInvalidNodeRef;
}

gc_node_ref_t Backward::chosenFunction(gc_node_ref_t call) const {
    // The words of refusalReason, as the place they are about: the input that carries the
    // function value when one does (the reason then explains why it is not evident), and the
    // callee the call names otherwise, which the reason names too.
    if (const gc_node_ref_t input = activeFunctionInput(call); input != kInvalidNodeRef) {
        return input;
    }
    const auto withInputs = forward().withInputsOf(call);
    if (withInputs.empty()) {
        return kInvalidNodeRef;
    }
    return ungated(forward(), withInputs.front());
}

std::string Backward::refusalReason(gc_node_ref_t call) const {
    static constexpr std::string_view passed =
        "it is passed (as an argument or a captured value) a function value that depends on a "
        "differentiated parameter, and which function that is is not evident where it is "
        "passed: ";
    static constexpr std::string_view head =
        "cannot differentiate through this call of a function value: ";
    if (kindOf(forwardTransaction_, call) == camel::graph::NodeKind::Func) {
        if (const gc_node_ref_t input = activeFunctionInput(call); input != kInvalidNodeRef) {
            return std::format(
                "cannot differentiate through this call of '{}': {}{}",
                calleeOf(forwardTransaction_, call)->name(), // left alone, so its callee is a graph
                passed,
                whyNotEvident(input));
        }
        return std::format(
            "cannot differentiate through this call of '{}': it is passed a value that depends "
            "on a differentiated parameter, but the call was left alone (its body is a macro, or "
            "the call could not be followed into it), so that dependence cannot be carried",
            calleeOf(forwardTransaction_, call)->name());
    }
    const auto withInputs = forward().withInputsOf(call);
    if (withInputs.empty()) {
        return std::string(head) + "the call names no function";
    }
    const gc_node_ref_t callee = ungated(forward(), withInputs.front());
    if (kindOf(forwardTransaction_, callee) == camel::graph::NodeKind::Data ||
        transforms::fillPayloadOf(forward(), callee).has_value()) {
        // The function called is known; the call was left alone all the same.
        if (const gc_node_ref_t input = activeFunctionInput(call); input != kInvalidNodeRef) {
            return std::string(head) + std::string(passed) + whyNotEvident(input);
        }
        return std::string(head) +
               "the function it calls is known, but cannot be differentiated through its body "
               "(a macro, or a function value without a graph)";
    }
    return std::string(head) +
           "which function it calls is not evident where it is called: " + whyNotEvident(callee);
}

std::string Backward::whyNotEvident(gc_node_ref_t function) const {
    function = ungated(forward(), function);
    // A member read is an operator now (`:op/access` by place, `:op/access_key` by name), and the
    // sentence about it is about what the read is, not about the kind it wears: asking the kind
    // alone said "the function is computed at run time" about a function read out of a tuple, and
    // a refusal with the wrong reason sends the next reader after the wrong thing. The read is
    // asked of `memberReadOf`, which answers the operator and a node of the old ACCS kind alike --
    // which is why the kind's own case below has nothing left to answer.
    if (transforms::memberReadOf(forward(), function).has_value()) {
        return "the function is read from a tuple, a struct or an array";
    }
    switch (kindOf(forwardTransaction_, function)) {
    case camel::graph::NodeKind::Port:
        if (!scope_.recursive.empty()) {
            return std::format(
                "the function is a parameter of '{}', a recursive function that passes it on "
                "to itself: a function value is followed into such a function once, not "
                "through its recursive call",
                scope_.recursive);
        }
        switch (scope_.role) {
        case GraphRole::Differentiated:
            return "the function is a parameter, or a captured value, of the function being "
                   "differentiated";
        case GraphRole::BranchArm:
            return "the call is inside a branch arm, and the function comes from outside "
                   "that arm, where it is not a function that is named or built";
        case GraphRole::Callee:
            return "the function is a parameter, or a captured value, of the function making "
                   "the call, and what is passed for it is not a function that is named or "
                   "built where it is passed";
        case GraphRole::LoopBody:
            return "the function is a parameter, or a captured value, of the body of a 'loop' "
                   "the differentiated function runs, and what is passed for it is not a "
                   "function that is named or built where it is passed";
        }
        break;
    case camel::graph::NodeKind::Pick:
        return "the function is chosen by a branch at run time";
    case camel::graph::NodeKind::Oper:
        // Nothing here names the operator. Which operator computed a function value is
        // *provenance*, and a verdict read off provenance is a verdict about where the value came
        // from rather than about what it is: a sentence such as "the function is the result of
        // 'transforms:split'" would name a transform this engine knows nothing else about, so the
        // engine does not learn to read provenance -- the library's `grad` covers those shapes.
        // What this engine can say about such a value by its content is the sentence below the
        // switch: it is computed at run time, so which function it calls is not evident where it is
        // called. A transform's own answer to "what is this function's derivative" is the library's
        // rule -- `lib/vjp/vjp.cml#grad` composes `vjp` from `split` and `transpose` -- and the
        // engine neither repeats that rule nor guesses at it. `break`, not a fallthrough: the cases
        // below read the node as the kind they name, and an operator node is not one of them.
        break;
    case camel::graph::NodeKind::Func:
        // A call that returns a function value is never retargeted: its callee is a graph.
        return std::format(
            "the function is the result of a call of '{}', and what that returns is not a "
            "function that is named or built in it",
            calleeOf(forwardTransaction_, function)->name());
    case camel::graph::NodeKind::Call:
        return "the function is the result of a call of another function value";
    case camel::graph::NodeKind::Data:
    case camel::graph::NodeKind::Bind:
        return "the function is known where it is passed, but could not be followed into the "
               "function it is passed to (a macro, a function with a derivative rule of its "
               "own, or a recursion)";
    case camel::graph::NodeKind::Loop:
    case camel::graph::NodeKind::Gate:
    case camel::graph::NodeKind::Each:
    case camel::graph::NodeKind::Join:
        break;
    }
    return "the function is computed at run time";
}

camel::core::OperId Backward::operId(gc_node_ref_t node) const {
    const auto payload = forward().payloadOf(node);
    return reinterpret_cast<const rt::GCOperBody *>(payload.data())->oper;
}

void Backward::visit(gc_node_ref_t node) {
    if (identityEaches_.contains(node)) {
        // The EACH copies its space into the array of its elements; the array's cotangent is
        // the space's cotangent unchanged. An EACH over a stream is the one reader that keeps a
        // stream's element gradients: the stream's tangent is the array of its positions'
        // tangent, and this array is the same one.
        if (!gradients_.contains(node)) {
            return;
        }
        const std::span<const gc_node_ref_t> inputs = forward().normInputsOf(node);
        if (!inputs.empty()) {
            accumulate(inputs.front(), gradient(node));
        }
        return;
    }
    if (auto site = sites_.find(node); site != sites_.end()) {
        visitCallSite(node, site->second);
        return;
    }
    switch (kindOf(forwardTransaction_, node)) {
    case camel::graph::NodeKind::Oper:
        // A conversion and a copy are calls of `:op/cast` / `:op/copy` now, and the gradient a
        // differentiated value passes through them is the one it had (the two kinds' answer): a
        // conversion converts it and a copy hands it on. Which of the two it is comes from the
        // operator's record (`shapeOfOperator`), where the shape is stated once, and not from the
        // letters of the node's URI: a reader of the text held a second statement of the same fact,
        // and a name that spells one of the two would have been read as the operation it names.
        {
            const std::span<const std::byte> payload = forward().payloadOf(node);
            const camel::core::OperId oper =
                payload.size() >= sizeof(camel::runtime::GCOperBody)
                    ? reinterpret_cast<const camel::runtime::GCOperBody *>(payload.data())->oper
                    : camel::core::kNoOper;
            switch (camel::runtime::shapeOfOperator(oper)) {
            case camel::ops::OperShape::Conversion:
            case camel::ops::OperShape::Entering:
                // Two shapes, one tangent, and two labels rather than a family: `:op/cast` is the
                // conversion the program writes and `:op/enter` the step the compiler inserts to
                // make two types meet, and the record states them apart (design principles 7.1).
                // Both hand the tangent on as the type the node states, which is what the pullback
                // asks here; a refinement does not, and keeps the default path below.
                visitForward(node, true);
                return;
            case camel::ops::OperShape::Clone:
                visitForward(node, false);
                return;
            case camel::ops::OperShape::Access:
                visitAccs(node);
                return;
            case camel::ops::OperShape::Construction:
                visitFill(node);
                return;
            default:
                break;
            }
        }
        visitOper(node);
        return;
    case camel::graph::NodeKind::Bind:
        fail("cannot differentiate through this kind of literal yet");
    case camel::graph::NodeKind::Gate:
        visitForward(node, false);
        return;
    case camel::graph::NodeKind::Data:
    case camel::graph::NodeKind::Port:
        // Leaves: a value has no inputs to pass a gradient to. A differentiated parameter is
        // read from the pass's own gradient map, not propagated to anything further.
        return;
    case camel::graph::NodeKind::Pick:
        // A branch value is read through the value projection `split` recorded, and that
        // projection carries the branch's site. A gradient arriving at the PICK itself means the
        // projection is missing; refusing it is better than dropping the arm's cotangent.
        fail(
            "a gradient reached a branch value that was not split into its value projection; "
            "the branch's arm cotangent cannot be carried");
    case camel::graph::NodeKind::Func:
        // Calls the forward rewrite left alone take no differentiable input: constants. Unless
        // one is passed a function value that carries an active value: its result then depends
        // on the differentiated parameter through a function that could not be followed into
        // the callee. The same holds for an active ordinary or with input: a call that still
        // has one was left alone although its result depends on the parameter (a macro, or a
        // body that could not be followed), and taking it for a constant would drop that part
        // of the gradient without any sign of it. Refuse it by name instead.
        if (activeFunctionInput(node) != kInvalidNodeRef) {
            refused_.push_back(node);
            return;
        }
        for (const auto inputs : {forward().withInputsOf(node), forward().normInputsOf(node)}) {
            for (gc_node_ref_t input : inputs) {
                if (active_.contains(input)) {
                    refused_.push_back(node);
                    return;
                }
            }
        }
        return;
    case camel::graph::NodeKind::Call:
        // Refused, by Engine::refuse once every graph has been looked at: the first such
        // call in source order is the one reported.
        refused_.push_back(node);
        return;
    case camel::graph::NodeKind::Loop:
        // Every loop a gradient reaches was rewritten by ForwardRewrite::rewriteLoop: its value
        // is read through the site it recorded, and the tape it collects carries the backward
        // pass. A loop that was not rewritten has no tangent of its own (nothing can flow through
        // it), so a gradient cannot arrive here. Reaching this is a defect in the rewrite.
        // An EACH arrives at the arm below instead, by its kind number: it is no more taped than a
        // loop that was not rewritten, and the same reasoning says no gradient can reach it.
        failAt(
            forward().nodeOrigin(node),
            std::format(
                "cannot differentiate through a 'loop' expression{}: the loop was not given a "
                "tape although a gradient reached it (a defect)",
                whereIs(forward().nodeOrigin(node))));
    case camel::graph::NodeKind::Each:
    case camel::graph::NodeKind::Join:
        // An EACH is no more taped than a LOOP that was not rewritten, and the same reasoning says
        // no gradient can reach it: reaching this arm is a defect in the rewrite, as for the LOOP
        // arm above. A JOIN is the same: it has no tape. These arms are listed rather than reached
        // through `default:`, so their numbers are the view's: these arms and the nine above are
        // the view's eleven kinds, and the number printed is the view's.
        fail(
            std::format(
                "cannot differentiate through node kind {}",
                static_cast<int>(kindOf(forwardTransaction_, node))));
    }
}

void Backward::visitCallSite(gc_node_ref_t node, const CallSite &site) {
    if (site.rule != nullptr) {
        visitRuleSite(node, site);
        return;
    }
    const gc_node_ref_t dy       = gradient(node);
    const gc_node_ref_t pullback = ref(site.pullback);
    const gc_node_ref_t tangents = addCall(
        targetTransaction_,
        site.plan.tangentsType,
        pullback,
        std::span<const gc_node_ref_t>(&dy, 1));
    for (size_t i = 0; i < site.inputs.size(); ++i) {
        if (const auto position = site.plan.tangentIndex(i)) {
            accumulate(
                site.inputs[i],
                addAccs(
                    targetTransaction_,
                    machineryTangentTypeOf(site.plan.portTypes[i]),
                    tangents,
                    *position));
        }
    }
}

// rule(inputs..., dy) returns the gradient of the one differentiable input, or a tuple of the
// gradients of all of them.
void Backward::visitRuleSite(gc_node_ref_t node, const CallSite &site) {
    FunctionType *ruleType = site.rule->graph()->funcType();
    std::vector<gc_node_ref_t> args;
    for (gc_node_ref_t input : site.inputs) {
        args.push_back(ref(input));
    }
    args.push_back(gradient(node));
    const gc_node_ref_t rule =
        target().materializeStaticValue(toSlot<::Function *>(site.rule), ruleType);
    const gc_node_ref_t result = addCall(targetTransaction_, ruleType->exitType(), rule, args);
    const size_t count         = site.plan.tangentsType->size();
    // The rule's declared result type is what it is; a rule whose gradient is a different width
    // than the value it differentiates is refused below, at this call.
    producing_ = node;
    for (size_t i = 0; i < site.inputs.size(); ++i) {
        if (const auto position = site.plan.tangentIndex(i)) {
            accumulate(
                site.inputs[i],
                count == 1 ? result
                           : addAccs(
                                 targetTransaction_,
                                 machineryTangentTypeOf(site.plan.portTypes[i]),
                                 result,
                                 *position));
        }
    }
    producing_ = kInvalidNodeRef;
}

void Backward::visitOper(gc_node_ref_t node) {
    const auto payload = forward().payloadOf(node);
    const auto *body   = reinterpret_cast<const rt::GCOperBody *>(payload.data());
    const std::string uri(body->uri());
    // Operators without an active input (conversions from integers, arithmetic on shapes) pass
    // no gradient on and need no rule. A `with` input is configuration by default (a flag, a
    // mode, a bound), so no gradient flows through it; an operator may also take a *value* this
    // way (`append`), and such an input has a tangent type and is differentiable like an
    // ordinary input (design principles 12.1). The activity analysis in run() already counts a
    // with input as an input, so the gate must count the ones that carry a value too: looking at
    // the ordinary inputs alone is what dropped the value's gradient silently.
    struct ValueWith {
        gc_node_ref_t input;
        size_t index; // in the call's with inputs, from 0
    };
    bool active = false;
    for (gc_node_ref_t input : forward().normInputsOf(node)) {
        active |= active_.contains(input);
    }
    std::vector<ValueWith> valueWith;
    size_t withIndex = 0;
    for (gc_node_ref_t input : forward().withInputsOf(node)) {
        if (active_.contains(input) &&
            machineryTangentTypeOf(typeOf(forwardTransaction_, input)) != nullptr) {
            valueWith.push_back(ValueWith{.input = input, .index = withIndex});
            active = true;
        }
        ++withIndex;
    }
    if (!active) {
        return;
    }
    // An OPER of a kernel that implements a Camel body: the body is the semantics (design
    // principles 8.8), and ForwardRewrite::expandKernelBodies turns the call site into a call
    // of that body before this pass runs. Reaching here therefore means the body was not
    // expanded for this call, and the kernel's registered rule is execution, not meaning: it is
    // not read, whether or not one is registered. Say what happened instead of differentiating
    // the kernel.
    if (engine_.implBodyKernelUris().contains(uri)) {
        failAt(
            forward().nodeOrigin(node),
            std::format(
                "operator '{}' implements the Camel body of an '#impl' function, and the call of "
                "that function was not expanded into the body before the reverse pass, so its "
                "derivative is the body's and not the kernel's (design principles 8.8){}",
                uri,
                whereIs(forward().nodeOrigin(node))));
    }
    // The rule is filed under the operator's id, so the node's URI is resolved to one first: a
    // node names its operator by id (camel/core/operator_record.h), and a rule keyed by text would
    // be a second spelling of "which operator this is".
    const std::optional<camel::core::OperId> ruleOf =
        camel::core::OperatorTable::instance().lookup(uri);
    const camel::core::VjpRule rule =
        ruleOf ? DerivativeRegistry::instance().findRule(*ruleOf) : nullptr;
    if (rule == nullptr) {
        // A device block is the lowering's node: no rule will ever answer for one, and the reader
        // needs the pass that was missing instead of the rule that was not registered. The design
        // says the transform is expanded by `std::macro` before `tiles::compile` lowers the body
        // (`docs/design/targets/gpu/compile.cn.md` 1), so a differentiated value that reaches one
        // of these blocks came from a transform the pipeline had not expanded yet.
        if (isDeviceBlockOfTilesCompile(uri)) {
            failAt(
                forward().nodeOrigin(node),
                std::format(
                    "no derivative rule for operator '{}' of type '{}'{}: it is a device block "
                    "`tiles::compile` wrote when it lowered the callee's body, so the derivative "
                    "is "
                    "the body's and not the block's -- the pass 'std::macro' runs before "
                    "'tiles::compile', expanding the transform that differentiates the body",
                    uri,
                    typeOf(forwardTransaction_, node)->toString(),
                    whereIs(forward().nodeOrigin(node))));
        }
        if (!valueWith.empty()) {
            failValueWith(
                forward().nodeOrigin(node),
                uri,
                valueWith.front().index,
                typeOf(forwardTransaction_, valueWith.front().input),
                "no derivative rule is registered for it");
        }
        failAt(
            forward().nodeOrigin(node),
            std::format(
                "no derivative rule for operator '{}' of type '{}'{}: a differentiated value "
                "passes through it, so its gradient cannot be dropped silently",
                uri,
                typeOf(forwardTransaction_, node)->toString(),
                whereIs(forward().nodeOrigin(node))));
    }
    std::vector<gc_node_ref_t> inputs;
    for (gc_node_ref_t input : forward().normInputsOf(node)) {
        inputs.push_back(ref(input));
    }
    std::vector<gc_node_ref_t> withInputs;
    for (gc_node_ref_t input : forward().withInputsOf(node)) {
        withInputs.push_back(ref(input));
    }
    // A rule reads the arguments as the kernel does (OperatorTraits::withAfterNorm).
    camel::core::joinKernelArguments(uri, inputs, withInputs);
    // A rule that is given an active value through a with parameter must add a gradient for it;
    // a rule that ignores the parameter would leave the contribution silently absent, which is
    // the defect this check exists for. The count is per value, so another path that already
    // accumulated a gradient cannot hide the omission.
    std::vector<uint64_t> before;
    before.reserve(valueWith.size());
    for (const ValueWith &value : valueWith) {
        before.push_back(contributions_[value.input]);
    }
    // What the rule hands the accumulator is checked against the value's element type; the
    // location of a refusal is this operator's own place in the program.
    producing_ = node;
    rule(
        *this,
        VjpCall{
            .uri        = uri,
            .inputs     = inputs,
            .withInputs = withInputs,
            .output     = ref(node),
            .origin     = forward().nodeOrigin(node),
            .attrs      = forward().nodeAttrs(node)});
    producing_ = kInvalidNodeRef;
    for (size_t i = 0; i < valueWith.size(); ++i) {
        const auto found   = contributions_.find(valueWith[i].input);
        const uint64_t now = found == contributions_.end() ? 0 : found->second;
        if (now == before[i]) {
            failValueWith(
                forward().nodeOrigin(node),
                uri,
                valueWith[i].index,
                typeOf(forwardTransaction_, valueWith[i].input),
                "its derivative rule added no gradient for it");
        }
    }
}

void Backward::visitAccs(gc_node_ref_t node) {
    // A member read's shape is the declared one: one ordinary operand, the value, and the member
    // as the call's `with` argument (`__access_value__`, builtin/operators/struct.cpp).
    // `memberReadOf` names the value, so the value is not guessed from an operand's position --
    // and a node that is not a member read at all says so here instead of having its bytes read as
    // one.
    const auto read = transforms::memberReadOf(forward(), node);
    if (!read.has_value()) {
        return;
    }
    const gc_node_ref_t source = read->value;
    Type *sourceType           = typeOf(forwardTransaction_, source);
    if (!isAggregate(sourceType) || !active_.contains(source)) {
        return;
    }
    size_t index = read->place;
    if (read->kind == rt::MemberKind::StructKey) {
        const auto field = tt::as_ptr<StructType>(sourceType)->findField(read->key);
        ASSERT(field.has_value(), "autodiff: struct field lookup failed.");
        index = *field;
    }
    Tangent moved = std::move(gradients_[node]);
    gradients_.erase(node);
    mergeInto(
        gradients_[source].elements[index],
        aggregateElement(sourceType, index),
        std::move(moved),
        source);
}

void Backward::visitFill(gc_node_ref_t node) {
    // The construction's kind, its values and the slot each value fills: from the body of a FILL
    // node, from the operands of a `:op/fill` call (`fillPayloadOf`). Reading the with-inputs
    // alone answered an empty list for the call -- a construction whose gradient then went
    // nowhere -- and reading the body alone read a `GCOperBody`'s bytes as a slot list.
    const auto built = transforms::fillPayloadOf(forward(), node);
    if (!built.has_value()) {
        failAt(
            forward().nodeOrigin(node),
            std::format(
                "a construction of '{}' states neither the slots its values fill nor what it hands "
                "the template, so its gradient cannot be taken apart{}",
                typeOf(forwardTransaction_, node)->toString(),
                whereIs(forward().nodeOrigin(node))));
    }
    Type *type = typeOf(forwardTransaction_, node);
    if (built->fillKind == rt::GCFillKind::Array) {
        // An array literal built from active values: the gradient of the array is the array of
        // its elements' gradients, so each element's gradient is read back out at its position
        // (design principles 12.1). An array whose element type has no tangent never has a
        // gradient here.
        Tangent moved = std::move(gradients_[node]);
        if (moved.value == kInvalidNodeRef) {
            return;
        }
        const auto &values   = built->values;
        const auto &slots    = built->slots;
        const auto *array    = tt::as_ptr<type::ArrayType>(type);
        Type *elementTangent = machineryTangentTypeOf(array->elemType());
        if (elementTangent == nullptr) {
            return;
        }
        for (size_t i = 0; i < values.size() && i < slots.size(); ++i) {
            if (!active_.contains(values[i])) {
                continue;
            }
            const gc_node_ref_t index = target().materializeStaticValue(
                toSlot<int64_t>(static_cast<int64_t>(slots[i])),
                Type::Int64());
            const std::array<gc_node_ref_t, 2> at{moved.value, index};
            accumulate(
                values[i],
                autodiff::addOper(
                    targetTransaction_,
                    elementTangent,
                    camel::core::uri::IndexArr,
                    at));
        }
        return;
    }
    if (built->fillKind != rt::GCFillKind::Tuple && built->fillKind != rt::GCFillKind::Struct) {
        fail("cannot differentiate through this kind of literal yet");
    }
    Tangent moved      = std::move(gradients_[node]);
    const auto &values = built->values;
    const auto &slots  = built->slots;
    for (size_t i = 0; i < values.size() && i < slots.size(); ++i) {
        const auto slot = static_cast<size_t>(slots[i]);
        auto element    = moved.elements.find(slot);
        if (element == moved.elements.end() || element->second.empty()) {
            continue;
        }
        Type *elementType = aggregateElement(type, slot);
        if (!active_.contains(values[i])) {
            continue;
        }
        mergeInto(gradients_[values[i]], elementType, std::move(element->second));
    }
}

void Backward::visitForward(gc_node_ref_t node, bool convert) {
    const auto inputs = forward().normInputsOf(node);
    if (inputs.empty()) {
        return;
    }
    const gc_node_ref_t source = inputs.front();
    Type *sourceType           = typeOf(forwardTransaction_, source);
    Type *sourceTangent        = machineryTangentTypeOf(sourceType);
    if (sourceTangent == nullptr) {
        return;
    }
    gc_node_ref_t g = gradient(node);
    if (convert &&
        !sourceTangent->equals(machineryTangentTypeOf(typeOf(forwardTransaction_, node)))) {
        const gc_node_ref_t cast =
            target().addOperNode(sourceTangent, nullptr, camel::core::kCastOperatorUri);
        target().setNormInputs(cast, std::span<const gc_node_ref_t>(&g, 1));
        g = cast;
    }
    accumulate(source, g);
}

std::vector<gc_node_ref_t> Backward::finishCaptures() {
    std::vector<gc_node_ref_t> kept;
    for (gc_node_ref_t primal : captures_) {
        const gc_node_ref_t node = toTarget_.at(primal);
        const bool used = !target().normUsersOf(node).empty() ||
                          !target().withUsersOf(node).empty() || target().outputNode() == node;
        if (used) {
            kept.push_back(primal);
        } else {
            target().removeClosureNode(node);
            target().eraseNode(node);
        }
    }
    return kept;
}

// ---------------------------------------------------------------- engine impl

PullbackPlan
Engine::reserve(const std::string &name, const PullbackPlan &types, bool nameComesFromSource) {
    PullbackPlan plan = types;
    const auto suffix = uniqueSuffix();
    plan.forward =
        group_.reserve("autodiff.fwd/" + name + suffix, name + ".fwd", nameComesFromSource);
    plan.pullback =
        group_.reserve("autodiff.pb/" + name + suffix, name + ".pb", nameComesFromSource);
    pullbackOrigins_.emplace_back(plan.pullback, reportOrigin());
    return plan;
}

PullbackPlan Engine::reservePullback(
    const std::string &name, const PullbackPlan &types, bool nameComesFromSource) {
    PullbackPlan plan = types;
    const auto suffix = uniqueSuffix();
    plan.pullback =
        group_.reserve("autodiff.pb/" + name + suffix, name + ".pb", nameComesFromSource);
    pullbackOrigins_.emplace_back(plan.pullback, reportOrigin());
    return plan;
}

const PullbackPlan &Engine::planFor(GCGraph *callee) {
    if (auto it = plans_.find(callee); it != plans_.end()) {
        return it->second;
    }
    std::unique_ptr<rt::GraphTransaction> source =
        rt::GraphTransaction::decode(inlining_.work(), callee);
    PullbackPlan plan;
    if (callee->closureNodes().empty()) {
        plan = reserve(
            callee->name(),
            makePlanTypes(
                portTypesOf(callee->view()),
                callee->funcType()->loweredExitType(),
                hasTangentType,
                &callee->funcType()->resources()),
            callee->nameComesFromSource());
    } else {
        // A function graph called directly hands its captures as trailing context arguments,
        // after the declared `with` ones. The plan reads them as trailing `with` parameters: the
        // call's inputs are the same, and the gradient of a capture is the gradient of a
        // parameter.
        auto &liftedDraft                   = source->edit();
        FunctionType *type                  = liftedDraft.funcType();
        const sem::ResourceSignature clause = type->resources();
        const std::vector<gc_node_ref_t> captures(copyOf(liftedDraft.closureNodes()));
        std::vector<Type *> withTypes, captureTypes, normTypes;
        for (size_t i = 0; i < type->withTypesCount(); ++i) {
            withTypes.push_back(type->withTypeAt(i));
        }
        for (size_t i = 0; i < type->normTypesCount(); ++i) {
            normTypes.push_back(type->normTypeAt(i));
        }
        Type *const exitType  = type->exitType();
        Type *const valueType = type->loweredExitType();
        for (gc_node_ref_t capture : captures) {
            captureTypes.push_back(typeOf(*source, capture));
        }
        param_vec_t withParams, normParams;
        for (size_t i = 0; i < type->withTypesCount(); ++i) {
            withParams.emplace_back(type->withTypeAt(i), type->withIsVarAt(i));
        }
        for (size_t i = 0; i < type->normTypesCount(); ++i) {
            normParams.emplace_back(type->normTypeAt(i), type->normIsVarAt(i));
        }
        for (size_t i = 0; i < captures.size(); ++i) {
            liftedDraft.removeClosureNode(captures[i]);
            liftedDraft.appendWithPort(captures[i]);
            withParams.emplace_back(captureTypes[i], false);
        }
        liftedDraft.setFuncType(rewrittenFunctionType(withParams, normParams, exitType));
        std::vector<Type *> portTypes(withTypes.begin(), withTypes.end());
        portTypes.insert(portTypes.end(), captureTypes.begin(), captureTypes.end());
        portTypes.insert(portTypes.end(), normTypes.begin(), normTypes.end());
        plan = reserve(
            callee->name(),
            makePlanTypes(std::move(portTypes), valueType, hasTangentType, &clause),
            callee->nameComesFromSource());
    }
    pending_.push_back(
        Pending{
            .plan   = plan,
            .source = std::move(source),
            .scope  = GraphScope{.role = GraphRole::Callee},
            .graph  = callee,
        });
    return plans_.emplace(callee, plan).first->second;
}

const PullbackPlan &Engine::planForClosure(GCGraph *graph) {
    if (auto it = closurePlans_.find(graph); it != closurePlans_.end()) {
        return it->second;
    }
    // The function's graph with its captured values as trailing norm ports: calling it with
    // the captures as extra arguments equals calling the closure.
    auto lifted        = rt::GraphTransaction::decode(inlining_.work(), graph);
    auto &liftedDraft  = lifted->edit();
    FunctionType *type = liftedDraft.funcType();
    // Read before the draft's type is replaced below: this is the clause the closure publishes.
    const sem::ResourceSignature clause = type->resources();
    param_vec_t withParams, normParams;
    for (size_t i = 0; i < type->withTypesCount(); ++i) {
        withParams.emplace_back(type->withTypeAt(i), type->withIsVarAt(i));
    }
    for (size_t i = 0; i < type->normTypesCount(); ++i) {
        normParams.emplace_back(type->normTypeAt(i), type->normIsVarAt(i));
    }
    std::vector<Type *> portTypes = portTypesOf(graph->view());
    for (gc_node_ref_t capture : copyOf(liftedDraft.closureNodes())) {
        Type *captured = typeOf(*lifted, capture);
        liftedDraft.removeClosureNode(capture);
        liftedDraft.appendNormPort(capture);
        normParams.emplace_back(captured, false);
        portTypes.push_back(captured);
    }
    liftedDraft.setFuncType(rewrittenFunctionType(withParams, normParams, type->exitType()));
    PullbackPlan plan = reserve(
        graph->name(),
        makePlanTypes(std::move(portTypes), type->loweredExitType(), hasTangentType, &clause),
        graph->nameComesFromSource());
    pending_.push_back(
        Pending{
            .plan   = plan,
            .source = std::move(lifted),
            .scope  = GraphScope{.role = GraphRole::Callee},
            .graph  = graph,
        });
    return closurePlans_.emplace(graph, plan).first->second;
}

PullbackPlan Engine::planForDraft(
    std::unique_ptr<rt::GraphTransaction> source, const std::string &name,
    const PullbackPlan &types, GraphScope scope) {
    PullbackPlan plan = reserve(name, types, true);
    // True: a draft is built under a name its builder supplies, and that name is the source's when
    // the builder read it there. A transformation that names a draft itself passes false at the
    // `reserve*` call that takes a made-up name (see `reserveRegionPullback`, `loop<N>.tape`).
    pending_.push_back(
        Pending{.plan = plan, .source = std::move(source), .scope = std::move(scope)});
    return plan;
}

// Reports the calls of function values the gradient has to pass and cannot. Every one of them is
// a report of its own: the one at the
// first call in source order is the fault's own and the rest are carried beside it, and each
// names where the function value was chosen as related information. Which of them a reader sees
// is the reader's business: a run-time fault stops at the first, and the macro evaluator reports
// every one of them, because a compile-time expansion collects all the mistakes in one round.
void Engine::refuse() {
    struct Place {
        std::string path;
        size_t line   = 0;
        size_t column = 0;
        bool known    = false;
        auto key() const { return std::tie(path, line, column); }
    };
    const auto placeOf = [&](uint64_t origin) {
        Place place;
        if (currentSource && origin != camel::source::kInvalidOriginId) {
            if (const auto *file = currentSource->fileForOrigin(origin)) {
                const auto range = currentSource->resolveOrigin(origin);
                place            = Place{file->path, range.start.line, range.start.character, true};
            }
        }
        return place;
    };
    const Refusal *first = &refusals_.front();
    Place firstPlace     = placeOf(first->origin);
    for (const Refusal &refusal : refusals_) {
        const Place place = placeOf(refusal.origin);
        if (place.known && (!firstPlace.known || place.key() < firstPlace.key())) {
            first      = &refusal;
            firstPlace = place;
        }
    }
    const std::string remedy =
        ". A call of a function value is differentiated when the function is named, "
        "or built by a lambda, in the function being differentiated or in a function it "
        "calls, and gets from there to the call by being bound, captured, passed as an "
        "argument or returned";
    const std::string exhausted =
        followingExhausted()
            ? std::format(
                  " (function values were followed through {} calls, the limit, as "
                  "happens when a recursive function passes function values on)",
                  kMaxFollowedCalls)
            : std::string();
    const auto reportOf = [&](const Refusal &refusal) {
        camel::core::error::CarriedReport report;
        report.origin     = static_cast<camel::source::origin_id_t>(refusal.origin);
        report.formatArgs = {"autodiff: " + refusal.reason + exhausted + remedy};
        if (refusal.chosen != 0 && currentSource) {
            if (const auto *file = currentSource->fileForOrigin(refusal.chosen)) {
                report.related.push_back(
                    camel::core::error::DiagLabel{
                        static_cast<camel::source::origin_id_t>(refusal.chosen),
                        "the function value is chosen here",
                        file->path});
            }
        }
        return report;
    };
    // The report the diagnostic itself is comes first, so that the related position the reporter
    // attaches belongs to the call the diagnostic is located at; the rest follow in the order the
    // pass met them.
    std::vector<camel::core::error::CarriedReport> carried{reportOf(*first)};
    for (const Refusal &refusal : refusals_) {
        if (&refusal != first) {
            carried.push_back(reportOf(refusal));
        }
    }
    failAtCarrying(first->origin, first->reason + exhausted + remedy, std::move(carried));
}

void Engine::build(Pending &pending) {
    const PullbackPlan &plan = pending.plan;
    auto &forward            = pending.source->edit();

    if (pending.graph != nullptr && recursions_.contains(pending.graph)) {
        pending.scope.recursive = pending.graph->name();
    }
    if (pending.graph != nullptr) {
        // A call of the function from its own graph is its recursion: it is not followed.
        pending.scope.enclosing.insert(pending.graph);
    }
    ForwardRewrite rewrite(*this, *pending.source, pending.scope);
    rewrite.run();
    // The rewrite may have found that the function calls itself (a call left as it is): the
    // refusals it records name the function as recursive.
    if (pending.graph != nullptr && pending.scope.recursive.empty() &&
        recursions_.contains(pending.graph)) {
        pending.scope.recursive = pending.graph->name();
    }
    const gc_node_ref_t value = valueNode(*pending.source);

    auto pullbackOwner = rt::GraphTransaction::open(plan.pullback);
    auto &pullback     = pullbackOwner->edit();
    pullback.setFuncType(plan.pullbackType);
    const gc_node_ref_t dy = addPort(*pullbackOwner, machineryTangentTypeOf(plan.valueType));
    pullback.appendNormPort(dy);

    const auto ports = portsOf(*pending.source);
    std::vector<gc_node_ref_t> differentiated;
    for (size_t i = 0; i < ports.size(); ++i) {
        if (plan.tangentIndex(i)) {
            differentiated.push_back(ports[i]);
        }
    }
    Backward backward(
        *this,
        *pending.source,
        *pullbackOwner,
        rewrite.sites(),
        pending.scope,
        refusals(),
        std::move(differentiated),
        /*residualPorts=*/false,
        {},
        rewrite.untapedLoops(),
        rewrite.identityEaches());
    backward.seed(value, dy);
    const auto edges = siteEdges(rewrite.sites());
    backward.run(valueOrder(*pending.source, value, 0, &edges));

    std::vector<gc_node_ref_t> tangents;
    for (size_t i = 0; i < ports.size(); ++i) {
        if (plan.tangentIndex(i)) {
            tangents.push_back(backward.gradient(ports[i]));
        }
    }
    setResult(*pullbackOwner, addAggregate(*pullbackOwner, plan.tangentsType, tangents));
    pruneUnreachable(*pullbackOwner);

    const std::vector<gc_node_ref_t> captures = backward.finishCaptures();
    // Where the forward graph holds each captured value: one of its ports, the value the pullback
    // was seeded with, or -- see below -- a value the forward graph made on the way. The closure
    // carries them in this order, and a tape that cannot carry the closure supplies them again in
    // it, so the list is kept beside the plan.
    {
        const std::vector<gc_node_ref_t> forwardPorts = portsOf(*pending.source);
        std::vector<size_t> capturePorts;
        capturePorts.reserve(captures.size());
        for (gc_node_ref_t capture : captures) {
            const auto port = std::find(forwardPorts.begin(), forwardPorts.end(), capture);
            if (port != forwardPorts.end()) {
                capturePorts.push_back(static_cast<size_t>(port - forwardPorts.begin()));
            } else {
                // A capture that is neither a port of this forward graph nor the value it was
                // seeded with is a value the forward graph made on the way: a measured fact, not
                // an impossibility (a loop body's pullback had two of its four captures like
                // this, and a body's pullback captured a function value outright). The layout
                // cannot name such a capture, and kCapturedValue does not stand for it; a tape
                // that carries values instead of closures has to get those values from what the
                // forward graph returns. So the invariant "every capture is a port or the value"
                // does not hold -- see the backlog card "tape 携带值需要口径先统一".
                capturePorts.push_back(kCapturedValue);
            }
        }
        pullbackCapturePorts_.insert_or_assign(plan.pullback, std::move(capturePorts));
    }

    const gc_node_ref_t closure = addClosure(
        group_,
        *pending.source,
        plan.pullback,
        plan.pullbackType,
        captures);
    const std::array<gc_node_ref_t, 2> pair{value, closure};
    setResult(*pending.source, addAggregate(*pending.source, plan.forwardValueType, pair));
    pruneUnreachable(*pending.source);

    FunctionType *sourceType = forward.funcType();
    param_vec_t withParams, normParams;
    for (size_t i = 0; i < sourceType->withTypesCount(); ++i) {
        withParams.emplace_back(sourceType->withTypeAt(i), false);
    }
    for (size_t i = 0; i < sourceType->normTypesCount(); ++i) {
        normParams.emplace_back(sourceType->normTypeAt(i), false);
    }
    // The pair the forward graph hands back holds the function's value in its lowered form -- the
    // final value of each `var` parameter beside the result -- so the parameters are plain here.
    // The forward graph runs the function's own body and hands the primal value back beside the
    // pullback, so it touches exactly what the function touches: the clause travels as it is, and
    // the parameters are the same positions, so nothing is renumbered.
    FunctionType *forwardType =
        rewrittenFunctionType(withParams, normParams, plan.forwardValueType, sourceType);
    if (plan.sourceClause && plan.sourceClause->mode == sem::ResourceSignature::Mode::Concrete) {
        forwardType = forwardType->withResources(*plan.sourceClause);
    }
    forward.setFuncType(forwardType);

    // The pullback carries the tags of the source's body. A derived graph runs the source's code,
    // and placement is one of the tags a body carries -- `#on(tiles::gpu(0))` written on the
    // function is a fact of its body region, and the back end reads it there -- so the backward of
    // a device function is device code, not a host graph to run node by node. The decoded source
    // keeps its body's tags; the pullback is opened empty, so it is given them here, where the two
    // graphs are handed over.
    const camel::core::attr::AttrSetId sourceTags = pending.source->graph().region(0).attrs;
    if (sourceTags != camel::core::attr::kNoAttrs) {
        pullback.setRegionAttrs(0, sourceTags);
    }

    group_.define(plan.forward, std::move(pending.source));
    group_.define(plan.pullback, std::move(pullbackOwner));
}

EachBodyPlan &Engine::eachBodyPlanFor(rt::GraphTransaction &transaction, gc_node_ref_t each) {
    const auto key = std::make_pair(&transaction, each);
    if (auto it = eachBodyPlans_.find(key); it != eachBodyPlans_.end()) {
        return it->second;
    }
    EachBodyPlan plan = buildEachBody(transaction, each);
    return eachBodyPlans_.emplace(key, std::move(plan)).first->second;
}

EachBodyPlan Engine::buildEachBody(rt::GraphTransaction &transaction, gc_node_ref_t each) {
    EachBodyPlan plan;
    auto &draft         = transaction.edit();
    const auto &view    = draft.view();
    uint32_t bodyRegion = camel::graph::kNoRegion;
    for (const uint32_t region : view.regionsOwnedBy(each)) {
        if (view.region(region).kind == camel::graph::RegionKind::EachBody) {
            bodyRegion = region;
            break;
        }
    }
    GUARD(
        bodyRegion != camel::graph::kNoRegion,
        "autodiff: an EACH has no body region to differentiate.");
    const std::vector<gc_node_ref_t> bodyPorts = copyOf(view.regionParameters(bodyRegion));
    plan.elementPorts                          = bodyPorts;
    for (gc_node_ref_t port : bodyPorts) {
        plan.elementTypes.push_back(typeOf(transaction, port));
    }
    plan.valueType = typeOf(transaction, draft.region(bodyRegion).result);
    plan.dyType =
        carriesGradient(plan.valueType) ? machineryTangentTypeOf(plan.valueType) : nullptr;
    if (plan.dyType == nullptr) {
        return plan;
    }
    // The calls and the nested loops of the body are differentiated in place, in the body region,
    // before the captures are read: a call of a closure built outside the body becomes a direct
    // call that reads what the closure captured, a value the body did not read before, and a
    // capture list read before the rewrite would leave that value's cotangent out of the site
    // (the arm rewrite collects its ports after its arms for the same reason).
    const GraphScope scope{.role = GraphRole::LoopBody};
    ForwardRewrite rewrite(*this, transaction, scope, bodyRegion);
    rewrite.run();
    const std::vector<gc_node_ref_t> external = externalInputsOf(transaction, bodyRegion);
    refuseFunctionValuesReadAsData(transaction, bodyRegion, external);
    plan.captureValues = external;
    for (gc_node_ref_t value : external) {
        plan.captureTypes.push_back(typeOf(transaction, value));
    }
    plan.portTypes = plan.captureTypes;
    plan.portTypes.insert(plan.portTypes.end(), plan.elementTypes.begin(), plan.elementTypes.end());
    plan.name                = std::format("each{}.tape", static_cast<size_t>(each));
    plan.nameComesFromSource = false;
    plan.graphs              = reservePullback(
        plan.name,
        makePlanTypes(plan.portTypes, plan.valueType, carriesGradient),
        plan.nameComesFromSource);

    const gc_node_ref_t value = draft.region(bodyRegion).result;
    auto pullbackOwner        = rt::GraphTransaction::open(plan.graphs.pullback);
    auto &pullback            = pullbackOwner->edit();
    pullback.setFuncType(plan.graphs.pullbackType);
    const gc_node_ref_t dy = addPort(*pullbackOwner, plan.dyType);
    pullback.appendNormPort(dy);
    std::vector<gc_node_ref_t> boundary = external;
    boundary.insert(boundary.end(), bodyPorts.begin(), bodyPorts.end());
    std::vector<gc_node_ref_t> differentiated;
    for (size_t i = 0; i < boundary.size(); ++i) {
        if (plan.graphs.tangentIndex(i)) {
            differentiated.push_back(boundary[i]);
        }
    }
    const std::unordered_set<gc_node_ref_t> boundarySet(boundary.begin(), boundary.end());
    Backward backward(
        *this,
        transaction,
        *pullbackOwner,
        rewrite.sites(),
        scope,
        refusals(),
        std::move(differentiated),
        /*residualPorts=*/true,
        boundarySet,
        rewrite.untapedLoops(),
        rewrite.identityEaches());
    backward.seed(value, dy);
    std::vector<gc_node_ref_t> order = valueOrder(transaction, value, bodyRegion);
    order.insert(order.begin(), boundary.begin(), boundary.end());
    backward.run(order);

    std::vector<gc_node_ref_t> tangents;
    for (size_t i = 0; i < plan.graphs.portTypes.size(); ++i) {
        if (plan.graphs.tangentIndex(i)) {
            tangents.push_back(backward.gradient(boundary[i]));
        }
    }
    const std::vector<gc_node_ref_t> residuals = backward.residuals();
    plan.residualValues                        = residuals;
    for (gc_node_ref_t residual : residuals) {
        plan.residualTypes.push_back(typeOf(transaction, residual));
    }
    setResult(*pullbackOwner, addAggregate(*pullbackOwner, plan.graphs.tangentsType, tangents));
    pruneUnreachable(*pullbackOwner);
    param_vec_t pullbackParams{{plan.dyType, false}};
    for (Type *residual : plan.residualTypes) {
        pullbackParams.emplace_back(residual, false);
    }
    pullback.setFuncType(
        rewrittenFunctionType(param_vec_t{}, pullbackParams, plan.graphs.tangentsType));

    std::vector<Type *> tapeTypes{plan.valueType};
    tapeTypes.insert(tapeTypes.end(), plan.residualTypes.begin(), plan.residualTypes.end());
    plan.roundCounter = residuals.empty();
    if (plan.roundCounter) {
        tapeTypes.push_back(Type::Int64());
    }
    plan.tapeElementType = TupleType::create(tapeTypes);
    group_.define(plan.graphs.pullback, std::move(pullbackOwner));
    return plan;
}

const LoopBodyPlan &Engine::loopBodyPlanFor(
    rt::GraphTransaction &transaction, gc_node_ref_t loop, size_t stateCount, bool iterates,
    bool arrayGradient, bool runCollection, Type *deliveredElementType) {
    const auto key = std::make_pair(&transaction, loop);
    if (auto it = loopBodyPlans_.find(key); it != loopBodyPlans_.end()) {
        ASSERT(
            it->second.stateTypes.size() == stateCount,
            "autodiff: one loop body used by two loops of different shapes.");
        ASSERT(
            (it->second.elementType != nullptr) == arrayGradient,
            "autodiff: one loop body used with and without its iterated array's gradient.");
        ASSERT(
            it->second.runCollection == runCollection,
            "autodiff: one loop body used with and without the run of its states.");
        ASSERT(
            it->second.runElementType == deliveredElementType,
            "autodiff: one loop body used with two different delivered value elements.");
        return it->second;
    }
    if (!loopBodiesBeingBuilt_.insert(key).second) {
        fail(
            "a 'loop' whose body needs its own tape (a loop nested in the body of the same loop) "
            "cannot be differentiated");
    }
    LoopBodyPlan plan = buildLoopBody(
        transaction,
        loop,
        stateCount,
        iterates,
        arrayGradient,
        runCollection,
        deliveredElementType);
    loopBodiesBeingBuilt_.erase(key);
    return loopBodyPlans_.emplace(key, std::move(plan)).first->second;
}

// The tape of a loop body: the body region itself now returns (the next state, the residuals its
// pullback reads), and the body's pullback takes those residuals as parameters. The residuals are
// primal values of the body: the operands the round's rules read again (and, for a call in the
// body, the pullback closure the round's call returned, which is a value like any other). They
// are what the forward loop collects, so the tape is arrays of those types.
LoopBodyPlan Engine::buildLoopBody(
    rt::GraphTransaction &transaction, gc_node_ref_t loop, size_t stateCount, bool iterates,
    bool arrayGradient, bool runCollection, Type *deliveredElementType) {
    LoopBodyPlan plan;
    plan.runCollection = runCollection;
    auto &draft = transaction.edit();
    const LoopView view(draft, loop);
    const uint32_t bodyRegion = view.bodyRegion();
    ASSERT(
        view.stateCount() == stateCount,
        "autodiff: a 'loop' body does not have the parameters the node says.");
    for (size_t j = 0; j < stateCount; ++j) {
        plan.stateTypes.push_back(view.stateType(j));
    }
    plan.stateValueType =
        stateCount == 1 ? plan.stateTypes.front() : TupleType::create(plan.stateTypes);
    if (runCollection) {
        // The run holds the value the loop's sequence hands out, one entry per round: the first
        // declared states, not the carried names (those are handed out only by the terminal read).
        // Match that value against the leading state types; a single state may itself be a tuple,
        // so try every prefix and stop at the first that has the delivered element's type.
        plan.runElementType = deliveredElementType;
        size_t declared     = 0;
        for (size_t d = 1; d <= stateCount && deliveredElementType != nullptr; ++d) {
            Type *candidate = d == 1 ? plan.stateTypes.front()
                                     : TupleType::create(
                                           std::vector<Type *>(
                                               plan.stateTypes.begin(),
                                               plan.stateTypes.begin() + d));
            if (typeEquals(candidate, deliveredElementType)) {
                declared = d;
                break;
            }
        }
        if (declared == 0) {
            fail(
                "a stream whose sequence is read needs a loop that declares the states the stream "
                "hands out; this loop's value is its body's value (or its states do not match the "
                "value its reader sees)");
        }
        plan.runStateCount = declared;
    }
    plan.dyType = carriesGradient(plan.stateValueType) ? machineryTangentTypeOf(plan.stateValueType)
                                                       : nullptr;
    if (plan.dyType == nullptr) {
        return plan; // nothing can flow through the loop: the caller leaves it alone
    }
    // A loop the plan answers in place for its array state (`runtime::planLoopStateReuse`) has one
    // array that every round writes into, so the tape this body is about to collect would hold
    // the same final array in every entry. The loop needs the tape, so its body copies instead:
    // a fallback, not a refusal — the program is legal either way, and the value and the
    // gradients do not change (test/cases/modules/autodiff/loop_grad_in_place.cml).
    rt::fallBackToCopyingUpdates(draft, bodyRegion);
    // The calls and the nested loops of the body are differentiated in place, in the body
    // region, before the captures are read: a call of a closure built outside the body becomes
    // a direct call that reads what the closure captured, a value the body did not read before,
    // and a capture list read before the rewrite would leave that value's cotangent out of the
    // site (the arm rewrite collects its ports after its arms for the same reason).
    const GraphScope scope{.role = GraphRole::LoopBody};
    ForwardRewrite rewrite(*this, transaction, scope, bodyRegion);
    rewrite.run();
    // The values the body reads from outside it: the loop's captures, which are also the site's
    // inputs before the initial states.
    const std::vector<gc_node_ref_t> external = LoopView(draft, loop).externalInputs(false);
    refuseFunctionValuesReadAsData(transaction, bodyRegion, external);
    plan.captureValues = external;
    for (gc_node_ref_t value : external) {
        plan.captureTypes.push_back(typeOf(transaction, value));
    }
    plan.portTypes = plan.captureTypes;
    plan.portTypes.insert(plan.portTypes.end(), plan.stateTypes.begin(), plan.stateTypes.end());
    // The element of an iterated array whose gradient the loop sends back: one more port of the
    // body pullback, after the captures and the states, so its gradient can be scattered into
    // the array's at each round's index.
    if (arrayGradient) {
        ASSERT(iterates, "autodiff: a loop that does not iterate has no element gradient.");
        const auto element = view.bodyElementParam();
        ASSERT(element.has_value(), "autodiff: a 'for' loop body has no element parameter.");
        plan.elementType = typeOf(transaction, *element);
        ASSERT(
            carriesGradient(plan.elementType),
            "autodiff: an iterated array with a tangent has an element without one.");
    }
    std::vector<Type *> pullbackPorts = plan.portTypes;
    if (plan.elementType != nullptr) {
        pullbackPorts.push_back(plan.elementType);
    }
    plan.name   = std::format("loop{}.tape", static_cast<size_t>(loop));
    // `loop<N>.tape` is a name the transform made up: no source wrote it, so the plan says so and
    // the graphs reserved under it -- and the reverse pass's, named after the same plan -- inherit
    // that answer.
    plan.nameComesFromSource = false;
    plan.graphs              = reservePullback(
        plan.name,
        makePlanTypes(pullbackPorts, plan.stateValueType, carriesGradient),
        plan.nameComesFromSource);

    // The body's result: the next state, followed by the collections the builder already gave
    // the loop (Builder::collectLoopAppends). They come first, before the tape; the gradient
    // still flows through the states alone, so the backward pass below is seeded with the state
    // value, not with the whole tuple.
    const gc_node_ref_t value = view.nextState();
    // The construction's kind, slots and values, whichever spelling the body wrote it in
    // (`fillPayloadOf`): its values are the states followed by the collections the builder gave
    // the loop, and the count of the latter is what the tape leaves out. They are read from the
    // payload and not from the with-inputs, which a call-shaped construction does not have.
    std::vector<gc_node_ref_t> existingComponents;
    size_t existingCollections = 0;
    const auto built           = transforms::fillPayloadOf(transaction.graph(), value);
    if (built.has_value() && built->fillKind == rt::GCFillKind::Tuple &&
        built->values.size() > stateCount && built->slots.size() == built->values.size()) {
        existingCollections = built->values.size() - stateCount;
        existingComponents  = built->values;
    }
    // The round's own values: the state each round leaves, and the value it gives each collection
    // slot the builder already made. They are the nodes the body's result writes, which is what
    // the builder's record of the run is read against -- not the reads this tape makes of them.
    std::vector<gc_node_ref_t> roundStates(stateCount, kInvalidNodeRef);
    std::vector<gc_node_ref_t> roundRows(existingCollections, kInvalidNodeRef);
    if (existingCollections > 0 && built.has_value()) {
        for (size_t k = 0; k < built->size(); ++k) {
            const size_t slot = built->slotOf(k);
            if (slot < stateCount) {
                roundStates[slot] = built->values[k];
            } else if (slot < stateCount + existingCollections) {
                roundRows[slot - stateCount] = built->values[k];
            }
        }
    }
    const uint32_t savedRegion = draft.insertRegion();
    draft.setInsertRegion(bodyRegion);
    std::vector<gc_node_ref_t> stateNext(stateCount, kInvalidNodeRef);
    std::vector<gc_node_ref_t> existingValues;
    for (size_t j = 0; j < stateCount; ++j) {
        stateNext[j] = (stateCount == 1 && existingCollections == 0)
                           ? value
                           : addAccs(transaction, plan.stateTypes[j], value, j);
    }
    for (size_t c = 0; c < existingCollections; ++c) {
        const gc_node_ref_t collection = existingComponents[stateCount + c];
        existingValues.push_back(collection);
        // The run holds the state after each round, and the collection slot the builder made for it
        // is typed with that state. The round's own value can spell the same type anonymously -- a
        // struct literal appended into a named array is written `{ x, y }` -- and a name is part of
        // a type (design principles 7.2), so the slot's element type is the one the run has:
        // reading the round's value there would give the run a different type from the state's.
        Type *const elementType = c < view.collectionCount() ? view.collectionElemType(c)
                                                             : typeOf(transaction, collection);
        plan.existingCollectionElemTypes.push_back(elementType);
        plan.existingCollectionTypes.push_back(ArrayType::create(elementType));
        // What the round gives the slot, read against the states: the builder's record of what the
        // run holds. It is read off the construction and not off the types, and a round that gives
        // the slot something the states are not leaves the record saying nothing.
        plan.existingCollectionRuns.push_back(runRecordOf(transaction, roundRows[c], roundStates));
    }
    const gc_node_ref_t stateValue =
        existingCollections == 0
            ? value
            : (stateCount == 1 ? stateNext.front()
                               : addAggregate(transaction, plan.stateValueType, stateNext));

    // The body's pullback: everything the body computes that its rules read again is a residual;
    // everything it reads from outside it (its state and the values around the loop) is a
    // boundary value the pullback takes as a parameter too. The order is the order the backward
    // pass first reads them, which is the order the tape collects them in.
    auto pullbackOwner = rt::GraphTransaction::open(plan.graphs.pullback);
    auto &pullback     = pullbackOwner->edit();
    pullback.setFuncType(plan.graphs.pullbackType);
    const gc_node_ref_t dy = addPort(*pullbackOwner, plan.dyType);
    pullback.appendNormPort(dy);
    std::vector<gc_node_ref_t> boundary(external.begin(), external.end());
    for (size_t j = 0; j < stateCount; ++j) {
        boundary.push_back(view.bodyStateParam(j));
    }
    if (plan.elementType != nullptr) {
        boundary.push_back(*view.bodyElementParam());
    }
    std::vector<gc_node_ref_t> primalPorts = boundary;
    std::vector<gc_node_ref_t> differentiated;
    for (size_t i = 0; i < primalPorts.size(); ++i) {
        if (plan.graphs.tangentIndex(i)) {
            differentiated.push_back(primalPorts[i]);
        }
    }
    const std::unordered_set<gc_node_ref_t> boundarySet(boundary.begin(), boundary.end());
    Backward backward(
        *this,
        transaction,
        *pullbackOwner,
        rewrite.sites(),
        scope,
        refusals(),
        std::move(differentiated),
        /*residualPorts=*/true,
        boundarySet,
        rewrite.untapedLoops(),
        rewrite.identityEaches());
    backward.seed(stateValue, dy);
    std::vector<gc_node_ref_t> order = valueOrder(transaction, stateValue, bodyRegion);
    order.insert(order.begin(), boundary.begin(), boundary.end());
    backward.run(order);

    // A state with no tangent that the body computes from an active value would lose that
    // value's gradient at the round boundary. Record it for the caller, which knows the loop
    // and can refuse it with the loop's location.
    plan.stateNextTainted.assign(stateCount, false);
    for (size_t j = 0; j < stateCount; ++j) {
        plan.stateNextTainted[j] =
            stateNext[j] != kInvalidNodeRef && backward.tainted(stateNext[j]);
    }

    // The tangents of the body's ports, in the order the site's pullback returns them. Asking for
    // them may add residuals (a zero tangent of an aggregate reads the primal), so the residual
    // list is read afterwards: the loop collects what this pullback ended up reading.
    std::vector<gc_node_ref_t> tangents;
    for (size_t i = 0; i < plan.graphs.portTypes.size(); ++i) {
        if (plan.graphs.tangentIndex(i)) {
            tangents.push_back(backward.gradient(primalPorts[i]));
        }
    }
    const std::vector<gc_node_ref_t> residuals = backward.residuals();
    for (gc_node_ref_t residual : residuals) {
        plan.residualTypes.push_back(typeOf(transaction, residual));
    }
    setResult(*pullbackOwner, addAggregate(*pullbackOwner, plan.graphs.tangentsType, tangents));
    pruneUnreachable(*pullbackOwner);
    param_vec_t pullbackParams{{plan.dyType, false}};
    for (Type *residual : plan.residualTypes) {
        pullbackParams.emplace_back(residual, false);
    }
    pullback.setFuncType(
        rewrittenFunctionType(param_vec_t{}, pullbackParams, plan.graphs.tangentsType));

    // The body the loop runs: the next state, then the values one round collects. The builder's
    // collections, if any, stay first; then the run of the states this plan adds for a
    // stream-delivering loop; the tape follows. A round's run value is the state the round leaves,
    // the same value the next state is made of, so the run holds one state value per round.
    std::vector<gc_node_ref_t> components = stateNext;
    components.insert(components.end(), existingValues.begin(), existingValues.end());
    plan.collectionElemTypes = plan.existingCollectionElemTypes;
    if (plan.runCollection) {
        gc_node_ref_t runValue = stateValue;
        if (plan.runStateCount > 0 && plan.runStateCount < stateCount) {
            if (plan.runStateCount == 1) {
                runValue = stateNext.front();
            } else {
                const std::vector<gc_node_ref_t> prefix(
                    stateNext.begin(),
                    stateNext.begin() + plan.runStateCount);
                runValue = addAggregate(transaction, plan.runElementType, prefix);
            }
        }
        components.push_back(runValue);
        plan.collectionElemTypes.push_back(plan.runElementType);
    }
    for (gc_node_ref_t residual : residuals) {
        components.push_back(residual);
        plan.collectionElemTypes.push_back(typeOf(transaction, residual));
    }
    if (residuals.empty()) {
        // Nothing to recollect: one slot counts the rounds, so the reverse pass knows how many
        // there were. It is a value the body produces, not a residual of the pullback.
        plan.roundCounter = true;
        plan.collectionElemTypes.push_back(Type::Int64());
        components.push_back(addLoopInt(transaction, 1));
    }
    plan.tapeCollectionTypes.clear();
    for (size_t c = plan.existingCollectionElemTypes.size() + (plan.runCollection ? 1u : 0u);
         c < plan.collectionElemTypes.size();
         ++c) {
        if (plan.collectionElemTypes[c] == nullptr) {
            fail("autodiff: internal error: a loop tape slot has no element type.");
        }
        plan.tapeCollectionTypes.push_back(ArrayType::create(plan.collectionElemTypes[c]));
    }
    for (Type *element : plan.collectionElemTypes) {
        if (element == nullptr) {
            fail("autodiff: internal error: a loop collection has no element type.");
        }
        plan.collectionTypes.push_back(ArrayType::create(element));
    }
    std::vector<Type *> resultTypes = plan.stateTypes;
    resultTypes.insert(
        resultTypes.end(),
        plan.collectionElemTypes.begin(),
        plan.collectionElemTypes.end());
    const gc_node_ref_t fill =
        addAggregate(transaction, TupleType::create(resultTypes), components);
    // Keep the order the body's own result had: the tape is written after the statements.
    const gc_node_ref_t oldResult = draft.region(bodyRegion).result;
    gc_node_ref_t bodyResult      = fill;
    if (oldResult != kInvalidNodeRef && oldResult != fill) {
        bodyResult = gateWaiting(transaction, fill, oldResult);
    }
    draft.setRegionResult(bodyRegion, bodyResult);
    std::vector<gc_node_ref_t> with = copyOf(draft.withInputsOf(loop));
    if (!with.empty()) {
        with[0] = bodyResult;
        draft.setWithInputs(loop, with);
    }
    draft.setInsertRegion(savedRegion);

    group_.define(plan.graphs.pullback, std::move(pullbackOwner));
    return plan;
}

GCGraph *Engine::gradient(GCGraph *function, bool withValue, bool hasAux) {
    FunctionType *type   = function->funcType();
    const auto signature = gradientSignature(type, withValue, hasAux);
    // A function the compiler refused (NotDifferentiable) has no signature. Reaching this point
    // with one means the compile-time check was bypassed: an internal defect, not a user error.
    ASSERT(signature.has_value(), "autodiff: a function the compiler accepted has no gradient.");
    if (!signature) {
        fail("autodiff: internal error: a function without a gradient reached the run time.");
    }

    // A function that declares its own derivative (`#vjp(rule)`) has one derivative wherever it is
    // differentiated: the rule is the function's local rule -- "hand the reverse pass to this
    // function" (design principles 12.1) -- and the top-level transform is the position with no
    // call above it. Taking the rule here, before the body is read at all, is what makes `grad(f)`
    // and a call of `f` answer the same number. Differentiating the body instead is what this used
    // to do, and a body derivative is a different number whenever the rule is a different one:
    // a wrong derivative, not a refusal, in the one position that has no caller to notice it.
    if (::Function *rule = ruleOfGraph(group_.program(), function)) {
        return gradientFromRule(function, rule, *signature, withValue, hasAux);
    }

    const GraphScope scope{.role = GraphRole::Differentiated};
    auto transaction = rt::GraphTransaction::decode(inlining_.work(), function);
    auto &draft      = transaction->edit();
    ForwardRewrite rewrite(*this, *transaction, scope);
    rewrite.run();
    // The pair the function returns, and -- of a `has_aux` call -- its two elements: the gradient
    // is taken of the first, and the second is handed back as it is. Reading the pair's element
    // node is how the auxiliary value stays part of the transform's result while the backward pass
    // is seeded at the value alone (the pair itself, being a tuple, has no gradient of its own).
    // A function with `var` parameters returns the pack of its declared result and the final value
    // of each `var` parameter (FunctionType::loweredExitType). The gradient is taken of the
    // declared result alone, and the final values go through to the transform's own pack unchanged,
    // so the result is read out of the pack here, once, where the pack is -- and nowhere matches
    // the tuple.
    FunctionType *const originalType = function->funcType();
    const bool packed                = originalType->varParamCount() > 0;
    const gc_node_ref_t returned     = valueNode(*transaction);
    std::vector<gc_node_ref_t> finals;
    gc_node_ref_t pair = returned;
    if (packed) {
        Type *packType = typeOf(*transaction, returned);
        pair = addAccs(*transaction, originalType->declaredResultOf(packType), returned, 0);
        for (size_t k = 0; k < originalType->varParamCount(); ++k) {
            finals.push_back(addAccs(
                *transaction,
                tt::as_ptr<TupleType>(packType)->typeAt(1 + k),
                returned,
                1 + k));
        }
    }
    gc_node_ref_t value = pair;
    gc_node_ref_t aux   = kInvalidNodeRef;
    if (hasAux) {
        Type *pairType = typeOf(*transaction, pair);
        value          = addAccs(
            *transaction,
            aggregateElement(pairType, PairShape::valueSlot),
            pair,
            PairShape::valueSlot);
        aux = addAccs(
            *transaction,
            aggregateElement(pairType, PairShape::pullbackSlot),
            pair,
            PairShape::pullbackSlot);
    }
    const auto edges                       = siteEdges(rewrite.sites());
    const std::vector<gc_node_ref_t> order = valueOrder(*transaction, value, 0, &edges);

    const auto withPorts = draft.withPorts();
    // `grad` and `with_grad` differentiate the first `with` parameter only. The other `with`
    // parameters and every ordinary parameter are data, even when their type has a tangent.
    Backward backward(
        *this,
        *transaction,
        *transaction,
        rewrite.sites(),
        scope,
        refusals(),
        withPorts.empty() ? std::vector<gc_node_ref_t>{}
                          : std::vector<gc_node_ref_t>{withPorts.front()},
        /*residualPorts=*/false,
        {},
        rewrite.untapedLoops(),
        rewrite.identityEaches());
    Type *valueType  = typeOf(*transaction, value);
    // The seed is the differential of the value the program returns: one for a float. **A value
    // whose derivative is zero by definition takes no seed** -- a zero contributes nothing to the
    // accumulation, and the answer is the zero of the differentiated parameter either way (design
    // principles 12.1: a number and a boolean are their own gradient, at zero). A seed of the
    // value's own type would be a cotangent the machinery would then have to carry through a graph
    // that keeps no arithmetic for it, which is the reverse half of the same law this transform's
    // gate now reads.
    const bool valueIsFloat = valueType != nullptr && (valueType->code() == TypeCode::Float32 ||
                                                       valueType->code() == TypeCode::Float64);
    if (valueIsFloat) {
        const slot_t one = valueType->code() == TypeCode::Float32
                               ? toSlot<camel::core::rtdata::Float32>(1.0f)
                               : toSlot<camel::core::rtdata::Float64>(1.0);
        backward.seed(value, draft.materializeStaticValue(one, valueType));
    }
    backward.run(order);

    // The differential form differentiates the first `with` parameter (9.9); the other `with`
    // parameters are constants and the ordinary parameters are data. What the call hands back is
    // the parameter's *gradient*, so it is built for the user: `with_grad(loss)<m>(x, y)` gives a
    // gradient of the same type as `m`, a discrete member of `m` included, whatever the tape
    // carried for it (`userGradient`).
    gc_node_ref_t result = backward.userGradient(withPorts.front());
    if (hasAux) {
        // `(gradient, aux)`, or `((value, aux), gradient)`: the same order as JAX's `grad` and
        // `value_and_grad` with `has_aux=True`. The pair the function returned is the value half of
        // `with_grad`'s result as it is, so the auxiliary value is read from it, not rebuilt.
        if (withValue) {
            const std::array<gc_node_ref_t, 2> both{pair, result};
            result = addAggregate(*transaction, signature->functionType->exitType(), both);
        } else {
            const std::array<gc_node_ref_t, 2> both{result, aux};
            result = addAggregate(*transaction, signature->functionType->exitType(), both);
        }
    } else if (withValue) {
        const std::array<gc_node_ref_t, 2> valueAndGradient{value, result};
        result = addAggregate(*transaction, signature->functionType->exitType(), valueAndGradient);
    }
    if (packed) {
        // The transform's own exit is the pack of its result and the final values of the `var`
        // parameters the function handed back (its signature keeps them).
        std::vector<gc_node_ref_t> parts{result};
        parts.insert(parts.end(), finals.begin(), finals.end());
        result = addAggregate(*transaction, signature->functionType->loweredExitType(), parts);
    }
    // The gradient function runs the function. Its result is the gradient, which need not
    // depend on everything the function did: what the function's own result waited for (a
    // print after the last value the gradient reads) is not an input of the gradient. The
    // gradient waits for it, so that the function's effects all happen, in their order.
    const gc_node_ref_t ran = draft.exitNode();
    if (ran != kInvalidNodeRef && ran != result && hasOrdering(*transaction, ran)) {
        result = gateWaiting(*transaction, result, ran);
    }
    setResult(*transaction, result);
    pruneUnreachable(*transaction);
    draft.setFuncType(signature->functionType);
    return publishGradient(function, std::move(transaction));
}

GCGraph *Engine::gradientFromRule(
    GCGraph *function, ::Function *rule, const GradientSignature &signature, bool withValue,
    bool hasAux) {
    // The rule is called the way the backward pass calls it at a call site of this function
    // (`Backward::visitRuleSite`): the function's arguments in order -- the `with` parameters and
    // then the ordinary ones -- followed by the differential of the value. The seed is `1`, the
    // differential of the value a program returns, as at the top of any `grad`.
    const uint64_t origin = callOrigin_;
    if (hasAux) {
        failAt(
            origin,
            "a '#vjp' rule is not used by the has_aux form of grad/with_grad: the rule gives the "
            "gradient, and the auxiliary value this form also returns comes from the function's "
            "own result, so the two halves are joined here only for the forms without aux (design "
            "principles 12.1: the rule is the derivative wherever the function is differentiated)");
    }
    if (!function->closureNodes().empty()) {
        failAt(
            origin,
            "a '#vjp' rule is not used by the top-level grad of a function value that carries "
            "captured values: the rule is called with the arguments alone, and calling such a "
            "function for `with_grad` needs its closure (design principles 12.1)");
    }
    auto transaction      = rt::GraphTransaction::decode(inlining_.work(), function);
    auto &draft           = transaction->edit();
    FunctionType *type    = function->funcType();
    Type *const valueType = type->exitType();
    const auto withPorts  = draft.withPorts();
    const auto normPorts  = draft.normPorts();
    std::vector<gc_node_ref_t> args(withPorts.begin(), withPorts.end());
    args.insert(args.end(), normPorts.begin(), normPorts.end());
    FunctionType *const ruleType = rule->graph()->funcType();
    const gc_node_ref_t ruleNode =
        draft.materializeStaticValue(toSlot<::Function *>(rule), ruleType);
    const slot_t one = valueType->code() == TypeCode::Float32
                           ? toSlot<camel::core::rtdata::Float32>(1.0f)
                           : toSlot<camel::core::rtdata::Float64>(1.0);
    args.push_back(draft.materializeStaticValue(one, valueType));
    gc_node_ref_t result = addCall(*transaction, ruleType->exitType(), ruleNode, args);
    if (withValue) {
        // `with_grad` also hands back the value the gradient belongs to: the function runs once,
        // here, and the result is the pair `(value, gradient)`. The value is the very result of
        // running the function, so its effects happen once, as they do when `with_grad` builds the
        // gradient from the body. A function value that carries no captured values is called with
        // the arguments the gradient function received: its `with` arguments are the call's `with`
        // arguments (after the callee, as a call writes them) and its ordinary ones are the call's.
        const camel::runtime::EnvTable *primalTable =
            camel::runtime::holderTableOf(*group_.program(), function);
        ::Function *const primal = ::Function::create(
            function,
            TupleType::create(std::vector<Type *>{}),
            mm::autoSpace(),
            primalTable);
        const gc_node_ref_t primalNode =
            draft.materializeStaticValue(toSlot<::Function *>(primal), type);
        std::vector<gc_node_ref_t> callWith{primalNode};
        callWith.insert(callWith.end(), withPorts.begin(), withPorts.end());
        const bool packed       = type->varParamCount() > 0;
        const gc_node_ref_t run = draft.addCallNode(type->loweredExitType());
        draft.setWithInputs(run, callWith);
        draft.setNormInputs(run, normPorts);
        gc_node_ref_t value = run;
        if (packed) {
            value = addAccs(*transaction, valueType, run, 0);
        }
        const std::array<gc_node_ref_t, 2> valueAndGradient{value, result};
        result = addAggregate(*transaction, signature.functionType->exitType(), valueAndGradient);
        if (packed) {
            std::vector<gc_node_ref_t> parts{result};
            Type *packType = type->loweredExitType();
            for (size_t k = 0; k < type->varParamCount(); ++k) {
                parts.push_back(addAccs(
                    *transaction,
                    tt::as_ptr<TupleType>(packType)->typeAt(1 + k),
                    run,
                    1 + k));
            }
            result = addAggregate(*transaction, signature.functionType->loweredExitType(), parts);
        }
    } else if (type->varParamCount() > 0) {
        // The function does not run: its `var` parameters come back as they went in.
        std::vector<gc_node_ref_t> parts{result};
        const auto addVarPorts = [&](std::span<const gc_node_ref_t> ports, size_t offset) {
            for (size_t i = 0; i < ports.size(); ++i) {
                const bool isVar = offset == 0
                                       ? (i < type->withTypesCount() && type->withIsVarAt(i))
                                       : (i < type->normTypesCount() && type->normIsVarAt(i));
                if (isVar) {
                    parts.push_back(ports[i]);
                }
            }
        };
        addVarPorts(withPorts, 0);
        addVarPorts(normPorts, 1);
        result = addAggregate(*transaction, signature.functionType->loweredExitType(), parts);
    }
    setResult(*transaction, result);
    // The body is not differentiated: nothing below the ports reads it any more, so it is dropped
    // here. What remains is the call of the rule (and, of `with_grad`, the call that gives the
    // value) with the same parameters the function has.
    pruneUnreachable(*transaction);
    draft.setFuncType(signature.functionType);
    return publishGradient(function, std::move(transaction));
}

GCGraph *
Engine::publishGradient(GCGraph *function, std::unique_ptr<rt::GraphTransaction> transaction) {
    const std::string suffix = uniqueSuffix();
    const rt::GraphId key    = group_.reserve(
        "autodiff.grad/" + function->mangledName() + suffix,
        "grad(" + function->name() + ")",
        function->nameComesFromSource());
    group_.define(key, std::move(transaction));
    while (!pending_.empty()) {
        Pending pending = std::move(pending_.front());
        pending_.pop_front();
        try {
            build(pending);
        } catch (const camel::core::error::RuntimeFault &) {
            if (refusals_.empty()) {
                throw;
            }
            // A graph that cannot be built behind a refused call: the refusal comes first.
            break;
        }
    }
    if (!refusals_.empty()) {
        refuse();
    }
    // The graphs the inlining made on the way are called by members of the group.
    group_.adopt(inlining_.work());
    group_.encode();
    // A pullback's nodes are made here, so none of them names a position; the graph does name one
    // (the call that asked for the derivative), and a refusal raised inside the graph is reported
    // there rather than at `?:?`.
    if (currentSource) {
        for (const auto &[id, origin] : pullbackOrigins_) {
            if (origin == camel::source::kInvalidOriginId) {
                continue;
            }
            if (GCGraph *graph = group_.encoded(id)) {
                currentSource->debugMap().registerGraphOrigin(graph->id(), origin);
            }
        }
    }
    return group_.encoded(key);
}

} // namespace

namespace {

/// The member of `type` that has no gradient, by the path to it inside the value and its type. A
/// struct or a tuple has a gradient exactly when every member has one, so the reason a whole value
/// is refused is always one member: the refusal names that member -- "field `s` has type string",
/// "element 1 has type string" -- and not only the value's own type. The path is the member's field
/// name, or its position where the member is a tuple's element: it is the refusal that says "field"
/// or "element" in front of it.
std::optional<std::pair<std::string, Type *>>
memberWithoutTangent(Type *type, const std::string &path) {
    if (type == nullptr) {
        return std::nullopt;
    }
    const auto hasTangent = [](Type *member) { return gradientTypeOf(member) != nullptr; };
    if (type->code() == TypeCode::Struct) {
        auto *st = tt::as_ptr<type::StructType>(type);
        for (size_t i = 0; i < st->size(); ++i) {
            Type *field = st->typeAt(i);
            if (hasTangent(field)) {
                continue;
            }
            std::string name = path.empty() ? std::string(st->fieldName(i))
                                            : std::format("{}.{}", path, st->fieldName(i));
            if (isAggregate(field)) {
                if (auto inner = memberWithoutTangent(field, name)) {
                    return inner;
                }
            }
            return std::make_pair(name, field);
        }
        return std::nullopt;
    }
    if (type->code() == TypeCode::Tuple) {
        auto *tuple = tt::as_ptr<type::TupleType>(type);
        for (size_t i = 0; i < tuple->size(); ++i) {
            Type *element = tuple->typeAt(i);
            if (hasTangent(element)) {
                continue;
            }
            // A member is named by its field name, or -- in a tuple, which has none -- by its
            // position ("1", and "t.1" one level in). How that reads is the refusal's business,
            // which adds "field `...`" / "element ..." for the top-level member only.
            std::string name = path.empty() ? std::format("{}", i) : std::format("{}.{}", path, i);
            if (isAggregate(element)) {
                if (auto inner = memberWithoutTangent(element, name)) {
                    return inner;
                }
            }
            return std::make_pair(name, element);
        }
        return std::nullopt;
    }
    return std::make_pair(path, type);
}

} // namespace

std::string differentiationRefusal(FunctionType *function, bool hasAux) {
    Type *valueType = function->exitType();
    // With `has_aux` the result is the pair `(value, aux)`: the first element is what is
    // differentiated, the second is handed back unchanged, and the pair itself is not a value a
    // gradient could be taken of (JAX's has_aux, which is what this parameter follows).
    if (hasAux) {
        if (valueType == nullptr || valueType->code() != TypeCode::Tuple ||
            tt::as_ptr<TupleType>(valueType)->size() != 2) {
            return std::format(
                "`has_aux` differentiates the first element of a pair, and it returns {}; write "
                "the function's result as `(value, aux)`",
                valueType ? valueType->toString() : "nothing");
        }
        auto *pair = tt::as_ptr<TupleType>(valueType);
        valueType  = pair->typeAt(0);
        if (valueType == nullptr ||
            (valueType->code() != TypeCode::Float64 && valueType->code() != TypeCode::Float32)) {
            return std::format(
                "`has_aux` differentiates the first element of the pair it returns, and that "
                "element is {}, not a float",
                valueType ? valueType->toString() : "nothing");
        }
    }
    if (valueType == nullptr ||
        (valueType->code() != TypeCode::Float64 && valueType->code() != TypeCode::Float32)) {
        // **A discrete scalar's derivative is zero by definition** (design principles 12.1): a
        // number and a boolean are their own gradient, at zero, so `grad` answers the zero of the
        // differentiated parameter's gradient and takes back the result's own type at zero. That is
        // the user's answer, and refusing it here was the machinery's narrower one -- which keeps
        // no tangent for a `bool` because it never adds one -- said to the user.
        //
        // The question is not whether the result has a gradient type: `gradientTypeOf` answers for
        // a pair, a struct and an array as well, member by member, and a pair is not a value a
        // gradient is taken of as a whole -- what the author writes instead is the split at the
        // call, and the refusal below is the one that tells them so. It is whether the result's
        // gradient is the zero of its own type with no cotangent to carry, which is the question
        // the forward lift answers when it writes that zero (`camel::core::discreteZeroSlot`).
        if (camel::core::discreteZeroSlot(valueType) != std::nullopt) {
            return {};
        }
        return std::format(
            "it returns {}, not a float",
            valueType ? valueType->toString() : "nothing");
    }
    // grad differentiates f's first `with` parameter (9.9); the ordinary parameters are data.
    if (function->withTypesCount() == 0) {
        return "it has no `with` parameter, and grad differentiates the first `with` parameter";
    }
    Type *first = function->withTypeAt(0);
    if (first == nullptr) {
        return "its first `with` parameter has no known type";
    }
    if (function->withIsVarAt(0)) {
        return std::format(
            "its first `with` parameter is a `var` of type {}; gradients do not flow through "
            "variables (design principles 3.5)",
            first->toString());
    }
    if (gradientTypeOf(first) == nullptr) {
        // Name the member that fails: a struct or a tuple has a gradient exactly when every
        // member has one, so the author is told which field has the type that has none.
        if (auto member = memberWithoutTangent(first, "")) {
            return std::format(
                "its first `with` parameter has type {}, whose {} has type {}, which has no "
                "gradient (a float, a tensor, or a struct or tuple of them)",
                first->toString(),
                first->code() == TypeCode::Tuple ? std::format("element {}", member->first)
                                                 : std::format("field `{}`", member->first),
                member->second->toString());
        }
        return std::format(
            "its first `with` parameter has type {}, which has no gradient (a float, a tensor, "
            "or a struct or tuple of them)",
            first->toString());
    }
    return {};
}

std::optional<GradientSignature>
gradientSignature(FunctionType *function, bool withValue, bool hasAux) {
    if (!differentiationRefusal(function, hasAux).empty()) {
        return std::nullopt;
    }
    GradientSignature signature;
    // The first `with` parameter is the differentiated one; every other parameter is passed
    // through so the gradient function runs the function. A `var` parameter stays one, so its
    // caller passes the variable and the function's writes reach it.
    signature.gradientType = gradientTypeOf(function->withTypeAt(0));
    Type *valueType        = function->exitType();
    // `has_aux` splits the pair the function returns: what is differentiated is its first element,
    // and the second is part of the transform's result, unchanged. The result is the gradient
    // followed by the auxiliary value, or -- of `with_grad` -- the pair the function gives
    // followed by the gradient, which is the order JAX's grad and value_and_grad use.
    Type *auxType = nullptr;
    if (hasAux) {
        auto *pair = tt::as_ptr<TupleType>(valueType);
        valueType  = pair->typeAt(0);
        auxType    = pair->typeAt(1);
    }
    Type *result = nullptr;
    if (hasAux && withValue) {
        Type *valueAndAux = TupleType::create(std::vector<Type *>{valueType, auxType});
        result = TupleType::create(std::vector<Type *>{valueAndAux, signature.gradientType});
    } else if (hasAux) {
        result = TupleType::create(std::vector<Type *>{signature.gradientType, auxType});
    } else {
        result = withValue
                     ? TupleType::create(std::vector<Type *>{valueType, signature.gradientType})
                     : signature.gradientType;
    }
    param_vec_t withParams, normParams;
    for (size_t i = 0; i < function->withTypesCount(); ++i) {
        withParams.emplace_back(function->withTypeAt(i), function->withIsVarAt(i));
    }
    for (size_t i = 0; i < function->normTypesCount(); ++i) {
        normParams.emplace_back(function->normTypeAt(i), function->normIsVarAt(i));
    }
    signature.functionType = rewrittenFunctionType(withParams, normParams, result, function);
    // The gradient runs the transformed function, so what a call through the gradient touches is
    // what the transformed function's own clause says -- and the parameters are the same, in the
    // same order, because the two loops above copy them one for one
    // (docs/design/evaluation/resources.cn.md 4: a call site reads the clause of the callee's type,
    // and a call through a function value has no other place to read it). Without this, a
    // gradient's type said nothing, every call through one was recorded as touching anything
    // unknown, and a graph holding one read as already beyond its own type --
    // `modules/transforms/jvp.cpp#liftSignature` carries the clause for the same reason, and two
    // transforms answering this question differently is the defect, not a choice.
    //
    // Where the gradient's result comes from and whether it allocates are facts of the gradient's
    // graph, not of this type, so the carried signature has only the clause's resource accesses. A
    // signature that names a capture is not carried: those are the *transformed* function's
    // capture positions and this type names none, so `Generic` (the honest "says nothing") is what
    // it keeps.
    const ResourceSignature &clause = function->resources();
    if (clause.mode == ResourceSignature::Mode::Concrete && clause.captures.empty()) {
        ResourceSignature carried = clause;
        signature.functionType = signature.functionType->withResources(carried);
    }
    return signature;
}

GradientGraph buildGradientGraph(
    const camel::core::context::context_ptr_t &context, const ::Function *function, bool withValue,
    bool hasAux) {
    if (function == nullptr || function->graph() == nullptr) {
        return GradientGraph{};
    }
    // The gradient reads the function's own graph: its loops and its branch arms are regions
    // there, and the transformation rewrites them where they are. The draft group is made over the
    // value's graph and table -- the program the value names -- and the gradient it builds is that
    // group's, the value the result carries.
    camel::runtime::GraphDraftGroup closure(
        context,
        function,
        camel::core::context::ContextRuntimeFacts(*context).programOfRuntimeGraphForFacts(
            *function->graph(),
            function->envTable()));
    Engine engine(context, closure, function->graph());
    auto *graph = engine.gradient(function->graph(), withValue, hasAux);
    // The gradient's function value is installed in the graph that calls it (a static DATA
    // node), and the collector reaches every program named by the function values of a rooted
    // graph through the function object itself (`Function::updateRefs`). Tracking the program here
    // would root every gradient ever built: a loop that builds 4000 of them would hold them all
    // (test/plans/feat/mm/graph_space.plan.toml).
    return {engine.group().program(), graph};
}

} // namespace camel::autodiff
