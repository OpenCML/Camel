// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The onnx::export_model translation pass (see export.h).
 */

#include "export.h"

#include "../../tensor/interop.h"
#include "../capability.h"
#include "../emitter.h"
#include "../exporter.h"

#include "camel/core/error/diagnostics.h"
#include "camel/core/mm.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/string.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/source/ids.h"
#include "camel/core/source/manager.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/execute/entry_args.h"
#include "camel/execute/graph_runtime_support.h"
#include "camel/execute/pass/params.h"
#include "camel/graph/graph_view.h"
#include "camel/passes/opt/config.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/reachable.h"
#include "camel/utils/path.h"

#include <algorithm>
#include <cstdlib>
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <unordered_set>
#include <vector>

namespace camel::onnx::passes {

using camel::core::error::RuntimeDiag;
using camel::core::type::TypeCode;
using camel::graph::GraphView;
using camel::graph::NodeKind;
using camel::graph::NodeRef;
using camel::graph::PortGroup;
using camel::runtime::gc_node_ref_t;
using camel::runtime::GCGraph;
using camel::runtime::GCNodeKind;

namespace {

constexpr const char *kPassName   = "onnx::export_model";
/// The operator the declaration `#op('onnx:export_model')` names: the kernel is filed under it.
constexpr const char *kPassUri    = "onnx:export_model";
constexpr const char *kRequestUri = "onnx:export_model";

/// Why the pass does not translate, and the node it is about. A refusal that is about no
/// particular node leaves `origin` invalid; apply() then reports it at the export_model call
/// being translated or, before any call is known, at the entry function (see locate()).
struct Refusal {
    uint64_t origin;
    std::string message;
};

/// One `onnx.export_model(...)` call of the entry graph, with its arguments read as constants.
struct Request {
    uint64_t origin = camel::source::kInvalidOriginId; // the call, for refusals about it
    ::Function *fn  = nullptr; // constant function value (the closure template when built by FILL)
    /// The graph of `fn`, as the value: the view is how it is read, the value is the identity.
    const camel::graph::Graph *graph = nullptr;
    std::vector<Example> captures;
    std::vector<Example> examples;
    std::string path;
    ExportOptions options;
};

/// The source origin of `ref`, or of the nearest input that has one (calls synthesized by the
/// compiler carry none; the function they call does).
uint64_t originNear(const GraphView &g, NodeRef ref) {
    if (const uint64_t origin = g.originOf(ref); origin != camel::source::kInvalidOriginId) {
        return origin;
    }
    for (const auto inputs :
         {g.inputs(ref, PortGroup::Context), g.inputs(ref, PortGroup::Normal)}) {
        for (const NodeRef input : inputs) {
            if (const uint64_t origin = g.originOf(input);
                origin != camel::source::kInvalidOriginId) {
                return origin;
            }
        }
    }
    return camel::source::kInvalidOriginId;
}

/// The value of `ref` when it is a constant of the graph (a DATA node in the static area).
///
/// The type is the record's own. This read used to take the static area's type instead
/// (`staticDataType()->typeAt(index)`, with the record as the fallback), on the theory that a node
/// could carry a slot index and no type; a frozen graph cannot, because the encoder folds the
/// effective type into the record when it writes the node (`effectiveDraftNodeType`, then
/// `typeIdOf`, runtime/graph.cpp) -- that is the one place a draft becomes a graph, and the reading
/// that pinned it (`test::view_types`) walks every node of every graph of a program and finds none
/// whose type sits only at its static slot.
std::optional<Example> constantOf(const GCGraph *g, gc_node_ref_t ref) {
    const auto *n = g->node(ref);
    if (n->kind != GCNodeKind::Data || n->dataIndex >= 0) {
        return std::nullopt;
    }
    const auto index = static_cast<size_t>(-n->dataIndex);
    return Example{g->staticArea()->get<slot_t>(index), n->dataType()};
}

std::string describeNode(const GraphView &g, NodeRef ref) {
    switch (g.kindOf(ref)) {
    case NodeKind::Oper: {
        const camel::core::OperId oper = g.operatorOf(ref);
        // A CAST, a COPY, a FILL and an ACCS are `Oper` on this face and name no operator record
        // (`kNoOper`, graph_view.h): they are described the way every other computed value is.
        if (oper != camel::core::kNoOper) {
            return std::format(
                "a value computed by '{}'",
                camel::core::OperatorTable::instance().uri(oper));
        }
        break;
    }
    case NodeKind::Func:
    case NodeKind::Call:
        return "the result of a call";
    default:
        break;
    }
    return "a value computed at run time";
}

/// Where to report argument `arg` of the request `node`: the argument when it has a source
/// position, the call otherwise.
uint64_t argOrigin(const GraphView &g, NodeRef node, NodeRef arg) {
    const uint64_t origin = originNear(g, arg);
    return origin != camel::source::kInvalidOriginId ? origin : originNear(g, node);
}

/// Reads `arg` of the request `node` as a constant; refuses when the preceding passes did not
/// reduce it to one. The pass does not execute the program to obtain it.
Example
constantArgAt(const GCGraph *g, gc_node_ref_t node, gc_node_ref_t arg, std::string_view what) {
    if (auto value = constantOf(g, arg)) {
        return *value;
    }
    throw Refusal{
        argOrigin(g->view(), node, arg),
        std::format(
            "the {} of onnx.export_model is {}, not a constant of the graph; onnx::export_model "
            "does not run the program: run std::opt before it so that it folds, or "
            "build it from constants only",
            what,
            describeNode(g->view(), arg))};
}

/// Ordinary argument `index` of the request: `fn` and `example` stay positional.
Example constantArg(const GCGraph *g, gc_node_ref_t node, size_t index, std::string_view what) {
    return constantArgAt(g, node, g->normInputsOf(node)[index], what);
}

/// `with` argument `index` of the request: `out`, `dynamic_axes` and `target` carry runtime
/// values, so the call gives them by name.
Example constantWithArg(const GCGraph *g, gc_node_ref_t node, size_t index, std::string_view what) {
    return constantArgAt(g, node, g->withInputsOf(node)[index], what);
}

/// The exported function: a constant function value, or a closure built (BIND) from a graph and
/// constant captures.
void readFunction(
    const core::context::Context &ctx, const GCGraph *g, gc_node_ref_t node, Request &request) {
    const gc_node_ref_t arg = g->normInputsOf(node)[0];
    const auto *n           = g->node(arg);
    if (n->kind == GCNodeKind::Bind && n->dataType() &&
        n->dataType()->code() == TypeCode::Function) {
        const camel::runtime::Program *program = ctx.programOfRuntimeGraph(*g);
        GCGraph *target = program != nullptr ? program->graph(g->calleeIdOf(arg)) : nullptr;
        if (target == nullptr) {
            throw Refusal{
                argOrigin(g->view(), node, arg),
                "the function argument of onnx.export_model is a closure of a graph the program "
                "does not hold"};
        }
        auto *fn = ::Function::create(
            program,
            target->id(),
            target->closureTupleType(),
            camel::core::mm::autoSpace());
        request.fn      = fn;
        request.graph   = target;
        const auto refs = g->withInputsOf(arg);
        request.captures.assign(
            request.graph->view().ports(PortGroup::Capture).size(),
            Example{NullSlot, nullptr});
        for (size_t k = 0; k < refs.size(); ++k) {
            const auto value = constantOf(g, refs[k]);
            if (!value || k >= request.captures.size()) {
                throw Refusal{
                    argOrigin(g->view(), node, refs[k]),
                    std::format(
                        "the function passed to onnx.export_model captures {}, not a constant "
                        "of the graph; onnx::export_model does not run the "
                        "program: run std::opt before it so that it folds, or pass "
                        "the value as a function argument",
                        describeNode(g->view(), refs[k]))};
            }
            request.captures[k] = *value;
        }
        for (const Example &capture : request.captures) {
            if (!capture.type) {
                throw Refusal{
                    argOrigin(g->view(), node, arg),
                    "the function passed to onnx.export_model has a capture that is not bound "
                    "in the graph"};
            }
        }
        return;
    }
    const Example value = constantArg(g, node, 0, "function argument");
    auto *fn            = rtdata::fromSlot<::Function *>(value.value);
    request.fn          = fn;
    request.graph       = fn ? fn->graph() : nullptr;
}

/// What the pass itself says about every export it makes: its own parameters, read once. Whether
/// a value comes from here or from the program is decided in one place, `mergeOptions`.
struct PassOptions {
    std::string out;    // the parameter `out`; empty: not given
    std::string target; // the parameter `target`; empty: not given
    /// The parameters `trace`, `dump` and `prep_stats`: what the pass prints beyond the file.
    bool trace     = false;
    bool dump      = false;
    bool prepStats = false;
};

/// The options one export runs with: the pass's word is the frame, and what it leaves unsaid is
/// the program's (the call's arguments, read into `fromTheProgram`). Both shapes of the export --
/// a request in the entry graph and the entry graph itself -- read `out`, `dynamic_axes` and
/// `target` through this function, so the defaulting and the precedence are stated once.
///
/// `target` empty is "not given", and "not given" must leave the export's own default alone: that
/// default is the runtime the operator form writes for, and the target decides more than the
/// capability check -- an f64 transposed product is written as Gemm/Einsum for
/// `onnxruntime-cpu` and as MatMul beside a Transpose for no target, which that runtime fuses into
/// an operator only float has a kernel for. Assigning it unconditionally also discarded the
/// `target` a request named. `target=none` is how the check is switched off.
ExportOptions mergeOptions(const PassOptions &pass, ExportOptions fromTheProgram) {
    fromTheProgram.trace     = pass.trace;
    fromTheProgram.dump      = pass.dump;
    fromTheProgram.prepStats = pass.prepStats;
    if (!pass.target.empty()) {
        fromTheProgram.target = pass.target;
    }
    return fromTheProgram;
}

Request readRequest(
    const core::context::Context &ctx, const GCGraph *g, gc_node_ref_t node,
    const PassOptions &pass) {
    Request request;
    request.origin  = originNear(g->view(), node);
    const auto with = g->withInputsOf(node);
    readFunction(ctx, g, node, request);
    if (!request.graph) {
        throw Refusal{originNear(g->view(), node), "onnx.export_model expects a function value"};
    }

    // `example` is the argument of a one-parameter function, or a tuple with one example per
    // parameter (as the export_model operator reads it).
    const Example example = constantArg(g, node, 1, "example argument");
    if (request.graph->view().ports(PortGroup::Normal).size() == 1 ||
        example.type->code() != TypeCode::Tuple) {
        request.examples.push_back(example);
    } else {
        auto *tupleType = static_cast<core::type::TupleType *>(example.type);
        auto *tuple     = rtdata::fromSlot<::Tuple *>(example.value);
        for (size_t i = 0; i < tupleType->size(); ++i) {
            request.examples.push_back({tuple->get<slot_t>(i), tupleType->typeAt(i)});
        }
    }

    if (!pass.out.empty()) {
        request.path = pass.out;
    } else if (with.empty()) {
        throw Refusal{
            originNear(g->view(), node),
            "the onnx.export_model call names no model file: give it as the `out` argument "
            "(export_model<out: \"model.onnx\">(fn, example)), or name it with the parameter "
            "out of the pass (onnx::export_model out=\"model.onnx\")"};
    } else if (const auto path = constantOf(g, with[0])) {
        request.path = rtdata::fromSlot<::String *>(path->value)->toString();
    } else {
        throw Refusal{
            argOrigin(g->view(), node, with[0]),
            std::format(
                "the output path of onnx.export_model is {}, not a constant of the graph; "
                "name the model file with the parameter out of the pass "
                "(onnx::export_model out=\"model.onnx\"), or write the path as a string literal",
                describeNode(g->view(), with[0]))};
    }
    if (with.size() > 1) {
        const Example axes = constantWithArg(g, node, 1, "dynamic_axes argument");
        request.options.dynamicAxes =
            tensor::parseIntArray(rtdata::fromSlot<::Array *>(axes.value), axes.type);
    }
    if (with.size() > 2) {
        const Example target   = constantWithArg(g, node, 2, "target argument");
        request.options.target = rtdata::fromSlot<::String *>(target.value)->toString();
    }
    request.options = mergeOptions(pass, std::move(request.options));
    return request;
}

/// The branch of `g` in whose arm `node` sits (the innermost one), when the condition of that
/// branch is not a constant of the graph: whether the arm runs is then decided at run time.
std::optional<gc_node_ref_t> runtimeBranchOver(GCGraph *g, gc_node_ref_t node) {
    std::optional<gc_node_ref_t> found;
    size_t foundSize = 0;
    for (auto it = g->nodes().begin(); it != g->nodes().end(); ++it) {
        const auto *n = *it;
        if (!n || n->kind != GCNodeKind::Brch) {
            continue;
        }
        const auto cond = g->normInputsOf(it.ref());
        if (!cond.empty() && constantOf(g, cond.front())) {
            continue;
        }
        const size_t arms = g->armCountOf(it.ref());
        for (size_t arm = 0; arm < arms; ++arm) {
            const auto region = camel::execute::collectRuntimeBranchArmRegion(g, it.ref(), arm);
            const auto &nodes = region.topoIndices;
            if (std::find(nodes.begin(), nodes.end(), node) != nodes.end() &&
                (!found || nodes.size() < foundSize)) {
                found     = it.ref();
                foundSize = nodes.size();
            }
        }
    }
    return found;
}

/// "file:line:column" of `origin`, or nothing when it has no source position.
std::string locationOf(const core::context::Context &ctx, uint64_t origin) {
    const auto source = ctx.sourceContext();
    if (!source || origin == camel::source::kInvalidOriginId) {
        return {};
    }
    const auto *file = source->fileForOrigin(origin);
    if (!file) {
        return {};
    }
    const auto range = source->resolveOrigin(origin);
    return std::format("{}:{}:{}", file->path, range.start.line + 1, range.start.character + 1);
}

/// Reads the request `node` of the entry graph. A request made in the arm of a branch decided
/// at run time is refused at that branch: what the arm computes is not a constant of the graph
/// (it waits for the branch), and that is the reason the program has to change first. When the
/// request cannot be read either (its own target or an argument is not constant), the two
/// reasons are reported together, the branch one first.
Request readEntryRequest(
    const core::context::Context &ctx, GCGraph *g, gc_node_ref_t node, const PassOptions &pass) {
    // The request may be unreadable for its own reason; that reason is kept and joined with the
    // branch one when the request also sits in a runtime arm.
    std::optional<Refusal> unreadable;
    std::optional<Request> request;
    try {
        request = readRequest(ctx, g, node, pass);
    } catch (const Refusal &refusal) {
        unreadable = refusal;
    }
    // Whether the arm runs is decided at run time: the pass cannot tell whether the request is
    // made, so a readable request in such an arm is refused too. Its arguments are constants of
    // the arm, not of the graph, and would otherwise look like a request made unconditionally.
    const auto brch = runtimeBranchOver(g, node);
    if (!brch) {
        if (unreadable) {
            throw *unreadable;
        }
        return *request;
    }
    const auto cond            = g->normInputsOf(*brch);
    const std::string location = locationOf(ctx, originNear(g->view(), node));
    uint64_t origin            = originNear(g->view(), *brch);
    if (origin == camel::source::kInvalidOriginId) {
        origin = originNear(g->view(), node);
    }
    std::string message = std::format(
        "the onnx.export_model call{} is made in an arm of this branch, and the "
        "condition of the branch{} is not known at compile time; onnx::export_model does not "
        "run the program, so it cannot tell whether the request is made, and what the "
        "arm computes is not a constant of the graph; write the export_model call "
        "outside the branch, or make the condition a constant",
        location.empty() ? std::string() : " at " + location,
        cond.empty() ? std::string() : std::format(" ({})", describeNode(g->view(), cond.front())));
    if (unreadable) {
        message += "; the request cannot be read either: " + unreadable->message;
    }
    throw Refusal{origin, std::move(message)};
}

/// The program that holds `g`: a graph the pass reads is always one of the context's.
const camel::runtime::Program &programOfGraph(const core::context::Context &ctx, const GCGraph *g) {
    const camel::runtime::Program *program = ctx.programOfRuntimeGraph(*g);
    if (program == nullptr) {
        throw std::logic_error("the ONNX export met a graph that belongs to no program");
    }
    return *program;
}

/// The function a call node of `g` calls, when it is statically known.
const GCGraph *
calleeGraphOf(const camel::runtime::Program &program, const GCGraph *g, gc_node_ref_t ref) {
    if (g->node(ref)->kind == GCNodeKind::Func) {
        return program.calleeOf(*g, ref);
    }
    if (const auto with = g->withInputsOf(ref); !with.empty()) {
        if (const auto fn = constantOf(g, with.front());
            fn && fn->type && fn->type->code() == TypeCode::Function) {
            return rtdata::fromSlot<::Function *>(fn->value)->graph();
        }
    }
    return nullptr;
}

/// A source-level name of the function a call node of `g` calls, when it is statically known.
std::string
calleeNameOf(const camel::runtime::Program &program, const GCGraph *g, gc_node_ref_t ref) {
    const auto *callee = calleeGraphOf(program, g, ref);
    if (!callee || callee->name().empty() || callee->name().starts_with("__")) {
        return {};
    }
    return callee->name().substr(0, callee->name().find('$'));
}

/// The definition of the function `g` was compiled from, or the first of its nodes that has a
/// source position (a graph a pass cloned keeps its nodes' origins but not its own).
uint64_t graphOriginOf(core::context::Context &ctx, const GCGraph *g) {
    if (g == nullptr) {
        return camel::source::kInvalidOriginId;
    }
    if (const auto source = ctx.sourceContext()) {
        const auto origin = source->debugMap().graphOrigin(g->id());
        if (origin != camel::source::kInvalidOriginId) {
            return origin;
        }
    }
    for (auto it = g->nodes().begin(); it != g->nodes().end(); ++it) {
        if (*it == nullptr) {
            continue;
        }
        if (const uint64_t origin = g->nodeOrigin(it.ref());
            origin != camel::source::kInvalidOriginId) {
            return origin;
        }
    }
    return camel::source::kInvalidOriginId;
}

/// Where a refusal about the program as a whole is reported: the entry function, that is the
/// function the entry graph calls (`main`) while it is still a call, the entry graph itself
/// once `main` has been inlined into it.
uint64_t entryOriginOf(core::context::Context &ctx, const GCGraph *root) {
    for (auto it = root->nodes().begin(); it != root->nodes().end(); ++it) {
        const auto *n = *it;
        if (n == nullptr || (n->kind != GCNodeKind::Func && n->kind != GCNodeKind::Call)) {
            continue;
        }
        const uint64_t origin =
            graphOriginOf(ctx, calleeGraphOf(programOfGraph(ctx, root), root, it.ref()));
        if (origin != camel::source::kInvalidOriginId) {
            return origin;
        }
    }
    return graphOriginOf(ctx, root);
}

/// Whether node `ref` of `g` is the export request (the operator kRequestUri).
bool isRequest(const GraphView &g, NodeRef ref) {
    static const camel::core::OperId request =
        camel::core::OperatorTable::instance().intern(kRequestUri);
    return g.kindOf(ref) == NodeKind::Oper && g.operatorOf(ref) == request;
}

bool holdsRequest(const GraphView &g) {
    for (const NodeRef ref : g.nodes()) {
        if (isRequest(g, ref)) {
            return true;
        }
    }
    return false;
}

/// Whether an export request is written somewhere in the program (in a function the entry
/// graph reaches), though none is visible in the entry graph itself.
bool requestIsReachable(const camel::runtime::Program &program, GCGraph *root) {
    for (auto *g : camel::runtime::collectReachableGraphs(program, root)) {
        if (g != nullptr && g != root && holdsRequest(g->view())) {
            return true;
        }
    }
    return false;
}

/// Whether `g` holds an export request or reaches, through calls of statically known
/// functions, a graph that does.
bool leadsToRequest(
    const camel::runtime::Program &program, const GCGraph *g,
    std::unordered_set<const GCGraph *> &seen) {
    if (g == nullptr || !seen.insert(g).second) {
        return false;
    }
    if (holdsRequest(g->view())) {
        return true;
    }
    for (auto it = g->nodes().begin(); it != g->nodes().end(); ++it) {
        const auto *n = *it;
        if (n && (n->kind == GCNodeKind::Func || n->kind == GCNodeKind::Call) &&
            leadsToRequest(program, calleeGraphOf(program, g, it.ref()), seen)) {
            return true;
        }
    }
    return false;
}

/// The call of the entry graph behind which the export request sits, when the calls from
/// there to the request are all calls of statically known functions.
std::optional<gc_node_ref_t>
callLeadingToRequest(const camel::runtime::Program &program, const GCGraph *root) {
    for (auto it = root->nodes().begin(); it != root->nodes().end(); ++it) {
        const auto *n = *it;
        if (!n || (n->kind != GCNodeKind::Func && n->kind != GCNodeKind::Call)) {
            continue;
        }
        std::unordered_set<const GCGraph *> seen{root};
        if (leadsToRequest(program, calleeGraphOf(program, root, it.ref()), seen)) {
            return it.ref();
        }
    }
    return std::nullopt;
}

/// What to tell about a call of the entry graph that hides the export request: why the
/// inliner left it, when a pass that inlines ran (it records its decisions, see InlineReport),
/// and that no such pass ran otherwise.
std::string
explainCallLeft(const core::context::Context &ctx, const GCGraph *root, gc_node_ref_t call) {
    const auto report =
        std::static_pointer_cast<const InlineReport>(ctx.passFact(kInlineReportFactKey));
    if (!report) {
        return "run std::opt before onnx::export_model (after std::macro when the program "
               "uses macros such as grad)";
    }
    const auto &program      = programOfGraph(ctx, root);
    const auto *callee       = calleeGraphOf(program, root, call);
    const std::string shown  = calleeNameOf(program, root, call);
    const std::string name   = shown.empty() ? "the called function" : "'" + shown + "'";
    const InlineDeclined *no = callee ? report->find(root->name(), callee->name()) : nullptr;
    // The budget is a parameter of the pass that ran the engine (std::opt, std::cxx::inline, ...),
    // not an environment variable; the message says which pass to change when it is known.
    const std::string source =
        !report->budgetFromParameter ? std::string("the default")
        : report->passName.empty()
            ? std::string("set by the growth_budget parameter")
            : std::format("set by the growth_budget parameter of {}", report->passName);
    const std::string raise =
        report->passName.empty()
            ? std::string(
                  "raise the budget by writing a larger growth_budget on the pass that "
                  "inlines (std::opt or std::cxx::inline)")
            : std::format(
                  "raise the budget by writing a larger growth_budget on {} (for example "
                  "{} growth_budget=8192)",
                  report->passName,
                  report->passName);
    const std::string budget = std::format("{} nodes, {}", report->growthBudget, source);
    if (no && no->why == InlineDecline::GrowthBudget) {
        return std::format(
            "the inliner ran before onnx::export_model and left this call because its growth "
            "budget "
            "was exhausted: the budget is {} nodes ({}), {} were spent, and inlining {} copies {} "
            "more; {}",
            report->growthBudget,
            source,
            report->growthSpent,
            name,
            no->calleeNodes,
            raise);
    }
    std::string why;
    if (!no) {
        why = "the inliner ran before onnx::export_model and left this call";
    } else {
        switch (no->why) {
        case InlineDecline::OwnerSize:
            why = std::format(
                "the inliner ran before onnx::export_model and left this call because inlining {} "
                "({} nodes) would make the entry graph ({} nodes) larger than the {} nodes a "
                "graph may reach by inlining",
                name,
                no->calleeNodes,
                no->callerNodes,
                report->maxOwnerNodes);
            break;
        case InlineDecline::Recursive:
            why = std::format(
                "the inliner ran before onnx::export_model and left this call because {} is "
                "recursive, and a recursive function is not copied into its callers; write "
                "the export_model call outside the recursion",
                name);
            break;
        case InlineDecline::ReachesRecursion:
            why = std::format(
                "the inliner ran before onnx::export_model and left this call because {} calls, "
                "directly or through other functions, a recursive function (a loop), and "
                "such a function is inlined only while it is small: the inlined function has {} "
                "compute nodes (at most {}; a constant, a parameter, a gate and what an inline "
                "splice adds are not counted); keep the function that makes "
                "the export_model call small by moving the rest of its work into a function "
                "it calls",
                name,
                no->calleeComputeNodes,
                report->smallNodes);
            break;
        case InlineDecline::Duplication:
            // The duplication budget is about the nodes inlining would copy (see
            // InlineDecline::calleeNodes), not about how small the function's own computation is.
            why = std::format(
                "the inliner ran before onnx::export_model and left this call because {} is "
                "called from {} places and is too large ({} nodes) to be copied to each; "
                "write the export_model call in a function that is called once",
                name,
                no->callSites,
                no->calleeNodes);
            break;
        case InlineDecline::InlinedCopy:
            why = std::format(
                "the inliner ran before onnx::export_model and left this call because it lies in a "
                "copy inlined from {} itself, where inlining it again would copy the function "
                "into its own copy; the call is the recursion of that copy, and the export "
                "reads it as the loop it is (write the call in the copy's own body without a "
                "branch on runtime data if it must be unrolled instead)",
                name);
            break;
        default:
            why = "the inliner ran before onnx::export_model and left this call";
            break;
        }
    }
    if (report->growthSpent >= report->growthBudget) {
        // Not the reason recorded for this call, but nothing is specialized or inlined once
        // the budget is spent, so it may be what kept the call from becoming inlinable.
        why += std::format(
            "; the growth budget of the inliner was also exhausted ({}, {} spent): {}",
            budget,
            report->growthSpent,
            raise);
    }
    return why;
}

/// The export requests of the entry graph. None, in a program that makes none anywhere, is
/// the other way to export: the entry graph itself is translated (see apply). A program that
/// does make a request, in a function its entry graph still calls (nothing was inlined), shows
/// none here: that is a missing simplification.
std::vector<Request>
collectRequests(const core::context::Context &ctx, GCGraph *root, const PassOptions &pass) {
    std::vector<Request> requests;
    std::optional<gc_node_ref_t> firstCall;
    for (auto it = root->nodes().begin(); it != root->nodes().end(); ++it) {
        const auto *n = *it;
        if (!n) {
            continue;
        }
        if (isRequest(root->view(), it.ref())) {
            requests.push_back(readEntryRequest(ctx, root, it.ref(), pass));
        } else if ((n->kind == GCNodeKind::Func || n->kind == GCNodeKind::Call) && !firstCall) {
            firstCall = it.ref();
        }
    }
    if (!requests.empty()) {
        return requests;
    }
    if (firstCall && requestIsReachable(programOfGraph(ctx, root), root)) {
        // The call behind which the request sits, when that is known; the first call else.
        const auto &program      = programOfGraph(ctx, root);
        const gc_node_ref_t call = callLeadingToRequest(program, root).value_or(*firstCall);
        const std::string callee = calleeNameOf(program, root, call);
        // "Not inlined" is the inliner's reading, and it holds only when one ran: this pass may be
        // the first of the pipeline, and then the call is the entry graph's own shape -- the
        // program's root holds one call, and the request is written in the function it calls.
        const std::string held =
            ctx.passFact(kInlineReportFactKey)
                ? std::format(
                      "the entry graph still contains a call{} that was not inlined, so no "
                      "onnx.export_model(fn, example, path) request is visible in it",
                      callee.empty() ? std::string() : std::format(" to '{}'", callee))
                : std::format(
                      "the entry graph is a call{} and holds no request: the "
                      "onnx.export_model(fn, example, path) request is written in a function the "
                      "entry graph only calls, and this pass reads the entry graph it is handed",
                      callee.empty() ? std::string() : std::format(" to '{}'", callee));
        throw Refusal{
            originNear(root->view(), call),
            std::format("{}; {}", held, explainCallLeft(ctx, root, call))};
    }
    return requests;
}

/// A macro operator (grad, with_grad, ...) left in the function means std::macro did
/// not run: its expansion is a graph rewrite, which this pass does not perform.
void refuseUnexpandedMacros(const GraphView &g) {
    const auto &operators = camel::core::OperatorTable::instance();
    for (const NodeRef ref : g.nodes()) {
        if (g.kindOf(ref) != NodeKind::Oper) {
            continue;
        }
        // Whether an operator is a macro is the operator's record (design principles 2.2), which
        // is where the node's own flag was set from; the view answers it through the table.
        const camel::core::OperId oper = g.operatorOf(ref);
        if (oper == camel::core::kNoOper || !operators.isMacro(oper)) {
            continue;
        }
        throw Refusal{
            originNear(g, ref),
            std::format(
                "macro operator '{}' is not expanded; run std::macro (then "
                "std::opt) before onnx::export_model",
                operators.uri(oper))};
    }
}

Model translate(core::context::Context &ctx, const Request &request) {
    refuseUnexpandedMacros(request.graph->view());
    try {
        return translateFunction(
            ctx,
            request.fn,
            request.captures,
            request.examples,
            request.options);
    } catch (const ExportError &e) {
        std::string message = e.what();
        if (e.kind() == ExportError::Kind::CallRemains) {
            message += "; onnx::export_model inlines what std::opt left once the shapes "
                       "of the examples are known, so this call is one no simplification "
                       "removes (run std::macro before the pass when the program uses macros "
                       "such as grad)";
        }
        // An error about the request as a whole (its examples, dynamic axes, target, the
        // function's arity or result) names no node: it is reported at the export_model call.
        throw Refusal{
            e.origin() != camel::source::kInvalidOriginId ? e.origin() : request.origin,
            std::move(message)};
    }
}

/// The export of a program that makes no request: the computation of `main` is the model.
void exportEntry(
    core::context::Context &ctx, const camel::runtime::Program *program, std::ostream &os,
    const PassOptions &pass) {
    // The entry graph names no file and no axes: what is left is the pass's own word, read through
    // the same function the requests read it through.
    const std::string &out      = pass.out;
    const ExportOptions options = mergeOptions(pass, ExportOptions{});
    auto *root                  = program->root();
    if (out.empty()) {
        throw Refusal{
            camel::source::kInvalidOriginId,
            std::format(
                "the model file is not named: give it as the parameter out, "
                "onnx::export_model out=\"model.onnx\"")};
    }
    // The target is the pass's own parameter: it is checked here, where the pass starts, and it
    // has nothing to do with whether the program holds an export request: the request machinery
    // is gone, so this check must not live in it.
    if (!options.target.empty() && options.target != "none" &&
        CapabilityTable::forTarget(options.target) == nullptr) {
        std::string known;
        for (const std::string &target : CapabilityTable::targets()) {
            known += (known.empty() ? "" : ", ") + target;
        }
        throw Refusal{
            camel::source::kInvalidOriginId,
            std::format(
                "unknown export target '{}' (known: {}, or 'none')",
                options.target,
                known)};
    }
    for (auto *g : camel::runtime::collectReachableGraphs(*program, root)) {
        if (g != nullptr) {
            refuseUnexpandedMacros(g->view());
        }
    }
    Model model;
    try {
        model = translateEntryGraph(ctx, program, options);
    } catch (const ExportError &e) {
        std::string message = e.what();
        if (e.kind() == ExportError::Kind::CallRemains) {
            message += "; onnx::export_model inlines what std::opt left, so this call is "
                       "one no simplification removes (run std::macro before the pass when "
                       "the program uses macros such as grad)";
        }
        // The program makes no export request, so what is translated is `main` as a whole:
        // say so, a driver program is refused here for what it does besides computing.
        // What is translated is the program the command line handed the pass: say so, a driver
        // program is refused here for what it does besides computing.
        message += " (the program is translated as a whole: its parameters are the model's "
                   "inputs, its result the outputs; a program that does more than compute "
                   "exports one of its functions with onnx.export_model instead)";
        throw Refusal{e.origin(), std::move(message)};
    }
    try {
        writeModelFile(model, camel::utils::pathFromUtf8(out));
    } catch (const std::runtime_error &e) {
        throw Refusal{camel::source::kInvalidOriginId, e.what()};
    }
    os << std::format("onnx::export_model: wrote {}\n", out);
}

} // namespace

const camel::runtime::Program *
OnnxExportPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    auto *graph = program->root();
    try {
        // What the pass itself says, read once: every request below weighs it against the program's
        // own words (mergeOptions), so no export can read the parameters one way and another
        // another.
        const PassOptions pass{out_, target_, trace_, dump_, prepStats_};
        // What is exported is declared in the program, by the export_model call itself, and the
        // pass looks for that call in the entry graph first. A program that declares nothing is
        // the other way to export: its `main` is the model, and only then does the
        // whole-translation path run, with its own check that `main` does nothing but compute.
        // Asking that check first would refuse the very call that declares the export, so the
        // search comes first.
        std::vector<Request> requests = collectRequests(*context_, graph, pass);
        if (requests.empty()) {
            exportEntry(*context_, program, os, pass);
            return program;
        }
        if (requests.size() > 1 && !pass.out.empty()) {
            // Reported at the second call: the first one is what the file name stands for.
            throw Refusal{
                requests[1].origin,
                std::format(
                    "the parameter out names one model file but the entry graph contains {} "
                    "onnx.export_model calls",
                    requests.size())};
        }
        std::vector<Model> models;
        for (const Request &request : requests) {
            models.push_back(translate(*context_, request));
        }
        for (size_t i = 0; i < requests.size(); ++i) {
            try {
                writeModelFile(models[i], camel::utils::pathFromUtf8(requests[i].path));
            } catch (const std::runtime_error &e) {
                throw Refusal{requests[i].origin, e.what()};
            }
            os << std::format("onnx::export_model: wrote {}\n", requests[i].path);
        }
    } catch (const Refusal &refusal) {
        // Every refusal is located: at the node it names, else at the export_model call it
        // concerns (set where it is raised), else at the entry function.
        uint64_t origin = refusal.origin;
        if (origin == camel::source::kInvalidOriginId) {
            origin = camel::execute::entryFunctionOrigin(*context_);
        }
        if (origin == camel::source::kInvalidOriginId) {
            origin = entryOriginOf(*context_, graph);
        }
        auto diag = context_->rtmDiags()->of(RuntimeDiag::TranslationRefused);
        if (origin != camel::source::kInvalidOriginId) {
            diag.atOrigin(origin);
        }
        diag.commit(kPassName, refusal.message);
    }
    // Translation hands the graph on: printing or exporting is not a reason to skip the run.
    return program;
}

void registerOnnxPasses() {
    PassDescriptor descriptor;
    // The pass, its documentation and its parameter `out` are the declaration in
    // stdlib/onnx.cml; the exporter's own signature carries the rest.
    descriptor.make = [](const core::context::context_ptr_t &ctx, const PassArgs &args) {
        return std::make_unique<OnnxExportPass>(
            ctx,
            args.getString("out"),
            args.getBool("trace"),
            args.getBool("dump"),
            args.getBool("prep_stats"),
            args.getString("target"));
    };
    registerModulePass(kPassUri, std::move(descriptor));
}

} // namespace camel::onnx::passes

