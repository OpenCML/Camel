// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Macro compile-time evaluator.
 *
 * The evaluator borrows runtime traversal and operator dispatch rules, but it
 * does not execute against the source graph's mutable static area. Each frame
 * receives a private static-area snapshot so closure binding and negative-slot
 * writes cannot leak back into the source runtime closure.
 */

#include "camel/core/context/context.h"
#include "camel/graph/graph_view.h"
#include "camel/runtime/node_operator.h"
#include "camel/runtime/program.h"
#include "camel/runtime/reachable.h"
#include "camel/runtime/resources.h"
#include "runtime.h"

#include "camel/core/effect_trace.h"
#include "camel/core/error/runtime.h"
#include "camel/core/mm.h"
#include "camel/core/mm/alloc/allocator.h"
#include "camel/core/operator_table.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/conv.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/string.h"
#include "camel/core/rtdata/struct.h"
#include "camel/core/rtdata/tagged.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/type/composite/func.h"
#include "camel/execute/call_result.h"
#include "camel/execute/executor.h"
#include "camel/execute/fault_isolation.h"
#include "camel/execute/fault_propagation.h"
#include "camel/execute/function_call.h"
#include "camel/execute/graph_runtime_support.h"
#include "camel/execute/limits.h"
#include "camel/execute/loop_driver.h"
#include "camel/execute/loop_frame.h"
#include "camel/execute/node_dispatch.h"
#include "camel/execute/operator_call.h"
#include "camel/execute/shaped_operators.h"
#include "camel/runtime/env_table.h"
#include "camel/utils/log.h"

#include <algorithm>
#include <cstdlib>
#include <format>
#include <iostream>
#include <map>
#include <mutex>
#include <set>
#include <tuple>
#include <unordered_map>
#include <unordered_set>

#ifdef _WIN32
#include <malloc.h>
#endif

namespace mm = camel::core::mm;

using namespace camel::core::context;
using namespace camel::core::error;
using namespace camel::core::rtdata;
using namespace camel::core::type;

namespace camel::execute::macro_runtime {

namespace {

// Why a macro call is not evaluated when it nests deeper than the limit of the evaluator
// (camel/execute/limits.h), with the limit and how to change it.
std::string tooManyNestedCalls(size_t limit, std::string_view graphName) {
    return std::format(
        "the evaluation needs more than {} nested calls (at '{}'). The limit is set with {} <n>",
        limit,
        graphName,
        camel::execute::kMaxMacroDepthOption);
}
constexpr size_t kMacroFramePoolSize = 8 * mm::MB;

/// The operator the plan names for an OPER node: an update node the memory plan marked Copy runs
/// the plain form of the in-place form it names, which copies
/// (docs/design/values/semantics.cn.md 2). Every other node runs the operator it names.
std::string plannedOperatorUri(camel::runtime::GCGraph &graph, camel::runtime::gc_node_ref_t ref) {
    // The plan names the operator in both directions, so this asks it and decides nothing itself:
    // an in-place form the plan marked Copy runs the plain form, and the copying form of an
    // operator that has an in-place form runs that one where the plan handed it the value it was
    // given (`ExecPlan::operatorUriFor`). Reading `plainForm` here and answering the declared URI
    // otherwise was one half of that answer, and the half it left out is the plan's decision.
    return camel::execute::planOf(graph).operatorUriFor(ref);
}

class MacroExecutionError : public std::runtime_error {
  public:
    using std::runtime_error::runtime_error;
};

using camel::runtime::gc_data_idx_t;
using camel::runtime::gc_node_ref_t;
using camel::runtime::GCGraph;
using camel::runtime::GCOperBody;

inline gc_data_idx_t dataIndexOf(const GCGraph *graph, gc_node_ref_t nodeRef) {
    const auto *node = graph ? graph->node(nodeRef) : nullptr;
    GUARD(node != nullptr, "Macro runtime node lookup resolved to null.");
    return node->dataIndex;
}

// A gate left by a statement rewrite carries its sole ordinary input unchanged.
gc_node_ref_t valueBehindGates(const GCGraph &graph, gc_node_ref_t ref) {
    for (size_t hops = 0; hops < graph.nodeCount(); ++hops) {
        const auto *node = graph.node(ref);
        if (!node || graph.view().kindOf(ref) != camel::graph::NodeKind::Gate)
            break;
        const auto inputs = graph.normInputsOf(ref);
        if (inputs.size() != 1)
            break;
        ref = inputs.front();
    }
    return ref;
}

// A graph's capture port: a BIND supplies it as its tuple's value at that position, and a direct
// FUNC supplies it after its declared `with` arguments. Ordinary parameters have no such
// constant-capture proof.
struct CapturePort {
    const GCGraph *graph;
    size_t index;
};

std::optional<CapturePort> capturePortOf(const GCGraph *graph, gc_node_ref_t ref) {
    const auto *node = graph->node(ref);
    if (!node || graph->view().kindOf(ref) != camel::graph::NodeKind::Port)
        return std::nullopt;
    const auto closure = graph->closureNodes();
    if (const auto pos = std::ranges::find(closure, ref); pos != closure.end())
        return CapturePort{graph, static_cast<size_t>(pos - closure.begin())};
    return std::nullopt;
}

std::optional<slot_t>
constantCaptureSlot(const camel::runtime::Program &program, CapturePort capture, int depth);

/// The tagged type (`T?` or `T!`) an operator node only takes apart, or nullptr when it does
/// something else. The judgement is the operator's own declaration -- its traits and its
/// signature -- and not the name the call happens to be spelled with: a pure operator with one
/// ordinary parameter, no `with` parameter and no rest, whose result is that parameter's payload,
/// is a projection. `:op/tag_is_null` (whose result is a `bool`) is not one, and a module that
/// declares the same shape is one, whatever URI it writes.
const TupleType *projectionInputOf(const camel::runtime::GCOperBody &body) {
    const auto traits = camel::core::OperatorTable::instance().find(body.oper);
    if (!traits.has_value() || !traits->pure) {
        return nullptr;
    }
    const auto *signature = body.chosenSignature();
    if (signature == nullptr || signature->normTypesCount() != 1 ||
        signature->withTypesCount() != 0 || signature->hasRest() || signature->hasWithRest()) {
        return nullptr;
    }
    const auto *tagged = asTagged(signature->normTypeAt(0));
    if (tagged == nullptr || !tagged->isTagged() ||
        !tagged->payloadType()->equals(signature->exitType())) {
        return nullptr;
    }
    return tagged;
}

/// The static slot of the constant input `nodeRef` of `graph` stands for: a static DATA node, or a
/// capture of `graph` that is bound to one constant at every place the graph is entered or its
/// function value is made. A capture is part of the function's value, so a capture bound to a
/// constant everywhere is a constant of the function: the captures of the graph a module defines
/// hold the values of the modules and rule sets it imports.
///
/// A tagged constant (`T!` or `T?`) is read apart by one pure one-input operator before the value
/// is used, the operator the front end writes for `->`, `??` and `!!`: a constant tagged value
/// under such a projection is the projection's result, so the judgement follows it. A value that
/// has failed or is null has no payload to hand on and is left to the run. Nested value projections
/// are bounded; forwarding a capture unchanged through calls is solved separately so recursive
/// calls do not consume this bound.
std::optional<slot_t> constantSlotOf(
    const camel::runtime::Program &program, const GCGraph *graph, gc_node_ref_t nodeRef,
    int depth = 0) {
    if (!graph || depth >= 8)
        return std::nullopt;
    nodeRef          = valueBehindGates(*graph, nodeRef);
    const auto *node = graph->node(nodeRef);
    if (node == nullptr) {
        return std::nullopt;
    }
    if (graph->view().kindOf(nodeRef) == camel::graph::NodeKind::Data) {
        if (node->dataIndex >= 0) {
            return std::nullopt;
        }
        return graph->staticArea()->get<slot_t>(static_cast<size_t>(-node->dataIndex));
    }
    if (graph->view().kindOf(nodeRef) == camel::graph::NodeKind::Oper) {
        // The tagged forms are read apart by one-input pure operators before anything uses the
        // value: `:op/tag_error_value` takes the T out of a `T!` in its ok state, and
        // `:op/tag_null_value` / `:op/tag_unwrap` do the same for a `T?`. An arrow whose left side
        // is a macro call's result is exactly that shape -- the pass materializes the result as a
        // constant and the front end puts the projection between it and the call that consumes it
        // -- so the judgement follows the projection and reads the payload out of the constant it
        // already knows. A tagged constant that has failed, or is null, has no payload to hand on
        // and stays a run-time call. This is the same judgement as every other constant here: a
        // node whose inputs are constant and whose operator only takes the inputs apart is
        // constant, and nothing is decided by the name of a call. The declaration says which
        // operators those are (pure, one ordinary parameter, result is its payload); the value
        // says which tagged form was in hand, by its type.
        const auto *body      = graph->nodeBodyAs<GCOperBody>(nodeRef);
        const auto normInputs = graph->normInputsOf(nodeRef);
        if (body != nullptr && normInputs.size() == 1 && graph->withInputsOf(nodeRef).empty()) {
            if (const auto *tagged = projectionInputOf(*body)) {
                const auto inner = constantSlotOf(program, graph, normInputs.front(), depth + 1);
                if (!inner.has_value()) {
                    return std::nullopt;
                }
                if (tagged->isFallible()) {
                    if (camel::core::rtdata::isErrorValue(*inner)) {
                        return std::nullopt;
                    }
                    return camel::core::rtdata::falliblePayload(*inner);
                }
                if (camel::core::rtdata::isNullWord(*inner)) {
                    return std::nullopt;
                }
                return camel::core::rtdata::nullablePayload(*inner);
            }
        }
        return std::nullopt;
    }
    if (const auto port = capturePortOf(graph, nodeRef))
        return constantCaptureSlot(program, *port, depth);
    return std::nullopt;
}

/// Every call that forwards a capture unchanged supplies an equality with the source port.
/// Follow those equalities across recursive calls, requiring every reachable port to have
/// a path to a concrete supplier. A cycle alone supplies no value; a second, different
/// external value or any unresolved operand prevents folding the whole capture.
std::optional<slot_t>
constantCaptureSlot(const camel::runtime::Program &program, CapturePort capture, int depth) {
    struct CallSite {
        const GCGraph *owner;
        gc_node_ref_t ref;
    };
    std::unordered_map<camel::runtime::GraphId, std::vector<CallSite>> callers;
    for (const GCGraph *owner : program.graphs()) {
        const camel::runtime::EnvTable *table = program.enclosingTable(*owner);
        for (auto it = owner->nodes().begin(); it != owner->nodes().end(); ++it) {
            const auto *node = *it;
            if (!node) {
                continue;
            }
            const camel::graph::NodeKind kind = owner->view().kindOf(it.ref());
            if (kind == camel::graph::NodeKind::Bind || kind == camel::graph::NodeKind::Func) {
                if (const camel::runtime::GCGraph *target =
                        program.calleeOf(table, *owner, it.ref())) {
                    callers[target->id()].push_back({owner, it.ref()});
                }
            }
        }
    }

    struct PortSources {
        CapturePort port;
        std::vector<size_t> users;
        bool anchored = false;
    };
    std::vector<PortSources> ports;
    std::map<std::tuple<camel::runtime::GraphId, size_t>, size_t> indices;
    auto indexOf = [&](CapturePort port) {
        const auto [it, inserted] =
            indices.try_emplace({port.graph->id(), port.index}, ports.size());
        if (inserted)
            ports.push_back({port, {}});
        return it->second;
    };
    indexOf(capture);
    std::optional<slot_t> found;
    std::vector<size_t> anchored;
    for (size_t i = 0; i < ports.size(); ++i) {
        const auto port  = ports[i].port;
        const auto sites = callers.find(port.graph->id());
        if (sites == callers.end())
            return std::nullopt;
        for (const auto &[owner, ref] : sites->second) {
            const auto inputs = owner->withInputsOf(ref);
            const camel::graph::NodeKind kind = owner->view().kindOf(ref);
            // A BIND's context inputs are the captured values; a direct FUNC hands them after its
            // declared `with` arguments.
            const size_t at = kind == camel::graph::NodeKind::Func
                                  ? port.index + port.graph->withPorts().size()
                                  : port.index;
            if ((kind != camel::graph::NodeKind::Bind && kind != camel::graph::NodeKind::Func) ||
                at >= inputs.size())
                return std::nullopt;
            const auto input = valueBehindGates(*owner, inputs[at]);
            if (const auto forwarded = capturePortOf(owner, input)) {
                const size_t source = indexOf(*forwarded);
                ports[source].users.push_back(i);
                continue;
            }
            const auto value = constantSlotOf(program, owner, input, depth + 1);
            if (!value || (found && *found != *value))
                return std::nullopt;
            found = value;
            if (!ports[i].anchored) {
                ports[i].anchored = true;
                anchored.push_back(i);
            }
        }
    }
    for (size_t pos = 0; pos < anchored.size(); ++pos) {
        for (auto user : ports[anchored[pos]].users) {
            if (!ports[user].anchored) {
                ports[user].anchored = true;
                anchored.push_back(user);
            }
        }
    }
    return anchored.size() == ports.size() ? found : std::nullopt;
}

inline slot_t getStaticRuntimeNodeSlot(
    const camel::runtime::Program &program, const GCGraph *graph, gc_node_ref_t nodeRef) {
    GUARD(graph != nullptr, "Macro static-slot lookup requires a runtime graph.");
    const auto value = constantSlotOf(program, graph, nodeRef);
    GUARD(value.has_value(), "Macro static-slot lookup requires a constant input.");
    return *value;
}

inline bool areStaticRuntimeDataInputs(
    const camel::runtime::Program &program, const GCGraph *graph,
    std::span<const gc_node_ref_t> inputs, size_t start = 0) {
    for (size_t i = start; i < inputs.size(); ++i) {
        if (!constantSlotOf(program, graph, inputs[i]).has_value()) {
            return false;
        }
    }
    return true;
}

inline bool isMacroFunction(const ::Function *funcObj) {
    return funcObj != nullptr && funcObj->graph() != nullptr && funcObj->graph()->isMacro();
}

inline std::string macroFunctionName(const ::Function *funcObj) {
    GUARD(funcObj != nullptr, "Macro function is null.");
    auto *runtimeGraph = funcObj->graph();
    GUARD(runtimeGraph != nullptr, "Macro function is missing runtime graph materialization.");
    return runtimeGraph->name();
}

inline const TupleType *ensureMacroClosureType(const GCGraph *graph) {
    GUARD(graph != nullptr, "Macro closure type lookup requires a runtime graph.");
    return graph->closureType() ? graph->closureType() : TupleType::create();
}

inline void bindRuntimeGraphArgs(
    const camel::runtime::Program &program, Frame *frame, GCGraph *calleeGraph,
    GCGraph *callerGraph, std::span<const gc_node_ref_t> withInputs,
    std::span<const gc_node_ref_t> normInputs) {
    GUARD(frame != nullptr, "Macro runtime argument binding requires a frame.");
    GUARD(calleeGraph != nullptr, "Macro runtime argument binding requires a callee graph.");
    GUARD(callerGraph != nullptr, "Macro runtime argument binding requires a caller graph.");
    const auto runtimeWithPorts = calleeGraph->withPorts();
    const auto runtimeNormPorts = calleeGraph->normPorts();
    GUARD(runtimeWithPorts.size() == withInputs.size(), "Runtime with-port count mismatch.");
    GUARD(runtimeNormPorts.size() == normInputs.size(), "Runtime norm-port count mismatch.");
    for (size_t i = 0; i < runtimeWithPorts.size(); ++i) {
        const auto *portRecord = calleeGraph->node(runtimeWithPorts[i]);
        GUARD(portRecord != nullptr, "Macro runtime with-port record is missing.");
        frame->set(
            portRecord->dataIndex,
            getStaticRuntimeNodeSlot(program, callerGraph, withInputs[i]));
    }
    for (size_t i = 0; i < runtimeNormPorts.size(); ++i) {
        const auto *portRecord = calleeGraph->node(runtimeNormPorts[i]);
        GUARD(portRecord != nullptr, "Macro runtime norm-port record is missing.");
        frame->set(
            portRecord->dataIndex,
            getStaticRuntimeNodeSlot(program, callerGraph, normInputs[i]));
    }
}

#ifdef _WIN32
void *alignedAlloc(size_t size, size_t align) { return _aligned_malloc(size, align); }
void alignedFree(void *ptr) { _aligned_free(ptr); }
#else
void *alignedAlloc(size_t size, size_t align) {
    return std::aligned_alloc(align, mm::alignUp(size, align));
}
void alignedFree(void *ptr) { std::free(ptr); }
#endif

} // namespace

class MacroStaticAreaStore final : public mm::IAllocator {
  public:
    ~MacroStaticAreaStore() override {
        for (void *ptr : allocations_) {
            alignedFree(ptr);
        }
    }

    void *alloc(size_t size, size_t align = alignof(slot_t)) override {
        void *ptr = alignedAlloc(size, align);
        if (!ptr) {
            throw std::bad_alloc();
        }
        allocations_.push_back(ptr);
        return ptr;
    }

    void free(void *payload, size_t payloadSize) override {
        (void)payloadSize;
        if (!payload) {
            return;
        }
        auto it = std::find(allocations_.begin(), allocations_.end(), payload);
        if (it != allocations_.end()) {
            allocations_.erase(it);
        }
        alignedFree(payload);
    }

    ::Tuple *cloneStaticArea(const GCGraph *graph) {
        GUARD(graph != nullptr, "Macro static-area snapshot requires a runtime graph.");
        const auto slots = graph->staticSlots();
        auto *snapshot   = ::Tuple::create(slots.size(), *this);
        for (size_t i = 0; i < slots.size(); ++i) {
            snapshot->set<slot_t>(i, slots[i]);
        }
        return snapshot;
    }

  private:
    std::vector<void *> allocations_;
};

struct MacroEvaluator::ValueRoot {
    slot_t value = NullSlot;
    Type *type   = nullptr;
};

MacroEvaluator::MacroEvaluator(const context_ptr_t &context, const camel::runtime::Program *program)
    : context_(context), program_(*context, program),
      framePool_(
          std::max<size_t>(
              kMacroFramePoolSize,
              camel::execute::framePoolBytes(camel::execute::macroDepthLimit(*context))),
          true),
      staticAreas_(std::make_unique<MacroStaticAreaStore>()),
      maxDepth_(camel::execute::macroDepthLimit(*context)) {
    framePool_.setActivities(&context->frameActivities());
    framePool_.registerGcTracer();
    mm::autoSpace().registerExternalRootTracer(
        this,
        "MacroEvaluator.valueRoots",
        [this](const mm::GenerationalAllocatorWithGC::RefRelocator &relocate) {
            traceValueRoots(relocate);
        });
}

MacroEvaluator::~MacroEvaluator() { mm::autoSpace().unregisterExternalRootTracer(this); }

MacroEvalResult MacroEvaluator::anchorResult(slot_t value, Type *type, uint8_t flags) {
    auto root               = std::make_unique<ValueRoot>();
    root->value             = value;
    root->type              = type;
    const slot_t *valueSlot = &root->value;
    valueRoots_.push_back(std::move(root));
    return MacroEvalResult{.valueSlot = valueSlot, .type = type, .runtimeFlags = flags};
}

void MacroEvaluator::traceValueRoots(
    const mm::GenerationalAllocatorWithGC::RefRelocator &relocate) {
    for (auto &root : valueRoots_) {
        if (!root || !root->type || !root->type->isGCTraced() || root->value == NullSlot) {
            continue;
        }
        auto *relocated = relocate(
            fromSlot<Object *>(root->value),
            root->type,
            RefTraceInfo{
                .owner     = nullptr,
                .ownerType = nullptr,
                .slotType  = root->type,
                .ownerKind = "MacroEvaluator",
                .slotName  = "valueRoot",
                .slotIndex = RefTraceInfo::npos,
            });
        root->value = toSlot(relocated);
    }
}

std::optional<MacroEvalResult>
MacroEvaluator::tryEvaluate(const MacroCandidate &candidate, std::ostream &os) {
    // Effects executed while a call is evaluated ahead of time are traced with stage "macro".
    camel::core::effect_trace::MacroStageScope macroStage;
    // A fault an operator raised and a fault a callee handed on carry the same value: what was
    // raised, where, and the several places a refusal names. Both are collected the same way.
    const auto recordFault = [&](const RuntimeFault &fault) {
        const DiagInfo info = getDiagInfo(fault.diag());
        const auto rendered = [&](const std::vector<std::string> &args) {
            std::string message = info.message;
            for (size_t i = 0; i < args.size(); ++i) {
                const std::string slot = std::format("{{{}}}", i);
                for (size_t at = message.find(slot); at != std::string::npos;
                     at        = message.find(slot, at + args[i].size())) {
                    message.replace(at, slot.size(), args[i]);
                }
            }
            return message;
        };
        if (fault.carried().empty()) {
            noteFailure(
                candidate,
                std::format("{}: {}", info.name, rendered(fault.formatArgs())),
                fault.hint().cachedOrigin);
        } else {
            for (const camel::core::error::CarriedReport &report : fault.carried()) {
                noteFailure(
                    candidate,
                    std::format("{}: {}", info.name, rendered(report.formatArgs)),
                    report.origin,
                    report.related);
            }
        }
    };
    try {
        auto *runtimeGraph = candidate.runtimeGraph;
        const auto *node   = runtimeGraph ? runtimeGraph->node(candidate.nodeRef) : nullptr;
        if (node == nullptr) {
            return std::nullopt;
        }
        switch (runtimeGraph->view().kindOf(candidate.nodeRef)) {
        case camel::graph::NodeKind::Func:
            return tryExecuteDirectFunc(runtimeGraph, candidate.nodeRef, os);
        case camel::graph::NodeKind::Call:
            return tryExecuteIndirectCall(runtimeGraph, candidate.nodeRef, os);
        case camel::graph::NodeKind::Oper:
            return tryExecuteStaticOper(runtimeGraph, candidate.nodeRef, os);
        case camel::graph::NodeKind::Data:
        case camel::graph::NodeKind::Port:
        case camel::graph::NodeKind::Bind:
        case camel::graph::NodeKind::Pick:
        case camel::graph::NodeKind::Gate:
        case camel::graph::NodeKind::Loop:
        case camel::graph::NodeKind::Each:
        case camel::graph::NodeKind::Join:
            return std::nullopt;
        }
    } catch (const MacroExecutionError &e) {
        (void)os;
        noteFailure(candidate, e.what());
        return std::nullopt;
    } catch (const Diagnostic &d) {
        (void)os;
        // The diagnostic of the failing operation, with its own position when it has one.
        std::string where;
        if (d.sourceContext) {
            std::optional<CharRange> range;
            std::string path;
            if (std::holds_alternative<camel::source::origin_id_t>(d.range)) {
                const auto origin = std::get<camel::source::origin_id_t>(d.range);
                range             = d.sourceContext->resolveOrigin(origin);
                path              = d.sourceContext->pathForOrigin(origin);
            } else if (std::holds_alternative<camel::source::span_id_t>(d.range)) {
                const auto span = std::get<camel::source::span_id_t>(d.range);
                range           = d.sourceContext->resolveSpan(span);
                path            = d.sourceContext->pathForSpan(span);
            }
            if (range && !path.empty()) {
                where = std::format(
                    " at {}:{}:{}",
                    path,
                    range->start.line + 1,
                    range->start.character + 1);
            }
        }
        noteFailure(candidate, std::format("{}{}: {}", d.name, where, d.message));
        return std::nullopt;
    } catch (const camel::execute::PropagatedFault &passed) {
        (void)os;
        recordFault(passed.fault);
        return std::nullopt;
    } catch (const RuntimeFault &fault) {
        (void)os;
        recordFault(fault);
        return std::nullopt;
    } catch (const std::exception &e) {
        (void)os;
        noteFailure(candidate, e.what());
        return std::nullopt;
    }
}

namespace {

/// What the candidate calls, for messages: the callee graph, the function constant, or the
/// operator.
std::string
calleeNameOf(const camel::runtime::Program &program, const GCGraph *graph, gc_node_ref_t nodeRef) {
    const auto *node = graph ? graph->node(nodeRef) : nullptr;
    if (!node) {
        return "(unknown)";
    }
    switch (graph->view().kindOf(nodeRef)) {
    case camel::graph::NodeKind::Func:
        if (const GCGraph *callee =
                program.calleeOf(program.enclosingTable(*graph), *graph, nodeRef)) {
            return callee->name();
        }
        break;
    case camel::graph::NodeKind::Call: {
        const auto withInputs = graph->withInputsOf(nodeRef);
        if (!withInputs.empty()) {
            const gc_node_ref_t calleeRef = withInputs.front();
            const auto *calleeNode        = graph->node(calleeRef);
            if (calleeNode && graph->view().kindOf(calleeRef) == camel::graph::NodeKind::Data &&
                calleeNode->dataIndex < 0) {
                return macroFunctionName(
                    fromSlot<::Function *>(getStaticRuntimeNodeSlot(program, graph, calleeRef)));
            }
        }
    } break;
    case camel::graph::NodeKind::Oper:
        if (const auto *body = graph->nodeBodyAs<GCOperBody>(nodeRef)) {
            return std::string(body->uri());
        }
        break;
    case camel::graph::NodeKind::Data:
    case camel::graph::NodeKind::Port:
    case camel::graph::NodeKind::Bind:
    case camel::graph::NodeKind::Pick:
    case camel::graph::NodeKind::Gate:
    case camel::graph::NodeKind::Loop:
    case camel::graph::NodeKind::Each:
    case camel::graph::NodeKind::Join:
        break;
    }
    return "(unknown)";
}

/// (call origin, text) pairs already reported in this process: the pass re-evaluates every
/// candidate each round, and export_model runs it several times.
bool firstReport(uint64_t origin, const std::string &text) {
    static std::mutex mutex;
    static std::set<std::pair<uint64_t, std::string>> seen;
    std::lock_guard<std::mutex> lock(mutex);
    return seen.emplace(origin, text).second;
}

} // namespace

void MacroEvaluator::noteFailure(
    const MacroCandidate &candidate, std::string reason, camel::source::origin_id_t origin,
    std::vector<camel::core::error::DiagLabel> related) {
    while (!reason.empty() && (reason.back() == '.' || reason.back() == '\n')) {
        reason.pop_back(); // the diagnostic's message ends the sentence itself
    }
    const uint64_t callOrigin =
        candidate.runtimeGraph ? candidate.runtimeGraph->nodeOrigin(candidate.nodeRef) : 0;
    const bool elsewhere = origin != camel::source::kInvalidOriginId && origin != callOrigin;
    if (elsewhere && callOrigin != 0 && context_->sourceContext()) {
        // Reported where the failure belongs; the text says where the macro call is.
        const auto id    = static_cast<camel::source::origin_id_t>(callOrigin);
        const auto range = context_->sourceContext()->resolveOrigin(id);
        reason += std::format(
            " (the macro call is at {}:{}:{})",
            context_->sourceContext()->pathForOrigin(id),
            range.start.line + 1,
            range.start.character + 1);
    }
    failures_.push_back(
        Failure{
            .origin  = elsewhere ? origin : callOrigin,
            .callee  = calleeNameOf(*program_, candidate.runtimeGraph, candidate.nodeRef),
            .reason  = std::move(reason),
            .related = std::move(related),
        });
}

void MacroEvaluator::reportFailures() {
    // Every call this expansion refused is collected here. What a run shows of them is one fault:
    // a refusal is a fault like a fault during the run of any pass (design principles 9.8), and a
    // fault during the run ends the run, so the run-time sink still ends it at the first. The
    // one fault carries what was collected: the first refusal in source order is its own place
    // and reason, and every other
    // refusal the expansion collected is a related position of it, one entry each, with its own
    // position and its own reason -- never a count of the rest, and never a rule of its own in the
    // CLI. The macro call and the stage of the pass that was running are recorded with it.
    std::vector<Failure> failures = std::move(failures_);
    failures_.clear();
    if (failures.empty()) {
        return;
    }
    const Failure &first   = failures.front();
    const auto firstOrigin = static_cast<camel::source::origin_id_t>(first.origin);
    std::vector<camel::core::error::DiagLabel> related = first.related;
    for (size_t i = 1; i < failures.size(); ++i) {
        const Failure &failure = failures[i];
        const auto origin      = static_cast<camel::source::origin_id_t>(failure.origin);
        related.push_back(
            camel::core::error::DiagLabel{
                origin,
                failure.reason,
                context_->sourceContext() ? context_->sourceContext()->pathForOrigin(origin)
                                          : std::string()});
        // The places that refusal is about beside its own (where the value it names was chosen),
        // as the refusal that stands at the fault's own place carries them.
        for (const camel::core::error::DiagLabel &label : failure.related) {
            related.push_back(label);
        }
    }
    RuntimeFault fault(
        RuntimeDiag::MacroEvaluationFailed,
        {first.callee, first.reason},
        "",
        nullptr,
        ExecutionSiteHint{.cachedOrigin = firstOrigin},
        RuntimeFaultPolicy::AbortCurrentExecution,
        // The places this fault is about beside its own: the reporter attaches them to the
        // diagnostic (`RuntimeErrorReporter::describe`).
        {camel::core::error::CarriedReport{
            .origin     = firstOrigin,
            .formatArgs = {first.reason},
            .related    = std::move(related)}});
    ExecutionSite site;
    site.cachedOrigin     = firstOrigin;
    Diagnostic diagnostic = context_->runtimeErrorReporter()->describe(fault, site);
    diagnostic.stage      = "pass:std::macro";
    context_->runtimeDiagSink()->add(std::move(diagnostic));
}

void MacroEvaluator::noteNotStatic(
    GCGraph *ownerGraph, gc_node_ref_t nodeRef, std::string_view callee,
    std::span<const gc_node_ref_t> withInputs, std::span<const gc_node_ref_t> normInputs,
    size_t withStart) {
    const auto isStatic = [&](gc_node_ref_t ref) {
        return constantSlotOf(*program_, ownerGraph, ref).has_value();
    };
    std::string which;
    for (size_t i = withStart; i < withInputs.size() && which.empty(); ++i) {
        if (!isStatic(withInputs[i])) {
            which = std::format("'with' argument {}", i - withStart + 1);
        }
    }
    for (size_t i = 0; i < normInputs.size() && which.empty(); ++i) {
        if (!isStatic(normInputs[i])) {
            which = std::format("argument {}", i + 1);
        }
    }
    const uint64_t origin = ownerGraph->nodeOrigin(nodeRef);
    std::string where     = "(no source position)";
    if (origin != 0 && context_->sourceContext()) {
        const auto id    = static_cast<camel::source::origin_id_t>(origin);
        const auto range = context_->sourceContext()->resolveOrigin(id);
        where            = std::format(
            "{}:{}:{}",
            context_->sourceContext()->pathForOrigin(id),
            range.start.line + 1,
            range.start.character + 1);
    }
    const std::string text = std::format(
        "'{}' at {} stays a run-time call: {} is not a constant.",
        callee,
        where,
        which);
    notStatic_.emplace_back(origin, std::move(text));
}

void MacroEvaluator::reportNotStatic() {
    for (const auto &[origin, text] : notStatic_) {
        if (firstReport(origin, text)) {
            CAMEL_LOG_WARN_S("Macro", "{}", text);
        }
    }
    notStatic_.clear();
}

bool MacroEvaluator::macroCallsFunctionParam(GCGraph *graph) const {
    GUARD(graph != nullptr, "Macro function-parameter analysis requires a runtime graph.");
    std::unordered_set<gc_node_ref_t> paramNodes;
    for (gc_node_ref_t ref : graph->withPorts())
        paramNodes.insert(ref);
    for (gc_node_ref_t ref : graph->normPorts())
        paramNodes.insert(ref);
    for (gc_node_ref_t ref : graph->closureNodes())
        paramNodes.insert(ref);
    for (auto it = graph->nodes().begin(); it != graph->nodes().end(); ++it) {
        const gc_node_ref_t nodeRef = it.ref();
        const auto *node            = *it;
        if (!node || graph->view().kindOf(nodeRef) != camel::graph::NodeKind::Call) {
            continue;
        }
        const auto withInputs = graph->withInputsOf(nodeRef);
        if (!withInputs.empty() && paramNodes.contains(withInputs.front())) {
            return true;
        }
    }
    return false;
}

std::optional<MacroEvalResult>
MacroEvaluator::tryExecuteDirectFunc(GCGraph *ownerGraph, gc_node_ref_t nodeRef, std::ostream &os) {
    const auto *node = ownerGraph ? ownerGraph->node(nodeRef) : nullptr;
    if (!node || ownerGraph->view().kindOf(nodeRef) != camel::graph::NodeKind::Func) {
        return std::nullopt;
    }
    auto *calleeGraph =
        program_->calleeOf(program_->enclosingTable(*ownerGraph), *ownerGraph, nodeRef);
    if (calleeGraph == nullptr || !calleeGraph->isMacro()) {
        return std::nullopt;
    }
    if (!areStaticRuntimeDataInputs(*program_, ownerGraph, ownerGraph->withInputsOf(nodeRef)) ||
        !areStaticRuntimeDataInputs(*program_, ownerGraph, ownerGraph->normInputsOf(nodeRef))) {
        noteNotStatic(
            ownerGraph,
            nodeRef,
            calleeGraph ? calleeGraph->name() : "(unknown)",
            ownerGraph->withInputsOf(nodeRef),
            ownerGraph->normInputsOf(nodeRef));
        return std::nullopt;
    }
    if (!calleeGraph || macroCallsFunctionParam(calleeGraph)) {
        return std::nullopt;
    }
    (void)os;
    CAMEL_LOG_INFO_S("Macro", "Execute direct macro '{}'.", calleeGraph->name());
    const auto withInputs     = ownerGraph->withInputsOf(nodeRef);
    const size_t declaredWith = calleeGraph->withPorts().size();
    const auto closureNodes   = calleeGraph->closureNodes();
    GUARD(
        withInputs.size() == declaredWith + closureNodes.size(),
        "Runtime direct macro call supplies one with argument per parameter and one capture "
        "value per capture port.");
    ::Function *entry = ::Function::create(
        calleeGraph,
        ensureMacroClosureType(calleeGraph),
        mm::autoSpace(),
        camel::runtime::holderTableOf(*program_, calleeGraph));
    // A direct call hands the callee's captures after its declared `with` arguments. The entry is
    // a function value of the graph, so the captures go into its tuple, retained as the layout
    // says, and the evaluator binds the graph's capture ports from it, the way it enters a value
    // of the graph.
    const auto *closureType = entry->closureType();
    if (auto *closure = entry->tuple(); closure != nullptr) {
        GUARD(
            closure->size() == closureNodes.size(),
            "Runtime direct macro entry carries one tuple slot per capture port.");
        for (size_t i = 0; i < closure->size(); ++i) {
            closure->set<slot_t>(
                i,
                getStaticRuntimeNodeSlot(*program_, ownerGraph, withInputs[declaredWith + i]),
                closureType);
        }
    }
    const slot_t value = executeFunction(
        entry,
        [&](Frame *frame, GCGraph *runtimeGraph) {
            bindRuntimeGraphArgs(
                *program_,
                frame,
                runtimeGraph,
                ownerGraph,
                ownerGraph->withInputsOf(nodeRef).first(declaredWith),
                ownerGraph->normInputsOf(nodeRef));
        },
        true,
        camel::source::kInvalidOriginId,
        // The value is made for this call alone: no one else holds the count it was made with.
        true);
    return anchorResult(value, node->dataType(), node->flags);
}

std::optional<MacroEvalResult> MacroEvaluator::tryExecuteIndirectCall(
    GCGraph *ownerGraph, gc_node_ref_t nodeRef, std::ostream &os) {
    const auto *node = ownerGraph ? ownerGraph->node(nodeRef) : nullptr;
    if (!node || ownerGraph->view().kindOf(nodeRef) != camel::graph::NodeKind::Call) {
        return std::nullopt;
    }
    const auto withInputs = ownerGraph->withInputsOf(nodeRef);
    if (withInputs.empty()) {
        return std::nullopt;
    }
    const auto *calleeNode = ownerGraph->node(withInputs.front());
    if (!calleeNode ||
        ownerGraph->view().kindOf(withInputs.front()) != camel::graph::NodeKind::Data ||
        calleeNode->dataIndex >= 0) {
        return std::nullopt;
    }
    auto *funcObj =
        fromSlot<::Function *>(getStaticRuntimeNodeSlot(*program_, ownerGraph, withInputs.front()));
    if (!funcObj || !isMacroFunction(funcObj) || macroCallsFunctionParam(funcObj->graph())) {
        return std::nullopt;
    }
    if (!areStaticRuntimeDataInputs(*program_, ownerGraph, withInputs, 1) ||
        !areStaticRuntimeDataInputs(*program_, ownerGraph, ownerGraph->normInputsOf(nodeRef))) {
        noteNotStatic(
            ownerGraph,
            nodeRef,
            macroFunctionName(funcObj),
            withInputs,
            ownerGraph->normInputsOf(nodeRef),
            1);
        return std::nullopt;
    }
    (void)os;
    CAMEL_LOG_INFO_S("Macro", "Execute indirect macro '{}'.", macroFunctionName(funcObj));
    const slot_t value = executeFunction(
        funcObj,
        [&](Frame *frame, GCGraph *runtimeGraph) {
            std::vector<gc_node_ref_t> withArgs;
            withArgs.reserve(withInputs.size() - 1);
            for (size_t i = 1; i < withInputs.size(); ++i) {
                withArgs.push_back(withInputs[i]);
            }
            bindRuntimeGraphArgs(
                *program_,
                frame,
                runtimeGraph,
                ownerGraph,
                withArgs,
                ownerGraph->normInputsOf(nodeRef));
        },
        true);
    return anchorResult(value, node->dataType(), node->flags);
}

namespace {

/// The graph a closure is made of, when `ref` is a BIND: the code is the graph the node names, the
/// captured values are its context inputs. Only the code is static; the values are whatever the
/// program computes. nullptr when `ref` is not a BIND. A bind names its graph by value or by the
/// environment-table key of a top-level function or generic instance.
GCGraph *
closureCodeOf(const camel::runtime::Program &program, const GCGraph *graph, gc_node_ref_t ref) {
    if (!camel::runtime::bindOf(*graph, ref).has_value()) {
        return nullptr;
    }
    return program.calleeOf(program.enclosingTable(*graph), *graph, ref);
}

} // namespace

std::optional<MacroEvalResult>
MacroEvaluator::tryExecuteStaticOper(GCGraph *ownerGraph, gc_node_ref_t nodeRef, std::ostream &os) {
    const auto *node = ownerGraph ? ownerGraph->node(nodeRef) : nullptr;
    if (!node || ownerGraph->view().kindOf(nodeRef) != camel::graph::NodeKind::Oper) {
        return std::nullopt;
    }
    const auto *body = ownerGraph->nodeBodyAs<GCOperBody>(nodeRef);
    if (!body || !camel::core::OperatorTable::instance().isMacro(body->oper)) {
        return std::nullopt;
    }
    // One operand may be a closure over run-time values: a macro operator reads the code of the
    // functions it is handed and never the values a closure captures, so the code being a
    // constant is what makes the call evaluable. The operand then stands as its code's own function
    // value (whose closure slots are unset), and the answer is closed over the same captures
    // again (applyMacroRewrite).
    gc_node_ref_t closureOperand = camel::runtime::kInvalidNodeRef;
    GCGraph *closureCode         = nullptr;
    bool staticInputs =
        areStaticRuntimeDataInputs(*program_, ownerGraph, ownerGraph->withInputsOf(nodeRef));
    if (staticInputs &&
        !areStaticRuntimeDataInputs(*program_, ownerGraph, ownerGraph->normInputsOf(nodeRef))) {
        // A norm input the constant reading cannot name may still be the code of a closure: the
        // operator reads that code, so what the closure captured is no part of the call's value.
        for (gc_node_ref_t in : ownerGraph->normInputsOf(nodeRef)) {
            if (constantSlotOf(*program_, ownerGraph, in).has_value()) {
                continue;
            }
            GCGraph *code = closureCodeOf(*program_.get(), ownerGraph, in);
            if (code == nullptr || closureOperand != camel::runtime::kInvalidNodeRef) {
                staticInputs = false;
                break;
            }
            closureOperand = in;
            closureCode    = code;
        }
    }
    if (!staticInputs) {
        noteNotStatic(
            ownerGraph,
            nodeRef,
            body->uri(),
            ownerGraph->withInputsOf(nodeRef),
            ownerGraph->normInputsOf(nodeRef));
        return std::nullopt;
    }

    operator_t op = body->op;
    const std::string planned(plannedOperatorUri(*ownerGraph, nodeRef));
    if (!op || planned != body->uri()) {
        const auto uri = planned;
        auto found     = context_->execMgr().find(uri);
        if (!found) {
            // A marked operator is not an executor's operator at all: the table says how it calls
            // the function values it receives, and an executor runs that declaration. The static
            // reading runs one operator and answers its value, so a marked node is left to the
            // dynamic path, which runs it the same way the schedulers do.
            if (camel::core::OperatorTable::instance().elementCalls(body->oper) != nullptr) {
                return std::nullopt;
            }
            throw MacroExecutionError(
                std::format("Operator '{}' is unavailable in macro execution.", uri));
        }
        op = *found;
    }

    ::Tuple *staticAreaSnapshot = staticAreas_->cloneStaticArea(ownerGraph);
    Frame *frame                = framePool_.acquire(ownerGraph->frameLayout(), staticAreaSnapshot);
    try {
        const auto normInputs = ownerGraph->normInputsOf(nodeRef);
        const auto withInputs = ownerGraph->withInputsOf(nodeRef);
        std::vector<gc_data_idx_t> indices;
        indices.reserve(normInputs.size() + withInputs.size());
        for (gc_node_ref_t in : normInputs) {
            indices.push_back(dataIndexOf(ownerGraph, in));
        }
        if (closureOperand != camel::runtime::kInvalidNodeRef) {
            // The closure stands as its code's own function value, with the closure slots unset:
            // the operator reads the code and never the captured values.
            frame->set(
                dataIndexOf(ownerGraph, closureOperand),
                toSlot(
                    ::Function::create(
                        closureCode,
                        closureCode->closureTupleType(),
                        mm::autoSpace(),
                        camel::runtime::holderTableOf(*program_, closureCode))));
        }
        size_t normCount = indices.size();
        for (gc_node_ref_t in : withInputs) {
            indices.push_back(dataIndexOf(ownerGraph, in));
        }

        data_arr_t nargs{indices.data(), normCount};
        data_arr_t wargs{indices.data() + normCount, indices.size() - normCount};
        FrameArgsView withView(*frame, wargs);
        FrameArgsView normView(*frame, nargs);
        // The type the call's value has, as every other back end reads it off the node it runs: an
        // operator that asks for its result type (`__cast_value__`) gets null here otherwise.
        withView.setResultType(node->dataType());
        normView.setResultType(withView.resultType());
        // What a pass recorded about this node (design principles 10.5).
        const auto attrs = ownerGraph->nodeAttrs(nodeRef);
        withView.setAttrs(attrs);
        normView.setAttrs(attrs);
        // And which node it is: the operator this one names (camel/core/operator.h).
        setCallOperator(withView, normView, body->oper);
        (void)os;
        CAMEL_LOG_INFO_S("Macro", "Execute static operator '{}'.", std::string(body->uri()));
        mm::safepoint("macro static operator");
        if (camel::core::effect_trace::enabled()) [[unlikely]] {
            camel::core::effect_trace::setSite(ownerGraph->nodeOrigin(nodeRef));
        }
        slot_t value = callNativeOperator(op, body->oper, withView, normView);
        framePool_.release(frame);
        if (closureOperand != camel::runtime::kInvalidNodeRef) {
            // The answer has to be a function over the closure's own layout, or there is nothing to
            // close over the captures again.
            const auto *answer = fromSlot<::Function *>(value);
            if (answer == nullptr || answer->tuple() == nullptr ||
                answer->tuple()->size() != ownerGraph->withInputsOf(closureOperand).size()) {
                return std::nullopt;
            }
            MacroEvalResult result = anchorResult(value, node->dataType(), node->flags);
            result.closureOperand  = closureOperand;
            return result;
        }
        return anchorResult(value, node->dataType(), node->flags);
    } catch (...) {
        framePool_.release(frame);
        // A refusal of the code is the program's to meet where the value is used (the run-time
        // transform says the same thing), so it is not a failure of the expansion here.
        if (closureOperand != camel::runtime::kInvalidNodeRef) {
            // Said at the info level so a call that stays a run-time call can be asked why.
            try {
                throw;
            } catch (const RuntimeFault &fault) {
                std::string args;
                for (const std::string &arg : fault.formatArgs()) {
                    args += (args.empty() ? "" : "; ") + arg;
                }
                CAMEL_LOG_INFO_S(
                    "Macro",
                    "'{}' over a closure stays a run-time call: {}: {}",
                    std::string(body->uri()),
                    getDiagInfo(fault.diag()).name,
                    args);
            } catch (const std::exception &e) {
                CAMEL_LOG_INFO_S(
                    "Macro",
                    "'{}' over a closure stays a run-time call: {}",
                    std::string(body->uri()),
                    e.what());
            } catch (...) {
            }
            return std::nullopt;
        }
        throw;
    }
}

slot_t MacroEvaluator::callNativeOperator(
    operator_t op, camel::core::OperId oper, ArgsView &withView, ArgsView &normView) {
    camel::execute::FunctionInvoker invoker;
    if (camel::core::OperatorTable::instance().callsGraphs(oper)) {
        invoker = [this](
                      ::Function *function,
                      const camel::runtime::Program *,
                      std::span<const slot_t>
                          withArgs,
                      std::span<const slot_t>
                          normArgs) {
            return executeFunction(
                function,
                [&](Frame *calleeFrame, GCGraph *callee) {
                    const auto norm = callee->normPorts();
                    const auto with = callee->withPorts();
                    for (size_t i = 0; i < normArgs.size(); ++i) {
                        calleeFrame->set(callee->node(norm[i])->dataIndex, normArgs[i]);
                    }
                    for (size_t i = 0; i < withArgs.size(); ++i) {
                        calleeFrame->set(callee->node(with[i])->dataIndex, withArgs[i]);
                    }
                    // The operator keeps its own references to the arguments it hands on
                    // (values-and-memory 6), so the callee's entry rows take one reference per
                    // counted formal before they run, as a marked call frame does in the node VM.
                    camel::runtime::applyBorrowedIncomingFormals(
                        camel::execute::planOf(*callee),
                        calleeFrame);
                },
                false);
        };
    }
    // Also for an operator that calls no graphs: its empty invoker masks the scope of anything
    // that runs outside this evaluator.
    camel::execute::FunctionCallScope scope(*context_, std::move(invoker));
    return (*op)(withView, normView, *context_);
}

slot_t MacroEvaluator::executeFunction(
    ::Function *funcObj, const std::function<void(Frame *, GCGraph *)> &fillArgs,
    bool requireMacroGraph, camel::source::origin_id_t callOrigin, bool ownsEntry,
    bool closureBoundByFillArgs) {
    if (!funcObj) {
        throw MacroExecutionError("Macro callee is null.");
    }
    auto *runtimeGraph = funcObj->graph();
    GUARD(runtimeGraph != nullptr, "Macro function must carry a runtime graph.");
    mm::RootHandle funcRoot(
        mm::autoSpace(),
        funcObj,
        runtimeGraph->funcType(),
        "MacroEvaluator.function");
    // A value the caller made for this call alone carries one count and nothing else holds it:
    // the count is given back when the call is over -- through the root, since a collection while
    // the macro ran may have moved the value -- including when the call ends by throwing.
    struct EntryCount {
        const mm::RootHandle &root;
        bool owns;
        ~EntryCount() {
            if (!owns) {
                return;
            }
            if (auto *entry = root.getAs<::Function>()) {
                entry->releaseCount();
            }
        }
    } entryCount{funcRoot, ownsEntry};
    if (requireMacroGraph && !runtimeGraph->isMacro()) {
        throw MacroExecutionError(
            std::format("'{}' is not marked as macro.", runtimeGraph->name()));
    }
    if (recursionDepth_ >= maxDepth_) {
        throw MacroExecutionError(tooManyNestedCalls(maxDepth_, runtimeGraph->name()));
    }
    // The evaluator nests on the native stack for every call.
    if (camel::execute::nativeStackNearlyExhausted()) [[unlikely]] {
        throw MacroExecutionError(
            std::format(
                "the evaluation needs more native stack than the thread has ({} nested calls on "
                "{} KiB, at '{}')",
                recursionDepth_,
                camel::execute::nativeStackSize() / 1024,
                runtimeGraph->name()));
    }

    ::Tuple *staticAreaSnapshot = staticAreas_->cloneStaticArea(runtimeGraph);
    Frame *frame          = framePool_.acquire(runtimeGraph->frameLayout(), staticAreaSnapshot);
    bool enteredExecution = false;
    // A fault is a value of this activation's frame (camel/core/error/fault_state.h): an operator
    // or callee that raises one records it at its node, the nodes that read it are skipped, and
    // the independent nodes of the same activation still run. The activation's exit is where an
    // open boundary turns the canonical fault into the failed value; every other activation hands
    // it to its caller, which records it at the call node. The boundary scope remains for the
    // operators that ask whether a boundary is open, but this evaluator no longer unwinds to it.
    bool frameGivenBack = false;
    auto abandon        = [&](bool unwinding) {
        if (frameGivenBack) {
            return;
        }
        frameGivenBack = true;
        if (enteredExecution) {
            recursionDepth_--;
            enteredExecution = false;
        }
        if (unwinding) {
            // A fault leaves values in the frame whose last-use rows did not run; the frame gives
            // back the slots the plan still holds there before it goes to the pool.
            frame->releaseHeldCounts();
        } else {
            // A normal exit keeps the one reference the caller takes over (the plan never gives
            // that value back here) and returns what the frame still holds besides it: the
            // prefetched copies of a formal, a kept value's further copies and the closure
            // captures the frame took, as the node VM's `releaseFrames` does at the same end.
            frame->releaseHeldCounts(true);
        }
        framePool_.release(frame);
    };
    const bool boundary =
        runtimeGraph->exitBehavior() == camel::runtime::GraphExitBehavior::FaultsBecomeErrors;
    std::optional<FaultIsolationScope> boundaryScope;
    if (boundary) {
        boundaryScope.emplace();
    }
    try {
        fillArgs(frame, runtimeGraph);
        if (!runtimeGraph->closureNodes().empty() && !closureBoundByFillArgs) {
            auto *closure           = funcRoot.getAs<::Function>()->tuple();
            const auto closureNodes = runtimeGraph->closureNodes();
            GUARD(
                closure != nullptr && closureNodes.size() == closure->size(),
                "Runtime closure tuple mismatch in macro execution.");
            for (size_t i = 0; i < closureNodes.size(); ++i) {
                const auto *closureRecord = runtimeGraph->node(closureNodes[i]);
                GUARD(closureRecord != nullptr, "Macro runtime closure record is missing.");
                frame->set(closureRecord->dataIndex, closure->get<slot_t>(i));
            }
        }
        recursionDepth_++;
        enteredExecution = true;
        mm::safepoint("macro function entry");
        const slot_t result = executeGraph(frame, runtimeGraph);
        const auto *selected =
            camel::execute::frameHasFaults(*frame)
                ? camel::execute::selectCanonicalFrameFault(*frame, *program_, *runtimeGraph)
                : nullptr;
        if (selected == nullptr) {
            abandon(false);
            if (boundary) {
                return camel::execute::wrapExitResult(
                    result,
                    camel::execute::exitValueType(*runtimeGraph));
            }
            return result;
        }
        const camel::core::error::ActivatedFault selectedFault = *selected;
        if (!boundary) {
            abandon(true);
            throw camel::execute::PropagatedFault(selectedFault.fault, selectedFault.site);
        }
        // The failed value is located at the call that crossed the boundary, as it was when a
        // boundary converted the thrown fault; the fault itself stays the one recorded.
        camel::core::error::ActivatedFault placed = selectedFault;
        placed.site.cachedOrigin                  = callOrigin;
        const camel::core::error::Diagnostic diagnostic =
            camel::execute::describeFrameFault(*context_, placed);
        abandon(true);
        return camel::execute::faultToExitResult(
            diagnostic,
            camel::execute::exitValueType(*runtimeGraph));
    } catch (...) {
        abandon(true);
        throw;
    }
}

struct MacroEvaluator::NodePolicy {
    MacroEvaluator &owner;
    GCGraph &runtimeGraph;
    Frame &frame;
    const camel::runtime::GCNode *node;
    uint32_t runtimeNodeIndex;
    size_t at;
    /// The plan of the graph version this evaluation runs: held by `executeGraph` for the whole
    /// node walk, so a node's branch or operator rows read it here instead of asking the fact
    /// store.
    const camel::runtime::ExecPlan &plan;
    /// The innermost scope the walk's path stands on at this node: the arm of the branch it is
    /// inside or the round of the repetition it is inside, zero outside both. The rows at the
    /// node's position are the ones that scope holds, as the node VM reads them.
    uint32_t scope = 0;

    CAMEL_ALWAYS_INLINE NodeOutcome onBind() {
        camel::execute::runBind(*owner.program_, runtimeGraph, runtimeNodeIndex, frame);
        return NodeOutcome::Continue;
    }

    CAMEL_ALWAYS_INLINE NodeOutcome onShaped() {
        // The shaped fast path writes the node's slot itself, so it has to hand its value to the
        // plan's rows at the node's position the way every other operator does: an accepted plan's
        // construction leaves the counted members its rows install, so the rows are this
        // instruction's own (camel/execute/operator_call.h, `callOperator`).
        (void)camel::execute::callOperator(
            {plan, frame, runtimeNodeIndex, static_cast<uint32_t>(at), scope},
            [&] {
                return camel::execute::runShapedOperator(runtimeGraph, runtimeNodeIndex, frame);
            },
            false);
        return NodeOutcome::Continue;
    }

    CAMEL_ALWAYS_INLINE NodeOutcome onBranchHead() {
        const camel::runtime::ExecBranch &branch = *plan.branchAtStep(at);
        const size_t jumpIdx =
            camel::execute::selectRuntimeBranchArm(&runtimeGraph, runtimeNodeIndex, &frame, false);
        frame.set(branch.choiceSlot, fromSlot<Int32>(static_cast<Int32>(jumpIdx)));
        return NodeOutcome::Continue;
    }

    CAMEL_ALWAYS_INLINE NodeOutcome onBranchMerge() {
        const camel::runtime::ExecBranch &branch = *plan.branchAtStep(at);
        // A branch value the plan installs at the merge is handed over by the merge's own row (the
        // arm's slot to the merge's): the merge leaves its slot empty here, as the node VM's does.
        if (camel::execute::positionInstallsProducedValue(plan, static_cast<uint32_t>(at))) {
            return NodeOutcome::Continue;
        }
        (void)camel::execute::mergeRuntimeBranch(runtimeGraph, branch, *node, frame);
        return NodeOutcome::Continue;
    }

    CAMEL_ALWAYS_INLINE NodeOutcome onCall() {
        const auto withInputs = runtimeGraph.withInputsOf(runtimeNodeIndex);
        GUARD(!withInputs.empty(), "Runtime CALL node must expose a callee input.");
        const auto *calleeRecord = runtimeGraph.node(withInputs.front());
        GUARD(calleeRecord != nullptr, "Runtime CALL callee record is missing.");
        const gc_data_idx_t calleeSlot = calleeRecord->dataIndex;
        ::Function *funcObj            = nullptr;
        if (calleeSlot < 0) {
            funcObj = fromSlot<::Function *>(
                getStaticRuntimeNodeSlot(*owner.program_, &runtimeGraph, withInputs.front()));
            if (!funcObj) {
                throw MacroExecutionError("CALL static callee is null.");
            }
        } else {
            funcObj = frame.get<::Function *>(calleeSlot);
        }
        if (!funcObj) {
            throw MacroExecutionError("CALL callee is null.");
        }
        GUARD(funcObj->graph() != nullptr, "Macro CALL callee is missing runtime graph.");
        // A macro body may call an ordinary function: the call runs in this evaluator like any
        // other step, so the effect it has happens when the evaluation runs it. What is required to
        // be a macro is the call the program itself writes (`true` at the entry points above); a
        // callee inside a body is whatever the body names, and refusing a plain function there
        // refused the body rather than the call.
        // A callee whose exit is a fault boundary is executed inside it, and what this step stores
        // is the value that exit gives, failed form included.
        GCGraph *const calleeGraph = funcObj->graph();
        slot_t result              = owner.executeFunction(
            funcObj,
            [&](Frame *calleeFrame, GCGraph *) {
                // A plan with rows writes the call's arguments into the callee's formals at the
                // position's rows; this fills only the captures the function value hands over.
                camel::execute::fillFrameForIndirectCall(
                    &frame,
                    calleeFrame,
                    &runtimeGraph,
                    runtimeNodeIndex,
                    plan.slotRowRefusal.empty());
                // The call boundary: the rows at the call position, whose targets are the callee's
                // formals -- the caller's own uses of the arguments come back there, and every
                // formal is written once, by its row. A call inside an arm or a round reaches its
                // rows on the scope the walk stands in.
                camel::execute::prepareCallFrame(
                    plan,
                    &frame,
                    static_cast<uint32_t>(at),
                    camel::execute::planOf(*calleeGraph),
                    calleeFrame,
                    false,
                    scope);
            },
            false,
            runtimeGraph.nodeOrigin(runtimeNodeIndex));
        // A counted answer the caller drops at this position (a void call, a result nothing
        // reads) hands its one reference back here, as every back end does through this call.
        result = camel::execute::finishCallResult(result, plan.dropsCallResultAt(at), &frame);
        frame.set(node->dataIndex, result);
        return NodeOutcome::Continue;
    }

    CAMEL_ALWAYS_INLINE NodeOutcome onFunc() {
        auto *calleeRuntimeGraph = owner.program_->calleeOf(
            owner.program_->enclosingTable(runtimeGraph),
            runtimeGraph,
            runtimeNodeIndex);
        GUARD(
            calleeRuntimeGraph != nullptr,
            "Runtime FUNC node must have a direct runtime callee graph.");
        auto *funcObj = ::Function::create(
            calleeRuntimeGraph,
            ensureMacroClosureType(calleeRuntimeGraph),
            mm::autoSpace(),
            camel::runtime::holderTableOf(*owner.program_, calleeRuntimeGraph));
        slot_t result = owner.executeFunction(
            funcObj,
            [&](Frame *calleeFrame, GCGraph *) {
                // A plan with rows writes the callee's formals at the call position's rows: the
                // caller fills none of them, or a formal's word would be written twice. A plan
                // without rows (refused, or the old driver) binds all its ports here.
                if (!plan.slotRowRefusal.empty()) {
                    camel::execute::fillFrameForDirectInvoke(
                        &frame,
                        calleeFrame,
                        &runtimeGraph,
                        runtimeNodeIndex);
                }
                // The same call boundary as a call through a function value: the rows at the
                // position write the callee's formals whichever spelling the call has. A call
                // inside an arm or a round reaches its rows on the scope the walk stands in.
                camel::execute::prepareCallFrame(
                    plan,
                    &frame,
                    static_cast<uint32_t>(at),
                    camel::execute::planOf(*calleeRuntimeGraph),
                    calleeFrame,
                    false,
                    scope);
            },
            false,
            runtimeGraph.nodeOrigin(runtimeNodeIndex),
            // The value is made for this call alone: no one else holds the count it was made with.
            true,
            // The direct invoke bound the callee's capture ports from the call's `with` inputs.
            true);
        result = camel::execute::finishCallResult(result, plan.dropsCallResultAt(at), &frame);
        frame.set(node->dataIndex, result);
        return NodeOutcome::Continue;
    }

    CAMEL_ALWAYS_INLINE NodeOutcome onOper() {
        const auto *body = runtimeGraph.nodeBodyAs<GCOperBody>(runtimeNodeIndex);
        operator_t op    = body->op;
        const std::string planned(plannedOperatorUri(runtimeGraph, runtimeNodeIndex));
        if (!op || planned != body->uri()) {
            const auto uri = planned;
            auto found     = owner.context_->execMgr().find(uri);
            if (!found) {
                // The one availability rule: an operator an executor answers is called through it.
                // A marked operator of the table is one an executor answers too, since the table
                // declares the calling of a function value and the executor runs that declaration;
                // an operator no rule of this file can execute is refused by name rather than
                // guessed at.
                throw MacroExecutionError(
                    std::format("Operator '{}' is unavailable in macro execution.", uri));
            }
            op = *found;
        }

        const auto normInputs = runtimeGraph.normInputsOf(runtimeNodeIndex);
        const auto withInputs = runtimeGraph.withInputsOf(runtimeNodeIndex);
        std::vector<gc_data_idx_t> indices;
        indices.reserve(normInputs.size() + withInputs.size());
        for (gc_node_ref_t in : normInputs) {
            indices.push_back(dataIndexOf(&runtimeGraph, in));
        }
        size_t normCount = indices.size();
        for (gc_node_ref_t in : withInputs) {
            indices.push_back(dataIndexOf(&runtimeGraph, in));
        }

        data_arr_t nargs{indices.data(), normCount};
        data_arr_t wargs{indices.data() + normCount, indices.size() - normCount};
        FrameArgsView withView(frame, wargs);
        FrameArgsView normView(frame, nargs);
        // The same reading the static path above takes, and the same one nodevm.cpp and
        // prl_sched.cpp take: the node's own type is the type of the value the call produces.
        withView.setResultType(node->dataType());
        normView.setResultType(withView.resultType());
        if (camel::core::effect_trace::enabled()) [[unlikely]] {
            camel::core::effect_trace::setSite(runtimeGraph.nodeOrigin(runtimeNodeIndex));
        }
        // The operator's rows run at its position, as they do in the node VM: the
        // value is stored first, so a give-back due at this position (a value nothing reads and
        // the program does not keep) can empty the slot the plan holds it in, and the rows after
        // would see what the plan left. The call is the one hook every back end uses
        // (camel/execute/operator_call.h).
        slot_t result = camel::execute::callOperator(
            {plan, frame, runtimeNodeIndex, static_cast<uint32_t>(at), scope},
            [&] {
                slot_t value = owner.callNativeOperator(op, body->oper, withView, normView);
                frame.set(node->dataIndex, value);
                return value;
            },
            false);
        (void)result;
        return NodeOutcome::Continue;
    }

    CAMEL_ALWAYS_INLINE NodeOutcome onLoop() {
        // The rounds ran at the events of the plan; the state is the value.
        return NodeOutcome::Continue;
    }

    CAMEL_ALWAYS_INLINE NodeOutcome onEach() {
        // The rounds ran at the events of the plan; an EACH's value is what its rounds gave.
        return NodeOutcome::Continue;
    }

    CAMEL_ALWAYS_INLINE NodeOutcome onValue() { return NodeOutcome::Continue; }

    CAMEL_ALWAYS_INLINE NodeOutcome onGate() { return NodeOutcome::Continue; }

    CAMEL_ALWAYS_INLINE NodeOutcome onUnsupported() {
        throw MacroExecutionError(
            std::format(
                "Unsupported runtime node kind {} in macro execution.",
                static_cast<int>(runtimeGraph.view().kindOf(runtimeNodeIndex))));
    }

    // A JOIN carries no node instruction; a walk that delivers joins handles its recipe before
    // dispatch. Keep the refusal for one that reaches here.
    CAMEL_ALWAYS_INLINE NodeOutcome onJoin() { return onUnsupported(); }
};

slot_t MacroEvaluator::executeGraph(Frame *frame, GCGraph *runtimeGraph) {
    GUARD(runtimeGraph != nullptr, "Macro runtime graph execution requires a runtime graph.");
    if (recursionDepth_ > maxDepth_) {
        throw MacroExecutionError(tooManyNestedCalls(maxDepth_, runtimeGraph->name()));
    }
    const camel::runtime::ExecPlan &runtimePlan = camel::execute::planOf(*runtimeGraph);
    const auto &runtimeTopoIndices              = runtimePlan.topo;
    const auto runtimeRecords                   = runtimePlan.nodesOfTopo();
    // Positions of the plan, as in the schedulers.
    std::optional<size_t> tillRuntimeIndex;
    std::optional<size_t> skipRuntimeIndex;
    std::optional<size_t> joinRuntimeIndex;
    // Same as the schedulers: the (tail, merge) pairs of the arms that enclose a nested branch.
    std::vector<std::pair<size_t, std::optional<size_t>>> enclosingArms;
    // The scope the walk stands on, and the scopes an arm or a round was entered from with the
    // position that ends it: at the position after a merge or a repetition the walk is back on
    // the scope outside it, as the node VM's walk is.
    uint32_t scope = 0;
    std::vector<std::pair<size_t, uint32_t>> scopesBelow;

    auto executeNode = [&](uint32_t runtimeNodeIndex, size_t at) {
        const auto *node = runtimeGraph->node(runtimeNodeIndex);
        GUARD(node != nullptr, "Macro execution encountered a null runtime node.");
        const auto &execPlan = runtimePlan;
        // A position whose value is its region's binding's rather than the node's own (a Port: the
        // slot is written by the binding that owns the port -- a function's parameters at call
        // setup, a region's by the loop events) is not a node this loop runs: reading its slot
        // here would read a port before its binding has run, and FVM emits no instruction for it
        // either. Which positions those are is the plan's and the runtime's answer
        // (`camel::runtime::positionValueAt`), asked here and not listed by kind.
        if (camel::runtime::positionValueAt(node->kind, execPlan.step[at]) ==
            camel::runtime::PositionValue::NoSlot) {
            return;
        }
        // A node whose value a fault took is skipped, and so are the nodes that read it; a node
        // with no data or synchronization path from the fault still runs. A branch whose selector
        // faulted has its arms prepared by the gate and runs on a selector that selects no arm.
        if (camel::execute::faultGateSkipsNode(*frame, *runtimeGraph, execPlan, runtimeNodeIndex)) {
            return;
        }
        try {
            const auto &en = runtimeRecords[at];
            const NodeAction action =
                camel::execute::nodeActionOf(*runtimeGraph, en, execPlan.step[at]);
            NodePolicy
                policy{*this, *runtimeGraph, *frame, node, runtimeNodeIndex, at, execPlan, scope};
            const NodeOutcome outcome = camel::execute::dispatchNode(action, policy);
            GUARD(
                outcome == NodeOutcome::Continue,
                "Macro evaluation cannot tail-call or yield through the node dispatch.");
            // The rows the plan has at this node's position, as the node VM runs them: an
            // operator's inside `callOperator` (its `onOper` above, on the scope the walk stands
            // on); a LOOP's and an EACH's at the exit the loop driver reaches; a branch head's own
            // rows here on the scope the path reached it on, with the arm's rows at the head run
            // where the arm is chosen; every other node's after the node stored its value. A
            // position whose value a gate forwards runs none: its readers find the value behind the
            // gate. The rows of a repetition's own moments (its begin, its test, its condition's
            // end, its end) ran in the driver at the moment the event happened, so the walk runs
            // only the rows of the positions between them, on the round's scope. The failure
            // question in `runNode` is still asked at every position the walk runs rows for, so an
            // input failure stops the node at its head as it does at every other node; the merge's
            // value is written by `onBranchMerge` before these rows run, and the rows run on the
            // arm's scope.
            const camel::runtime::PositionValue producedAtPosition =
                camel::runtime::positionValueAt(node->kind, execPlan.step[at]);
            const camel::runtime::ExecLoop *roundLoop =
                !execPlan.loops.empty() ? camel::execute::detail::loopOfRoundScope(execPlan, scope)
                                        : nullptr;
            const bool eventRows =
                roundLoop != nullptr &&
                (at == roundLoop->begin || at == roundLoop->testAt ||
                 (roundLoop->hasFilter && at == roundLoop->condEnd) || at == roundLoop->position);
            if (execPlan.step[at] == camel::runtime::ExecStep::BranchHead) {
                // The head's own rows run on the scope the path reached it on; the rows the arm
                // keeps at the head run where the arm is chosen, on the arm's scope. The head's
                // slot holds the branch's value only once the merge has written it, so no produced
                // value is handed to the failure question here.
                (void)camel::execute::runNode(
                    {execPlan, *frame, runtimeNodeIndex, static_cast<uint32_t>(at), scope},
                    [] { return NullSlot; },
                    false);
            } else if (
                !camel::runtime::rowsRunAtRegionExit(node->kind) && !eventRows &&
                producedAtPosition != camel::runtime::PositionValue::Forwarded) {
                (void)camel::execute::runNode(
                    {execPlan, *frame, runtimeNodeIndex, static_cast<uint32_t>(at), scope},
                    [&] {
                        if (producedAtPosition != camel::runtime::PositionValue::Own ||
                            node->dataIndex == 0) {
                            return NullSlot;
                        }
                        return frame->get<slot_t>(node->dataIndex);
                    },
                    false);
            }
        } catch (const camel::execute::PropagatedFault &passed) {
            camel::execute::recordFrameFault(*frame, passed.fault, passed.site, runtimeNodeIndex);
        } catch (const RuntimeFault &fault) {
            if (!camel::core::error::isIsolatableFault(fault.diag())) {
                throw;
            }
            camel::execute::recordFrameFault(
                *frame,
                fault,
                camel::execute::makeNodeFaultSite(
                    context_.get(),
                    runtimeGraph,
                    runtimeNodeIndex,
                    recursionDepth_),
                runtimeNodeIndex);
        }
    };

    const auto &plan       = runtimePlan;
    uint32_t resumedLoop   = camel::execute::kNoLoop;
    const size_t maxRounds =
        plan.loops.empty() ? 0 : camel::execute::staticRoundLimit(context_.get());
    for (size_t at = 0; at < runtimeTopoIndices.size(); ++at) {
        const uint32_t runtimeNodeIndex = runtimeTopoIndices[at];
        mm::safepoint("macro node boundary");
        // A scope's rows end at the position it names: the node after an arm's merge, or after a
        // repetition's position, is back on the scope that arm or round was entered from.
        while (!scopesBelow.empty() && scopesBelow.back().first < at) {
            scope = scopesBelow.back().second;
            scopesBelow.pop_back();
        }
        if (tillRuntimeIndex.has_value()) {
            if (*tillRuntimeIndex == at) {
                tillRuntimeIndex.reset();
            } else {
                continue;
            }
        }
        // A loop of the graph starts, tests its round, or ends one here (stepLoops).
        if (!plan.loops.empty()) {
            const uint32_t resumedBefore = resumedLoop;
            const size_t resume = camel::execute::stepLoops(
                plan,
                at,
                *frame,
                resumedLoop,
                [&](const camel::runtime::ExecLoop &, size_t rounds) {
                    if (rounds >= maxRounds) {
                        throw MacroExecutionError(
                            std::format(
                                "the loop in '{}' runs more than {} rounds ahead of time. The "
                                "limit is set with {} <n>",
                                runtimeGraph->name(),
                                maxRounds,
                                camel::execute::kMaxStaticRoundsOption));
                    }
                    mm::safepoint("macro loop round");
                },
                nullptr,
                false,
                false); // This evaluator runs the state tuple's FILL: a round's row gives the tuple
                        // back.
            if (resume == camel::execute::kNoLoopJump) {
                // The round of each loop that starts here runs its body inside the round's scope:
                // the rows of the positions the body holds are the round's own, until the position
                // that ends the round gives the walk back the scope it came from.
                for (const uint32_t code : plan.loopEventsAt(at)) {
                    if (camel::runtime::execLoopEventOf(code) !=
                        camel::runtime::ExecLoopEvent::Begin) {
                        continue;
                    }
                    const uint32_t index = camel::runtime::execLoopIndexOf(code);
                    if (index == resumedBefore) {
                        continue;
                    }
                    const camel::runtime::ExecLoop &started = plan.loops[index];
                    if (!camel::execute::detail::loopRunsByRows(plan, started)) {
                        continue;
                    }
                    scopesBelow.emplace_back(started.position, scope);
                    scope = camel::execute::detail::loopRowScope(plan, index, 1);
                }
            }
            if (resume != camel::execute::kNoLoopJump) {
                at = resume - 1;
                continue;
            }
        }
        if (!skipRuntimeIndex.has_value() && !enclosingArms.empty() &&
            joinRuntimeIndex.has_value() && *joinRuntimeIndex == at) {
            skipRuntimeIndex = enclosingArms.back().first;
            joinRuntimeIndex = enclosingArms.back().second;
            enclosingArms.pop_back();
        }
        if (skipRuntimeIndex.has_value() && *skipRuntimeIndex == at) {
            skipRuntimeIndex.reset();
            tillRuntimeIndex = joinRuntimeIndex;
        }

        executeNode(runtimeNodeIndex, at);
        if (plan.step[at] == camel::runtime::ExecStep::BranchHead) {
            // Same arm range as the schedulers: from the arm's first executable node in the
            // linear order (nodes of an inlined arm can precede its recorded head) through
            // its tail; an arm with nothing to execute resumes at the merge.
            const camel::runtime::ExecBranch &branch = *plan.branchAtStep(at);
            size_t jumpIdx = static_cast<size_t>(frame->get<Int32>(branch.choiceSlot));
            GUARD(jumpIdx < branch.armCount, "Macro PICK arm index is out of range.");
            // The chosen arm runs on the arm's scope: the rows the arm keeps at the head run here,
            // in front of the arm's first node, and the arm's positions read that scope from now
            // on until the walk passes the merge.
            const uint32_t armScope = 1u + branch.armBegin + static_cast<uint32_t>(jumpIdx);
            scopesBelow.emplace_back(branch.merge, scope);
            scope = armScope;
            camel::runtime::applySlotRowsAtPosition(
                plan,
                frame,
                static_cast<uint32_t>(at),
                armScope);
            const size_t entry = plan.armEntriesOf(branch)[jumpIdx];
            if (skipRuntimeIndex.has_value()) {
                enclosingArms.emplace_back(*skipRuntimeIndex, joinRuntimeIndex);
            }
            joinRuntimeIndex = branch.merge;
            tillRuntimeIndex = entry;
            if (entry == branch.merge) {
                skipRuntimeIndex.reset();
            } else {
                skipRuntimeIndex = plan.armTailsOf(branch)[jumpIdx];
            }
        }
    }
    // A frame that holds a fault has no return value to read: the node that would have written the
    // returned slot failed, and the activation's fault path turns that fault into a boundary's
    // failed value or hands it on. Reading the slot anyway reads a value nothing produced; the node
    // VM ends its walk under the same rule.
    if (camel::execute::frameHasFaults(*frame)) {
        return NullSlot;
    }
    // The end rows at the graph's last position answer its value: a Move to Return takes the word
    // and the reference its slot held out together for the caller's result slot, a Copy leaves the
    // holder's own reference with the word carrying one for the caller's slot, and every other
    // slot is empty from here on.
    return camel::runtime::applySlotRowsAtEnd(plan, frame);
}

} // namespace camel::execute::macro_runtime
