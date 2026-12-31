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

#include "camel/core/context/context.h"
#include "camel/core/context/context_runtime_facts.h"
#include "camel/core/error/diagnostics.h"
#include "camel/core/error/diagnostics/messages/runtime.h"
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
#include "camel/runtime/env_table.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/program.h"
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

constexpr const char *kPassName = "onnx::export_model";
/// The URI the pass is registered under, the one its declaration in stdlib/onnx.cml carries.
constexpr const char *kPassUri = "onnx:export_model";

/// Why the pass does not translate, and the node it is about. A refusal that is about no
/// particular node leaves `origin` invalid; apply() then reports it at the entry function.
struct Refusal {
    uint64_t origin;
    std::string message;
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

/// The program that holds `g`: a graph the pass reads is always one of the context's.
const camel::runtime::Program &programOfGraph(const core::context::Context &ctx, const GCGraph *g) {
    const camel::runtime::Program *program =
        camel::core::context::ContextRuntimeFacts(ctx).programOfRuntimeGraph(*g);
    if (program == nullptr) {
        throw std::logic_error("the ONNX export met a graph that belongs to no program");
    }
    return *program;
}

/// The function a call node of `g` calls, when it is statically known.
const GCGraph *
calleeGraphOf(const camel::runtime::Program &program, const GCGraph *g, gc_node_ref_t ref) {
    if (g->node(ref)->kind == GCNodeKind::Func) {
        return program.calleeOf(program.enclosingTable(*g), *g, ref);
    }
    if (const auto with = g->withInputsOf(ref); !with.empty()) {
        if (const auto fn = constantOf(g, with.front());
            fn && fn->type && fn->type->code() == TypeCode::Function) {
            return rtdata::fromSlot<::Function *>(fn->value)->graph();
        }
    }
    return nullptr;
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

/// The export: the computation of `main` is the model. This is the one road -- the pass
/// translates the function the command line handed it, and never looks in the program for a call
/// that asks for a different function to be translated.
void exportEntry(
    core::context::Context &ctx, const camel::runtime::Program *program, std::ostream &os,
    const std::string &out, const ExportOptions &options) {
    auto *root = program->root();
    if (out.empty()) {
        throw Refusal{
            camel::source::kInvalidOriginId,
            std::format(
                "the model file is not named: give it as the parameter out, "
                "onnx::export_model out=\"model.onnx\"")};
    }
    // The target is the pass's own parameter: it is checked here, where the pass starts.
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
            message += "; onnx::export_model inlines what its export simplification can inline, "
                       "so this call is one no simplification removes (run std::macro before the "
                       "pass when the program uses macros such as grad)";
        }
        // What is translated is the program the command line handed the pass: say so, a driver
        // program is refused here for what it does besides computing.
        message += " (the program is translated as a whole: its parameters are the model's "
                   "inputs, its result the outputs; a program that does more than compute is "
                   "not a function of its inputs, and a model is what one such function "
                   "computes)";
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

const Function *OnnxExportPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    auto *graph = program->root();
    try {
        // There is one road: the pass translates the function it was handed -- the program's
        // `main` -- and does not look in the program for a node that asks for another function
        // to be translated. What it prints is what its parameters asked for.
        ExportOptions options;
        options.trace     = trace_;
        options.dump      = dump_;
        options.prepStats = prepStats_;
        // `target` empty is the declaration's "not given", and "not given" must leave the
        // export's own default alone. `target=none` is how the check is switched off.
        if (!target_.empty()) {
            options.target = target_;
        }
        exportEntry(*context_, program, os, out_, options);
    } catch (const Refusal &refusal) {
        // Every refusal is located: at the node it names (set where it is raised), else at the
        // entry function.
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
    return passResultFunction(program);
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