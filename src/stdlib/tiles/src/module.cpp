// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Public module boundary: function graphs are inspected, never traced by executing the body.

#include "camel/core/context/context.h"
#include "camel/core/derivative.h"
#include "camel/core/error/runtime.h"
#include "camel/core/mm/gen.h"
#include "camel/core/module/builtin.h"
#include "camel/core/resource_semantics.h"
#include "camel/core/rtdata/foreign.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/string.h"
#include "camel/core/rtdata/struct.h"
#include "camel/core/rtdata/tagged.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/trace.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/native.h"
#include "camel/core/type/resolver.h"
#include "camel/core/type/tree.h"
#include "camel/execute/devices.h"
#include "camel/execute/executor.h"
#include "camel/execute/function_call.h"
#include "camel/profile/profile.h"
#include "camel/utils/log.h"
#include "registrations.gen.h"
#include "src/stdlib/tensor/ops/registry.h"
#include "src/stdlib/tensor/tensor.h"
#include "src/stdlib/tensor/type.h"
#include "tiles/device.h"
#include "tiles/internal/capability.h"
#include "tiles/internal/compiled_scope.h"
#include "tiles/internal/graph_values.h"
#include "tiles/internal/host_jit.h"
#include "tiles/internal/placement.h"
#include "tiles/internal/profile_hooks.h"
#include "tiles/internal/regions.h"
#include "tiles/internal/resident_block.h"
#include "tiles/internal/submission.h"
#include "tiles/internal/tree_transfer.h"
#include "tiles/program.h"
#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <mutex>
#include <nlohmann/json.hpp>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <utility>

namespace camel::tiles {
namespace {
using namespace core::type;
using namespace core::context;
using namespace core::module;
namespace td = core::rtdata;

/// The reverse rule of `tiles:upload`: the transfer is a value identity, so the cotangent of the
/// result goes back across the same boundary in the opposite direction. The cotangent is the
/// gradient of the result, and uploading the primal put it on the device, so the adjoint returns
/// to the host with `tiles:download`.
void uploadVjp(core::VjpBuilder &builder, const core::VjpCall &call) {
    if (call.inputs.empty()) {
        return;
    }
    if (auto dy = builder.gradientOf(call.output)) {
        const core::vjp_node_t input[] = {*dy};
        builder.accumulateGradient(
            call.inputs[0],
            builder.addOper(builder.nodeType(*dy), "tiles:download", input));
    }
}

/// The reverse rule of `tiles:download`: its cotangent returns to the device with
/// `tiles:upload`, the transfer that inverts the download.
void downloadVjp(core::VjpBuilder &builder, const core::VjpCall &call) {
    if (call.inputs.empty()) {
        return;
    }
    if (auto dy = builder.gradientOf(call.output)) {
        const core::vjp_node_t input[] = {*dy};
        builder.accumulateGradient(
            call.inputs[0],
            builder.addOper(builder.nodeType(*dy), "tiles:upload", input));
    }
}

// What a kernel asks the device for, so a miss can name the operator the user called and the
// graph it was given. `unit` is that graph, when the ask was about one.
struct Ask {
    const char *oper;
    std::string unit;
};

template <class F> slot_t checked(Ask ask, F &&body) {
    pollRetiredBlocks();
    try {
        return body();
    } catch (const DeviceUnavailable &e) {
        // The run named this device (`--devices`); it is missing, so the report names it rather
        // than moving the work to the host.
        core::error::throwRuntimeFault(
            core::error::RuntimeDiag::DeviceUnavailable,
            std::to_string(e.ordinal()),
            e.what());
    } catch (const UnsupportedComputation &e) {
        // A capability miss is a dispatch decision, not a fault (tiles/internal/capability.h):
        // the back end has no program for this graph, and whether a shape or the operator itself
        // is missing is what the miss says. `RuntimeError` would tell the user the runtime broke.
        // No `#on(tiles::gpu(0))` scope is claimed here: the graph may be one no tag covers, or one
        // segment of a scope the pass has cut. A scope's own promise refused while it runs is
        // `GpuScopeNoDeviceProgram`; the pass refuses one while it compiles, with the error value
        // `GpuScopeUnsupported`.
        core::error::throwRuntimeFault(
            core::error::RuntimeDiag::GraphNoDeviceProgram,
            ask.oper,
            ask.unit.empty() ? std::string("this graph") : ask.unit,
            e.what());
    } catch (const BackendUnavailable &e) {
        // Also a capability miss: this run has no device to serve the operator with. `--devices
        // cpu` says so on purpose, and a run the driver refuses says why. `DeviceUnavailable` is
        // the other shape of this: there the run named a device that must exist.
        core::error::throwRuntimeFault(
            core::error::RuntimeDiag::DeviceNotSelected, ask.oper, e.what());
    } catch (const core::error::RuntimeFault &) {
        throw;
    } catch (const std::exception &e) {
        core::error::throwRuntimeFault(
            core::error::RuntimeDiag::RuntimeError,
            std::string("tiles: ") + e.what());
    }
}
template <class F> slot_t checked(F &&body) {
    return checked(Ask{"tiles", std::string{}}, std::forward<F>(body));
}

/// A run that wanted a device and found none runs the `#on(tiles::gpu(0))` scope on the host, and
/// says so
/// (design principles 13.7): the first time, once for the process, with the reason the probe gave
/// -- no device, or a driver or NVRTC that did not load. A `--devices cpu` run selected the host on
/// purpose, so nothing fell back and nothing is said; a `--devices <ordinal>` run named a device
/// that must exist, and start-up refuses it before any graph runs.
///
/// One line for the process and not one per graph: a program with ten tagged scopes falls back ten
/// times to the same host, and ten identical lines is noise a reader learns to skip.
void warnHostFallback(const std::string &reason) {
    static std::once_flag once;
    std::call_once(once, [reason] {
        std::cerr << "warning: tiles: no device for a #on(tiles::gpu(0)) scope, so the host runs it"
                  << " (reason: " << reason << ")\n";
    });
}

/// The startup check of `--devices` (GPU plan 5.3): every ordinal the run named must be one this
/// machine has. It runs before any graph executes, whether or not the program reaches a device
/// operation, so a device that is not there is reported where it was asked for rather than at
/// the first device call or not at all. The reason names what the machine has (how many devices,
/// or why none can be asked for) and every other named ordinal that is missing.
std::optional<execute::DeviceValidationFailure> validateCudaDevices() {
    const auto &selection = execute::selectedDevices();
    if (selection.cuda.empty()) {
        // The core answers `--devices cpu` itself; this is the ordinary guard for a validator
        // that is asked without a device list.
        return std::nullopt;
    }
    const CudaDeviceAvailability devices = cudaDeviceAvailability(selection.cuda);
    if (devices.missing.empty()) {
        return std::nullopt;
    }
    std::string reason;
    if (devices.count == 0) {
        reason = devices.reason.empty() ? "this machine has no CUDA device" : devices.reason;
    } else if (devices.count == 1) {
        reason = "this machine has 1 CUDA device (ordinal 0)";
    } else {
        reason = "this machine has " + std::to_string(devices.count) +
                 " CUDA devices (ordinals 0 to " + std::to_string(devices.count - 1) + ")";
    }
    if (devices.missing.size() > 1) {
        reason += "; missing: ";
        std::string separator;
        for (const int ordinal : devices.missing) {
            reason += separator + std::to_string(ordinal);
            separator = ", ";
        }
    }
    return execute::DeviceValidationFailure{devices.missing.front(), std::move(reason)};
}

Program prepare(ArgsView &with, ArgsView &norm, Context &ctx, bool staticRegion = false) {
    // Only extraction holds GC pointers. CUDA work uses owned host snapshots and releases
    // them after execution; the cache never retains Camel objects or shape-only identities.
    core::mm::NoCollectionScope noCollection;
    auto *fn = with.get<::Function *>(0);
    std::vector<Argument> args;
    if (fn->graph()->normPorts().size() == 1) {
        args.push_back({norm.slot(0), norm.type(0)});
    } else {
        auto *tuple = norm.get<::Tuple *>(0);
        auto *type  = static_cast<TupleType *>(norm.type(0));
        for (size_t i = 0; i < type->size(); ++i)
            args.push_back({tuple->get<slot_t>(i), type->typeAt(i)});
    }
    return prepareProgram(fn, args, ctx.factsStore(), ctx, staticRegion);
}

// A scope a pass has cut is a wrapper graph: its statements are the exec calls of
// `regionSegments`, each carrying the graph of one segment. The wrapper is not a program of its
// own (an operator with context arguments has no plan), so a report operator asked about such a
// graph reports the segments: one plan each, which is the unit `tiles::compile` made.
std::string jsonString(const std::string &text) {
    std::string out = "\"";
    for (const char c : text) {
        if (c == '"' || c == '\\')
            out += '\\';
        out += c;
    }
    return out + '"';
}
std::string segmentEntry(const RegionSegment &segment, const std::string &field, Context &ctx) {
    // The plan of a type-only template: `Deferred` reading, because the values its inputs take
    // are the ones the call that runs the segment binds, and a report made before that call has
    // none. Everything else is the plan the outline generated for the segment.
    const auto &graph = *segment.graph->graph();
    const auto entry =
        "{\"call\":" + std::to_string(segment.call) + ",\"graph\":" + jsonString(graph.name());
    if (!canCompileRegionTemplate(segment.graph, ctx.factsStore()))
        return entry + ",\"specialization\":\"at_invocation\"}";
    return entry + ",\"" + field + "\":" +
           inspect(compileTypes(segment.graph, ctx.factsStore(), ctx), InputBindings::Deferred) +
           "}";
}
// What a segment report does not have: the values of the segment's inputs, which the call that
// runs it binds while the scope runs. Saying it keeps the reading from being taken for a run.
constexpr const char *unboundInputs =
    "\"inputs\":\"unbound: the call that runs a segment binds its inputs\"";
std::string segmentPlanReport(const std::vector<RegionSegment> &segments, Context &ctx) {
    std::string text = std::string("{\"schema\":1,") + unboundInputs + ",\"segments\":[";
    for (size_t i = 0; i < segments.size(); ++i)
        text += (i ? "," : "") + segmentEntry(segments[i], "plan", ctx);
    return text + "]}";
}
std::string segmentSourceReport(const std::vector<RegionSegment> &segments, Context &ctx) {
    std::string text;
    for (size_t i = 0; i < segments.size(); ++i) {
        const auto &graph = *segments[i].graph->graph();
        text += "// segment " + std::to_string(i) + ": " + graph.name() + " (call " +
                std::to_string(segments[i].call) +
                "), inputs unbound: the call that runs it binds them\n";
        if (canCompileRegionTemplate(segments[i].graph, ctx.factsStore()))
            text += compileTypes(segments[i].graph, ctx.factsStore(), ctx).source() + "\n";
        else
            text += "// CUDA source specializes from the invocation shapes\n";
    }
    return text;
}
std::string segmentBenchmarkReport(const std::vector<RegionSegment> &segments, Context &ctx) {
    // What a segment can be timed on is its plan: the values its inputs take are bound by the
    // call that runs it, while the scope runs, and a report made before that call has none. The
    // samples of a plan with no inputs would measure values nothing wrote, so they are not taken.
    std::string text = std::string("{\"schema\":1,") + unboundInputs +
                       ",\"timing\":\"not measured: the call that runs a segment binds its "
                       "inputs, and this report has none\",\"segments\":[";
    for (size_t i = 0; i < segments.size(); ++i)
        text += (i ? "," : "") + segmentEntry(segments[i], "plan", ctx);
    return text + "]}";
}
slot_t regionsKernel(ArgsView &with, ArgsView &, Context &ctx) {
    auto *fn = with.get<::Function *>(0);
    return checked(Ask{"tiles:regions", std::string(fn->graph()->name())}, [&] {
        core::mm::NoCollectionScope noCollection;
        auto text = inspectRegions(
            *fn,
            ctx.shared_from_this(),
            ctx.factsStore(),
            regionSegments(*fn->graph()));
        return td::toSlot(
            ::String::fromAt(std::source_location::current(), text, core::mm::autoSpace()));
    });
}

slot_t sourceKernel(ArgsView &with, ArgsView &norm, Context &ctx) {
    auto *fn = with.get<::Function *>(0);
    return checked(Ask{"tiles:source", std::string(fn->graph()->name())}, [&] {
        core::mm::NoCollectionScope noCollection;
        const auto segments = regionSegments(*fn->graph());
        if (!segments.empty())
            return td::toSlot(
                ::String::fromAt(
                    std::source_location::current(),
                    segmentSourceReport(segments, ctx),
                    core::mm::autoSpace()));
        auto program = prepare(with, norm, ctx);
        return td::toSlot(
            ::String::fromAt(
                std::source_location::current(),
                program.source(),
                core::mm::autoSpace()));
    });
}
slot_t inspectKernel(ArgsView &with, ArgsView &norm, Context &ctx) {
    auto *fn = with.get<::Function *>(0);
    return checked(Ask{"tiles:inspect", std::string(fn->graph()->name())}, [&] {
        core::mm::NoCollectionScope noCollection;
        const auto segments = regionSegments(*fn->graph());
        if (!segments.empty())
            return td::toSlot(
                ::String::fromAt(
                    std::source_location::current(),
                    segmentPlanReport(segments, ctx),
                    core::mm::autoSpace()));
        return td::toSlot(
            ::String::fromAt(
                std::source_location::current(),
                inspect(prepare(with, norm, ctx)),
                core::mm::autoSpace()));
    });
}
slot_t benchmarkKernel(ArgsView &with, ArgsView &norm, Context &ctx) {
    auto *fn = with.get<::Function *>(0);
    return checked(Ask{"tiles:benchmark", std::string(fn->graph()->name())}, [&] {
        core::mm::NoCollectionScope noCollection;
        const auto segments = regionSegments(*fn->graph());
        if (!segments.empty())
            return td::toSlot(
                ::String::fromAt(
                    std::source_location::current(),
                    segmentBenchmarkReport(segments, ctx),
                    core::mm::autoSpace()));
        return td::toSlot(
            ::String::fromAt(
                std::source_location::current(),
                benchmark(std::make_shared<const Program>(prepare(with, norm, ctx))),
                core::mm::autoSpace()));
    });
}
slot_t runPrepared(ArgsView &with, std::shared_ptr<const Program> program) {
    auto data = execute(program);
    // Prevent collection of partially assembled aggregates while allocating leaves.
    core::mm::NoCollectionScope noCollection;
    size_t leaf = 0, offset = 0;
    struct Rebuilt {
        slot_t value;
        bool owned;
    };
    auto rebuild = [&](auto &&self, Type *type) -> Rebuilt {
        if (deviceScalarDType(type) || deviceArrayType(type)) {
            const auto &output = program->nodes.at(program->outputs.at(leaf++));
            const size_t width = bytes(output);
            if (width > data.size() - offset)
                throw std::runtime_error("device result payload is incomplete");
            const auto value = hostLeafValue(
                type,
                output.shape,
                output.dtype,
                std::span(data).subspan(offset, width));
            offset += width;
            return {value, deviceArrayType(type)};
        }
        if (type->code() == TypeCode::Tuple) {
            auto *types = static_cast<TupleType *>(type);
            auto *tuple = ::Tuple::createAt(
                std::source_location::current(),
                types->size(),
                core::mm::autoSpace());
            for (size_t i = 0; i < types->size(); ++i) {
                const auto child = self(self, types->typeAt(i));
                tuple->set(i, child.value, types);
                if (child.owned) {
                    if (auto *object = td::fromSlot<td::Object *>(child.value);
                        object != nullptr && object->isCountedAllocation())
                        object->releaseCount();
                }
            }
            return {td::toSlot(tuple), true};
        }
        auto *types  = static_cast<StructType *>(type);
        auto *object = ::Struct::createAt(
            std::source_location::current(),
            types->size(),
            core::mm::autoSpace());
        for (size_t i = 0; i < types->size(); ++i) {
            const auto child = self(self, types->typeAt(i));
            object->set(i, child.value, types);
            if (child.owned) {
                if (auto *object = td::fromSlot<td::Object *>(child.value);
                    object != nullptr && object->isCountedAllocation())
                    object->releaseCount();
            }
        }
        return {td::toSlot(object), true};
    };
    const auto result =
        rebuild(rebuild, static_cast<FunctionType *>(with.type(0))->exitType()).value;
    if (leaf != program->outputs.size() || offset != data.size())
        throw std::runtime_error("device result payload disagrees with the result type");
    return result;
}
slot_t runCompiledKernel(ArgsView &with, ArgsView &norm, Context &ctx) {
    auto *fn = with.get<::Function *>(0);
    return checked(Ask{"tiles:run_compiled", std::string(fn->graph()->name())}, [&] {
        return runPrepared(with, std::make_shared<const Program>(prepare(with, norm, ctx, true)));
    });
}
slot_t availableKernel(ArgsView &, ArgsView &, Context &) {
    // checked, so that a device the run named and that is missing is a diagnostic rather than
    // "no device here": `available()` answers a capability question, not a configuration one.
    return checked([] { return td::toSlot(available()); });
}
std::vector<size_t> inputExports(ArgsView &with) {
    if (with.size() == 1)
        return {};
    const auto *indices = with.get<::Tuple *>(1);
    std::vector<size_t> result;
    result.reserve(indices->size());
    for (size_t i = 0; i < indices->size(); ++i)
        result.push_back(static_cast<size_t>(indices->get<int64_t>(i)));
    return result;
}

slot_t wrapInputExports(
    ArgsView &with, ArgsView &norm, slot_t original, std::span<const size_t> ordinals,
    std::span<const std::shared_ptr<DeviceValue>> placed = {}) {
    if (ordinals.empty())
        return original;
    core::mm::NoCollectionScope noCollection;
    auto *type = static_cast<TupleType *>(with.resultType());
    auto *out =
        ::Tuple::createAt(std::source_location::current(), type->size(), core::mm::autoSpace());
    out->set(0, original, type);
    if (type->typeAt(0)->isGCTraced()) {
        if (auto *object = td::fromSlot<td::Object *>(original);
            object != nullptr && object->isCountedAllocation())
            object->releaseCount();
    }
    for (size_t i = 0; i < ordinals.size(); ++i) {
        const bool ownedSlot = !placed.empty() && placed[i] != nullptr;
        const auto slot = ownedSlot ? residentArrayValue(type->typeAt(i + 1), placed[i])
                                    : (with.get<::Function *>(0)->graph()->normPorts().size() == 1
                                           ? norm.slot(0)
                                           : norm.get<::Tuple *>(0)->get<slot_t>(ordinals[i]));
        out->set(i + 1, slot, type);
        if (ownedSlot && type->typeAt(i + 1)->isGCTraced()) {
            if (auto *object = td::fromSlot<td::Object *>(slot);
                object != nullptr && object->isCountedAllocation())
                object->releaseCount();
        }
    }
    return td::toSlot(out);
}

slot_t runResidentPrepared(
    ArgsView &with, std::shared_ptr<const Program> program, bool queueRegion = false,
    bool blocks = false, ArgsView *norm = nullptr, std::span<const size_t> exports = {},
    bool hostResult = false) {
    return checked([&] {
        std::vector<size_t> inputs;
        for (const auto ordinal : exports) {
            if (program->parameterInputCounts.at(ordinal) != 1) {
                inputs.push_back(SIZE_MAX);
                continue;
            }
            size_t offset = 0;
            for (size_t i = 0; i < ordinal; ++i)
                offset += program->parameterInputCounts[i];
            inputs.push_back(program->parameterInputs.at(offset));
        }
        auto values = queueRegion ? executeRegionResident(std::move(program), inputs)
                                  : executeResident(std::move(program));
        core::mm::NoCollectionScope noCollection;
        auto *exitType   = static_cast<FunctionType *>(with.type(0))->exitType();
        auto *resultType =
            hostResult ? exitType : (blocks ? blockResidentType(exitType) : residentType(exitType));
        size_t leaf      = 0;
        std::unordered_map<const DeviceValue *, slot_t> arrays;
        struct Rebuilt {
            slot_t value;
            bool owned;
        };
        auto rebuild = [&](auto &&self, Type *type) -> Rebuilt {
            if (asDeviceType(type))
                return {wrapDevice(values.at(leaf++)), true};
            if ((blocks || hostResult) && deviceArrayType(type)) {
                const auto &value = values.at(leaf++);
                if (const auto found = arrays.find(value.get()); found != arrays.end())
                    return {found->second, false};
                const auto array = residentArrayValue(type, value);
                arrays.emplace(value.get(), array);
                return {array, true};
            }
            if (hostResult && deviceScalarDType(type)) {
                const auto &value = values.at(leaf++);
                const auto data   = downloadValue(*value);
                return {hostLeafValue(type, value->shape, value->dtype, data), false};
            }
            if (type->code() == TypeCode::Tuple) {
                auto *types = static_cast<TupleType *>(type);
                auto *out   = ::Tuple::createAt(
                    std::source_location::current(),
                    types->size(),
                    core::mm::autoSpace());
                for (size_t i = 0; i < types->size(); ++i) {
                    const auto child = self(self, types->typeAt(i));
                    out->set(i, child.value, types);
                    if (child.owned) {
                        if (auto *object = td::fromSlot<td::Object *>(child.value);
                            object != nullptr && object->isCountedAllocation())
                            object->releaseCount();
                    }
                }
                return {td::toSlot(out), true};
            }
            auto *types = static_cast<StructType *>(type);
            auto *out   = ::Struct::createAt(
                std::source_location::current(),
                types->size(),
                core::mm::autoSpace());
            for (size_t i = 0; i < types->size(); ++i) {
                const auto child = self(self, types->typeAt(i));
                out->set(i, child.value, types);
                if (child.owned) {
                    if (auto *object = td::fromSlot<td::Object *>(child.value);
                        object != nullptr && object->isCountedAllocation())
                        object->releaseCount();
                }
            }
            return {td::toSlot(out), true};
        };
        const auto original = rebuild(rebuild, resultType).value;
        return exports.empty()
                   ? original
                   : wrapInputExports(
                         with,
                         *norm,
                         original,
                         exports,
                         std::span<const std::shared_ptr<DeviceValue>>(values).subspan(leaf));
    });
}
slot_t runCompiledDeviceKernel(ArgsView &with, ArgsView &norm, Context &ctx) {
    std::shared_ptr<const Program> program;
    auto *fn = with.get<::Function *>(0);
    checked(Ask{"tiles:run_compiled_device", std::string(fn->graph()->name())}, [&] {
        program = std::make_shared<const Program>(prepare(with, norm, ctx, true));
        return slot_t{};
    });
    return runResidentPrepared(with, std::move(program));
}
/// A transfer operator reads its input as a borrowed argument and answers an owned value. A
/// transfer that hands the input's object through unchanged (a host leaf with nothing to move, or
/// a host-only run) has taken no reference for that answer, so the operator takes one here.
slot_t retainEchoedValue(Type *type, slot_t input, slot_t output) {
    if (output == input && type != nullptr && type->isGCTraced()) {
        if (auto *object = td::fromSlot<td::Object *>(output))
            object->retainCount();
    }
    return output;
}
slot_t uploadKernel(ArgsView &, ArgsView &norm, Context &) {
    return checked(
        [&] { return retainEchoedValue(norm.type(0), norm.slot(0), transferTree(norm, true)); });
}
slot_t downloadKernel(ArgsView &, ArgsView &norm, Context &) {
    return checked(
        [&] { return retainEchoedValue(norm.type(0), norm.slot(0), transferTree(norm, false)); });
}
// The public `upload` and `download` are value-identical (`T => T`): a data block moves between
// the host and the device, or stays where it is. Without a device there is nothing to move, so
// they hand the value back unchanged; the internal block/retain operators keep the resident form.
slot_t uploadHostKernel(ArgsView &, ArgsView &norm, Context &) {
    const auto input = norm.slot(0);
    if (selectedHostOnly() || !available())
        return retainEchoedValue(norm.type(0), input, input);
    return checked(
        [&] { return retainEchoedValue(norm.type(0), input, transferHostTree(norm, true)); });
}
slot_t downloadHostKernel(ArgsView &, ArgsView &norm, Context &) {
    const auto input = norm.slot(0);
    if (selectedHostOnly() || !available())
        return retainEchoedValue(norm.type(0), input, input);
    return checked(
        [&] { return retainEchoedValue(norm.type(0), input, transferHostTree(norm, false)); });
}
slot_t downloadBlockKernel(ArgsView &, ArgsView &norm, Context &) {
    const auto input = norm.slot(0);
    return checked([&] {
        return retainEchoedValue(
            norm.type(0),
            input,
            transferBlockTree(norm.type(0), input, false, false));
    });
}
// Called only while collection is inhibited; aggregates are rebuilt with exact types.
slot_t hostResidentValue(Type *hostType, slot_t value, bool retain) {
    if (hostType->code() == TypeCode::Tuple || hostType->code() == TypeCode::Struct) {
        const bool tuple   = hostType->code() == TypeCode::Tuple;
        const size_t count = tuple ? static_cast<TupleType *>(hostType)->size()
                                   : static_cast<StructType *>(hostType)->size();
        auto *outType      = retain ? residentType(hostType) : hostType;
        if (tuple) {
            auto *input  = td::fromSlot<::Tuple *>(value);
            auto *output =
                ::Tuple::createAt(std::source_location::current(), count, core::mm::autoSpace());
            auto *fields = static_cast<TupleType *>(hostType);
            for (size_t i = 0; i < count; ++i) {
                const slot_t child =
                    hostResidentValue(fields->typeAt(i), input->get<slot_t>(i), retain);
                output->set(i, child, static_cast<TupleType *>(outType));
                if (fields->typeAt(i)->isGCTraced()) {
                    if (auto *object = td::fromSlot<td::Object *>(child);
                        object != nullptr && object->isCountedAllocation())
                        object->releaseCount();
                }
            }
            return td::toSlot(output);
        }
        auto *input  = td::fromSlot<::Struct *>(value);
        auto *output =
            ::Struct::createAt(std::source_location::current(), count, core::mm::autoSpace());
        auto *fields = static_cast<StructType *>(hostType);
        for (size_t i = 0; i < count; ++i) {
            const slot_t child =
                hostResidentValue(fields->typeAt(i), input->get<slot_t>(i), retain);
            output->set(i, child, static_cast<StructType *>(outType));
            if (fields->typeAt(i)->isGCTraced()) {
                if (auto *object = td::fromSlot<td::Object *>(child);
                    object != nullptr && object->isCountedAllocation())
                    object->releaseCount();
            }
        }
        return td::toSlot(output);
    }
    if (retain) {
        auto host = snapshotHostLeaf(hostType, value, "tiles:retain_host");
        return wrapDevice(
            retainHostBytes(std::move(host.shape), host.dtype, std::move(host.bytes)));
    }
    auto *wrapper       = td::fromSlot<td::ForeignResourceObject *>(value);
    const auto resident = *wrapper->resourceAs<std::shared_ptr<DeviceValue>>();
    const auto data     = downloadValue(*resident);
    return hostLeafValue(hostType, resident->shape, resident->dtype, data);
}
slot_t retainHostKernel(ArgsView &, ArgsView &norm, Context &) {
    return checked([&] {
        core::mm::NoCollectionScope noCollection;
        return hostResidentValue(norm.type(0), norm.slot(0), true);
    });
}
struct HostArgument {
    slot_t value;
    bool owned;
};

/// Whether any leaf of `value` has to be turned into a host value. An ordinary host argument (the
/// common case) is passed through as the caller's own slot; only a resident or device-block leaf is
/// downloaded, and only the aggregates on a path to one are rebuilt.
bool needsHostConversion(Type *hostType, Type *givenType, slot_t value, bool passBlocks) {
    if (asDeviceType(givenType))
        return true;
    if (hostType->code() == TypeCode::Tuple && givenType->code() == TypeCode::Tuple) {
        auto *host  = static_cast<TupleType *>(hostType);
        auto *given = static_cast<TupleType *>(givenType);
        auto *input = td::fromSlot<::Tuple *>(value);
        if (input == nullptr || host->size() != given->size())
            return true;
        for (size_t i = 0; i < host->size(); ++i) {
            if (needsHostConversion(
                    host->typeAt(i),
                    given->typeAt(i),
                    input->get<slot_t>(i),
                    passBlocks))
                return true;
        }
        return false;
    }
    if (hostType->code() == TypeCode::Struct && givenType->code() == TypeCode::Struct) {
        auto *host  = static_cast<StructType *>(hostType);
        auto *given = static_cast<StructType *>(givenType);
        auto *input = td::fromSlot<::Struct *>(value);
        if (input == nullptr || host->size() != given->size())
            return true;
        for (size_t i = 0; i < host->size(); ++i) {
            if (needsHostConversion(
                    host->typeAt(i),
                    given->typeAt(i),
                    input->get<slot_t>(i),
                    passBlocks))
                return true;
        }
        return false;
    }
    if (!passBlocks && deviceArrayType(givenType)) {
        auto *array = td::fromSlot<Array *>(value);
        return array && array->block() &&
               array->block()->device().device_type != core::array::kDLCPU;
    }
    return false;
}

// One argument of a resident execution call, as the host value the callee takes: a leaf that
// arrived resident is downloaded, an ordinary host leaf is passed through. `run_host_resident`
// and `run_preferred_resident` take either form — the region pass hands them resident inputs,
// while a direct call usually has host arguments — and both declare the host aggregate as their
// ordinary parameter.
HostArgument hostArgument(Type *hostType, Type *givenType, slot_t value, bool passBlocks) {
    if (!needsHostConversion(hostType, givenType, value, passBlocks))
        return {value, false};
    if (asDeviceType(givenType))
        return {hostResidentValue(hostType, value, false), hostType->isGCTraced()};
    if (hostType->code() == TypeCode::Tuple) {
        auto *host  = static_cast<TupleType *>(hostType);
        auto *given = static_cast<TupleType *>(givenType);
        auto *input = td::fromSlot<::Tuple *>(value);
        auto *out =
            ::Tuple::createAt(std::source_location::current(), host->size(), core::mm::autoSpace());
        for (size_t i = 0; i < host->size(); ++i) {
            const auto child =
                hostArgument(host->typeAt(i), given->typeAt(i), input->get<slot_t>(i), passBlocks);
            out->set(i, child.value, host);
            if (child.owned) {
                if (auto *object = td::fromSlot<td::Object *>(child.value);
                    object != nullptr && object->isCountedAllocation())
                    object->releaseCount();
            }
        }
        return {td::toSlot(out), true};
    }
    if (hostType->code() == TypeCode::Struct) {
        auto *host  = static_cast<StructType *>(hostType);
        auto *given = static_cast<StructType *>(givenType);
        auto *input = td::fromSlot<::Struct *>(value);
        auto *out   = ::Struct::createAt(
            std::source_location::current(),
            host->size(),
            core::mm::autoSpace());
        for (size_t i = 0; i < host->size(); ++i) {
            const auto child =
                hostArgument(host->typeAt(i), given->typeAt(i), input->get<slot_t>(i), passBlocks);
            out->set(i, child.value, host);
            if (child.owned) {
                if (auto *object = td::fromSlot<td::Object *>(child.value);
                    object != nullptr && object->isCountedAllocation())
                    object->releaseCount();
            }
        }
        return {td::toSlot(out), true};
    }
    if (!passBlocks && deviceArrayType(givenType)) {
        auto *array = td::fromSlot<Array *>(value);
        if (array && array->block() && array->block()->device().device_type != core::array::kDLCPU)
            // The public transfer surface is ordinary values whose array leaves may carry a
            // device block. A host fallback reads the elements on the host, so the block is
            // downloaded here rather than refused.
            return {transferBlockTree(hostType, value, false, true), hostType->isGCTraced()};
        if (array)
            array->requireHostElements("tiles CPU fallback");
    }
    return {value, false};
}
slot_t invokeResidentWrapper(
    ArgsView &with, ArgsView &norm, Context &ctx, bool device, bool blocks = false,
    bool hostResult = false) {
    auto *type = static_cast<FunctionType *>(with.type(0));
    std::vector<slot_t> arguments;
    checked([&] {
        core::mm::NoCollectionScope noCollection;
        type_vec_t fields;
        for (size_t i = 0; i < type->normTypesCount(); ++i)
            fields.push_back(type->normTypeAt(i));
        const auto addArgument = [&](Type *hostType, const HostArgument &host) {
            arguments.push_back(host.value);
            // The callee's formal owns the reference it starts with; a borrowed argument is the
            // caller's, so take the reference the callee receives. A converted argument is fresh
            // here and its reference is the one handed over.
            if (!host.owned && hostType->isGCTraced()) {
                if (auto *object = td::fromSlot<td::Object *>(host.value))
                    object->retainCount();
            }
        };
        if (fields.size() == 1) {
            const auto host = hostArgument(fields[0], norm.type(0), norm.slot(0), device);
            addArgument(fields[0], host);
        } else {
            auto *packed = norm.get<::Tuple *>(0);
            auto *given  = static_cast<TupleType *>(norm.type(0));
            for (size_t i = 0; i < fields.size(); ++i) {
                const auto host =
                    hostArgument(fields[i], given->typeAt(i), packed->get<slot_t>(i), device);
                addArgument(fields[i], host);
            }
        }
        return slot_t{};
    });
    // The callee adopts the arguments (`bindMarkedFunctionFrame` sets the formal slots) and its
    // plan gives their references back, so no reference taken for the call is released here. The
    // callee's answer carries a reference of its own: a transfer that answers a different object
    // has given that reference back, while one that hands the answer through unchanged passes the
    // same reference to this call's answer.
    const auto result = execute::invokeFunction(ctx, with.get<::Function *>(0), {}, arguments);
    return checked([&] {
        slot_t answer = NullSlot;
        if (blocks)
            answer = transferBlockTree(type->exitType(), result, true, device);
        else if (hostResult)
            answer = device ? transferHostResultTree(type->exitType(), result, true) : result;
        else if (device)
            answer = transferTree(type->exitType(), result, true);
        else {
            core::mm::NoCollectionScope noCollection;
            answer = hostResidentValue(type->exitType(), result, true);
        }
        auto *exitType = type->exitType();
        if (answer != result && exitType != nullptr && exitType->isGCTraced()) {
            if (auto *object = td::fromSlot<td::Object *>(result))
                object->releaseCount();
        }
        return answer;
    });
}
slot_t runHostResidentKernel(ArgsView &with, ArgsView &norm, Context &ctx) {
    return invokeResidentWrapper(with, norm, ctx, false);
}
slot_t retainPreferred(ArgsView &with, ArgsView &norm, Context &ctx, bool blocks) {
    const auto ordinal = configuredCudaOrdinal();
    std::string probeMiss;
    const bool gpu = checked([&] {
        if (!ordinal)
            return false;
        try {
            (void)deviceInfo();
            return true;
        } catch (const BackendUnavailable &e) {
            probeMiss = e.what();
            return false;
        }
    });
    if (blocks) {
        const auto input = norm.slot(0);
        return checked([&] {
            return retainEchoedValue(
                norm.type(0),
                input,
                transferBlockTree(norm.type(0), input, true, gpu));
        });
    }
    return gpu ? uploadKernel(with, norm, ctx) : retainHostKernel(with, norm, ctx);
}
slot_t retainPreferredKernel(ArgsView &with, ArgsView &norm, Context &ctx) {
    return retainPreferred(with, norm, ctx, false);
}
slot_t retainBlockKernel(ArgsView &with, ArgsView &norm, Context &ctx) {
    return retainPreferred(with, norm, ctx, true);
}
slot_t runPreferredResident(
    ArgsView &with, ArgsView &norm, Context &ctx, bool blocks, bool hostResult = false) {
    const auto exports = blocks ? inputExports(with) : std::vector<size_t>{};
    std::shared_ptr<Program> program;
    std::string refusalOper, refusalDetail;
    bool refusalShape = false;
    bool runtimeShape = false;
    // Whether the run has a device at all. A run without one is not a missing program: the host
    // runs the program, and `--devices cpu` names that on purpose.
    const auto ordinal = configuredCudaOrdinal();
    std::string probeMiss;
    const bool device = checked([&] {
        if (!ordinal)
            return false;
        try {
            (void)deviceInfo();
            return true;
        } catch (const BackendUnavailable &e) {
            probeMiss = e.what();
            return false;
        }
    });
    if (blocks && with.size() == 1 && execute::selectedDevices().cpu) {
        auto *fn   = with.get<::Function *>(0);
        auto *type = static_cast<FunctionType *>(with.type(0))->exitType();
        if (deviceArrayType(type) && isQueuedRegion(fn, ctx.factsStore()) &&
            canCompileRegionTemplate(fn, ctx.factsStore())) {
            std::string reason;
            std::optional<kernel::HostResult> result;
            checked([&] {
                std::shared_ptr<const kernel::HostKernel> image;
                std::optional<Program> bound;
                try {
                    core::mm::NoCollectionScope noCollection;
                    image = kernel::hostExecutable(fn, ctx.factsStore(), ctx, reason);
                    if (image)
                        bound = prepare(with, norm, ctx, true);
                } catch (const UnsupportedComputation &miss) {
                    reason = miss.what();
                }
                if (bound)
                    result = kernel::executeHostProgram(*image, *bound, reason);
                return slot_t{};
            });
            if (result) {
                if (core::traceEnabled(core::TraceArea::Plan))
                    core::trace(core::TraceArea::Plan)
                        << "TILES_HOST_KERNEL implementation=x64_sse_f32_add native_stores="
                        << result->stores << '\n';
                core::mm::NoCollectionScope noCollection;
                return hostLeafValue(type, result->shape, result->dtype, result->bytes);
            }
            if (core::traceEnabled(core::TraceArea::Plan))
                core::trace(core::TraceArea::Plan) << "TILES_HOST_FALLBACK " << reason << '\n';
        }
    }
    if (device) {
        auto *segment = with.get<::Function *>(0);
        // The pass already selected and ordered the device regions. Calling this
        // wrapper runs those required submissions and their explicit host code.
        // Recompiling the wrapper would mistake the generated exec for a kernel.
        if (!isQueuedRegion(segment, ctx.factsStore())) {
            const auto regions = regionSegments(*segment->graph());
            if (std::ranges::any_of(regions, [&](const RegionSegment &region) {
                    return isQueuedRegion(region.graph, ctx.factsStore());
                }))
                return wrapInputExports(
                    with,
                    norm,
                    invokeResidentWrapper(with, norm, ctx, true, blocks, hostResult),
                    exports);
        }
        checked(Ask{"tiles:run_preferred_resident", std::string(segment->graph()->name())}, [&] {
            if (canCompileRegionTemplate(segment, ctx.factsStore())) {
                try {
                    program = std::make_shared<Program>(prepare(with, norm, ctx, true));
                    return slot_t{};
                } catch (const UnsupportedComputation &) {
                    // A direct call can still specialize from values used as attributes.
                }
            }
            try {
                program = std::make_shared<Program>(prepare(with, norm, ctx));
            } catch (const UnsupportedComputation &e) {
                refusalOper   = e.oper();
                refusalDetail = e.what();
                refusalShape  = e.reason() == UnsupportedComputation::Reason::Shape;
                runtimeShape  = e.reason() == UnsupportedComputation::Reason::RuntimeShape;
            }
            return slot_t{};
        });
    }
    if (!program) {
        // A `#on(tiles::gpu(0))` graph is a device unit (GPU design 2.3): a run that cannot make
        // its device program must report it, not replay the graph on the host (GPU design 6.1).
        // Outside a
        // `#on(tiles::gpu(0))` scope the host is this operator's own contract — the device when it
        // can serve the graph, the host otherwise — and stays.
        auto *fn = with.get<::Function *>(0);
        // The first scope of a run that wanted a device and found none: the host runs it, and the
        // run says so once (design principles 13.7). Reaching this call is what says the scope is
        // there -- the pass writes it in place of a `#on(tiles::gpu(0))` scope and leaves an
        // untagged program alone. `--devices cpu` chose the host and never needs the warning.
        if (!device && ordinal)
            warnHostFallback(probeMiss);
        if (device && !runtimeShape &&
            bodyPlacementOf(fn->graph()->view()).placement == Placement::GpuRequired) {
            // A refusal with no operator names the class the compiler could not build, which is
            // always about the use's shapes or types; one with an operator says which one.
            const bool shape = refusalOper.empty() || refusalShape;
            const std::string who =
                refusalOper.empty() ? std::string(fn->graph()->name()) : refusalOper;
            core::error::throwRuntimeFault(
                core::error::RuntimeDiag::GpuScopeNoDeviceProgram,
                std::string(fn->graph()->name()),
                // The message takes the whole predicate, as the compile-time report does.
                "operator '" + who + "' has no device program",
                std::string(
                    shape ? "no device program for this shape"
                          : "no device program for this operator") +
                    ": " + refusalDetail);
        }
        return wrapInputExports(
            with,
            norm,
            invokeResidentWrapper(with, norm, ctx, false, blocks, hostResult),
            exports);
    }
    // Selection is complete before transfers. Transfer/compile/launch faults
    // propagate; none trigger replay of the graph on another target.
    checked([&] {
        std::unordered_map<const DeviceValue *, std::shared_ptr<const DeviceValue>> placed;
        for (auto &node : program->nodes)
            if (node.resident) {
                const auto *key = node.resident.get();
                auto found      = placed.find(key);
                if (found == placed.end())
                    found = placed.emplace(key, placeOnDevice(node.resident)).first;
                node.resident = found->second;
            }
        return slot_t{};
    });
    return runResidentPrepared(
        with,
        std::move(program),
        isQueuedRegion(with.get<::Function *>(0), ctx.factsStore()),
        blocks,
        &norm,
        exports,
        !blocks && hostResult);
}
slot_t runPreferredResidentKernel(ArgsView &with, ArgsView &norm, Context &ctx) {
    return runPreferredResident(with, norm, ctx, false);
}
// The public `run_preferred_resident` gives its result as ordinary values; the internal region
// runners (`run_preferred_resident` on a test pass and `exec_block`) keep the resident form.
slot_t runPreferredHostKernel(ArgsView &with, ArgsView &norm, Context &ctx) {
    return runPreferredResident(with, norm, ctx, false, true);
}
slot_t runBlockKernel(ArgsView &with, ArgsView &norm, Context &ctx) {
    return runPreferredResident(with, norm, ctx, true);
}
slot_t driverInfo(std::string (*read)(), const char *uri) {
    // The declaration is `() => string!`, so what the call answers is a value of the tagged form:
    // the description goes in the value half of the two-field tuple (
    // docs/design/evaluation/errors.cn.md 2). A bare string slot would answer a value whose first
    // word is read as the tag, which is neither "a value" nor "failed".
    static const TupleType *resultType = TupleType::fallible(Type::String());
    try {
        return td::makeOkAt(
            std::source_location::current(),
            td::toSlot(
                ::String::fromAt(std::source_location::current(), read(), core::mm::autoSpace())),
            resultType);
    } catch (const BackendUnavailable &e) {
        // This build or this machine having no device is not a broken run: the call answers an
        // error value of kind `DeviceUnavailable` and the caller decides how to report it. An
        // ordinal the run named with `--devices` and that is not there is the other shape of
        // this: it is refused at start-up, before any graph runs, and stays a fault.
        return td::makeErrorAt(std::source_location::current(), "DeviceUnavailable", e.what(), uri);
    }
}
slot_t deviceKernel(ArgsView &, ArgsView &, Context &) {
    return driverInfo(deviceInfo, "<tiles::device>");
}
slot_t memoryStatsKernel(ArgsView &, ArgsView &, Context &) {
    return driverInfo(memoryStats, "<tiles::memory_stats>");
}
slot_t synchronizeKernel(ArgsView &, ArgsView &, Context &) {
    return checked(Ask{"tiles:synchronize", {}}, [] {
        synchronizeDevice();
        return NullSlot;
    });
}

bool supportedLeaves(Type *type) {
    return !core::type::tree::firstRejectedLeaf(type, [](Type *leaf) {
        return deviceScalarDType(leaf) || deviceArrayType(leaf);
    });
}
// Placement changes storage, not the computation function's tensor signature.
bool acceptsInput(Type *expected, Type *actual) {
    if (const auto *device = asDeviceType(actual))
        return expected->assignableFrom(device->hostType());
    if (actual->code() == TypeCode::Tuple && expected->code() == TypeCode::Tuple) {
        auto *a = static_cast<TupleType *>(actual);
        auto *e = static_cast<TupleType *>(expected);
        if (a->size() != e->size())
            return false;
        for (size_t i = 0; i < a->size(); ++i)
            if (!acceptsInput(e->typeAt(i), a->typeAt(i)))
                return false;
        return true;
    }
    if (actual->code() == TypeCode::Struct && expected->code() == TypeCode::Struct) {
        auto *a = static_cast<StructType *>(actual);
        auto *e = static_cast<StructType *>(expected);
        if (a->size() != e->size())
            return false;
        for (size_t i = 0; i < a->size(); ++i)
            if (a->fieldName(i) != e->fieldName(i) || !acceptsInput(e->typeAt(i), a->typeAt(i)))
                return false;
        return true;
    }
    return supportedLeaves(actual) && expected->assignableFrom(actual);
}
std::optional<Type *> resolve(const type_vec_t &with, const type_vec_t &norm, bool source) {
    if (with.size() != 1 || norm.size() != 1 || with[0]->code() != TypeCode::Function)
        return std::nullopt;
    const auto *fn = static_cast<FunctionType *>(with[0]);
    if (!supportedLeaves(fn->exitType()) || fn->normTypesCount() == 0)
        return std::nullopt;
    type_vec_t args;
    if (fn->normTypesCount() == 1)
        args = {norm[0]};
    else if (norm[0]->code() == TypeCode::Tuple) {
        auto *tuple = static_cast<TupleType *>(norm[0]);
        for (size_t i = 0; i < tuple->size(); ++i)
            args.push_back(tuple->typeAt(i));
    }
    if (args.size() != fn->normTypesCount())
        return std::nullopt;
    for (size_t i = 0; i < args.size(); ++i) {
        if (fn->normIsVarAt(i) || !acceptsInput(fn->normTypeAt(i), args[i]))
            return std::nullopt;
    }
    return source ? Type::String() : fn->exitType();
}

// The operator groups whose signature the module computes from an argument; a declaration cannot
// write any of them (standard library conventions 1-2). `upload` and `download` map
// every leaf of their argument into or out of its resident form; the resident/query groups
// take the function's parameter list as their ordinary parameter; `regions` accepts any function
// value. `stdlib/signatures/tiles.cml` records their reference entries, and the two fixed
// signatures (`available`, `device`) are declared in `stdlib/tiles.cml`, so no group here is a
// declaration's duplicate.
const std::vector<oper_group_ptr_t> &getOperatorGroups() {
    static const std::vector<oper_group_ptr_t> groups{
        OperatorGroup::create(
            "upload",
            {{"tiles:upload",
              DynamicFuncTypeResolver::create(
                  {{0, {}}, {1, {false}}},
                  "(T: f32, i64 or bool array, supported scalar, struct or tuple) => T",
                  [](const type_vec_t &with, const type_vec_t &norm) -> std::optional<Type *> {
                      if (!with.empty() || norm.size() != 1)
                          return std::nullopt;
                      auto *result = transferTreeType(norm[0], true);
                      return result ? std::optional<Type *>(norm[0]) : std::nullopt;
                  })}}),
        OperatorGroup::create(
            "download",
            {{"tiles:download",
              DynamicFuncTypeResolver::create(
                  {{0, {}}, {1, {false}}},
                  "T => T",
                  [](const type_vec_t &with, const type_vec_t &norm) -> std::optional<Type *> {
                      if (!with.empty() || norm.size() != 1)
                          return std::nullopt;
                      return std::optional<Type *>(norm[0]);
                  })}}),
        OperatorGroup::create(
            "run_preferred_resident",
            {{"tiles:run_preferred_resident",
              DynamicFuncTypeResolver::create(
                  {{1, {false}}, {1, {false}}},
                  "<fn: (...) => NumericAggregate>(inputs: NumericAggregate) => NumericAggregate",
                  [](const type_vec_t &with, const type_vec_t &norm) -> std::optional<Type *> {
                      return resolve(with, norm, false);
                  })}}),
        OperatorGroup::create(
            "source",
            {{"tiles:source",
              DynamicFuncTypeResolver::create(
                  {{1, {false}}, {1, {false}}},
                  "<fn: (...) => NumericAggregate>(inputs: NumericAggregate) => string",
                  [](const type_vec_t &with, const type_vec_t &norm) -> std::optional<Type *> {
                      return resolve(with, norm, true);
                  })}}),
        OperatorGroup::create(
            "inspect",
            {{"tiles:inspect",
              DynamicFuncTypeResolver::create(
                  {{1, {false}}, {1, {false}}},
                  "<fn: (...) => NumericAggregate>(inputs: NumericAggregate) => string",
                  [](const type_vec_t &with, const type_vec_t &norm) -> std::optional<Type *> {
                      return resolve(with, norm, true);
                  })}}),
        OperatorGroup::create(
            "benchmark",
            {{"tiles:benchmark",
              DynamicFuncTypeResolver::create(
                  {{1, {false}}, {1, {false}}},
                  "<fn: (...) => NumericAggregate>(inputs: NumericAggregate) => string",
                  [](const type_vec_t &with, const type_vec_t &norm) -> std::optional<Type *> {
                      return resolve(with, norm, true);
                  })}}),
        OperatorGroup::create(
            "regions",
            {{"tiles:regions",
              DynamicFuncTypeResolver::create(
                  {{1, {false}}, {0, {}}},
                  "<fn: Function>() => string",
                  [](const type_vec_t &with, const type_vec_t &norm) -> std::optional<Type *> {
                      if (with.size() != 1 || !norm.empty() ||
                          with[0]->code() != TypeCode::Function)
                          return std::nullopt;
                      return Type::String();
                  })}})};
    return groups;
}

class TilesModule final : public BuiltinModule {
  public:
    explicit TilesModule(context_ptr_t ctx) : BuiltinModule("tiles", ctx) {
        tensor::ops::registerTensorOps();
        registerRegionPass(
            {&retainBlockKernel,
             &runBlockKernel,
             &downloadBlockKernel,
             "tiles:retain_block",
             "tiles:exec_block",
             "tiles:download_block",
             true});
        // The operator surface of a program, grouped by what the device can run: the reading the
        // support surface's gap list is measured with.
        registerCensusPass();
        registerRegionTestOperators();
        // The internal resident form (`DeviceType`) is not a name a program can write: placement is
        // a property of a data block, not a type in a signature (design principles 13.6). The
        // resident form stays internal until the value-representation card removes it.
        // `#on(tiles::gpu(0))` is a standard tag of the core (design principles 13.7);
        // `tiles::compile` reads it and refuses a scope the device cannot run (GPU design 6.1).
        // `available` and `device` are declared in stdlib/tiles.cml: their
        // signatures are fixed, so the declaration is their one source and C++ exports no group
        // for them. The seven groups behind `getOperatorGroups()` compute their signature from an
        // argument and remain the module's own; the reference entries are in
        // stdlib/signatures/tiles.cml.
        for (const auto &group : getOperatorGroups())
            exportEntity(group->name(), group);
    }
    bool load() override {
        if (loaded_)
            return true;
        // The one device probe of the process, reported here because the device sources are
        // built without libcamel as well (see capability.h). `gpu_probe.once_per_process`
        // (test/plans/feat/modules/tiles.plan.toml) counts this line: however many calls
        // prefer a device, there must be one.
        deviceProbeStarted = [] {
            CAMEL_LOG_INFO_S("tiles", "probe: constructing the CUDA backend");
        };
        // `std::profile` (camel/profile/profile.h): what the CUDA path of this module did. Each
        // hook asks the session itself, so a run without the pass records nothing.
        profile_hooks::kernel = [](const char *label) {
            if (camel::profile::enabled()) {
                camel::profile::kernelLaunch(label);
            }
        };
        profile_hooks::toDevice = [](uint64_t bytes) {
            if (camel::profile::enabled()) {
                camel::profile::transferToDevice(bytes);
            }
        };
        profile_hooks::toHost = [](uint64_t bytes) {
            if (camel::profile::enabled()) {
                camel::profile::transferToHost(bytes);
            }
        };
        profile_hooks::synchronise = [](const char *what) {
            if (camel::profile::enabled()) {
                camel::profile::synchronise(what);
            }
        };
        profile_hooks::deviceCompile = [](const char *what, uint64_t ns) {
            if (camel::profile::enabled()) {
                camel::profile::deviceCompile(what, ns);
            }
        };
        profile_hooks::device = [](const char *name) {
            if (camel::profile::enabled()) {
                camel::profile::setDevice(name);
            }
        };
        ::camel::registrations::tiles::installExecutorFactories(context_);
        // The kinds of fact this module files (`tiles.compiled_scope` and its family): registered
        // when the module loads, not on the first reader's call, so `registeredKinds` names them as
        // soon as anything can ask about the module's graphs.
        ::camel::registrations::tiles::installFactKinds();
        core::OperatorTable::instance().set("tiles:retain_host", {.pure = false});
        core::OperatorTable::instance().set(
            "tiles:run_host_resident",
            {.pure = false, .callsGraphs = true, .readsGraphs = true});
        core::OperatorTable::instance().set("tiles:retain_preferred", {.pure = false});
        core::OperatorTable::instance().set(
            "tiles:run_preferred_resident",
            {.pure = false, .callsGraphs = true, .readsGraphs = true});
        core::OperatorTable::instance().set("tiles:retain_block", {.pure = false});
        core::OperatorTable::instance().set("tiles:download_block", {.pure = false});
        // The region test passes keep the resident form between their own upload, runner and
        // download steps. These three internal URIs are that path: the public `upload`,
        // `download` and `run_preferred_resident` hand ordinary values to a program and must
        // not be what a test pass's generated calls reach.
        core::OperatorTable::instance().set("tiles:upload_resident", {.pure = false});
        core::OperatorTable::instance().set("tiles:download_resident", {.pure = false});
        core::OperatorTable::instance().set(
            "tiles:run_preferred_resident_internal",
            {.pure = false, .callsGraphs = true, .readsGraphs = true});
        core::OperatorTable::instance().set(
            "tiles:exec_block",
            {.pure = false, .callsGraphs = true, .readsGraphs = true});
        // The operators that initialize a driver or compile code are never constant-folded.
        // Moving a value between the host and the device is different: `upload` and `download`
        // return the same value, since where a data block lives is not observable
        // (docs/design/targets/gpu/values.cn.md 3), so they are pure computations. Their result
        // is operand 0 (`ResultAlias::Same`), the value identity the folds read: a call over a
        // constant becomes that host constant rather than moving it
        // (docs/design/targets/gpu/values.cn.md 4).
        core::OperatorTable::instance().declare(
            "tiles",
            {{"upload", true},
             {"download", true},
             {"source", false},
             {"inspect", false},
             {"benchmark", false},
             {"available", false},
             {"memory_stats", false},
             {"synchronize", false},
             {"device", false}});
        // `regions` reads the graph of the function value it is handed and answers the region
        // analysis as a string; its own contract says it neither executes the graph nor
        // initializes CUDA (tiles/internal/regions.h, `inspectRegions`), so it touches no
        // resource, and a clause that named one would be a claim its body contradicts.
        // It is not foldable either: the answer is the analysis of a graph the
        // compiler cannot see through, which is what `readsGraphs` says, and `pure` here is the
        // resource claim and not a promise that a call may be computed ahead of time
        // (operator_table.h, `declareUnfoldable`). The module's signature for it in
        // stdlib/signatures/tiles.cml says the same thing the other way round -- no `uses`
        // clause -- and the empty entry in the resource table below is the same claim once more,
        // in the place a reader looks for an operator's accesses.
        core::OperatorTable::instance().set(
            "tiles:regions", {.pure = true, .readsGraphs = true, .foldable = false});
        // These compile the graph of the function value they receive: a back end that runs a
        // private copy of the program with its loops lowered hands them the program's own
        // graph, LOOP nodes included (OperatorTraits::readsGraphs; op-semantics 11.4).
        for (const char *name :
             {"run_compiled", "run_compiled_device", "source", "inspect", "benchmark"}) {
            core::OperatorTable::instance().set(
                std::string("tiles:") + name,
                {.pure = false, .readsGraphs = true});
        }
        for (const char *name : {"tiles:run_compiled", "tiles:run_compiled_device"})
            core::OperatorTable::instance().set(
                name,
                {.pure = false, .callsGraphs = true, .readsGraphs = true});
        // What each touches (docs/design/operators/record.cn.md 1): device memory is a foreign
        // resource `tiles:device` for the resident and compiled-scope operators (the compiled-scope
        // runners read the device values among their inputs, the resident ones return new ones
        // that may be inputs again); the driver and the device are ambient state `tiles:driver`.
        // The public `upload` and `download` are pure value identities: moving a data block is an
        // unobservable allocation (docs/design/targets/gpu/values.cn.md 3), so they touch no
        // resource and declare no access; their result alias is operand 0, the value identity a
        // fold replaces a constant call with (docs/design/targets/gpu/values.cn.md 4). Every other
        // operator listed here is an effect outside the program, as its traits say; `regions` also
        // touches nothing, and its empty entry says so.
        {
            using namespace core::sem;
            const Resource device{.cls = ResourceClass::Foreign, .name = "tiles:device"};
            const auto readsDevice = [&] {
                return operandAccess(ResourceClass::Foreign, 0, AccessMode::Read, device.name);
            };
            const auto readsArray = [] {
                return operandAccess(ResourceClass::Object, 0, AccessMode::Read);
            };
            const auto driver = [](AccessMode mode) { return ambientAccess("tiles:driver", mode); };
            core::OperatorTable::instance().declareResources(
                "tiles",
                {
                    // The public `upload` and `download` are pure value identities: the data block
                    // moves, the value and its type do not, and where a block lives is not
                    // observable (docs/design/targets/gpu/values.cn.md 3). Their entries still
                    // have to be written: an operator this table says nothing about is the one
                    // `accessList` reads as a read-modify-write of every resource (`[*, var *]`).
                    // The result is
                    // operand 0 (`same`), so a constant call folds to that host constant instead
                    // of moving the constant (`OperatorTable::valueIdentity`;
                    // docs/design/targets/gpu/values.cn.md 4).
                    {"upload",
                     ResourceSpec{
                         .result = ResultAlias{.kind = ResultAlias::Kind::Same, .operand = 0}}},
                    {"download",
                     ResourceSpec{
                         .result = ResultAlias{.kind = ResultAlias::Kind::Same, .operand = 0}}},
                    {"retain_block",
                     ResourceSpec{
                         .accesses = {readsArray(), driver(AccessMode::ReadModifyWrite)},
                         .result   = ResultAlias{.kind = ResultAlias::Kind::MayAlias, .operand = 0},
                         .externalEffect = true}},
                    {"download_block",
                     ResourceSpec{
                         .accesses =
                             {readsArray(), readsDevice(), driver(AccessMode::ReadModifyWrite)},
                         .result = ResultAlias{.kind = ResultAlias::Kind::MayAlias, .operand = 0},
                         .externalEffect = true}},
                    {"exec_block",
                     ResourceSpec{
                         .accesses =
                             {readsArray(), readsDevice(), driver(AccessMode::ReadModifyWrite)},
                         .result = ResultAlias{.kind = ResultAlias::Kind::MayAlias, .operand = 0},
                         .externalEffect = true}},
                    {"run_compiled",
                     ResourceSpec{
                         .accesses       = {readsDevice(), driver(AccessMode::ReadModifyWrite)},
                         .externalEffect = true}},
                    {"run_compiled_device",
                     ResourceSpec{
                         .accesses = {readsDevice(), driver(AccessMode::ReadModifyWrite)},
                         .result   = ResultAlias{.kind = ResultAlias::Kind::MayAlias, .operand = 0},
                         .allocates      = device,
                         .externalEffect = true}},
                    {"benchmark",
                     ResourceSpec{
                         .accesses       = {readsDevice(), driver(AccessMode::ReadModifyWrite)},
                         .externalEffect = true}},
                    // The region report touches nothing (the trait above says why), so its entry
                    // is the empty one. It has to be written: an operator this table says nothing
                    // about is the one `accessList` reads as a read-modify-write of every resource
                    // (`[*, var *]`), and that reading is not a declaration.
                    {"regions", ResourceSpec{}},
                    {"source", externalAmbient("tiles:driver", AccessMode::Read)},
                    {"inspect", externalAmbient("tiles:driver", AccessMode::Read)},
                    {"available", externalAmbient("tiles:driver", AccessMode::ReadModifyWrite)},
                    {"memory_stats", externalAmbient("tiles:driver", AccessMode::ReadModifyWrite)},
                    {"synchronize", externalAmbient("tiles:driver", AccessMode::ReadModifyWrite)},
                    {"device", externalAmbient("tiles:driver", AccessMode::ReadModifyWrite)},
                    // `retain_preferred` keeps a value where the run prefers to compute it: with a
                    // device it uploads (`retainPreferredKernel` falls through to `uploadKernel`,
                    // which read-modify-writes the driver and makes a device value; the public
                    // `upload` above states no such resources because its move is a pure value
                    // identity), and without one it answers the host value. The union of the two
                    // paths is what it may do, which is what a clause states.
                    {"retain_preferred",
                     ResourceSpec{
                         .accesses       = {driver(AccessMode::ReadModifyWrite)},
                         .allocates      = device,
                         .externalEffect = true}},
                    // The three resident runners take the host aggregate as their ordinary
                    // parameter and download any resident leaf inside it before the callee sees it
                    // (`hostArgument`), so they read the device values among operand 0 and
                    // read-modify-write the driver, exactly as `downloadKernel` does. `retain_host`
                    // keeps a value where the host can read it, `run_host_resident` hands back what
                    // the host ran, and both answer the resident form of the value,
                    // which is a new `tiles:device` handle. `run_preferred_resident` may make its
                    // program for the device instead, and its result may be a device value it was
                    // handed ("returned inputs share native ownership"). op-semantics 8 and 14.4
                    // state these touches; design principles 3.3 is why they are declared here and
                    // not read off each implementation: a body that calls one could prove nothing
                    // about its own clause while the table said nothing about them.
                    {"retain_host",
                     ResourceSpec{
                         .accesses       = {readsDevice(), driver(AccessMode::ReadModifyWrite)},
                         .allocates      = device,
                         .externalEffect = true}},
                    {"run_host_resident",
                     ResourceSpec{
                         .accesses       = {readsDevice(), driver(AccessMode::ReadModifyWrite)},
                         .allocates      = device,
                         .externalEffect = true}},
                    {"run_preferred_resident",
                     ResourceSpec{
                         .accesses = {readsDevice(), driver(AccessMode::ReadModifyWrite)},
                         .result   = ResultAlias{.kind = ResultAlias::Kind::MayAlias, .operand = 0},
                         .allocates      = device,
                         .externalEffect = true}},
                    // The internal test-pass forms of the three public operators above; they
                    // keep the resident form between generated calls and have the same touches.
                    {"upload_resident",
                     ResourceSpec{
                         .accesses       = {driver(AccessMode::ReadModifyWrite)},
                         .allocates      = device,
                         .externalEffect = true}},
                    {"download_resident",
                     ResourceSpec{
                         .accesses       = {readsDevice(), driver(AccessMode::ReadModifyWrite)},
                         .externalEffect = true}},
                    {"run_preferred_resident_internal",
                     ResourceSpec{
                         .accesses = {readsDevice(), driver(AccessMode::ReadModifyWrite)},
                         .result   = ResultAlias{.kind = ResultAlias::Kind::MayAlias, .operand = 0},
                         .allocates      = device,
                         .externalEffect = true}},
                });
        }
        // The reverse engine's rules for the two public transfers. Each rule is filed under the
        // operator's id at module load, so the engine asks the same operator table the program
        // does; no URI is matched by the reverse walk. The transfer is a value identity whose
        // adjoint is the opposite transfer, the same law the ruleset files for the library.
        core::DerivativeRegistry::instance().setRule("tiles:upload", &uploadVjp);
        core::DerivativeRegistry::instance().setRule("tiles:download", &downloadVjp);
        // The driver asks this before the first graph runs; the selection is the run's, and this
        // module is the one that owns the CUDA ordinals it names.
        execute::registerDeviceValidator("tiles", validateCudaDevices);
        loaded_ = true;
        return true;
    }
};
} // namespace

RegionTestKernels regionTestKernels() {
    return {
        &runCompiledKernel,
        &testNativeCall,
        &testCompiledCall,
        {&uploadKernel,
         &runCompiledDeviceKernel,
         &downloadKernel,
         "tiles:upload_resident",
         "tiles:run_compiled_device",
         "tiles:download_resident"},
        {&retainHostKernel,
         &runHostResidentKernel,
         &downloadKernel,
         "tiles:retain_host",
         "tiles:run_host_resident",
         "tiles:download_resident"},
        {&retainPreferredKernel,
         &runPreferredResidentKernel,
         &downloadKernel,
         "tiles:retain_preferred",
         "tiles:run_preferred_resident_internal",
         "tiles:download_resident"}};
}
} // namespace camel::tiles

extern "C" camel::core::module::Module *
camel_module_create_tiles(camel::core::context::Context *ctx) {
    return new camel::tiles::TilesModule(ctx->shared_from_this());
}

extern "C" void camel_tiles_gpu_info_v1(void (*writeReport)(const char *)) {
    using nlohmann::json;
    const auto info   = camel::tiles::cudaRuntimeInfo();
    const json report = {
        {"status", info.status},
        {"driver_version", info.driverVersion ? json(*info.driverVersion) : json(nullptr)},
        {"nvrtc_version", info.nvrtcVersion ? json(*info.nvrtcVersion) : json(nullptr)},
        {"device_count", info.deviceCount ? json(*info.deviceCount) : json(nullptr)},
        {"reason", info.reason.empty() ? json(nullptr) : json(info.reason)},
    };
    writeReport(report.dump(-1, ' ', true, json::error_handler_t::replace).c_str());
}

// The executor factory of this module: the protocol it answers and how its executor is built. The
// table generated from this macro registers it when the module loads.
CAMEL_EXECUTOR_FACTORY(tiles, "tiles", [](::camel::core::context::context_ptr_t ctx) {
    return std::make_shared<Executor>(
        ctx,
        std::unordered_map<std::string, operator_t>{
            {"run_compiled", &camel::tiles::runCompiledKernel},
            {"run_compiled_device", &camel::tiles::runCompiledDeviceKernel},
            {"test_call", &camel::tiles::testNativeCall},
            {"test_compiled_call", &camel::tiles::testCompiledCall},
            {"retain_host", &camel::tiles::retainHostKernel},
            {"retain_preferred", &camel::tiles::retainPreferredKernel},
            {"run_preferred_resident", &camel::tiles::runPreferredHostKernel},
            {"run_preferred_resident_internal", &camel::tiles::runPreferredResidentKernel},
            {"upload_resident", &camel::tiles::uploadKernel},
            {"download_resident", &camel::tiles::downloadKernel},
            {"retain_block", &camel::tiles::retainBlockKernel},
            {"exec_block", &camel::tiles::runBlockKernel},
            {"download_block", &camel::tiles::downloadBlockKernel},
            {"run_host_resident", &camel::tiles::runHostResidentKernel},
            {"upload", &camel::tiles::uploadHostKernel},
            {"download", &camel::tiles::downloadHostKernel},
            {"source", &camel::tiles::sourceKernel},
            {"inspect", &camel::tiles::inspectKernel},
            {"regions", &camel::tiles::regionsKernel},
            {"benchmark", &camel::tiles::benchmarkKernel},
            {"available", &camel::tiles::availableKernel},
            {"memory_stats", &camel::tiles::memoryStatsKernel},
            {"synchronize", &camel::tiles::synchronizeKernel},
            {"device", &camel::tiles::deviceKernel}});
});
