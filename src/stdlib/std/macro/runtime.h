// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Macro-specific rewrite model.
 *
 * The runtime-native macro pipeline is split into three layers:
 * - candidate collection over the reachable runtime closure
 * - compile-time evaluation against a read-only source graph
 * - draft rewriting that materializes the evaluated result into the next graph
 */

#pragma once

#include "camel/core/context/frame.h"
#include "camel/core/error/runtime.h"
#include "camel/core/rtdata/base.h"
#include "camel/core/source/ids.h"
#include "camel/core/type/base.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/program_hold.h"

#include <functional>
#include <iosfwd>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace camel::execute::macro_runtime {

class MacroStaticAreaStore;

struct MacroCandidate {
    camel::runtime::GCGraph *runtimeGraph = nullptr;
    camel::runtime::gc_node_ref_t nodeRef = camel::runtime::kInvalidNodeRef;
};

struct MacroEvalResult {
    const slot_t *valueSlot       = nullptr;
    camel::core::type::Type *type = nullptr;
    uint8_t runtimeFlags          = 0;
    /// The closure the answer is a new body for, when the operator was handed one: a FILL of the
    /// function-closure kind in the candidate's graph whose static input names the code and whose
    /// `with` inputs are the captured values (run-time values, which the evaluation never saw). The
    /// answer is a function value over that closure's layout; it is spliced as the same captures
    /// closed over the answer's code.
    camel::runtime::gc_node_ref_t closureOperand = camel::runtime::kInvalidNodeRef;

    slot_t value() const { return valueSlot ? *valueSlot : NullSlot; }
    bool valid() const { return valueSlot != nullptr && type != nullptr; }
};

class MacroEvaluator {
  public:
    /// An evaluator of the macro calls of the graphs of `program`.
    MacroEvaluator(
        const camel::core::context::context_ptr_t &context, const camel::runtime::Program *program);
    ~MacroEvaluator();

    std::optional<MacroEvalResult> tryEvaluate(const MacroCandidate &candidate, std::ostream &os);

    /// An evaluator belongs to one rewrite round. Only failures from the final round,
    /// in which nothing changes, are reported: another expansion can make an
    /// unsuccessful call evaluable.
    /// Reports the failures of the current round as run-time faults (`RuntimeDiag::
    /// MacroEvaluationFailed`) at the call, with the reason, through the run-time diagnostics
    /// sink: a failed evaluation stops the pipeline like any other fault during the run of a
    /// pass (design principles 9.8). An argument that is not a constant is not a failure and is
    /// never reported here.
    void reportFailures();
    /// Logs the notes of the round that no longer changes: a call still not constant there is the
    /// one the run makes at run time, and the note is the reading that says so.
    void reportNotStatic();

  private:
    struct Failure {
        uint64_t origin = 0;
        std::string callee;
        std::string reason;
        /// Places the report is about beside the one it stands at (see CarriedReport): a fault of
        /// autodiff that refused several calls carries one report per call, and the place the
        /// refused value was chosen goes to the diagnostic as related information.
        std::vector<camel::core::error::DiagLabel> related;
    };
    std::vector<Failure> failures_;
    /// `origin`, when valid, is the place the failure is about (a fault that names one): the
    /// error is reported there, and its text says where the macro call is. `related` are the
    /// places that report is about beside its own.
    void noteFailure(
        const MacroCandidate &candidate, std::string reason,
        camel::source::origin_id_t origin = camel::source::kInvalidOriginId,
        std::vector<camel::core::error::DiagLabel> related = {});
    /// The normal reason a macro call is not evaluated: an argument that is not a constant.
    /// Collected here and logged at warn level (visible with -v) by reportNotStatic, naming the
    /// argument: a call that is not constant in one round may be constant in the next, because a
    /// round differentiates what an earlier round built (4.5 evaluates a macro call whose argument
    /// is another macro call's result), so a note given per round would name calls that are built
    /// afterwards.
    void noteNotStatic(
        camel::runtime::GCGraph *ownerGraph, camel::runtime::gc_node_ref_t nodeRef,
        std::string_view callee, std::span<const camel::runtime::gc_node_ref_t> withInputs,
        std::span<const camel::runtime::gc_node_ref_t> normInputs, size_t withStart = 0);
    /// One note: the call's place and the text, deduplicated when it is logged.
    std::vector<std::pair<uint64_t, std::string>> notStatic_;

    camel::core::context::context_ptr_t context_;
    /// The program whose graphs are evaluated, held through ProgramHold: the evaluator runs Camel
    /// code, and the macro evaluator reaches a safepoint before every static operator, at every
    /// function entry and at every node. A bare
    /// `Program *` here is a program the collector does not trace, and a collection that falls
    /// while the evaluator holds it leaves the old addresses of its graphs' static values in the
    /// slots.
    camel::runtime::ProgramHold program_;
    camel::core::context::FramePool framePool_;
    std::unique_ptr<MacroStaticAreaStore> staticAreas_;
    size_t recursionDepth_ = 0;
    // Nested calls one evaluation may open (camel/execute/limits.h).
    size_t maxDepth_;

    struct ValueRoot;
    std::vector<std::unique_ptr<ValueRoot>> valueRoots_;

    MacroEvalResult anchorResult(slot_t value, camel::core::type::Type *type, uint8_t flags);
    void
    traceValueRoots(const camel::core::mm::GenerationalAllocatorWithGC::RefRelocator &relocate);
    bool macroCallsFunctionParam(camel::runtime::GCGraph *graph) const;
    std::optional<MacroEvalResult> tryExecuteDirectFunc(
        camel::runtime::GCGraph *ownerGraph, camel::runtime::gc_node_ref_t nodeRef,
        std::ostream &os);
    std::optional<MacroEvalResult> tryExecuteIndirectCall(
        camel::runtime::GCGraph *ownerGraph, camel::runtime::gc_node_ref_t nodeRef,
        std::ostream &os);
    std::optional<MacroEvalResult> tryExecuteStaticOper(
        camel::runtime::GCGraph *ownerGraph, camel::runtime::gc_node_ref_t nodeRef,
        std::ostream &os);
    /// Runs one activation of `funcObj`. A callee whose exit is a fault boundary
    /// (GraphExitBehavior::FaultsBecomeErrors) is run inside one, so a fault that arises in it
    /// is the value this activation answers rather than something its callers hear about (design
    /// principles 2.2, 3.6); `callOrigin` is the position reported for such a fault, when the call
    /// site has one. `ownsEntry` says the caller made `funcObj` for this call alone: the count
    /// the value was made with is given back when the call is over, read through the root the
    /// call holds it under (a collection during the macro may have moved the value).
    /// `closureBoundByFillArgs` says `fillArgs` already bound the graph's capture ports: a direct
    /// invoke fills every context port of the callee from the call's `with` inputs.
    slot_t executeFunction(
        ::Function *funcObj,
        const std::function<void(camel::core::context::Frame *, camel::runtime::GCGraph *)>
            &fillArgs,
        bool requireMacroGraph,
        camel::source::origin_id_t callOrigin = camel::source::kInvalidOriginId,
        bool ownsEntry = false, bool closureBoundByFillArgs = false);
    /// Runs the native operator `op` (the operator `oper`) with its arguments. The call has a
    /// function-call scope of its own (camel/execute/function_call.h): an operator that calls
    /// graphs calls them in this evaluator, with its depth and its stack check; any other masks
    /// the scope of whatever runs outside (design: native subgraph call, item 7).
    slot_t callNativeOperator(
        operator_t op, camel::core::OperId oper, ArgsView &withView, ArgsView &normView);
    slot_t executeGraph(camel::core::context::Frame *frame, camel::runtime::GCGraph *runtimeGraph);
    // The node-kind actions of `executeGraph`, kept beside the state they read: one method per
    // action, so the shared dispatcher chooses and this policy executes.
    struct NodePolicy;
};

std::vector<MacroCandidate>
collectMacroCandidates(std::span<camel::runtime::GCGraph *const> closure);

bool applyMacroRewrite(
    camel::runtime::RuntimeGraphDraftSession &session, const MacroCandidate &candidate,
    const MacroEvalResult &result, std::ostream &os);

} // namespace camel::execute::macro_runtime