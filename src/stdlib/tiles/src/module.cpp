// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Public module boundary: function graphs are inspected, never traced by executing the body.

#include "camel/core/error/runtime.h"
#include "camel/core/mm/gen.h"
#include "camel/core/mm/root_handle.h"
#include "camel/core/module/builtin.h"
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
#include "camel/runtime/operator_instance.h"
#include "camel/utils/log.h"
#include "src/stdlib/tensor/ops/registry.h"
#include "src/stdlib/tensor/ops/support.h"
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
        // No `#gpu` scope is claimed here: the graph may be one no tag covers, or one segment of
        // a scope the pass has cut. A scope's own promise refused while it runs is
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

/// A run that wanted a device and found none runs the `#gpu` scope on the host, and says so
/// (design principles 13.4): the first time, once for the process, with the reason the probe gave
/// -- no device, or a driver or NVRTC that did not load. A `--devices cpu` run selected the host on
/// purpose, so nothing fell back and nothing is said; a `--devices <ordinal>` run named a device
/// that must exist, and start-up refuses it before any graph runs.
///
/// One line for the process and not one per graph: a program with ten tagged scopes falls back ten
/// times to the same host, and ten identical lines is noise a reader learns to skip.
void warnHostFallback(const std::string &reason) {
    static std::once_flag once;
    std::call_once(once, [reason] {
        std::cerr << "warning: tiles: no device for a #gpu scope, so the host runs it"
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
    return prepareProgram(fn, args, ctx.facts(), staticRegion);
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
    if (!canCompileRegionTemplate(segment.graph, ctx.facts()))
        return entry + ",\"specialization\":\"at_invocation\"}";
    return entry + ",\"" + field +
           "\":" + inspect(compileTypes(segment.graph, ctx.facts()), InputBindings::Deferred) + "}";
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
        if (canCompileRegionTemplate(segments[i].graph, ctx.facts()))
            text += compileTypes(segments[i].graph, ctx.facts()).source() + "\n";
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
            *fn->program(), *fn->graph(), ctx.facts(), regionSegments(*fn->graph()));
        return td::toSlot(::String::from(text, core::mm::autoSpace()));
    });
}

slot_t sourceKernel(ArgsView &with, ArgsView &norm, Context &ctx) {
    auto *fn = with.get<::Function *>(0);
    return checked(Ask{"tiles:source", std::string(fn->graph()->name())}, [&] {
        core::mm::NoCollectionScope noCollection;
        const auto segments = regionSegments(*fn->graph());
        if (!segments.empty())
            return td::toSlot(
                ::String::from(segmentSourceReport(segments, ctx), core::mm::autoSpace()));
        auto program = prepare(with, norm, ctx);
        return td::toSlot(::String::from(program.source(), core::mm::autoSpace()));
    });
}
slot_t inspectKernel(ArgsView &with, ArgsView &norm, Context &ctx) {
    auto *fn = with.get<::Function *>(0);
    return checked(Ask{"tiles:inspect", std::string(fn->graph()->name())}, [&] {
        core::mm::NoCollectionScope noCollection;
        const auto segments = regionSegments(*fn->graph());
        if (!segments.empty())
            return td::toSlot(
                ::String::from(segmentPlanReport(segments, ctx), core::mm::autoSpace()));
        return td::toSlot(::String::from(inspect(prepare(with, norm, ctx)), core::mm::autoSpace()));
    });
}
slot_t benchmarkKernel(ArgsView &with, ArgsView &norm, Context &ctx) {
    auto *fn = with.get<::Function *>(0);
    return checked(Ask{"tiles:benchmark", std::string(fn->graph()->name())}, [&] {
        core::mm::NoCollectionScope noCollection;
        const auto segments = regionSegments(*fn->graph());
        if (!segments.empty())
            return td::toSlot(
                ::String::from(segmentBenchmarkReport(segments, ctx), core::mm::autoSpace()));
        return td::toSlot(
            ::String::from(
                benchmark(std::make_shared<const Program>(prepare(with, norm, ctx))),
                core::mm::autoSpace()));
    });
}
slot_t runPrepared(ArgsView &with, std::shared_ptr<const Program> program) {
    auto data = execute(program);
    // Prevent collection of partially assembled aggregates while allocating leaves.
    core::mm::NoCollectionScope noCollection;
    size_t leaf = 0, offset = 0;
    auto rebuild = [&](auto &&self, Type *type) -> slot_t {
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
            return value;
        }
        if (type->code() == TypeCode::Tuple) {
            auto *types = static_cast<TupleType *>(type);
            auto *tuple = ::Tuple::create(types->size(), core::mm::autoSpace());
            for (size_t i = 0; i < types->size(); ++i)
                tuple->set(i, self(self, types->typeAt(i)), types);
            return td::toSlot(tuple);
        }
        auto *types  = static_cast<StructType *>(type);
        auto *object = ::Struct::create(types->size(), core::mm::autoSpace());
        for (size_t i = 0; i < types->size(); ++i)
            object->set(i, self(self, types->typeAt(i)), types);
        return td::toSlot(object);
    };
    const auto result = rebuild(rebuild, static_cast<FunctionType *>(with.type(0))->exitType());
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
    auto *out  = ::Tuple::create(type->size(), core::mm::autoSpace());
    out->set(0, original, type);
    for (size_t i = 0; i < ordinals.size(); ++i) {
        const auto slot = !placed.empty() && placed[i]
                              ? residentArrayValue(type->typeAt(i + 1), placed[i])
                              : (with.get<::Function *>(0)->graph()->normPorts().size() == 1
                                     ? norm.slot(0)
                                     : norm.get<::Tuple *>(0)->get<slot_t>(ordinals[i]));
        out->set(i + 1, slot, type);
    }
    return td::toSlot(out);
}

slot_t runResidentPrepared(
    ArgsView &with, std::shared_ptr<const Program> program, bool queueRegion = false,
    bool blocks = false, ArgsView *norm = nullptr, std::span<const size_t> exports = {}) {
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
        auto *resultType = blocks ? blockResidentType(exitType) : residentType(exitType);
        size_t leaf      = 0;
        std::unordered_map<const DeviceValue *, slot_t> arrays;
        auto rebuild     = [&](auto &&self, Type *type) -> slot_t {
            if (asDeviceType(type))
                return wrapDevice(values.at(leaf++));
            if (blocks && deviceArrayType(type)) {
                const auto &value = values.at(leaf++);
                if (const auto found = arrays.find(value.get()); found != arrays.end())
                    return found->second;
                const auto array = residentArrayValue(type, value);
                arrays.emplace(value.get(), array);
                return array;
            }
            if (type->code() == TypeCode::Tuple) {
                auto *types = static_cast<TupleType *>(type);
                auto *out   = ::Tuple::create(types->size(), core::mm::autoSpace());
                for (size_t i = 0; i < types->size(); ++i)
                    out->set(i, self(self, types->typeAt(i)), types);
                return td::toSlot(out);
            }
            auto *types = static_cast<StructType *>(type);
            auto *out   = ::Struct::create(types->size(), core::mm::autoSpace());
            for (size_t i = 0; i < types->size(); ++i)
                out->set(i, self(self, types->typeAt(i)), types);
            return td::toSlot(out);
        };
        const auto original = rebuild(rebuild, resultType);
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
slot_t uploadKernel(ArgsView &, ArgsView &norm, Context &) {
    return checked([&] { return transferTree(norm, true); });
}
slot_t downloadKernel(ArgsView &, ArgsView &norm, Context &) {
    return checked([&] { return transferTree(norm, false); });
}
slot_t downloadBlockKernel(ArgsView &, ArgsView &norm, Context &) {
    return checked([&] { return transferBlockTree(norm.type(0), norm.slot(0), false, false); });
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
            auto *output = ::Tuple::create(count, core::mm::autoSpace());
            for (size_t i = 0; i < count; ++i)
                output->set(
                    i,
                    hostResidentValue(
                        static_cast<TupleType *>(hostType)->typeAt(i),
                        input->get<slot_t>(i),
                        retain),
                    static_cast<TupleType *>(outType));
            return td::toSlot(output);
        }
        auto *input  = td::fromSlot<::Struct *>(value);
        auto *output = ::Struct::create(count, core::mm::autoSpace());
        for (size_t i = 0; i < count; ++i)
            output->set(
                i,
                hostResidentValue(
                    static_cast<StructType *>(hostType)->typeAt(i),
                    input->get<slot_t>(i),
                    retain),
                static_cast<StructType *>(outType));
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
// One argument of a resident execution call, as the host value the callee takes: a leaf that
// arrived resident is downloaded, an ordinary host leaf is passed through. `run_host_resident`
// and `run_preferred_resident` take either form — the region pass hands them resident inputs,
// while a direct call usually has host arguments — and both declare the host aggregate as their
// ordinary parameter.
slot_t hostArgument(Type *hostType, Type *givenType, slot_t value, bool passBlocks) {
    if (asDeviceType(givenType))
        return hostResidentValue(hostType, value, false);
    if (hostType->code() == TypeCode::Tuple) {
        auto *host  = static_cast<TupleType *>(hostType);
        auto *given = static_cast<TupleType *>(givenType);
        auto *input = td::fromSlot<::Tuple *>(value);
        auto *out   = ::Tuple::create(host->size(), core::mm::autoSpace());
        for (size_t i = 0; i < host->size(); ++i)
            out->set(
                i,
                hostArgument(host->typeAt(i), given->typeAt(i), input->get<slot_t>(i), passBlocks),
                host);
        return td::toSlot(out);
    }
    if (hostType->code() == TypeCode::Struct) {
        auto *host  = static_cast<StructType *>(hostType);
        auto *given = static_cast<StructType *>(givenType);
        auto *input = td::fromSlot<::Struct *>(value);
        auto *out   = ::Struct::create(host->size(), core::mm::autoSpace());
        for (size_t i = 0; i < host->size(); ++i)
            out->set(
                i,
                hostArgument(host->typeAt(i), given->typeAt(i), input->get<slot_t>(i), passBlocks),
                host);
        return td::toSlot(out);
    }
    if (!passBlocks && deviceArrayType(givenType)) {
        if (auto *array = td::fromSlot<Array *>(value))
            array->requireHostElements("tiles CPU fallback");
    }
    return value;
}
slot_t invokeResidentWrapper(
    ArgsView &with, ArgsView &norm, Context &ctx, bool device, bool blocks = false) {
    auto *type = static_cast<FunctionType *>(with.type(0));
    core::mm::RootHandle root(core::mm::autoSpace(), "tiles.host.arguments");
    std::vector<slot_t> arguments;
    checked([&] {
        core::mm::NoCollectionScope noCollection;
        type_vec_t fields;
        for (size_t i = 0; i < type->normTypesCount(); ++i)
            fields.push_back(type->normTypeAt(i));
        auto *tupleType = TupleType::create(fields);
        auto *tuple     = ::Tuple::create(fields.size(), core::mm::autoSpace());
        root.reset(tuple, tupleType);
        if (fields.size() == 1) {
            const auto host = hostArgument(fields[0], norm.type(0), norm.slot(0), device);
            tuple->set(0, host, tupleType);
            arguments.push_back(host);
        } else {
            auto *packed = norm.get<::Tuple *>(0);
            auto *given  = static_cast<TupleType *>(norm.type(0));
            for (size_t i = 0; i < fields.size(); ++i) {
                const auto host =
                    hostArgument(fields[i], given->typeAt(i), packed->get<slot_t>(i), device);
                tuple->set(i, host, tupleType);
                arguments.push_back(host);
            }
        }
        return slot_t{};
    });
    // Binding precedes the callee's first safepoint. Do not suppress GC through
    // graph execution, and do not translate/replay faults from the original graph.
    const auto result = execute::invokeFunction(ctx, with.get<::Function *>(0), {}, arguments);
    return checked([&] {
        if (blocks)
            return transferBlockTree(type->exitType(), result, true, device);
        if (device)
            return transferTree(type->exitType(), result, true);
        core::mm::NoCollectionScope noCollection;
        return hostResidentValue(type->exitType(), result, true);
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
    if (blocks)
        return checked([&] { return transferBlockTree(norm.type(0), norm.slot(0), true, gpu); });
    return gpu ? uploadKernel(with, norm, ctx) : retainHostKernel(with, norm, ctx);
}
slot_t retainPreferredKernel(ArgsView &with, ArgsView &norm, Context &ctx) {
    return retainPreferred(with, norm, ctx, false);
}
slot_t retainBlockKernel(ArgsView &with, ArgsView &norm, Context &ctx) {
    if (with.size() == 0)
        return retainPreferred(with, norm, ctx, true);

    // A private loop cache is initialised to null. The first dynamic retain
    // runs here in its original dependency chain, even when the loop is lazy.
    const auto *cacheType = with.size() == 1 ? asNullable(with.type(0)) : nullptr;
    const auto *device = cacheType ? asDeviceType(cacheType->payloadType()) : nullptr;
    if (!device || norm.size() != 1 || !deviceScalarDType(norm.type(0)) ||
        device->hostType() != norm.type(0)) {
        return checked([]() -> slot_t {
            throw std::invalid_argument("invalid cached scalar for tiles:retain_block");
        });
    }
    const auto cache = with.slot(0);
    if (td::isNullValue(cache))
        return retainPreferred(with, norm, ctx, true);
    return td::nullablePayload(cache);
}
// Bind a single extracted view at its original invocation, where the ordinary host
// bounds and the resident block's extents are known. The declaration supplies both
// the result shape and the read map. Array::view pins the existing block and keeps
// its byte offset, including when the input was already a view.
std::optional<slot_t> bindResidentView(
    const runtime::GCGraph &graph, runtime::gc_node_ref_t id, ArgsView &packed, int ordinal) {
    const auto inputs = runtime::kernelArgumentsOf(graph, id).norm;
    const auto ports  = graph.normPorts();
    auto valueOf      = [&](runtime::gc_node_ref_t input) -> std::optional<slot_t> {
        if (const auto value = graph.view().constantOf(input))
            return value;
        const auto it = std::ranges::find(ports, input);
        if (it == ports.end())
            return std::nullopt;
        auto *given = ports.size() == 1
                          ? packed.type(0)
                          : static_cast<TupleType *>(packed.type(0))->typeAt(it - ports.begin());
        if (asDeviceType(given))
            return std::nullopt;
        return ports.size() == 1 ? packed.slot(0)
                                 : packed.get<::Tuple *>(0)->get<slot_t>(it - ports.begin());
    };
    const auto sourceSlot = valueOf(inputs.front());
    if (!sourceSlot)
        return {};
    auto *source = td::fromSlot<Array *>(*sourceSlot);
    if (!source || !source->isCompact())
        return {};

    type_vec_t types{
        tensor::ops::tensorOf(source->dtype(), tensor::knownShape(source->shapeVector()))};
    std::vector<StaticArg> args{std::nullopt};
    for (const auto input : std::span(inputs).subspan(1)) {
        const auto value = valueOf(input);
        if (!value)
            return {};
        types.push_back(graph.node(input)->dataType());
        args.emplace_back(*value);
    }
    const auto oper     = graph.nodeBodyAs<runtime::GCOperBody>(id)->oper;
    const auto instance = core::sem::instantiate(oper, {types, {}, args});
    if (!instance || !instance->checks.empty() || instance->norm.empty() ||
        !instance->domain.guard.empty() || !instance->norm.front().valid.empty() ||
        instance->norm.front().indirect)
        return {};
    const auto extents = instance->extents();
    const auto map =
        core::sem::rowMajorView(*instance, instance->norm.front(), source->shapeVector());
    if (!extents || !map || map->offset < 0 || map->strides.size() != extents->size() ||
        !core::sem::holds(
            *instance,
            instance->domain.constraints,
            std::vector<int64_t>(extents->size())))
        return {};
    uint64_t stride = 1;
    for (size_t axis = extents->size(); axis-- > 0;) {
        if ((*extents)[axis] < 0 || (stride && uint64_t((*extents)[axis]) > UINT64_MAX / stride))
            return {};
        if ((*extents)[axis] > 1 && uint64_t(map->strides[axis]) != stride)
            return {};
        stride *= uint64_t((*extents)[axis]);
    }
    const auto offset = uint64_t(map->offset);
    if (offset > source->numel() || stride > source->numel() - offset)
        return {};
    if (!source->block() || source->block()->device().device_type == core::array::kDLCPU)
        return {};
    if (source->block()->device().device_type != core::array::kDLCUDA ||
        source->block()->device().device_id != ordinal)
        throw std::runtime_error("ordinary device array belongs to another CUDA backend");
    return td::toSlot(Array::view(source, *extents, offset));
}

slot_t runPreferredResident(ArgsView &with, ArgsView &norm, Context &ctx, bool blocks) {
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
    if (blocks && device) {
        auto *fn          = with.get<::Function *>(0);
        const auto &graph = *fn->graph();
        const auto id     = graph.outputNodeRef();
        if (isResidentView(fn, ctx.facts())) {
            std::optional<slot_t> bound;
            const auto result = checked([&]() {
                core::mm::NoCollectionScope guard;
                bound = bindResidentView(graph, id, norm, *ordinal);
                return bound ? wrapInputExports(with, norm, *bound, exports) : slot_t{};
            });
            if (bound)
                return result;
            // The original operator checks the bounds before its first element access.
            return wrapInputExports(
                with,
                norm,
                invokeResidentWrapper(with, norm, ctx, true, true),
                exports);
        }
    }
    if (blocks && with.size() == 1 && execute::selectedDevices().cpu) {
        auto *fn   = with.get<::Function *>(0);
        auto *type = static_cast<FunctionType *>(with.type(0))->exitType();
        if (deviceArrayType(type) && isQueuedRegion(fn, ctx.facts()) &&
            canCompileRegionTemplate(fn, ctx.facts())) {
            std::string reason;
            std::optional<kernel::HostResult> result;
            checked([&] {
                std::shared_ptr<const kernel::HostKernel> image;
                std::optional<Program> bound;
                try {
                    core::mm::NoCollectionScope noCollection;
                    image = kernel::hostExecutable(fn, ctx.facts(), reason);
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
        if (!isQueuedRegion(segment, ctx.facts())) {
            const auto regions = regionSegments(*segment->graph());
            if (std::ranges::any_of(regions, [&](const RegionSegment &region) {
                    return isQueuedRegion(region.graph, ctx.facts());
                }))
                return wrapInputExports(
                    with,
                    norm,
                    invokeResidentWrapper(with, norm, ctx, true, blocks),
                    exports);
        }
        checked(Ask{"tiles:run_preferred_resident", std::string(segment->graph()->name())}, [&] {
            if (canCompileRegionTemplate(segment, ctx.facts())) {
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
        // A `#gpu` graph is a device unit (GPU design 2.3): a run that cannot make its device
        // program must report it, not replay the graph on the host (GPU design 6.1). Outside a
        // `#gpu` scope the host is this operator's own contract — the device when it can serve
        // the graph, the host otherwise — and stays.
        auto *fn = with.get<::Function *>(0);
        // The first scope of a run that wanted a device and found none: the host runs it, and the
        // run says so once (design principles 13.4). Reaching this call is what says the scope is
        // there -- the pass writes it in place of a `#gpu` scope and leaves an untagged program
        // alone. `--devices cpu` chose the host and never needs the warning.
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
            invokeResidentWrapper(with, norm, ctx, false, blocks),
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
        isQueuedRegion(with.get<::Function *>(0), ctx.facts()),
        blocks,
        &norm,
        exports);
}
slot_t runPreferredResidentKernel(ArgsView &with, ArgsView &norm, Context &ctx) {
    return runPreferredResident(with, norm, ctx, false);
}
slot_t runBlockKernel(ArgsView &with, ArgsView &norm, Context &ctx) {
    return runPreferredResident(with, norm, ctx, true);
}
slot_t driverInfo(std::string (*read)(), const char *uri) {
    // The declaration is `() => string!`, so what the call answers is a value of the tagged form:
    // the description goes in the value half of the two-field tuple (docs/technical/
    // 29_nullable_and_fallible_values.md). A bare string slot would answer a value whose first
    // word is read as the tag, which is neither "a value" nor "failed".
    static const TupleType *resultType = TupleType::fallible(Type::String());
    try {
        return td::makeOk(td::toSlot(::String::from(read(), core::mm::autoSpace())), resultType);
    } catch (const BackendUnavailable &e) {
        // This build or this machine having no device is not a broken run: the call answers an
        // error value of kind `DeviceUnavailable` and the caller decides how to report it. An
        // ordinal the run named with `--devices` and that is not there is the other shape of
        // this: it is refused at start-up, before any graph runs, and stays a fault.
        return td::makeError("DeviceUnavailable", e.what(), uri);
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
// every leaf of their argument into or out of the `Device<...>` handle; the resident/query groups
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
                  "(T: f32, i64 or bool array, supported scalar, struct or tuple) => Device<T>",
                  [](const type_vec_t &with, const type_vec_t &norm) -> std::optional<Type *> {
                      if (!with.empty() || norm.size() != 1)
                          return std::nullopt;
                      auto *result = transferTreeType(norm[0], true);
                      return result ? std::optional<Type *>(result) : std::nullopt;
                  })}}),
        OperatorGroup::create(
            "download",
            {{"tiles:download",
              DynamicFuncTypeResolver::create(
                  {{0, {}}, {1, {false}}},
                  "(Device<T>) => T",
                  [](const type_vec_t &with, const type_vec_t &norm) -> std::optional<Type *> {
                      if (!with.empty() || norm.size() != 1)
                          return std::nullopt;
                      auto *result = transferTreeType(norm[0], false);
                      return result ? std::optional<Type *>(result) : std::nullopt;
                  })}}),
        OperatorGroup::create(
            "run_preferred_resident",
            {{"tiles:run_preferred_resident",
              DynamicFuncTypeResolver::create(
                  {{1, {false}}, {1, {false}}},
                  "<fn: (...) => NumericAggregate>(inputs: NumericAggregate) => DeviceAggregate",
                  [](const type_vec_t &with, const type_vec_t &norm) -> std::optional<Type *> {
                      auto result = resolve(with, norm, false);
                      if (!result)
                          return result;
                      auto *type = residentType(*result);
                      return type ? std::optional<Type *>(type) : std::nullopt;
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
        registerRegionTestPasses(
            &runCompiledKernel,
            {&uploadKernel,
             &runCompiledDeviceKernel,
             &downloadKernel,
             "tiles:upload",
             "tiles:run_compiled_device",
             "tiles:download"},
            {&retainHostKernel,
             &runHostResidentKernel,
             &downloadKernel,
             "tiles:retain_host",
             "tiles:run_host_resident",
             "tiles:download"},
            {&retainPreferredKernel,
             &runPreferredResidentKernel,
             &downloadKernel,
             "tiles:retain_preferred",
             "tiles:run_preferred_resident",
             "tiles:download"});
        // The exported `Device` is the name a program applies its own host type to
        // (`Device<f32[3]>`), so the host type of the object the name is bound to is never a
        // value's type: it is one tensor, and the spelling's argument replaces it.
        camel::core::type::registerNativeType(
            "tiles",
            "Device",
            DeviceType::get(camel::core::type::ArrayType::openRank(
                camel::core::type::Type::create(camel::core::type::TypeCode::Float32))));
        // `#gpu` is a standard tag of the core (design principles 13.4); `tiles::compile` reads
        // it and refuses a scope the device cannot run (GPU design 6.1).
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
        context_->registerExecutorFactory("tiles", [ctx = context_]() -> executor_ptr_t {
            return std::make_shared<Executor>(
                ctx,
                std::unordered_map<std::string, operator_t>{
                    {"run_compiled", &runCompiledKernel},
                    {"run_compiled_device", &runCompiledDeviceKernel},
                    {"test_call", &testNativeCall},
                    {"test_compiled_call", &testCompiledCall},
                    {"retain_host", &retainHostKernel},
                    {"retain_preferred", &retainPreferredKernel},
                    {"run_preferred_resident", &runPreferredResidentKernel},
                    {"retain_block", &retainBlockKernel},
                    {"exec_block", &runBlockKernel},
                    {"download_block", &downloadBlockKernel},
                    {"run_host_resident", &runHostResidentKernel},
                    {"upload", &uploadKernel},
                    {"download", &downloadKernel},
                    {"source", &sourceKernel},
                    {"inspect", &inspectKernel},
                    {"regions", &regionsKernel},
                    {"benchmark", &benchmarkKernel},
                    {"available", &availableKernel},
                    {"memory_stats", &memoryStatsKernel},
                    {"synchronize", &synchronizeKernel},
                    {"device", &deviceKernel}});
        });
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
        core::OperatorTable::instance().set(
            "tiles:exec_block",
            {.pure = false, .callsGraphs = true, .readsGraphs = true});
        // The operators that initialize a driver or compile code are never constant-folded.
        core::OperatorTable::instance().declare(
            "tiles",
            {{"upload", false},
             {"download", false},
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
        // What each touches (docs/design/op-semantics 8, 14.4): device memory is a foreign
        // resource `tiles:device` (upload makes one; the compiled-scope runners read the device
        // values among their inputs, the resident ones return new ones that may be inputs
        // again); the driver and the device are ambient state `tiles:driver`. Every operator
        // listed here is an effect outside the program, as its traits say; `regions` is the one
        // that touches nothing, and its empty list below is how this table states that.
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
                    {"upload",
                     ResourceSpec{
                         .accesses       = {driver(AccessMode::ReadModifyWrite)},
                         .allocates      = device,
                         .externalEffect = true}},
                    {"download",
                     ResourceSpec{
                         .accesses       = {readsDevice(), driver(AccessMode::ReadModifyWrite)},
                         .externalEffect = true}},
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
                    // about is the one `accessList` reads as a write of the global resource, and
                    // that reading is not a declaration.
                    {"regions", ResourceSpec{}},
                    {"source", externalAmbient("tiles:driver", AccessMode::Read)},
                    {"inspect", externalAmbient("tiles:driver", AccessMode::Read)},
                    {"available", externalAmbient("tiles:driver", AccessMode::ReadModifyWrite)},
                    {"memory_stats", externalAmbient("tiles:driver", AccessMode::ReadModifyWrite)},
                    {"synchronize", externalAmbient("tiles:driver", AccessMode::ReadModifyWrite)},
                    {"device", externalAmbient("tiles:driver", AccessMode::ReadModifyWrite)},
                    // `retain_preferred` keeps a value where the run prefers to compute it: with a
                    // device it uploads (`retainPreferredKernel` falls through to `uploadKernel`,
                    // which is the `upload` entry above -- the driver read-modify-written and a
                    // device value made), and without one it answers the host value. The union of
                    // the two paths is what it may do, which is what a clause states.
                    {"retain_preferred",
                     ResourceSpec{
                         .accesses       = {driver(AccessMode::ReadModifyWrite)},
                         .allocates      = device,
                         .externalEffect = true}},
                    // The three resident runners take the host aggregate as their ordinary
                    // parameter and download any resident leaf inside it before the callee sees it
                    // (`hostArgument`), so they read the device values among operand 0 and
                    // read-modify-write the driver, exactly as `download` above. `retain_host`
                    // keeps a value where the host can read it, `run_host_resident` hands back what
                    // the host ran, and both answer a resident value wrapped in a `Device<...>`,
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
                });
        }
        // The driver asks this before the first graph runs; the selection is the run's, and this
        // module is the one that owns the CUDA ordinals it names.
        execute::registerDeviceValidator("tiles", validateCudaDevices);
        loaded_ = true;
        return true;
    }
};
} // namespace
} // namespace camel::tiles

extern "C" camel::core::module::Module *camel_module_create(camel::core::context::Context *ctx) {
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
