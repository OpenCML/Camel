// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Lower a bounded, independent f32 addition in the existing kernel IR to x64.

#include "tiles/internal/host_jit.h"
#include "camel/core/rtdata/func.h"
#include "camel/facts/facts.h"
#include "camel/facts/registration.h"
#include "camel/runtime/graph.h"
#include "tiles/device.h"

#if (defined(_M_X64) || defined(__x86_64__)) && (defined(_WIN32) || defined(__linux__))
#define CAMEL_TILES_HAS_HOST_ENCODER 1
#include <camel/jit/x64_encoder.h>
#include <xmmintrin.h>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#endif
#endif

#include <array>
#include <cerrno>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <system_error>
#include <unordered_map>
#include <utility>

namespace camel::tiles::kernel {

struct HostKernel::Image {
    void *mapping       = nullptr;
    size_t mappingBytes = 0;
    size_t bufferCount  = 0;
    std::array<size_t, 3> slots{};
    std::array<size_t, 3> byteCounts{};
    size_t stores = 0;

    Image()                         = default;
    Image(const Image &)            = delete;
    Image &operator=(const Image &) = delete;
    ~Image() {
#if defined(CAMEL_TILES_HAS_HOST_ENCODER) && defined(_WIN32)
        if (mapping)
            VirtualFree(mapping, 0, MEM_RELEASE);
#elif defined(CAMEL_TILES_HAS_HOST_ENCODER)
        if (mapping)
            munmap(mapping, mappingBytes);
#endif
    }
};

HostKernel::HostKernel(std::shared_ptr<const Image> image) : image_(std::move(image)) {}

bool HostKernel::canRun() {
#if defined(CAMEL_TILES_HAS_HOST_ENCODER)
    // Require round-to-nearest, gradual underflow and all SIMD exceptions masked.
    constexpr unsigned control   = 0x0000ffc0;
    constexpr unsigned canonical = 0x00001f80;
    return (_mm_getcsr() & control) == canonical;
#else
    return false;
#endif
}

#if defined(CAMEL_TILES_HAS_HOST_ENCODER)
namespace {

// A generated target has no clang function-sanitizer type descriptor. Keep the
// checked descriptor address mapped, as the FastVM x64 loader does.
constexpr size_t entryOffset = 16;
constexpr size_t maxElements = 4096;
constexpr std::array<uint8_t, 4> endBranch{0xf3, 0x0f, 0x1e, 0xfa};

struct Addition {
    const Loop &loop;
    const IndexBinding &position;
    std::array<const Access *, 3> accesses;
};

std::optional<Addition> matchAddition(const KernelBody &body) {
    if (body.faultSlot || body.statements.size() != 1)
        return std::nullopt;
    const auto *loop = std::get_if<Loop>(&body.statements.front());
    if (!loop || loop->body.size() != 5 || loop->unroll)
        return std::nullopt;
    const auto *position = std::get_if<IndexBinding>(&loop->body[0]);
    const auto *first    = std::get_if<Load>(&loop->body[1]);
    const auto *second   = std::get_if<Load>(&loop->body[2]);
    const auto *sum      = std::get_if<ScalarBinding>(&loop->body[3]);
    const auto *store    = std::get_if<Store>(&loop->body[4]);
    if (!position || !first || !second || !sum || !store || sum->value.type() != ScalarType::F32 ||
        store->value.symbolName() != sum->name)
        return std::nullopt;
    const auto operands = sum->value.operandsOf(ScalarOp::Add);
    if (operands.size() != 2)
        return std::nullopt;
    if (operands[0].symbolName() == second->name && operands[1].symbolName() == first->name)
        std::swap(first, second);
    if (operands[0].symbolName() != first->name || operands[1].symbolName() != second->name)
        return std::nullopt;
    return Addition{*loop, *position, {&first->source, &second->source, &store->target}};
}

bool overlaps(std::span<std::byte> first, std::span<std::byte> second) {
    if (first.empty() || second.empty())
        return false;
    const auto a = reinterpret_cast<uintptr_t>(first.data());
    const auto b = reinterpret_cast<uintptr_t>(second.data());
    return a <= b ? b - a < first.size() : a - b < second.size();
}

} // namespace
#endif

std::optional<HostKernel>
HostKernel::compile(const KernelBody &body, const SerialGrid &grid, std::string &reason) {
    validateBody(body);
    reason.clear();
    const auto unavailable = [&](std::string why) -> std::optional<HostKernel> {
        reason = std::move(why);
        return std::nullopt;
    };
#if defined(CAMEL_TILES_HAS_HOST_ENCODER)
    const auto addition = matchAddition(body);
    const size_t lanes  = size_t(grid.blockX) * grid.gridX;
    if (!addition || !lanes || lanes > maxElements || grid.blockY != 1 || grid.gridY != 1 ||
        addition->loop.step != lanes || !addition->loop.end.symbols().empty())
        return unavailable("host JIT requires an independent f32 addition launch");
    auto image         = std::make_shared<Image>();
    image->bufferCount = body.buffers.size();
    for (size_t i = 0; i < image->slots.size(); ++i) {
        const size_t slot  = addition->accesses[i]->buffer;
        const auto &buffer = body.buffers.at(slot);
        if (buffer.space != MemorySpace::Global || buffer.type != ScalarType::F32 ||
            buffer.writable != (i == 2) ||
            buffer.extent >
                static_cast<size_t>(std::numeric_limits<int32_t>::max()) / sizeof(float))
            return unavailable("host JIT requires separate global f32 output storage");
        image->slots[i]      = slot;
        image->byteCounts[i] = buffer.extent * sizeof(float);
    }
    const auto bound = addition->loop.end.evaluate({});
    if (bound > maxElements || image->byteCounts[2] != bound * sizeof(float))
        return unavailable("host JIT addition exceeds its specialization limit or output extent");

    std::vector<uint8_t> code(endBranch.begin(), endBranch.end());
    jit::x64::Encoder out(code);
    constexpr uint8_t table = 6; // R10 is volatile on both ABIs.
#ifdef _WIN32
    out.emitMovRegReg(table, 1); // Windows x64 passes the pointer table in RCX.
#else
    out.emitMovRegReg(table, 8); // System V passes the pointer table in RDI.
#endif
    // These base registers are volatile on both ABIs. The leaf neither touches
    // the stack nor needs an unwind record. Use the x64 encoder's register map,
    // REX and displacement methods for memory operands outside the VM frame.
    constexpr std::array<uint8_t, 3> bases{4, 5, 7}; // R8, R9, R11
    const auto disp32 = [](uint8_t reg, uint8_t base) {
        return static_cast<uint8_t>(0x80 | ((reg & 7) << 3) | (base & 7));
    };
    for (size_t i = 0; i < bases.size(); ++i) {
        const auto reg  = out.hw(bases[i]);
        const auto base = out.hw(table);
        out.emitRex(true, reg, base);
        out.emitBytes({0x8b, disp32(reg, base)});
        out.emitDisp32(static_cast<int32_t>(i * sizeof(void *)));
    }
    const auto f32Memory = [&](uint8_t opcode, size_t buffer, int32_t offset) {
        const auto base = out.hw(bases[buffer]);
        out.emitByte(0xf3);
        out.emitRex(false, 0, base);
        out.emitBytes({0x0f, opcode, disp32(0, base)});
        out.emitDisp32(offset);
    };
    std::vector<bool> stored(bound);
    // The current CPU target resolves the physical grid and index expressions during
    // specialization. The emitted leaf loads and writes the invocation's buffers directly.
    for (size_t lane = 0; lane < lanes; ++lane) {
        std::unordered_map<std::string, uint64_t> indices{
            {"thread_x", lane % grid.blockX},
            {"block_x", lane / grid.blockX},
            {"thread_y", 0},
            {"thread_z", 0},
            {"block_y", 0},
            {"block_z", 0}};
        for (uint64_t index = addition->loop.begin.evaluate(indices); index < bound;
             index += lanes) {
            indices[addition->loop.index]    = index;
            indices[addition->position.name] = addition->position.value.evaluate(indices);
            std::array<int32_t, 3> offsets{};
            for (size_t i = 0; i < offsets.size(); ++i) {
                const auto at = addition->accesses[i]->evaluate(indices);
                if (!at || *at >= image->byteCounts[i] / sizeof(float))
                    return unavailable("host JIT addition has a masked or out-of-range access");
                offsets[i] = static_cast<int32_t>(*at * sizeof(float));
            }
            const size_t destination = offsets[2] / sizeof(float);
            if (stored[destination])
                return unavailable("host JIT addition stores an output more than once");
            stored[destination] = true;
            ++image->stores;
            f32Memory(0x10, 0, offsets[0]); // MOVSS xmm0, [input]
            f32Memory(0x58, 1, offsets[1]); // ADDSS xmm0, [input]
            f32Memory(0x11, 2, offsets[2]); // MOVSS [output], xmm0
        }
    }
    if (image->stores != bound)
        return unavailable("host JIT addition does not cover its output");
    out.movRaxImm64(image->stores);
    out.ret();

    image->mappingBytes = entryOffset + code.size();
#ifdef _WIN32
    image->mapping =
        VirtualAlloc(nullptr, image->mappingBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (!image->mapping)
        throw std::system_error(GetLastError(), std::system_category(), "VirtualAlloc");
#else
    image->mapping = mmap(
        nullptr,
        image->mappingBytes,
        PROT_READ | PROT_WRITE,
        MAP_PRIVATE | MAP_ANONYMOUS,
        -1,
        0);
    if (image->mapping == MAP_FAILED) {
        image->mapping = nullptr;
        throw std::system_error(errno, std::generic_category(), "mmap");
    }
#endif
    std::memset(image->mapping, 0, entryOffset);
    auto *entry = static_cast<char *>(image->mapping) + entryOffset;
    std::memcpy(entry, code.data(), code.size());
#ifdef _WIN32
    DWORD previousProtection = 0;
    if (!VirtualProtect(
            image->mapping,
            image->mappingBytes,
            PAGE_EXECUTE_READ,
            &previousProtection)) {
        const auto error = GetLastError();
        if (error == ERROR_ACCESS_DENIED || error == ERROR_DYNAMIC_CODE_BLOCKED)
            return unavailable("system policy disallows executable memory");
        throw std::system_error(error, std::system_category(), "VirtualProtect");
    }
    if (!FlushInstructionCache(GetCurrentProcess(), entry, code.size()))
        throw std::system_error(GetLastError(), std::system_category(), "FlushInstructionCache");
#else
    if (mprotect(image->mapping, image->mappingBytes, PROT_READ | PROT_EXEC) != 0) {
        const int error = errno;
        if (error == EPERM || error == EACCES)
            return unavailable("system policy disallows executable memory");
        throw std::system_error(error, std::generic_category(), "mprotect");
    }
    __builtin___clear_cache(entry, entry + code.size());
#endif
    return HostKernel(std::move(image));
#else
    (void)grid;
    return unavailable("host JIT requires x64 Windows or Linux");
#endif
}

size_t HostKernel::run(std::span<std::span<std::byte>> buffers) const {
#if defined(CAMEL_TILES_HAS_HOST_ENCODER)
    if (!canRun())
        throw std::runtime_error("the host JIT floating-point environment is unsupported");
    if (buffers.size() != image_->bufferCount)
        throw std::invalid_argument("host JIT buffer count does not match the body");
    std::array<void *, 3> pointers{};
    for (size_t i = 0; i < pointers.size(); ++i) {
        auto buffer = buffers[image_->slots[i]];
        if (buffer.size() != image_->byteCounts[i])
            throw std::invalid_argument("host JIT buffer byte count does not match the body");
        pointers[i] = buffer.data();
    }
    const auto output = buffers[image_->slots[2]];
    if (overlaps(output, buffers[image_->slots[0]]) || overlaps(output, buffers[image_->slots[1]]))
        throw std::invalid_argument("host JIT addition output overlaps an input");
    using Entry       = size_t (*)(void *const *);
    const auto entry  = reinterpret_cast<Entry>(static_cast<char *>(image_->mapping) + entryOffset);
    const auto stores = entry(pointers.data());
    if (stores != image_->stores)
        throw std::runtime_error("host JIT addition returned an invalid store count");
    return stores;
#else
    (void)buffers;
    throw std::logic_error("host JIT cannot run on this platform");
#endif
}

namespace {
// Target is fixed for a module build. The fact store also keys by graph revision and declaration
// epoch. Each cached image owns only its sealed instructions and buffer layout.
constexpr uint64_t x64SseTarget = 0x7836347373650001ULL;
} // namespace

CAMEL_FACT_KIND(
    camel::tiles::kernel, hostImageKind,
    ::camel::facts::registerKind<std::shared_ptr<const HostKernel>>(
        ::camel::facts::Kind<std::shared_ptr<const HostKernel>>{
            .key               = "tiles.host_f32_add",
            .owner             = "tiles",
            .cls               = ::camel::facts::Class::Target,
            .scope             = ::camel::facts::Scope::Graph,
            .dependence        = ::camel::facts::Dependence::Anchors,
            .readsDeclarations = true,
            .print             = [](const std::shared_ptr<const HostKernel> &) {
                return std::string("x64 SSE f32 addition");
            }}));

std::shared_ptr<const HostKernel> hostExecutable(
    Function *function, camel::facts::Store &facts, camel::core::context::Context &context,
    std::string &reason) {
    if (!HostKernel::canRun()) {
        reason = "host architecture or floating-point environment is unsupported";
        return {};
    }
    const camel::facts::Anchor anchor{function->graph(), camel::facts::kWholeGraph};
    if (auto cached =
            facts.get<std::shared_ptr<const HostKernel>>(hostImageKind(), anchor, x64SseTarget))
        return *cached;
    const auto program = compileTypes(function, facts, context);
    if (program.launches.size() != 1 || program.outputs.size() != 1 ||
        program.launches.front().node != program.outputs.front()) {
        reason = "requires one output of one launch";
        return {};
    }
    auto launch      = program.launches.front();
    const auto &root = program.nodes.at(launch.node);
    if (launch.implementation != "standard" || root.op != "add" || root.dtype != DType::F32 ||
        root.inputs.size() != 2 || launch.members.size() != 1) {
        reason = "requires one standard f32 addition";
        return {};
    }
    for (const auto input : root.inputs) {
        if (program.nodes.at(input).op != "input") {
            reason = "requires two input buffers";
            return {};
        }
    }
    const auto body = serialBody(program, launch);
    auto executable = HostKernel::compile(
        body,
        {launch.blockX, launch.blockY, launch.gridX, launch.gridY},
        reason);
    if (!executable)
        return {};
    auto image = std::make_shared<const HostKernel>(std::move(*executable));
    facts.put(hostImageKind(), anchor, image, x64SseTarget);
    return image;
}

std::optional<HostResult>
executeHostProgram(const HostKernel &kernel, const Program &program, std::string &reason) {
    validatePlan(program);
    const auto output = program.outputs.at(0);
    const auto &root  = program.nodes.at(output);
    for (const auto input : root.inputs) {
        const auto &node = program.nodes.at(input);
        if (node.resident && node.resident->placement.device_type != core::array::kDLCPU) {
            reason = "requires host inputs";
            return std::nullopt;
        }
    }
    // serialBody's global buffer table is in program-node order. Bind only the two actual
    // operands; shape-only formal parameters have no payload at all.
    std::vector<std::vector<std::byte>> storage(program.nodes.size());
    for (const auto input : root.inputs) {
        const auto &node = program.nodes[input];
        storage[input]   = node.resident ? downloadValue(*node.resident) : hostStorage(node);
    }
    storage[output].resize(bytes(root));
    std::vector<std::span<std::byte>> buffers;
    for (auto &bytes : storage)
        buffers.emplace_back(bytes);
    const auto stores = kernel.run(buffers);
    return HostResult{root.shape, root.dtype, std::move(storage[output]), stores};
}

} // namespace camel::tiles::kernel
