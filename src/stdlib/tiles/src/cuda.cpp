// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Scoped execution, resident allocation ownership and GPU benchmark measurements.

#include "tiles/device.h"
#include "tiles/dtype.h"
#include "tiles/internal/capability.h"
#include "tiles/internal/mixed_gemm.h"
#include "tiles/internal/profile_hooks.h"
#include "tiles/internal/submission.h"
#include "tiles/program.h"
#include <algorithm>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <nlohmann/json.hpp>
#include <optional>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#ifdef CAMEL_TILES_CUDA
#include "tiles/internal/cuda_backend.h"
#include "tiles/internal/cuda_resources.h"
#include "tiles/internal/cuda_submission.h"
#include "tiles/internal/kernel_ir.h"

namespace camel::tiles {
using namespace cuda_detail;
ScalarUploadKey cuda_detail::scalarUploadKey(const Node &node) {
    if (!node.shape.empty() || !hostData(node))
        throw std::invalid_argument("CUDA scalar cache key requires one host element");
    const auto storage = hostStorage(node);
    ScalarUploadKey key{.dtype = node.dtype, .bits = 0};
    std::memcpy(&key.bits, storage.data(), storage.size());
    return key;
}
namespace {
std::string tensorDescription(DType dtype, const Shape &shape) {
    std::ostringstream description;
    description << dtypeName(dtype) << '[';
    for (size_t axis = 0; axis < shape.size(); ++axis) {
        if (axis)
            description << ',';
        description << shape[axis];
    }
    description << ']';
    return description.str();
}

// Loop divisions report through the outer program's fault slot and node identity.
// Allocation and the host-only shortcut must inspect owned bodies as well.
bool programMayFault(const Program &program) {
    return std::ranges::any_of(
               program.launches,
               [](const Launch &launch) {
                   return launch.implementation == "empty_axis_mean_fault";
               }) ||
           std::ranges::any_of(program.nodes, [](const Node &node) {
               // The node's may-fault term is the fact the compiler read at lowering
               // (`core.operatorEffects`), so a conversion is answered by the pair of types it
               // converts between and `take`/the class-label kernels by their declarations.
               // `scalar_div`'s kernel reports a zero divisor of a float division through the
               // fault slot although the operator's declaration does not call it a fault; that
               // report is the kernel's own and is asked apart from the fact.
               return node.mayFault || node.op == "scalar_div" ||
                      (node.loop && programMayFault(node.loop->body));
           });
}

struct ValueDependencies {
    std::vector<size_t> inputs;
    bool relaxed = false;
};
ValueDependencies valueDependencies(
    const Program &program, size_t output, const std::vector<bool> *libraryOutputs = nullptr);

ValueDependencies loopDependencies(const Node &producer, size_t ordinal) {
    const auto &region        = *producer.loop;
    const size_t states       = region.stateInputs.size();
    std::vector<size_t> ports = region.stateInputs;
    ports.insert(ports.end(), region.captureInputs.begin(), region.captureInputs.end());
    struct Transition {
        std::vector<bool> inputs;
        bool relaxed = false;
    };
    std::vector<Transition> transitions;
    for (auto next : region.nextStates) {
        const auto dependencies = valueDependencies(region.body, next);
        Transition transition{std::vector<bool>(ports.size()), dependencies.relaxed};
        for (auto input : dependencies.inputs) {
            const auto port = std::find(ports.begin(), ports.end(), input);
            // Embedded constants have no corresponding invocation dependency.
            if (port != ports.end())
                transition.inputs[port - ports.begin()] = true;
        }
        transitions.push_back(std::move(transition));
    }
    // Compose exact simultaneous transitions. Captures and arithmetic permissions
    // are absorbing dependencies; states advance by exactly the selected trip count.
    // Repeated squaring avoids walking a potentially very large static domain.
    const auto advance = [&](const Transition &from) {
        Transition result{std::vector<bool>(ports.size()), from.relaxed};
        for (size_t input = 0; input < ports.size(); ++input) {
            if (!from.inputs[input])
                continue;
            if (input >= states) {
                result.inputs[input] = true;
                continue;
            }
            const auto &step = transitions[input];
            result.relaxed   = result.relaxed || step.relaxed;
            for (size_t port = 0; port < ports.size(); ++port)
                result.inputs[port] = result.inputs[port] || step.inputs[port];
        }
        return result;
    };
    Transition selected{std::vector<bool>(ports.size())};
    selected.inputs[ordinal] = true;
    if (region.countedWhile) {
        // The count is a device value. Account for zero rounds and every round
        // that can run, as well as the two inputs that control termination.
        selected.inputs[region.countedWhile->counterState]          = true;
        selected.inputs[states + region.countedWhile->limitCapture] = true;
        for (;;) {
            auto expanded = advance(selected);
            for (size_t port = 0; port < ports.size(); ++port)
                expanded.inputs[port] = expanded.inputs[port] || selected.inputs[port];
            if (expanded.inputs == selected.inputs && expanded.relaxed == selected.relaxed)
                break;
            selected = std::move(expanded);
        }
    } else {
        for (size_t remaining = region.domain.size(); remaining;) {
            if (remaining & 1)
                selected = advance(selected);
            remaining >>= 1;
            if (remaining) {
                std::vector<Transition> squared;
                for (const auto &transition : transitions)
                    squared.push_back(advance(transition));
                transitions = std::move(squared);
            }
        }
    }
    ValueDependencies result{.relaxed = selected.relaxed};
    for (size_t port = 0; port < ports.size(); ++port)
        if (selected.inputs[port])
            result.inputs.push_back(producer.inputs[port]);
    return result;
}

ValueDependencies
valueDependencies(const Program &program, size_t output, const std::vector<bool> *libraryOutputs) {
    constexpr auto relaxed = core::sem::kReassociate | core::sem::kContract |
                             core::sem::kApproxMath | core::sem::kChangePrecision;
    std::vector<bool> visited(program.nodes.size());
    std::vector<size_t> pending{output};
    ValueDependencies result;
    while (!pending.empty()) {
        const auto id = pending.back();
        pending.pop_back();
        if (visited[id])
            continue;
        visited[id]      = true;
        const auto &node = program.nodes[id];
        if (node.op == "result" && program.nodes[node.inputs[0]].loop) {
            // A projection selects one state, not every sibling result of its
            // producer. The recurrence container grants no numeric permission.
            const auto dependencies = loopDependencies(
                program.nodes[node.inputs[0]],
                static_cast<size_t>(node.attributes[0]));
            result.relaxed = result.relaxed || dependencies.relaxed;
            pending.insert(pending.end(), dependencies.inputs.begin(), dependencies.inputs.end());
            continue;
        }
        result.relaxed = result.relaxed || bool(node.permissions & relaxed) ||
                         (libraryOutputs && (*libraryOutputs)[id]);
        if (node.op == "input")
            result.inputs.push_back(id);
        pending.insert(pending.end(), node.inputs.begin(), node.inputs.end());
    }
    return result;
}

// Exported resident storage: a share of one pooled device lease plus the logical
// byte limit recorded when the value was published. The rounded pool capacity is
// an implementation detail and must never widen what metadata may read.
struct OwnedAllocation final : DeviceStorage {
    std::shared_ptr<AllocationLease> lease;
    size_t logicalBytes = 0;
    CUdeviceptr pointer() const { return lease ? lease->devicePointer() : 0; }
    bool contains(uint64_t address, size_t bytes) const {
        if (!lease || !lease->valid() || address < pointer())
            return false;
        const auto offset = address - pointer();
        return offset <= logicalBytes && bytes <= logicalBytes - offset;
    }
    std::vector<std::byte> read(uint64_t address, size_t bytes) const override {
        if (!contains(address, bytes))
            throw std::runtime_error("resident CUDA storage metadata mismatch");
        const auto &owner = lease->backend();
        Current current(owner->api, owner->context);
        std::vector<std::byte> result(bytes);
        if (!result.empty()) {
            owner->api.check(
                owner->api.cuMemcpyDtoH(result.data(), address, result.size()),
                "download resident tensor");
            if (profile_hooks::toHost) {
                profile_hooks::toHost(result.size());
            }
        }
        return result;
    }
    // Ownership is shared: the lease returns its block exactly when the last
    // share drops, which covers this storage and the Resources that drained the
    // pending stream. No Camel references or allocator locks participate.
    ~OwnedAllocation() override = default;
};

// Production submissions and benchmarks share allocation, uploads and launches.
std::optional<GemmPrecision> gemmPrecision(const Launch &stage) {
    if (stage.implementation == "cublas_f32")
        return GemmPrecision::F32;
    if (stage.implementation == "cublas_bf16")
        return GemmPrecision::BF16;
    return std::nullopt;
}

std::string allocationTensor(const Node &node, size_t id) {
    return "tensor " + tensorDescription(node.dtype, node.shape) + " at node " +
           std::to_string(id) + " (" + node.op + ")";
}

[[noreturn]] void
reportGemmAllocation(const GemmAllocationFailure &error, const Program &program, size_t id) {
    const auto &node = program.nodes[id];
    throw std::runtime_error(
        std::string(error.what()) + " while processing output " + allocationTensor(node, id) +
        " (" + std::to_string(bytes(node)) + " logical output bytes)");
}

const GemmFactory defaultGemmFactory = [](std::shared_ptr<Backend> backend, CUstream stream) {
    return std::make_shared<MixedGemm>(std::move(backend), stream);
};

// Benchmarks explicitly complete upload before timing; production records one
// completion after all work. Allocation reuse requires restoring every input.
class DeviceRun {
    ModuleLease moduleLease; // Outlives stream draining and all execution resources.
    std::shared_ptr<const Program> programOwner; // Includes borrowed device input owners.
    const Program &program;
    Api &api;
    std::shared_ptr<Submission> submission;
    // Before Resources in member order: benchmark storage drains before handle
    // destruction. Native submissions additionally retain it through completion.
    std::shared_ptr<MixedGemm> mixedGemm;
    std::unique_ptr<Resources> ownedResources;
    Resources &resources;
    std::vector<CUdeviceptr> pointers;
    std::vector<CUfunction> kernels;
    std::vector<void *> hostInputs;
    std::optional<StoragePlan> captureStorage;
    struct ScalarMiss {
        size_t node;
        ScalarUploadKey key;
    };
    std::vector<ScalarMiss> scalarMisses;
    CUdeviceptr table;
    CUdeviceptr fault = 0;
    kernel::FaultRecord *clearFault = nullptr;

    bool readsInput(size_t id) const {
        return std::ranges::any_of(program.launches, [&](const Launch &launch) {
            return kernel::launchWorkItems(program, launch) &&
                   std::ranges::any_of(launch.members, [&](size_t member) {
                       const auto &inputs = program.nodes[member].inputs;
                       return std::ranges::find(inputs, id) != inputs.end();
                   });
        });
    }

    void preserveCapturedInputs(std::span<const size_t> requested) {
        if (requested.empty())
            return;
        std::vector<size_t> live;
        for (const auto id : requested)
            if (id != SIZE_MAX && hostInputs.at(id) && readsInput(id))
                live.push_back(id);
        auto alternate = planCaptureStorage(program, live, MemoryPool::capacityFor);
        if (!alternate)
            return;
        const auto baseSlots  = program.storage.bytes.size();
        const auto baseLeases = resources.leases.size();
        std::vector<CUdeviceptr> extra;
        extra.reserve(alternate->retainedInputs.size());
        try {
            for (const auto input : alternate->retainedInputs) {
                const auto slot    = baseSlots + extra.size();
                const auto address = resources.allocate(alternate->storage.bytes[slot]);
                // The same idle block may cost too much for this input but fit the next.
                if (resources.leases.back()->capacity() >= bytes(program.nodes[input])) {
                    resources.leases.pop_back();
                    extra.push_back(0);
                    continue;
                }
                extra.push_back(address);
            }
        } catch (const PoolOutOfMemory &) {
            // Only optional allocations are in this block. No work uses them yet.
        }
        if (extra.size() != alternate->retainedInputs.size()) {
            resources.leases.resize(baseLeases);
            return;
        }
        for (size_t id = 0; id < alternate->storage.slots.size(); ++id) {
            const auto slot = alternate->storage.slots[id];
            if (slot == SIZE_MAX || slot < baseSlots)
                continue;
            if (const auto pointer = extra[slot - baseSlots])
                pointers[id] = pointer;
            else
                // This input and all later occupants keep sharing the original allocation.
                alternate->storage.slots[id] = program.storage.slots[id];
        }
        captureStorage.emplace(std::move(alternate->storage));
    }

  public:
    DeviceRun(
        std::shared_ptr<const Program> snapshot, Api &a, ModuleLease module,
        std::shared_ptr<Submission> pending = {}, const GemmFactory &makeGemm = defaultGemmFactory,
        std::span<const size_t> preserveInputs = {})
        : moduleLease(std::move(module)), programOwner(std::move(snapshot)), program(*programOwner),
          api(a), submission(std::move(pending)),
          ownedResources(submission ? nullptr : std::make_unique<Resources>(moduleLease.backend)),
          resources(submission ? submission->resources() : *ownedResources) {
        const auto &p = program;
        std::vector<bool> skipUpload(p.nodes.size());
        std::vector<bool> certifiedRates(p.launches.size());
        if (std::ranges::any_of(p.launches, [](const Launch &stage) {
                return stage.implementation == "adam_rates_step";
            })) {
            std::vector<size_t> uses(p.nodes.size());
            for (const auto &node : p.nodes)
                for (auto id : node.inputs)
                    ++uses[id];
            for (auto id : p.outputs)
                ++uses[id];
            for (size_t i = 0; i < p.launches.size(); ++i) {
                if (p.launches[i].implementation != "adam_rates_step")
                    continue;
                const auto &node              = p.nodes[p.launches[i].node];
                const auto &inputs            = node.inputs;
                const auto &guard             = p.nodes[inputs[5]];
                const auto exclusiveHostInput = [&](size_t id) {
                    const auto &input = p.nodes[id];
                    return uses[id] == 1 && input.op == "input" && !input.resident &&
                           hostData(input);
                };
                // The plan carries authorization from Adam decomposition. Select the entry
                // using this invocation's bound guard, even when the source came from cache.
                certifiedRates[i] = !node.attributes.empty() && exclusiveHostInput(inputs[5]) &&
                                    guard.integerData.size() == 1 &&
                                    guard.integerData.front() == 1 &&
                                    exclusiveHostInput(inputs[3]) && exclusiveHostInput(inputs[4]);
                skipUpload[inputs[5]] = uses[inputs[5]] == 1;
                if (certifiedRates[i]) {
                    skipUpload[inputs[3]] = true;
                    skipUpload[inputs[4]] = true;
                }
            }
        }
        std::vector<CUdeviceptr> scalarSlots;
        if (submission) {
            scalarSlots.resize(p.storage.bytes.size());
            std::map<std::pair<DType, uint64_t>, CUdeviceptr> sharedScalars;
            std::vector<size_t> uses(p.storage.bytes.size());
            for (auto slot : p.storage.slots)
                if (slot != SIZE_MAX)
                    ++uses[slot];
            for (size_t id = 0; id < p.nodes.size(); ++id) {
                const auto &node = p.nodes[id];
                const auto slot  = p.storage.slots[id];
                // The plan never writes an input node, but it can recycle its
                // physical slot for a later result. Such a slot and any input
                // returned to callers must stay outside the immutable cache.
                if (node.op != "input" || !node.shape.empty() || node.resident ||
                    slot == SIZE_MAX || uses[slot] != 1 || !hostData(node) || skipUpload[id] ||
                    std::ranges::find(p.outputs, id) != p.outputs.end())
                    continue;
                const auto key      = scalarUploadKey(node);
                auto [entry, first] = sharedScalars.try_emplace(std::pair{key.dtype, key.bits}, 0);
                if (!first) {
                    skipUpload[id] = true;
                } else if (auto hit = moduleLease.backend->readyScalar(key)) {
                    entry->second = hit->pointer();
                    submission->keepAlive(std::move(hit));
                    skipUpload[id] = true;
                } else {
                    // This submission owns the lease until completion. Only its first use
                    // stages a copy, on the same stream as every reader of that address.
                    entry->second = resources.allocateStorage(p, slot);
                    scalarMisses.push_back({id, key});
                }
                scalarSlots[slot] = entry->second;
            }
        }
        std::vector<CUdeviceptr> allocations;
        allocations.reserve(p.storage.bytes.size());
        for (size_t slot = 0; slot < p.storage.bytes.size(); ++slot) {
            const auto scalar = scalarSlots.empty() ? CUdeviceptr{0} : scalarSlots[slot];
            allocations.push_back(scalar ? scalar : resources.allocateStorage(p, slot));
        }
        pointers.assign(p.nodes.size(), 0);
        for (size_t id = 0; id < p.nodes.size(); ++id)
            if (p.nodes[id].resident) {
                auto allocation =
                    std::dynamic_pointer_cast<OwnedAllocation>(p.nodes[id].resident->owner);
                if (!allocation ||
                    !allocation->contains(p.nodes[id].resident->address, bytes(p.nodes[id])) ||
                    &allocation->lease->backend()->api != &a)
                    throw std::runtime_error("resident input belongs to another CUDA backend");
                if (p.nodes[id].resident->completion) {
                    if (submission)
                        submission->depend(p.nodes[id].resident->completion);
                    else
                        p.nodes[id].resident->completion->wait();
                }
                pointers[id] = p.nodes[id].resident->address;
            } else if (p.storage.slots[id] != SIZE_MAX)
                pointers[id] = allocations[p.storage.slots[id]];
        if (programMayFault(p)) {
            fault      = resources.allocate(sizeof(*clearFault), "kernel fault record");
            clearFault = static_cast<kernel::FaultRecord *>(
                resources.allocateHost(sizeof(*clearFault), "kernel fault upload staging"));
            *clearFault = {};
            pointers.push_back(fault);
        }
        const size_t tableBytes = pointers.size() * sizeof(CUdeviceptr);
        table                   = resources.allocate(tableBytes, "kernel argument table");
        void *hostTable = resources.allocateHost(tableBytes, "kernel argument table staging");
        // All host inputs of one submission share a single pinned staging region:
        // the forest is copied into it once and every input reaches its own device
        // block on the same stream.
        size_t hostTotal = 0;
        for (size_t id = 0; id < p.nodes.size(); ++id) {
            const auto &node = p.nodes[id];
            if (p.storage.slots[id] != SIZE_MAX && hostData(node) && !skipUpload[id]) {
                if (bytes(node) > SIZE_MAX - hostTotal)
                    throw std::overflow_error("Tiles host input staging overflows");
                hostTotal += bytes(node);
            }
        }
        hostInputs.assign(p.nodes.size(), nullptr);
        if (hostTotal) {
            void *hostStaging = resources.allocateHost(hostTotal, "kernel input staging");
            size_t hostOffset = 0;
            auto miss         = scalarMisses.begin();
            for (size_t id = 0; id < p.nodes.size(); ++id) {
                const auto &node = p.nodes[id];
                if (p.storage.slots[id] == SIZE_MAX || !hostData(node) || skipUpload[id])
                    continue;
                // The bytes are the node's own element width: an f32 node copies its bits, a bf16
                // or f16 node the value rounded once into the element type.
                hostInputs[id] = static_cast<std::byte *>(hostStaging) + hostOffset;
                const auto size = bytes(node);
                if (miss != scalarMisses.end() && miss->node == id) {
                    // The cache key is the same physical encoding sent to CUDA.
                    std::memcpy(hostInputs[id], &miss->key.bits, size);
                    ++miss;
                } else {
                    const auto storage = hostStorage(node);
                    std::memcpy(hostInputs[id], storage.data(), storage.size());
                }
                hostOffset += size;
            }
        }
        const auto needsBf16 = std::ranges::any_of(p.launches, [](const Launch &s) {
            return gemmPrecision(s) == GemmPrecision::BF16;
        });
        const auto firstGemm = std::ranges::find_if(p.launches, [](const Launch &s) {
            return gemmPrecision(s).has_value();
        });
        if (firstGemm != p.launches.end()) {
            try {
                mixedGemm = makeGemm(moduleLease.backend, resources.stream);
                if (!mixedGemm)
                    throw std::logic_error("missing cuBLAS handle after initialization");
            } catch (const GemmUnavailable &) {
                if (needsBf16)
                    throw;
                // The f32 plan includes the canonical kernel for this capability miss.
            } catch (const GemmAllocationFailure &error) {
                reportGemmAllocation(error, program, firstGemm->node);
            }
            if (mixedGemm && submission)
                submission->keepGemm(mixedGemm);
        }
        for (size_t i = 0; i < p.launches.size(); ++i) {
            const auto &launch = p.launches[i];
            if (mixedGemm && gemmPrecision(launch)) {
                kernels.push_back(nullptr);
                continue;
            }
            CUfunction kernel;
            const auto entry = launch.implementation == "adam_rates_step" && !certifiedRates[i]
                                   ? launch.name + "_reference"
                                   : launch.name;
            api.check(
                api.cuModuleGetFunction(&kernel, moduleLease.compiled->module, entry.c_str()),
                "resolve kernel");
            kernels.push_back(kernel);
        }
        preserveCapturedInputs(preserveInputs);
        std::memcpy(hostTable, pointers.data(), tableBytes);
        api.check(
            api.cuMemcpyHtoDAsync(table, hostTable, tableBytes, resources.stream),
            "upload argument table");
    }
    void cacheCompletedInputs() {
        if (scalarMisses.empty())
            return;
        try {
            std::vector<std::pair<ScalarUploadKey, std::shared_ptr<AllocationLease>>> leases;
            leases.reserve(scalarMisses.size());
            for (const auto &[node, key] : scalarMisses)
                leases.emplace_back(key, resources.shareDevice(pointers[node]));
            submission->afterSuccess([backend = moduleLease.backend, leases = std::move(leases)] {
                for (const auto &[key, lease] : leases)
                    backend->rememberScalar(key, lease);
            });
        } catch (const std::bad_alloc &) {
            // Retaining an optional cache entry is not needed to execute the submission.
        }
    }
    CUstream stream() const { return resources.stream; }
    CUdeviceptr faultSlot() const { return fault; }
    std::string_view executedImplementation(size_t stage) const {
        const auto &launch = program.launches.at(stage);
        if (launch.implementation == "cublas_f32" && kernels.at(stage))
            return "standard";
        return launch.implementation;
    }
    void upload(bool complete = true) {
        if (fault)
            api.check(
                api.cuMemcpyHtoDAsync(fault, clearFault, sizeof(*clearFault), resources.stream),
                "clear kernel fault");
        for (size_t id = 0; id < program.nodes.size(); ++id) {
            const auto &n = program.nodes[id];
            if (hostInputs[id]) {
                api.check(
                    api.cuMemcpyHtoDAsync(pointers[id], hostInputs[id], bytes(n), resources.stream),
                    "upload input");
                // `std::profile`: host->device traffic and the kernel count of this region.
                if (profile_hooks::toDevice) {
                    profile_hooks::toDevice(bytes(n));
                }
            }
        }
        // Benchmark upload timing includes DMA completion. Native submissions keep
        // the same pinned staging alive and record completion after their kernels.
        if (complete)
            synchronize();
    }
    void launch() {
        void *args[] = {&table};
        for (size_t i = 0; i < program.launches.size(); ++i) {
            const auto &s = program.launches[i];
            if (!kernel::launchWorkItems(program, s))
                continue;
            if (kernels[i]) {
                api.check(
                    api.cuLaunchKernel(
                        kernels[i],
                        s.gridX,
                        s.gridY,
                        1,
                        s.blockX,
                        s.blockY,
                        1,
                        0,
                        resources.stream,
                        args,
                        nullptr),
                    "launch kernel");
            } else {
                try {
                    mixedGemm->run(program, program.nodes[s.node], pointers, *gemmPrecision(s));
                } catch (const GemmAllocationFailure &error) {
                    reportGemmAllocation(error, program, s.node);
                }
            }
            if (profile_hooks::kernel) {
                profile_hooks::kernel(s.name.c_str());
            }
        }
    }
    void synchronize() {
        api.check(api.cuStreamSynchronize(resources.stream), "complete GPU computation");
        if (profile_hooks::synchronise) {
            profile_hooks::synchronise("tiles stream");
        }
        if (fault) {
            kernel::FaultRecord status;
            api.check(api.cuMemcpyDtoH(&status, fault, sizeof(status)), "read kernel fault");
            kernel::checkFault(program, status);
        }
    }
    std::vector<std::byte> download() {
        size_t total = 0;
        for (auto output : program.outputs) {
            if (bytes(program.nodes[output]) > SIZE_MAX - total)
                throw std::overflow_error("Tiles result download overflows");
            total += bytes(program.nodes[output]);
        }
        // One pinned region takes every result; the copies are queued before the
        // single synchronisation, so the host waits once for the whole forest.
        void *pinned  = total ? resources.allocateHost(total, "kernel output staging") : nullptr;
        size_t offset = 0;
        for (auto output : program.outputs) {
            const size_t count = bytes(program.nodes[output]);
            if (count)
                api.check(
                    api.cuMemcpyDtoHAsync(
                        static_cast<std::byte *>(pinned) + offset,
                        pointers[output],
                        count,
                        resources.stream),
                    "download result");
            offset += count;
        }
        synchronize();
        std::vector<std::byte> result(total);
        offset = 0;
        for (auto output : program.outputs) {
            const size_t count = bytes(program.nodes[output]);
            if (count) {
                std::memcpy(
                    result.data() + offset,
                    static_cast<const std::byte *>(pinned) + offset,
                    count);
                if (profile_hooks::toHost)
                    profile_hooks::toHost(count);
            }
            offset += count;
        }
        return result;
    }
    std::shared_ptr<DeviceValue> retainAllocation(size_t id) {
        const auto &node = program.nodes[id];
        auto owner       = std::make_shared<OwnedAllocation>();
        auto value       = std::make_shared<DeviceValue>();
        value->shape     = node.shape;
        value->dtype     = node.dtype;
        value->address   = pointers[id];
        value->owner     = owner;
        value->placement = {core::array::kDLCUDA, configuredCudaOrdinal().value_or(0)};
        // Each exported value keeps its logical byte bound and shares only the lease.
        // The submission owns that lease until all pending DMA has drained.
        if (submission)
            submission->keepAlive(owner);
        owner->lease = resources.shareDevice(pointers[id]);
        if (!owner->lease)
            throw std::runtime_error("resident output allocation is not owned");
        owner->logicalBytes = bytes(node);
        return value;
    }
    std::shared_ptr<DeviceValue> retainInput(size_t id) {
        if (id == SIZE_MAX)
            return {};
        const auto &node  = program.nodes.at(id);
        const auto &slots = captureStorage ? captureStorage->slots : program.storage.slots;
        const size_t slot = slots.at(id);
        if (node.op != "input" || node.shape.empty() || node.resident || !bytes(node) ||
            !hostInputs.at(id) || slot == SIZE_MAX || std::ranges::count(slots, slot) != 1)
            return {};
        return readsInput(id) ? retainAllocation(id) : nullptr;
    }
    std::vector<std::shared_ptr<DeviceValue>>
    retainOutputs(std::span<const size_t> preserveInputs) {
        std::vector<std::shared_ptr<DeviceValue>> result;
        std::unordered_map<size_t, std::shared_ptr<DeviceValue>> retained;
        for (auto id : program.outputs) {
            if (auto it = retained.find(id); it != retained.end()) {
                result.push_back(it->second);
                continue;
            }
            const auto &node = program.nodes[id];
            if (node.resident) {
                // A returned resident input keeps its own lease and owner.
                auto value = std::make_shared<DeviceValue>(*node.resident);
                if (submission)
                    submission->keepAlive(value->owner);
                retained.emplace(id, value);
                result.push_back(std::move(value));
                continue;
            }
            auto value = retainAllocation(id);
            retained.emplace(id, value);
            result.push_back(std::move(value));
        }
        for (auto id : preserveInputs)
            result.push_back(retainInput(id));
        return result;
    }
};
struct Event {
    Api &api;
    CUevent handle = nullptr;
    explicit Event(Api &a) : api(a) {
        api.check(api.cuEventCreate(&handle, 0), "create timing event");
    }
    ~Event() {
        if (handle)
            api.cuEventDestroy(handle);
    }
};
using Clock = std::chrono::steady_clock;
double elapsed(Clock::time_point start) {
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}
} // namespace

CUdeviceptr cuda_detail::Resources::allocateStorage(const Program &program, size_t slot) {
    const size_t size = program.storage.bytes[slot];
    try {
        return allocate(size);
    } catch (const PoolOutOfMemory &error) {
        // Later, smaller tensors can reuse a slot. Name its largest occupant even if
        // the plan reserves more bytes than any one occupant uses.
        size_t largest = SIZE_MAX, logicalBytes = 0;
        for (size_t id = 0; id < program.nodes.size(); ++id) {
            if (program.storage.slots[id] != slot)
                continue;
            const auto logical = bytes(program.nodes[id]);
            if (largest == SIZE_MAX || logical > logicalBytes) {
                largest      = id;
                logicalBytes = logical;
            }
        }
        if (largest != SIZE_MAX) {
            auto purpose = allocationTensor(program.nodes[largest], largest);
            if (logicalBytes != size)
                purpose += " (" + std::to_string(logicalBytes) + " logical tensor bytes)";
            error.raiseFor(purpose);
        }
        error.raiseFor("storage slot " + std::to_string(slot));
    }
}
CUdeviceptr cuda_detail::Resources::allocateUpload(const HostLeaf &leaf, size_t ordinal) {
    try {
        return allocate(leaf.bytes.size());
    } catch (const PoolOutOfMemory &error) {
        error.raiseFor(
            "upload tensor leaf " + std::to_string(ordinal) + " (" +
            tensorDescription(leaf.dtype, leaf.shape) + ")");
    }
}

std::string deviceInfo() { return backend().description; }
void synchronizeDevice() {
    auto &b = backend();
    Current current(b.api, b.context);
    const auto status = b.api.cuCtxSynchronize();
    if (profile_hooks::synchronise)
        profile_hooks::synchronise("tiles device");
    b.api.check(status, "synchronize selected CUDA device");
}
std::string memoryStats() {
    const PoolStats stats = backend().pool(PoolKind::Device).stats();
    return nlohmann::json{
        {"live_bytes", stats.liveBytes},
        {"idle_bytes", stats.idleBytes},
        {"reserved_bytes", stats.liveBytes + stats.idleBytes},
        {"peak_live_bytes", stats.peakLiveBytes},
        {"peak_idle_bytes", stats.peakIdleBytes},
        {"peak_reserved_bytes", stats.peakReservedBytes},
    }
        .dump();
}
std::shared_ptr<const DeviceValue> placeOnDevice(std::shared_ptr<const DeviceValue> value) {
    if (!value)
        throw std::invalid_argument("missing resident value");
    const auto allocation = std::dynamic_pointer_cast<OwnedAllocation>(value->owner);
    const auto target     = sharedBackend();
    if (allocation && allocation->lease && allocation->lease->backend() == target) {
        if (!allocation->contains(
                value->address,
                bytes(Node{.shape = value->shape, .dtype = value->dtype})))
            throw std::runtime_error("resident CUDA storage metadata mismatch");
        // Consumers borrow this lease and join its completion on their own stream.
        return value;
    }
    if (value->block)
        throw std::runtime_error("ordinary device array belongs to another CUDA backend");
    return uploadValue(value->shape, value->dtype, downloadValue(*value));
}
std::vector<std::shared_ptr<DeviceValue>> uploadValues(std::span<const HostLeaf> values) {
    size_t total = 0;
    for (const auto &leaf : values) {
        if (bytes(Node{.shape = leaf.shape, .dtype = leaf.dtype}) != leaf.bytes.size() ||
            (leaf.dtype == DType::F64 && !leaf.shape.empty()))
            throw std::runtime_error("device upload shape mismatch");
        if (leaf.bytes.size() > SIZE_MAX - total)
            throw std::overflow_error("device upload batch is too large");
        total += leaf.bytes.size();
    }
    if (values.empty())
        return {};
    auto b = sharedBackend();
    Current current(b->api, b->context);
    // Staging owns every destination block as well as the one pinned source, so
    // an exception anywhere below drains the queued copies before a block can
    // return to the pool. The leases are shared, not moved: each returned value
    // keeps its own block alive after this scope ends. Only the physical capacity
    // is rounded; the logical payload stays exactly the uploaded size.
    Resources staging(b);
    std::vector<std::shared_ptr<DeviceValue>> result;
    std::vector<CUdeviceptr> pointers;
    result.reserve(values.size());
    pointers.reserve(values.size());
    for (size_t i = 0; i < values.size(); ++i) {
        const auto &leaf          = values[i];
        const CUdeviceptr pointer = staging.allocateUpload(leaf, i);
        auto allocation           = std::make_shared<OwnedAllocation>();
        allocation->lease         = staging.shareDevice(pointer);
        if (!allocation->lease)
            throw std::runtime_error("upload destination allocation is not owned");
        allocation->logicalBytes = leaf.bytes.size();
        auto value               = std::make_shared<DeviceValue>();
        value->shape             = leaf.shape;
        value->dtype             = leaf.dtype;
        value->address           = pointer;
        value->owner             = std::move(allocation);
        value->placement         = {core::array::kDLCUDA, configuredCudaOrdinal().value_or(0)};
        pointers.push_back(pointer);
        result.push_back(std::move(value));
    }
    if (total) {
        auto *pinned =
            static_cast<std::byte *>(staging.allocateHost(total, "tensor upload staging"));
        size_t offset = 0;
        for (size_t i = 0; i < values.size(); ++i) {
            const auto &leaf = values[i];
            if (leaf.bytes.empty())
                continue;
            std::memcpy(pinned + offset, leaf.bytes.data(), leaf.bytes.size());
            b->api.check(
                b->api.cuMemcpyHtoDAsync(
                    pointers[i],
                    pinned + offset,
                    leaf.bytes.size(),
                    staging.stream),
                "upload resident tensor");
            if (profile_hooks::toDevice)
                profile_hooks::toDevice(leaf.bytes.size());
            offset += leaf.bytes.size();
        }
        b->api.check(b->api.cuStreamSynchronize(staging.stream), "complete resident upload");
        if (profile_hooks::synchronise)
            profile_hooks::synchronise("resident upload");
    }
    staging.markDrained();
    return result;
}
std::shared_ptr<DeviceValue>
uploadValue(const Shape &shape, DType dtype, std::span<const std::byte> data) {
    const HostLeaf leaf{shape, dtype, data};
    auto values = uploadValues(std::span<const HostLeaf>(&leaf, 1));
    return std::move(values.front());
}
std::vector<std::vector<std::byte>> downloadValues(std::span<const DeviceValue *const> values) {
    std::vector<std::vector<std::byte>> result(values.size());
    struct Copy {
        size_t index;
        CUdeviceptr source;
        size_t bytes;
    };
    std::vector<Copy> copies;
    std::vector<const DeviceCompletion *> waited;
    std::shared_ptr<Backend> batchBackend;
    for (size_t i = 0; i < values.size(); ++i) {
        const auto &value = *values[i];
        // Distinct leaves published by one submission share one completion, so
        // the whole forest waits for it once.
        if (value.completion &&
            std::find(waited.begin(), waited.end(), value.completion.get()) == waited.end()) {
            value.completion->wait();
            waited.push_back(value.completion.get());
        }
        const size_t count    = bytes(Node{.shape = value.shape, .dtype = value.dtype});
        if (!value.owner || (count && !value.address))
            throw std::runtime_error("invalid resident tensor");
        if (!count)
            continue;
        const auto allocation = std::dynamic_pointer_cast<OwnedAllocation>(value.owner);
        if (!allocation || !allocation->contains(value.address, count) ||
            (batchBackend && allocation->lease->backend() != batchBackend)) {
            // Host storage and any foreign or inconsistent CUDA storage keep their
            // own checked read; they cannot share this backend's stream. A foreign
            // CUDA block still needs its own context for the synchronous copy.
            if (allocation && allocation->lease && allocation->lease->valid()) {
                auto foreign = allocation->lease->backend();
                Current current(foreign->api, foreign->context);
                result[i] = value.owner->read(value.address, count);
            } else {
                result[i] = value.owner->read(value.address, count);
            }
            continue;
        }
        if (!batchBackend)
            batchBackend = allocation->lease->backend();
        copies.push_back({i, value.address, count});
    }
    if (copies.empty())
        return result;
    auto b = std::move(batchBackend);
    Current current(b->api, b->context);
    Resources staging(b);
    size_t total = 0;
    for (const auto &copy : copies) {
        if (copy.bytes > SIZE_MAX - total)
            throw std::overflow_error("device download batch is too large");
        total += copy.bytes;
    }
    auto *pinned = static_cast<std::byte *>(staging.allocateHost(total, "tensor download staging"));
    size_t offset = 0;
    for (const auto &copy : copies) {
        b->api.check(
            b->api.cuMemcpyDtoHAsync(pinned + offset, copy.source, copy.bytes, staging.stream),
            "download resident tensor");
        offset += copy.bytes;
    }
    b->api.check(b->api.cuStreamSynchronize(staging.stream), "complete resident download");
    staging.markDrained();
    if (profile_hooks::synchronise)
        profile_hooks::synchronise("resident download");
    offset = 0;
    for (const auto &copy : copies) {
        result[copy.index].resize(copy.bytes);
        std::memcpy(result[copy.index].data(), pinned + offset, copy.bytes);
        offset += copy.bytes;
        if (profile_hooks::toHost)
            profile_hooks::toHost(copy.bytes);
    }
    return result;
}
bool available() {
    try {
        (void)backend();
        return true;
    } catch (const DeviceUnavailable &) {
        // A device the run named is missing: that is the run's configuration, not a capability
        // of this machine, so the caller reports it instead of treating the host as the answer.
        throw;
    } catch (const std::exception &) {
        return false;
    }
}

std::vector<std::byte> execute(std::shared_ptr<const Program> snapshot) {
    if (!snapshot)
        throw std::invalid_argument("missing Tiles program snapshot");
    const auto &p = *snapshot;
    validatePlan(p);
    (void)backend();
    if (!programMayFault(p) &&
        std::none_of(
            p.nodes.begin(),
            p.nodes.end(),
            [](const Node &n) { return bool(n.resident); }) &&
        std::all_of(p.outputs.begin(), p.outputs.end(), [&](size_t id) {
            return !elements(p.nodes[id].shape) ||
                   (p.nodes[id].op == "input" && !p.nodes[id].resident);
        })) {
        std::vector<std::byte> result;
        for (auto output : p.outputs) {
            const auto &node = p.nodes[output];
            if (!hostData(node))
                continue;
            const std::vector<std::byte> storage = hostStorage(node);
            result.insert(result.end(), storage.begin(), storage.end());
        }
        return result;
    }
    auto submitted = submitProgram(std::move(snapshot));
    submitted.completion->wait();
    std::vector<const DeviceValue *> outputs;
    outputs.reserve(submitted.outputs.size());
    for (const auto &output : submitted.outputs)
        outputs.push_back(output.get());
    // All result leaves come back on one stream with one pinned region and one
    // synchronisation, not one per leaf.
    auto leaves = downloadValues(outputs);
    std::vector<std::byte> result;
    for (auto &leaf : leaves)
        result.insert(result.end(), leaf.begin(), leaf.end());
    return result;
}

SubmittedProgram cuda_detail::submitWithGemmFactory(
    std::shared_ptr<const Program> snapshot, const GemmFactory &factory,
    std::span<const size_t> preserveInputs) {
    if (!snapshot)
        throw std::invalid_argument("missing Tiles program snapshot");
    const auto &p = *snapshot;
    validatePlan(p);
    auto b = sharedBackend();
    Current current(b->api, b->context);
    auto module = b->module(p);
    auto completion =
        std::make_shared<Submission>(b, std::make_unique<Resources>(b), snapshot, module);
    DeviceRun
        run(std::move(snapshot), b->api, std::move(module), completion, factory, preserveInputs);
    run.upload(false);
    run.launch();
    SubmittedProgram submitted{run.retainOutputs(preserveInputs), completion};
    for (const auto &output : submitted.outputs) {
        if (!output)
            continue;
        // A submitted region can join several producers, even when it only
        // uploads or forwards inputs. Publish this submission on its outputs
        // without changing the token of an existing alias.
        output->block.reset();
        output->offset     = 0;
        output->completion = completion;
    }
    run.cacheCompletedInputs();
    completion->finish(run.faultSlot());
    return submitted;
}

SubmittedProgram submitProgram(std::shared_ptr<const Program> snapshot) {
    return cuda_detail::submitWithGemmFactory(std::move(snapshot), defaultGemmFactory);
}

std::vector<std::shared_ptr<DeviceValue>> executeResident(std::shared_ptr<const Program> snapshot) {
    auto submitted = submitProgram(std::move(snapshot));
    submitted.completion->wait();
    return std::move(submitted.outputs);
}

std::vector<std::shared_ptr<DeviceValue>> executeRegionResident(
    std::shared_ptr<const Program> snapshot, std::span<const size_t> preserveInputs) {
    if (!snapshot)
        throw std::invalid_argument("missing Tiles program snapshot");
    if (preserveInputs.empty() && !snapshot->outputs.empty() && snapshot->launches.empty() &&
        snapshot->nodes.size() == 1 && snapshot->nodes.front().op == "input" &&
        snapshot->nodes.front().resident && snapshot->nodes.front().resident->block) {
        // Returning existing arrays requires no stream or event. Submitting
        // an empty job here would synchronise when its last completion drops.
        validatePlan(*snapshot);
        auto value = placeOnDevice(snapshot->nodes.front().resident);
        return {snapshot->outputs.size(), std::make_shared<DeviceValue>(*value)};
    }
    // A checked fault must reach the scheduler at the operator even if the
    // caller drops its value. Other regions can hand ownership to consumers.
    const bool observe = snapshot->outputs.empty() || programMayFault(*snapshot);
    auto submitted =
        cuda_detail::submitWithGemmFactory(std::move(snapshot), defaultGemmFactory, preserveInputs);
    if (observe)
        submitted.completion->wait();
    return std::move(submitted.outputs);
}

std::string benchmark(std::shared_ptr<const Program> snapshot) {
    if (!snapshot)
        throw std::invalid_argument("missing Tiles program snapshot");
    const auto &program = *snapshot;
    using nlohmann::json;
    validatePlan(program);
    if (std::none_of(program.outputs.begin(), program.outputs.end(), [&](size_t id) {
            return elements(program.nodes[id].shape) && program.nodes[id].op != "input";
        }))
        throw std::runtime_error("benchmark requires a nonempty computed output");
    Program reference = program;
    generate(reference, {.fuseElementwise = false, .parallelMax = false, .libraryMatmul = false});
    auto start              = Clock::now();
    Backend &b              = backend();
    double initializationMs = elapsed(start);
    Current current(b.api, b.context);
    json report = {
        {"schema", 1},
        {"device", b.description},
        {"driver_version", b.api.driverVersion()},
        {"nvrtc_version", b.api.compilerVersion()},
        {"target", b.architecture},
        {"dtype", dtypeName(program.nodes.front().dtype)},
        {"fmad", false},
        {"compile_options", b.compileOptions()},
        {"initialization_host_ms", initializationMs},
        {"warmups", 5},
        {"repetitions", 21},
        {"timing", "CUDA event span including launch gaps; inputs restored before every sample"},
        {"includes_graph_specialization", false},
        {"reference_policy",
         {{"fuse_elementwise", false}, {"parallel_max", false}, {"library_matmul", false}}}};
    report["output_shapes"] = json::array();
    report["output_dtypes"] = json::array();
    for (auto output : program.outputs)
        report["output_dtypes"].push_back(dtypeName(program.nodes[output].dtype));
    if (std::any_of(program.nodes.begin(), program.nodes.end(), [&](const auto &n) {
            return n.dtype != program.nodes.front().dtype;
        }))
        report["dtype"] = "mixed";
    for (auto output : program.outputs)
        report["output_shapes"].push_back(program.nodes[output].shape);
    if (program.outputs.size() == 1)
        report["output_shape"] = program.nodes[program.outputs.front()].shape;
    report["input_shapes"] = json::array();
    for (const auto &n : program.nodes)
        if (n.op == "input")
            report["input_shapes"].push_back(n.shape);
    const std::shared_ptr<const Program> plans[] = {
        std::move(snapshot),
        std::make_shared<const Program>(std::move(reference))};
    const char *names[] = {"optimized", "unfused"};
    std::unique_ptr<DeviceRun> runs[2];
    std::vector<bool> libraryOutputs(program.nodes.size());
    for (size_t i = 0; i < 2; ++i) {
        const auto &p                 = *plans[i];
        auto &r                       = report[names[i]];
        r["plan"]                     = json::parse(inspect(p));
        r["compile_cache_hit"]        = b.cached(p);
        start                         = Clock::now();
        auto module                   = b.module(p);
        r["compile_load_host_ms"]     = elapsed(start);
        start                         = Clock::now();
        runs[i]                       = std::make_unique<DeviceRun>(plans[i], b.api, module);
        r["executed_implementations"] = json::array();
        for (size_t stage = 0; stage < p.launches.size(); ++stage) {
            const auto implementation = runs[i]->executedImplementation(stage);
            r["executed_implementations"].push_back(implementation);
            if (i == 0 && (implementation == "cublas_f32" || implementation == "cublas_bf16"))
                libraryOutputs[p.launches[stage].node] = true;
        }
        r["allocation_setup_host_ms"] = elapsed(start);
        r["device_ms"]                = json::array();
        r["upload_host_ms"]           = json::array();
    }
    report["identical_device_code"] = plans[0]->source() == plans[1]->source() &&
                                      report["optimized"]["executed_implementations"] ==
                                          report["unfused"]["executed_implementations"];
    Event begin(b.api), end(b.api);
    std::vector<std::byte> results[2];
    for (size_t i = 0; i < 2; ++i) {
        start = Clock::now();
        runs[i]->upload();
        runs[i]->launch();
        results[i]                                                = runs[i]->download();
        report[names[i]]["first_upload_execute_download_host_ms"] = elapsed(start);
    }
    auto compare = [&] {
        size_t bitwiseElements = 0, relaxedElements = 0, mismatches = 0, offset = 0;
        double maxAbs = 0, maxRel = 0;
        for (auto output : program.outputs) {
            const auto &node   = program.nodes[output];
            const size_t count = elements(node.shape), length = bytes(node);
            if (length > results[0].size() - offset || length > results[1].size() - offset)
                throw std::runtime_error("incomplete benchmark output");
            if (!isFloating(node.dtype) ||
                !valueDependencies(program, output, &libraryOutputs).relaxed) {
                bitwiseElements += count;
                if (length &&
                    std::memcmp(results[0].data() + offset, results[1].data() + offset, length))
                    throw std::runtime_error(
                        "benchmark correctness gate failed against unfused execution");
                offset += length;
                continue;
            }
            relaxedElements += count;
            const size_t width = dtypeWidth(node.dtype);
            const auto read    = [&](const std::vector<std::byte> &raw) {
                kernel::ScalarValue value{node.dtype, 0};
                std::memcpy(&value.bits, raw.data() + offset, width);
                return value.asWideF64();
            };
            for (size_t i = 0; i < count; ++i, offset += width) {
                const double a = read(results[0]), r = read(results[1]);
                if (!std::isfinite(a) || !std::isfinite(r)) {
                    if (!(a == r || (std::isnan(a) && std::isnan(r))))
                        ++mismatches;
                    continue;
                }
                const double diff = std::abs(a - r);
                maxAbs            = std::max(maxAbs, diff);
                maxRel            = std::max(maxRel, diff / std::max(1e-30, std::abs(r)));
                if (diff > 1e-6 + 1e-5 * std::abs(r))
                    ++mismatches;
            }
        }
        if (offset != results[0].size() || offset != results[1].size())
            throw std::runtime_error("unexpected benchmark output size");
        if (mismatches)
            throw std::runtime_error("benchmark correctness gate failed against unfused execution");
        return json{
            {"bitwise_elements", bitwiseElements},
            {"relaxed_elements", relaxedElements},
            {"reference", "same-device unfused execution"},
            {"max_abs_error", maxAbs},
            {"max_rel_error", maxRel},
            {"mismatches", mismatches}};
    };
    report["correctness_before"] = compare();
    // Alternate ordering to reduce systematic clock/cache bias. Restoring inputs is
    // essential: the production storage plan may reuse their allocation for results.
    for (int sample = -5; sample < 21; ++sample) {
        for (size_t order = 0; order < 2; ++order) {
            size_t i  = (order + (sample + 5) % 2) % 2;
            auto &run = *runs[i];
            start     = Clock::now();
            run.upload();
            double uploadMs = elapsed(start);
            b.api.check(b.api.cuEventRecord(begin.handle, run.stream()), "record timing start");
            run.launch();
            b.api.check(b.api.cuEventRecord(end.handle, run.stream()), "record timing end");
            b.api.check(b.api.cuEventSynchronize(end.handle), "wait for timing end");
            float ms = 0;
            b.api.check(
                b.api.cuEventElapsedTime(&ms, begin.handle, end.handle),
                "read device time");
            if (sample >= 0) {
                report[names[i]]["device_ms"].push_back(ms);
                report[names[i]]["upload_host_ms"].push_back(uploadMs);
            }
        }
    }
    for (size_t i = 0; i < 2; ++i) {
        start                 = Clock::now();
        results[i]            = runs[i]->download();
        auto &r               = report[names[i]];
        r["download_host_ms"] = elapsed(start);
        auto samples          = r["device_ms"].get<std::vector<double>>();
        std::sort(samples.begin(), samples.end());
        r["device_min_ms"]    = samples.front();
        r["device_median_ms"] = samples[samples.size() / 2];
        r["device_p90_ms"]    = samples[(samples.size() - 1) * 9 / 10];
    }
    report["correctness_after"] = compare();
    double optimized            = report["optimized"]["device_median_ms"];
    if (optimized > 0)
        report["median_speedup"] = report["unfused"]["device_median_ms"].get<double>() / optimized;
    else
        report["median_speedup"] = nullptr;
    return report.dump();
}
} // namespace camel::tiles
#else
namespace camel::tiles {
std::string deviceInfo() {
    // Every entry point here answers "there is no device"; which reason it gives is the run's
    // question and not this build's. `--devices cpu` needs no device at all and always passes
    // (camel/execute/devices.h), so a run that selected the host only is answered by naming that
    // selection — the same sentence the CUDA build gives (capability.cpp). What this build can
    // serve is only what a run that wanted a device is told.
    throw BackendUnavailable(
        selectedHostOnly()
            ? hostOnlySelectionReason()
            : "tiles was built without CUDA Toolkit headers; install CUDA and rebuild");
}
bool available() { return false; }
void synchronizeDevice() { (void)deviceInfo(); }
std::string memoryStats() { return deviceInfo(); }
std::shared_ptr<const DeviceValue> placeOnDevice(std::shared_ptr<const DeviceValue>) {
    (void)deviceInfo();
    return {};
}
std::vector<std::shared_ptr<DeviceValue>> executeResident(std::shared_ptr<const Program>) {
    (void)deviceInfo();
    return {};
}
std::vector<std::shared_ptr<DeviceValue>>
executeRegionResident(std::shared_ptr<const Program>, std::span<const size_t>) {
    (void)deviceInfo();
    return {};
}
SubmittedProgram submitProgram(std::shared_ptr<const Program>) {
    (void)deviceInfo();
    return {};
}
std::shared_ptr<DeviceValue> uploadValue(const Shape &, DType, std::span<const std::byte>) {
    (void)deviceInfo();
    return {};
}
std::vector<std::shared_ptr<DeviceValue>> uploadValues(std::span<const HostLeaf>) {
    (void)deviceInfo();
    return {};
}
std::vector<std::vector<std::byte>> downloadValues(std::span<const DeviceValue *const> values) {
    std::vector<std::vector<std::byte>> result;
    result.reserve(values.size());
    for (const auto *value : values)
        result.push_back(downloadValue(*value));
    return result;
}
std::vector<std::byte> execute(std::shared_ptr<const Program>) {
    (void)deviceInfo();
    return {};
}
std::string benchmark(std::shared_ptr<const Program>) {
    (void)deviceInfo();
    return {};
}
} // namespace camel::tiles
#endif
