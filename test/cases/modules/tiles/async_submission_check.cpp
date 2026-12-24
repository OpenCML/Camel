/**
 * Copyright (c) 2024 the OpenCML Organization
 * Camel is licensed under the MIT license: https://opensource.org/license/mit
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND.
 * Author: Camel Contributors
 * Created: Oct. 18, 2026
 * Updated: Dec. 25, 2026
 * Supported by: National Key Research and Development Program of China
 */

// Execute real asynchronous native chains without publishing pending Camel values.
#include "camel/core/error/runtime.h"
#include "camel/core/mm.h"
#include "camel/core/mm/block.h"
#include "camel/core/mm/root_handle.h"
#include "camel/core/operator_table.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/type/composite/array.h"
#include "src/stdlib/nn/adam_correction.h"
#include "src/stdlib/tensor/kernels/update.h"
#include "adam_temporary_slots.h"
#include "tiles/device.h"
#include "tiles/internal/capability.h"
#include "tiles/internal/cuda_backend.h"
#include "tiles/internal/cuda_submission.h"
#include "tiles/internal/mixed_gemm.h"
#include "tiles/internal/profile_hooks.h"
#include "tiles/internal/resident_block.h"
#include "tiles/internal/submission.h"
#include "tiles/program.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <climits>
#include <cmath>
#include <cstring>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <thread>

using namespace camel::tiles;
using namespace camel::tiles::cuda_detail;
void testAsyncFailuresAndConcurrency();
void runMemoryPoolChecks();

namespace {
void require(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}

std::shared_ptr<const Program> generated(Program program) {
    generate(program);
    return std::make_shared<const Program>(std::move(program));
}

Program identity(std::shared_ptr<const DeviceValue> input) {
    Program p;
    p.nodes = {
        {.op       = "input",
         .shape    = input->shape,
         .dtype    = input->dtype,
         .resident = std::move(input)}};
    p.outputs = {0};
    return p;
}

Program twice(std::shared_ptr<const DeviceValue> input) {
    auto p = identity(std::move(input));
    p.nodes.push_back(
        {.op = "add", .shape = p.nodes[0].shape, .inputs = {0, 0}, .dtype = p.nodes[0].dtype});
    p.outputs = {1};
    return p;
}

std::vector<uint32_t> bits(const DeviceValue &value) {
    const auto bytes = downloadValue(value);
    require(bytes.size() % sizeof(uint32_t) == 0, "invalid result byte count");
    std::vector<uint32_t> result(bytes.size() / sizeof(uint32_t));
    if (!bytes.empty())
        std::memcpy(result.data(), bytes.data(), bytes.size());
    return result;
}

void testAdamTemporarySlots() {
    using camel::tensor::kernels::AdaptiveUpdateRates;
    using camel::tensor::kernels::adaptiveUpdateOne;
    adam_temporary_test::checkPlan();
    const auto compact = std::make_shared<Program>(adam_temporary_test::program(false));
    const auto visible = std::make_shared<Program>(adam_temporary_test::program(true));
    const auto compactValues = executeResident(compact);
    const auto visibleValues = executeResident(visible);
    for (size_t i = 0; i < compactValues.size(); ++i)
        require(downloadValue(*compactValues[i]) == downloadValue(*visibleValues[i]),
                "donating a temporary changed an Adam result or initial input");
    const AdaptiveUpdateRates rates{.lr = .01, .beta1 = .9, .beta2 = .999, .eps = 1e-8,
                                    .correct1 = .1, .correct2 = .001};
    std::array<std::vector<uint32_t>, 3> old, updated;
    for (size_t i = 0; i < 3; ++i) {
        old[i] = bits(*visibleValues.at(13 + i));
        updated[i] = bits(*compactValues.at(i));
    }
    for (size_t lane = 0; lane < 4; ++lane) {
        auto param = compact->nodes[0].data[lane], grad = compact->nodes[1].data[lane];
        auto mean = compact->nodes[2].data[lane], variance = compact->nodes[3].data[lane];
        for (const auto *expected : {&old, &updated}) {
            double p, m, v;
            adaptiveUpdateOne(rates, param, grad, mean, variance, p, m, v);
            param = static_cast<float>(p);
            mean = static_cast<float>(m);
            variance = static_cast<float>(v);
            require((*expected)[0][lane] == std::bit_cast<uint32_t>(param) &&
                        (*expected)[1][lane] == std::bit_cast<uint32_t>(mean) &&
                        (*expected)[2][lane] == std::bit_cast<uint32_t>(variance),
                    "Adam old or updated state differs from host bits");
        }
    }
    std::cout << "tiles Adam temporaries: 16 values in 13 slots, visible old state in 16; "
                 "both GPU updates match host bits\n";
}

void testNativeGemm() {
    auto backend = sharedBackend();
    Resources first(backend), second(backend);
    auto &api             = backend->api;
    const auto getCurrent = api.driver.symbol<decltype(&::cuCtxGetCurrent)>("cuCtxGetCurrent");
    const auto current    = [&] {
        CUcontext context = nullptr;
        api.check(getCurrent(&context), "query GEMM caller context");
        return context;
    };
    const auto callerContext = current();
    std::unique_ptr<MixedGemm> firstGemm, secondGemm;
    try {
        firstGemm  = std::make_unique<MixedGemm>(backend, first.stream);
        secondGemm = std::make_unique<MixedGemm>(backend, second.stream);
    } catch (const GemmUnavailable &error) {
        std::cout << "tiles cuBLAS: skipped (" << error.what() << ")\n";
        return;
    }
    require(current() == callerContext, "native GEMM construction changed the caller context");
    require(first.stream != second.stream, "cuBLAS test needs distinct streams");
    require(firstGemm->supports(GemmPrecision::F32), "f32 GEMM was rejected by capability");
    const auto preciseValue = std::bit_cast<float>(0x3f800001U);
    Program p;
    p.nodes = {
        {.op = "input", .shape = {2, 2}, .data = {preciseValue, 0, 0, 2}},
        {.op = "input", .shape = {2, 3}, .data = {1, -1, 0, 2, 3, 4}},
        {.op = "matmul", .shape = {2, 3}, .inputs = {0, 1}}};
    const auto submit = [&](Resources &resources, MixedGemm &gemm, GemmPrecision precision) {
        std::vector<CUdeviceptr> pointers;
        {
            Current activate(api, backend->context);
            for (const auto &node : p.nodes) {
                pointers.push_back(resources.allocate(bytes(node)));
                if (node.data.empty())
                    continue;
                void *staging = resources.allocateHost(bytes(node));
                std::memcpy(staging, node.data.data(), bytes(node));
                api.check(
                    api.cuMemcpyHtoDAsync(pointers.back(), staging, bytes(node), resources.stream),
                    "upload native GEMM input");
            }
        }
        gemm.run(p, p.nodes.back(), pointers, precision);
        require(current() == callerContext, "native GEMM changed the caller context");
        auto *result = static_cast<float *>(resources.allocateHost(bytes(p.nodes.back())));
        {
            Current activate(api, backend->context);
            api.check(
                api.cuMemcpyDtoHAsync(
                    result,
                    pointers.back(),
                    bytes(p.nodes.back()),
                    resources.stream),
                "queue native GEMM result");
        }
        return result;
    };
    const auto *a      = submit(first, *firstGemm, GemmPrecision::F32);
    const auto *b      = submit(second, *secondGemm, GemmPrecision::F32);
    const float *mixed = nullptr;
    if (firstGemm->supports(GemmPrecision::BF16)) {
        p.nodes.front().data.front() = 3;
        mixed                        = submit(first, *firstGemm, GemmPrecision::BF16);
    }
    {
        Current activate(api, backend->context);
        api.check(api.cuStreamSynchronize(first.stream), "finish first native GEMM stream");
        api.check(api.cuStreamSynchronize(second.stream), "finish second native GEMM stream");
    }
    const std::array expected{preciseValue, -preciseValue, 0.0f, 4.0f, 6.0f, 8.0f};
    require(
        std::memcmp(a, expected.data(), sizeof(expected)) == 0 &&
            std::memcmp(b, expected.data(), sizeof(expected)) == 0,
        "cuBLAS f32 changed the low mantissa bit or stream results differed");
    if (mixed) {
        const std::array bf16{3.0f, -3.0f, 0.0f, 4.0f, 6.0f, 8.0f};
        require(
            std::equal(bf16.begin(), bf16.end(), mixed),
            "existing BF16 mode changed when sharing the f32 handle");
    }
    firstGemm.reset();
    secondGemm.reset();
    require(current() == callerContext, "native GEMM teardown changed the caller context");
    std::cout << "tiles cuBLAS: exact f32 inputs, stream ordering and context restoration passed\n";
    if (mixed)
        std::cout << "tiles cuBLAS: BF16 and f32 share a handle correctly\n";
}

std::shared_ptr<const Program> testGemmProgram() {
    namespace sem = camel::core::sem;
    const std::string uri = "tilestest:gemm_fallback";
    const auto f32 = camel::core::type::TypeCode::Float32;
    auto &table = camel::core::OperatorTable::instance();
    const auto id = table.intern(uri);
    sem::OperatorSemantics declaration{
        .key = sem::OperatorKey::of(uri),
        .laws = {{.name = "fma", .kind = sem::LawKind::FmaChain,
                  .input = f32, .accumulator = f32, .result = f32}}};
    table.declareSemantics(uri, declaration);
    Program p;
    p.contracts = {{.uri = uri, .key = declaration.key, .declaration = table.semantics(id)}};
    p.nodes = {{.op = "input", .shape = {2, 2}, .data = {1, 2, 3, 4}},
               {.op = "input", .shape = {2, 3}, .data = {5, 6, 7, 8, 9, 10}},
               {.op = "matmul", .shape = {2, 3}, .inputs = {0, 1}, .allowLibraryMatmul = true,
                .semantic = 0}};
    p.outputs = {2};
    auto &map = p.nodes.back().indexing.emplace();
    const auto row = map.exprs.dim(0), col = map.exprs.dim(1), inner = map.exprs.dim(2);
    const auto two = map.exprs.constant(2), three = map.exprs.constant(3);
    map.domain.dims = {{"row", two, sem::DimRole::Parallel}, {"col", three, sem::DimRole::Parallel},
                       {"inner", two, sem::DimRole::Reduction}};
    map.norm = {{.kind = sem::AccessKind::Affine, .coords = {row, inner}},
                {.kind = sem::AccessKind::Affine, .coords = {inner, col}}};
    map.output = {.coords = {row, col}, .mode = sem::WriteMode::Combine};
    map.law = 0;
    const auto program = generated(std::move(p));
    require(program->launches.size() == 1 && program->launches.front().implementation == "cublas_f32",
            "GEMM fixture did not select an f32 library GEMM");
    return program;
}

void testGemmAllocationFailure(const std::shared_ptr<const Program> &program) {
    bool namedAllocation = false;
    try {
        (void)submitWithGemmFactory(program, [](auto, auto) -> std::shared_ptr<MixedGemm> {
            throw GemmAllocationFailure("cuBLAS create failed with CUBLAS_STATUS_ALLOC_FAILED");
        });
    } catch (const std::runtime_error &error) {
        const std::string_view message(error.what());
        namedAllocation = message.contains("CUBLAS_STATUS_ALLOC_FAILED") &&
                          message.contains("output tensor f32[2,3] at node 2 (matmul)") &&
                          message.contains("24 logical output bytes");
    }
    require(
        namedAllocation,
        "a GEMM allocation failure did not identify its output tensor and size");
    std::cout << "tiles f32 GEMM: allocation failure names the output tensor and size\n";
}

struct CaptureAllocationProbe {
    decltype(&::cuMemAlloc) allocate = nullptr;
    size_t calls = 0;
    size_t failAt = SIZE_MAX;
    size_t failures = 0;
    size_t kernels = 0;
};
CaptureAllocationProbe *captureAllocation = nullptr;

CUresult CUDAAPI captureMemAlloc(CUdeviceptr *address, size_t size) {
    auto &probe = *captureAllocation;
    ++probe.calls;
    if (probe.calls == probe.failAt || (probe.calls > probe.failAt && probe.calls - probe.failAt == 1)) {
        ++probe.failures;
        return CUDA_ERROR_OUT_OF_MEMORY;
    }
    return probe.allocate(address, size);
}

void testCaptureStorageAllocationFailure() {
    Program p;
    p.nodes = {
        {.op = "input", .shape = {256}, .data = std::vector<float>(256, 3)},
        {.op = "input", .shape = {512}, .data = std::vector<float>(512, -5)},
        {.op = "reindex", .shape = {256}, .inputs = {0}, .strides = {1}},
        {.op = "reindex", .shape = {512}, .inputs = {1}, .strides = {1}},
        {.op = "reindex", .shape = {1}, .inputs = {2}, .strides = {1}},
        {.op = "reindex", .shape = {1}, .inputs = {3}, .strides = {1}},
    };
    p.outputs = {2, 3, 4, 5};
    const auto program = generated(std::move(p));
    const size_t captures[] = {0, 1};
    const auto proposed = planCaptureStorage(*program, captures, MemoryPool::capacityFor);
    require(proposed && proposed->retainedInputs.size() == 2,
            "capture storage fixture did not produce two optional slots");

    const auto device = sharedBackend();
    auto &pool = device->pool(PoolKind::Device);
    CaptureAllocationProbe probe{.allocate = device->api.cuMemAlloc};
    std::vector<std::vector<uint32_t>> expected;
    {
        struct Restore {
            Api &api;
            decltype(&::cuMemAlloc) allocation;
            void (*kernel)(const char *);
            ~Restore() {
                api.cuMemAlloc = allocation;
                profile_hooks::kernel = kernel;
                captureAllocation = nullptr;
            }
        } restore{device->api, device->api.cuMemAlloc, profile_hooks::kernel};
        captureAllocation = &probe;
        device->api.cuMemAlloc = captureMemAlloc;
        profile_hooks::kernel = [](const char *) { ++captureAllocation->kernels; };

        size_t oldCalls, oldKernels, oldLive;
        pool.trim();
        {
            const auto baseline = submitProgram(program);
            oldCalls = probe.calls;
            oldKernels = probe.kernels;
            oldLive = pool.stats().liveBytes;
            require(oldKernels == program->launches.size() && oldKernels > 0,
                    "the capture storage fixture did not record its launches");
            baseline.completion->wait();
            for (const auto &value : baseline.outputs)
                expected.push_back(bits(*value));
        }
        pool.trim();
        probe.calls = probe.kernels = 0;
        probe.failAt = oldCalls + 2;
        const auto result = submitWithGemmFactory(program, {}, captures);
        require(probe.failures == 2 && probe.calls == oldCalls + 3,
                "the second optional allocation did not exhaust its single retry");
        require(pool.stats().liveBytes == oldLive &&
                    pool.stats().idleBytes >= MemoryPool::capacityFor(sizeof(float)),
                "the first optional lease was not returned after the second failed");
        require(probe.kernels == oldKernels, "optional allocation failure repeated a launch");
        require(result.outputs.size() == expected.size() + 2 &&
                    !result.outputs[expected.size()] && !result.outputs.back(),
                "the fallback published an overwritten input");
        result.completion->wait();
        for (size_t i = 0; i < expected.size(); ++i)
            require(bits(*result.outputs[i]) == expected[i], "optional failure changed old-plan output");
    }
    {
        Current current(device->api, device->context);
        pool.trim();
        // Seed enough equally sized idle allocations to cover the mandatory slots and table.
        // An optional slot of this size consumes the whole first input but half the second.
        std::vector<MemoryPool::Block> seeds;
        for (size_t i = 0; i < program->storage.bytes.size() + 3; ++i)
            seeds.push_back(pool.checkout(bytes(program->nodes[0])));
        for (auto block : seeds)
            pool.release(block);
        const auto result = submitWithGemmFactory(program, {}, captures);
        result.completion->wait();
        require(result.outputs.size() == expected.size() + 2 &&
                    !result.outputs[expected.size()] && result.outputs.back(),
                "one oversized optional slot discarded an independent captured input");
        require(bits(*result.outputs.back()) ==
                    std::vector<uint32_t>(512, std::bit_cast<uint32_t>(-5.0f)),
                "retained input contains a later occupant's data");
        for (size_t i = 0; i < expected.size(); ++i)
            require(bits(*result.outputs[i]) == expected[i], "partial retention changed an output");
    }
    std::cout << "tiles capture storage: the second optional slot can fail without replay or a lease leak\n";
}

void testMissingGemmLibrary() {
    const auto program = testGemmProgram();
    testGemmAllocationFailure(program);
    unsigned attempts = 0;
    const auto result = submitWithGemmFactory(program, [&](auto, auto) -> std::shared_ptr<MixedGemm> {
        ++attempts;
        throw GemmUnavailable("test cuBLAS library is unavailable");
    });
    result.completion->wait();
    const std::array<float, 6> expected{21, 24, 27, 47, 54, 61};
    const auto payload = downloadValue(*result.outputs.at(0));
    require(attempts == 1 && payload.size() == sizeof(expected) &&
                std::memcmp(payload.data(), expected.data(), sizeof(expected)) == 0,
            "missing optional library did not execute the generated matrix kernel");
    bool propagated = false;
    try {
        (void)submitWithGemmFactory(program, [](auto, auto) -> std::shared_ptr<MixedGemm> {
            throw std::runtime_error("test GEMM initialization error");
        });
    } catch (const std::runtime_error &error) {
        propagated = std::string(error.what()) == "test GEMM initialization error";
    }
    require(propagated, "a GEMM initialization error was treated as a missing library");

    std::cout << "tiles f32 GEMM: missing library runs the generated kernel and other errors propagate\n";

    auto backend = sharedBackend();
    const auto before = MixedGemm::stats(*backend);
    bool available = false;
    const auto factory = [&](std::shared_ptr<Backend> owner, CUstream stream) {
        auto handle = std::make_shared<MixedGemm>(std::move(owner), stream);
        available = true;
        return handle;
    };
    const auto first = submitWithGemmFactory(program, factory);
    if (!available) {
        first.completion->wait();
        std::cout << "tiles GEMM handle reuse: skipped (no cuBLAS library)\n";
        return;
    }
    const auto second = submitWithGemmFactory(program, factory);
    const auto pending = MixedGemm::stats(*backend);
    const size_t initialReuse = std::min(before.idle, size_t{2});
    require(pending.created == before.created + 2 - initialReuse &&
                pending.reused == before.reused + initialReuse &&
                pending.idle == before.idle - initialReuse,
            "independent pending GEMM submissions did not hold exclusive handles");

    first.completion->wait();
    const auto drained = MixedGemm::stats(*backend);
    require(drained.idle == pending.idle + 1, "observed completion did not return its GEMM handle");
    const auto third = submitWithGemmFactory(program, factory);
    const auto reused = MixedGemm::stats(*backend);
    require(reused.created == drained.created && reused.reused == drained.reused + 1 &&
                reused.idle == drained.idle - 1,
            "the next stream did not reuse the completed GEMM handle");
    for (const auto *submitted : {&first, &second, &third}) {
        const auto bytes = downloadValue(*submitted->outputs.at(0));
        require(bytes.size() == sizeof(expected) &&
                    std::memcmp(bytes.data(), expected.data(), sizeof(expected)) == 0,
                "pooled GEMM changed the matrix output");
    }
    std::cout << "tiles GEMM handle reuse: independent submissions and completed reuse passed"
              << " created=" << reused.created - before.created
              << " reused=" << reused.reused - before.reused << '\n';
}

void testNativeChain() {
    Program p;
    p.nodes = {
        {.op = "input", .shape = {8}, .data = {0, -0.0f, 0.5f, -0.5f, 1, -1, 3, -7}},
        {.op = "add", .shape = {8}, .inputs = {0, 0}}};
    p.outputs                                   = {1};
    auto source                                 = generated(std::move(p));
    std::weak_ptr<const Program> sourceLifetime = source;
    auto producer                               = submitProgram(source);
    auto first = std::dynamic_pointer_cast<Submission>(producer.completion);
    require(bool(first), "CUDA submission completion missing");
    std::weak_ptr<DeviceCompletion> producerLifetime = first;
    const auto producerStream                        = first->stream();
    source.reset();
    auto consumer = submitProgram(generated(twice(producer.outputs.at(0))));
    auto second   = std::dynamic_pointer_cast<Submission>(consumer.completion);
    require(
        second && producerStream != second->stream(),
        "producer/consumer did not use distinct streams");
    producer.outputs.clear();
    producer.completion.reset();
    first.reset();
    second.reset();
    consumer.completion->wait();
    const std::vector<uint32_t> expected = {
        0,
        0x80000000U,
        0x40000000U,
        0xc0000000U,
        0x40800000U,
        0xc0800000U,
        0x41400000U,
        0xc1e00000U};
    require(bits(*consumer.outputs.at(0)) == expected, "cross-stream computation bits mismatch");
    require(sourceLifetime.expired(), "completed submission retained its program snapshot");
    require(producerLifetime.expired(), "completed consumer retained its producer submission");
    auto repeated    = identity(consumer.outputs.at(0));
    repeated.outputs = {0, 0};
    auto aliases     = submitProgram(generated(std::move(repeated)));
    consumer.outputs.clear();
    consumer.completion.reset();
    aliases.completion->wait();
    require(
        bits(*aliases.outputs.at(0)) == expected && bits(*aliases.outputs.at(1)) == expected,
        "zero-launch duplicate identity lost its producer");
    Program empty;
    empty.nodes      = {{.op = "input", .shape = {0, 3}}};
    empty.outputs    = {0};
    auto emptyResult = submitProgram(generated(std::move(empty)));
    emptyResult.completion->wait();
    require(downloadValue(*emptyResult.outputs.at(0)).empty(), "empty submission returned bytes");
    std::cout
        << "tiles async chain: distinct streams, exact bits, identities and empty outputs passed\n";
}

// This test submits on one host thread and observes real CUDA API calls.
struct RegionWaitProbe {
    Api &api;
    decltype(Api::cuEventSynchronize) synchronizeEvent;
    decltype(Api::cuStreamSynchronize) synchronizeStream;
    decltype(Api::cuMemcpyDtoHAsync) readAsync;
    decltype(profile_hooks::toDevice) upload;
    decltype(profile_hooks::toHost) download;
    size_t eventWaits = 0, streamWaits = 0, uploaded = 0, downloaded = 0;
    size_t reads = 0, readBytes = 0;
    CUdeviceptr readAddress = 0;
    inline static thread_local RegionWaitProbe *active = nullptr;

    explicit RegionWaitProbe(Api &api)
        : api(api), synchronizeEvent(api.cuEventSynchronize),
          synchronizeStream(api.cuStreamSynchronize), readAsync(api.cuMemcpyDtoHAsync),
          upload(profile_hooks::toDevice),
          download(profile_hooks::toHost) {
        active = this;
        api.cuEventSynchronize = waitEvent;
        api.cuStreamSynchronize = waitStream;
        api.cuMemcpyDtoHAsync = copyToHost;
        profile_hooks::toDevice = [](uint64_t size) { active->uploaded += size; };
        profile_hooks::toHost = [](uint64_t size) { active->downloaded += size; };
    }
    ~RegionWaitProbe() {
        api.cuEventSynchronize = synchronizeEvent;
        api.cuStreamSynchronize = synchronizeStream;
        api.cuMemcpyDtoHAsync = readAsync;
        profile_hooks::toDevice = upload;
        profile_hooks::toHost = download;
        active = nullptr;
    }
    static CUresult CUDAAPI waitEvent(CUevent event) {
        ++active->eventWaits;
        return active->synchronizeEvent(event);
    }
    static CUresult CUDAAPI waitStream(CUstream stream) {
        ++active->streamWaits;
        return active->synchronizeStream(stream);
    }
    static CUresult CUDAAPI copyToHost(
        void *destination, CUdeviceptr source, size_t size, CUstream stream) {
        ++active->reads;
        active->readAddress = source;
        active->readBytes += size;
        return active->readAsync(destination, source, size, stream);
    }
};

void testResidentView() {
    namespace core = camel::core;
    const std::array payload{9.0f, 8.0f, 7.0f, 6.0f, 5.0f, 4.0f, 3.0f, 2.0f};
    const auto uploaded = uploadValue({8}, DType::F32, std::as_bytes(std::span(payload)));
    const auto backend = sharedBackend();
    RegionWaitProbe probe(backend->api);
    auto &pool = backend->pool(PoolKind::Device);
    const auto allocations = pool.stats().checkouts;
    auto *arrayType = core::type::ArrayType::create(core::type::Type::Float32());
    core::mm::RootHandle original(core::mm::autoSpace(), "tiles test original");
    core::mm::RootHandle middle(core::mm::autoSpace(), "tiles test middle view");
    core::mm::RootHandle empty(core::mm::autoSpace(), "tiles test empty view");
    std::shared_ptr<DeviceValue> view, zero;
    {
        core::mm::NoCollectionScope noCollection;
        auto *array = core::rtdata::fromSlot<Array *>(residentArrayValue(arrayType, uploaded));
        original.reset(array, arrayType);
        auto *slice = Array::view(array, Shape{2}, 3);
        auto *tail = Array::view(array, Shape{0}, 8);
        middle.reset(slice, arrayType);
        empty.reset(tail, arrayType);
        auto *block = array->block();
        require(block && slice->block() == block && tail->block() == block,
                "ordinary Array views did not share the native Block identity");
        const auto device = block->device();
        require(device.device_type == core::array::kDLCUDA &&
                    device.device_id == configuredCudaOrdinal().value_or(0) &&
                    reinterpret_cast<uintptr_t>(block->data()) == uploaded->address,
                "ordinary Array block did not retain its CUDA device, ordinal, and native address");
        view = borrowResidentBlock(*slice);
        zero = borrowResidentBlock(*tail);
        require(view && zero && view->block.get() == block && zero->block.get() == block &&
                    view->owner == uploaded->owner && zero->owner == uploaded->owner &&
                    view->shape == Shape{2} && zero->shape == Shape{0} &&
                    view->offset == 3 * sizeof(float) && zero->offset == sizeof(payload) &&
                    view->address == uploaded->address + view->offset &&
                    zero->address == uploaded->address + zero->offset &&
                    view->placement.device_type == device.device_type &&
                    view->placement.device_id == device.device_id &&
                    zero->placement.device_type == device.device_type &&
                    zero->placement.device_id == device.device_id,
                "the borrowed resident values lost their native owner or view byte range");
        bool hostFault = false;
        std::ostringstream output;
        try {
            slice->print(output, arrayType);
        } catch (const core::error::RuntimeFault &fault) {
            hostFault = fault.diag() == core::error::RuntimeDiag::HostArrayAccess;
        }
        require(hostFault && output.str().empty(), "printing a device view did not reject host access");
    }
    require(pool.stats().checkouts == allocations && probe.uploaded == 0 && probe.downloaded == 0 &&
                probe.reads == 0 && probe.streamWaits == 0 && probe.eventWaits == 0,
            "wrapping, viewing, or rejecting host reads of CUDA storage copied or synchronized it");

    const DeviceValue *inputs[]{view.get(), zero.get()};
    const auto downloaded = downloadValues(inputs);
    const auto expected = std::as_bytes(std::span(payload).subspan(3, 2));
    require(downloaded.size() == 2 && downloaded[0].size() == expected.size() &&
                std::equal(downloaded[0].begin(), downloaded[0].end(), expected.begin()) &&
                downloaded[1].empty(),
            "downloading the views did not return the sliced and empty native payloads");
    require(probe.reads == 1 && probe.readAddress == view->address &&
                probe.readBytes == expected.size() && probe.downloaded == expected.size() &&
                pool.stats().checkouts == allocations,
            "explicit readback did not copy exactly the nonempty view range");
    std::cout << "tiles resident view: native block identity, bounded readback and host fault passed\n";
}

void testScalarUploadCache() {
    const auto backend = sharedBackend();
    backend->clearReadyScalars();
    RegionWaitProbe probe(backend->api);
    for (const auto dtype : {DType::F16, DType::BF16}) {
        // These f32 representations have identical low bits. The cache uses
        // the two encoded narrow values, not that common input byte suffix.
        const auto key = [&](float value) {
            return scalarUploadKey(Node{.op = "input", .data = {value}, .dtype = dtype});
        };
        require(key(1.0f) != key(2.0f), "narrow scalar payloads made colliding cache keys");
    }
    constexpr uint64_t positiveZero = 0;
    constexpr uint64_t negativeZero = uint64_t{1} << 63;
    const auto submit = [](uint64_t payload) {
        Program program;
        program.nodes = {
            {.op = "input", .scalarBits = payload, .dtype = DType::F64},
            {.op = "scalar_neg", .inputs = {0}, .dtype = DType::F64}};
        program.outputs = {1};
        return submitProgram(generated(std::move(program)));
    };
    const auto read = [](const SubmittedProgram &job) {
        job.completion->wait();
        const auto value = downloadValue(*job.outputs.front());
        uint64_t result = 0;
        require(value.size() == sizeof(result), "scalar cache test returned a wrong-width value");
        std::memcpy(&result, value.data(), sizeof(result));
        return result;
    };
    const auto first = submit(positiveZero);
    require(!backend->readyScalar({DType::F64, positiveZero}) && probe.uploaded == 8,
            "the scalar cache published a pending input or missed the initial upload");
    require(read(first) == negativeZero && backend->readyScalar({DType::F64, positiveZero}),
            "the completed input was not published with its exact bits");

    const auto reused = submit(positiveZero);
    require(probe.uploaded == 8, "an identical scalar uploaded again");
    backend->clearReadyScalars();
    require(!backend->readyScalar({DType::F64, positiveZero}), "the scalar cache did not trim");
    const auto changed = submit(negativeZero);
    require(probe.uploaded == 16 && read(changed) == positiveZero,
            "a changed sign bit did not bind a new scalar payload");
    require(read(reused) == negativeZero,
            "an evicted scalar allocation was reused before its consumer finished");
    require(read(submit(negativeZero)) == positiveZero && probe.uploaded == 16,
            "a second bit pattern was not independently reusable");

    const auto before = probe.uploaded;
    constexpr int fresh = 40;
    for (int i = 1; i <= fresh; ++i) {
        submit(negativeZero).completion->wait();
        submit(std::bit_cast<uint64_t>(static_cast<double>(i))).completion->wait();
    }
    require(probe.uploaded == before + fresh * sizeof(double) &&
                !backend->readyScalar({DType::F64, std::bit_cast<uint64_t>(1.0)}),
            "cold scalar entries did not age out while the frequently read input stayed resident");
    backend->clearReadyScalars();
    std::cout << "tiles scalar cache: exact bits, completed publication and safe eviction passed\n";
}

void testAdamRatesGuard() {
    namespace correction = camel::nn::correction;
    const auto backend = sharedBackend();
    backend->clearReadyScalars();
    RegionWaitProbe probe(backend->api);
    const auto scalar = [](double value) {
        return Node{.op = "input", .scalarBits = std::bit_cast<uint64_t>(value), .dtype = DType::F64};
    };
    const auto make = [&](int64_t prior, double beta1, double beta2, double c1, double c2,
                          int64_t guarded, std::shared_ptr<const DeviceValue> clock = {},
                          bool authorized = true, bool observesReference = false,
                          std::shared_ptr<const DeviceValue> residentGuard = {}) {
        Program program;
        Node initial{.op = "input", .shape = {1}, .dtype = DType::I64};
        if (clock)
            initial.resident = std::move(clock);
        else
            initial.integerData = {prior};
        Node guard{.op = "input", .dtype = DType::I64};
        if (residentGuard)
            guard.resident = std::move(residentGuard);
        else
            guard.integerData = {guarded};
        program.nodes = {
            std::move(initial), scalar(beta1), scalar(beta2), scalar(c1), scalar(c2),
            std::move(guard),
            {.op = "adam_rates_step", .inputs = {0, 1, 2, 3, 4, 5},
             .attributes = authorized ? std::vector<int64_t>{1} : std::vector<int64_t>{},
             .dtype = DType::I64,
             .results = {{{}, DType::F64}, {{}, DType::F64}, {{1}, DType::I64}}},
            {.op = "result", .inputs = {6}, .attributes = {0}, .dtype = DType::F64},
            {.op = "result", .inputs = {6}, .attributes = {1}, .dtype = DType::F64},
            {.op = "result", .shape = {1}, .inputs = {6}, .attributes = {2}, .dtype = DType::I64}};
        program.outputs = {7, 8, 9};
        if (observesReference)
            program.outputs.push_back(3);
        return submitProgram(generated(std::move(program)));
    };
    const auto verify = [&](const SubmittedProgram &job, double c1, double c2, int64_t step) {
        job.completion->wait();
        const DeviceValue *outputs[]{job.outputs.at(0).get(), job.outputs.at(1).get(),
                                    job.outputs.at(2).get()};
        const auto actual = downloadValues(outputs);
        const std::array expected{std::bit_cast<uint64_t>(c1), std::bit_cast<uint64_t>(c2),
                                  std::bit_cast<uint64_t>(step)};
        for (size_t i = 0; i != expected.size(); ++i)
            require(actual[i].size() == sizeof(uint64_t) &&
                        std::memcmp(actual[i].data(), &expected[i], sizeof(uint64_t)) == 0,
                    "Adam rate stage returned wrong correction or clock bits");
    };
    constexpr double b1 = 0.9, b2 = 0.999;
    const double c1 = 1.0 - std::pow(b1, 4.0), c2 = 1.0 - std::pow(b2, 4.0);
    require(correction::matchesPair(b1, b2, 4, c1, c2), "the default Adam rates failed certification");
    const auto candidate = make(3, b1, b2, c1, c2, 1);
    require(probe.uploaded == 24, "certified Adam staged its guard or reference corrections");
    verify(candidate, c1, c2, 4);

    // Simulate a reference implementation that rounds one correction differently.
    const double c3 = std::nextafter(correction::tiles_adam_correction(b1, 5), 1.0);
    const double c4 = 1.0 - std::pow(b2, 5.0);
    require(!correction::matchesPair(b1, b2, 5, c3, c4), "a wrong reference correction passed the guard");
    const auto previous = probe.uploaded;
    const auto fallback = make(4, b1, b2, c3, c4, 0, candidate.outputs.at(2));
    require(probe.uploaded == previous + 16, "fallback must send the two reference values");
    verify(fallback, c3, c4, 5);
    const auto forged = make(4, b1, b2, c3, c4, 1, candidate.outputs.at(2), false);
    verify(forged, c3, c4, 5);
    const auto shared = make(4, b1, b2, c3, c4, 1, candidate.outputs.at(2), true, true);
    verify(shared, c3, c4, 5);
    const int64_t one[] = {1};
    const auto deviceGuard = uploadValue({}, DType::I64, std::as_bytes(std::span(one)));
    const auto resident = make(4, b1, b2, c3, c4, 1, candidate.outputs.at(2), true, false, deviceGuard);
    verify(resident, c3, c4, 5);
    backend->clearReadyScalars();
    std::cout << "tiles Adam guard: certified bits, reference fallback, resident clock passed\n";
}

void testRegionHandoff() {
    RegionWaitProbe probe(sharedBackend()->api);
    Program input;
    input.nodes = {
        {.op = "input", .shape = {2}, .data = {1, -2}},
        {.op = "add", .shape = {2}, .inputs = {0, 0}}};
    input.outputs = {1};
    const auto first = executeRegionResident(generated(std::move(input))).at(0);
    const auto placed = placeOnDevice(first);
    const auto alias = executeRegionResident(generated(identity(placed))).at(0);
    require(
        placed.get() == first.get() && alias->owner == first->owner &&
            alias->address == first->address,
        "compiled identity copied an already resident buffer");
    const auto result = executeRegionResident(generated(twice(alias))).at(0);
    const auto bytes = size_t{2} * sizeof(float);
    require(
        probe.eventWaits == 0 && probe.streamWaits == 0 && probe.uploaded == bytes &&
            probe.downloaded == 0,
        "resident handoff waited on the host or transferred data");
    const DeviceValue *observe = result.get();
    const auto host = downloadValues(std::span(&observe, 1)).front();
    const std::array expected{4.0f, -8.0f};
    require(host.size() == bytes && std::memcmp(host.data(), expected.data(), bytes) == 0,
            "observing the handoff did not return the completed result");
    require(
        probe.eventWaits == 1 && probe.streamWaits == 1 && probe.downloaded == bytes,
        "host observation did not settle the dependencies and read the leaf once");

    Program fault;
    fault.nodes = {
        {.op = "input", .scalarBits = std::bit_cast<uint64_t>(1.0), .dtype = DType::F64},
        {.op = "input", .scalarBits = std::bit_cast<uint64_t>(0.0), .dtype = DType::F64},
        {.op = "scalar_div", .inputs = {0, 1}, .dtype = DType::F64}};
    fault.outputs = {2};
    bool observed = false;
    try {
        (void)executeRegionResident(generated(std::move(fault)));
    } catch (const std::exception &error) {
        observed = std::string(error.what()).find("division by zero at Tiles node") !=
                   std::string::npos;
    }
    require(observed && probe.eventWaits == 2,
            "a checked fault escaped the region without being observed");
    std::cout << "tiles resident region: borrowed storage, deferred observation and eager faults passed\n";
}

void expectFault(const std::shared_ptr<DeviceCompletion> &completion) {
    for (int attempt = 0; attempt < 2; ++attempt) {
        bool failed = false;
        try {
            completion->wait();
        } catch (const std::exception &error) {
            failed = std::string(error.what()).find("division by zero at Tiles node") !=
                     std::string::npos;
        }
        require(failed, "ancestor scalar fault was lost or changed on repeat observation");
    }
    bool failed = false;
    try {
        (void)completion->ready();
    } catch (const std::exception &error) {
        failed =
            std::string(error.what()).find("division by zero at Tiles node") != std::string::npos;
    }
    require(failed, "ready did not preserve the cached scalar fault");
}

void testFaultChain() {
    Program p;
    p.nodes = {
        {.op = "input", .scalarBits = std::bit_cast<uint64_t>(1.0), .dtype = DType::F64},
        {.op = "input", .scalarBits = std::bit_cast<uint64_t>(-0.0), .dtype = DType::F64},
        {.op = "scalar_div", .inputs = {0, 1}, .dtype = DType::F64}};
    p.outputs     = {2};
    auto producer = submitProgram(generated(std::move(p)));
    auto middle   = submitProgram(generated(identity(producer.outputs.at(0))));
    auto consumer = submitProgram(generated(identity(middle.outputs.at(0))));
    producer.outputs.clear();
    producer.completion.reset();
    middle.outputs.clear();
    middle.completion.reset();
    expectFault(consumer.completion);
    bool failed = false;
    try {
        (void)downloadValue(*consumer.outputs.at(0));
    } catch (const std::exception &error) {
        failed =
            std::string(error.what()).find("division by zero at Tiles node") != std::string::npos;
    }
    require(failed, "identity output download discarded its submission fault");
    std::cout << "tiles async faults: two identity consumers preserve ancestor failures passed\n";
}

void testTakeFaultCompletion() {
    constexpr int64_t count = 1025;
    std::vector<int64_t> indices(count, 0);
    indices[1]   = -9007199254740995LL;
    indices[768] = 9007199254740993LL;

    // No element can be gathered from a zero-width row, but all indices must be checked.
    // Both bad indices fit i64. They differ in sign and may be visited by different CUDA blocks.
    namespace sem = camel::core::sem;
    const std::string uri = "tilestest:async_take";
    sem::OperatorSemantics declaration{.key = sem::OperatorKey::of(uri)};
    declaration.faults = std::vector<sem::FaultSpec>{{sem::FaultKind::IndexOutOfRange, 1}};
    auto &table = camel::core::OperatorTable::instance();
    const auto id = table.intern(uri);
    table.declareSemantics(uri, declaration);
    const auto run = [&](bool nodeMayFault) {
        Program p;
        p.nodes = {
            {.op = "input", .shape = {3, 0}, .dtype = DType::I64},
            {.op = "input", .shape = {count}, .integerData = indices, .dtype = DType::I64},
            {.op = "take", .shape = {count, 0}, .inputs = {0, 1}, .dtype = DType::I64}};
        p.contracts.push_back(
            {.uri = uri, .key = declaration.key, .declaration = table.semantics(id)});
        auto &take = p.nodes.back();
        take.semantic = 0;
        // The declaration's IndexOutOfRange fault is the node's may-fault fact. The second run
        // omits this fact on purpose: the generated kernels still write the fault record, so the
        // program must report its bounds fault instead of writing past an argument table.
        if (nodeMayFault)
            take.mayFault = true;
        auto &map = take.indexing.emplace();
        const auto row = map.exprs.dim(0), column = map.exprs.dim(1);
        map.domain.params = {{.name = "source_rows", .operand = 0, .axis = 0, .value = 3}};
        map.domain.dims = {{"row", map.exprs.constant(count), sem::DimRole::Parallel},
                           {"column", map.exprs.constant(0), sem::DimRole::Parallel}};
        map.norm = {{.kind = sem::AccessKind::Indirect, .coords = {sem::kNoExpr, column},
                     .onInvalid = sem::OnInvalid::Fault,
                     .indirect = sem::Indirect{.indexOperand = 1, .indexCoords = {row}, .axis = 0}},
                    {.kind = sem::AccessKind::Affine, .coords = {row}}};
        map.output.coords = {row, column};
        p.outputs = {2};
        auto gather = submitProgram(generated(std::move(p)));
        auto consumer = submitProgram(generated(identity(gather.outputs.at(0))));
        gather.outputs.clear();
        gather.completion.reset();

        const auto expectFirstIndex = [](auto observe) {
            try {
                observe();
            } catch (const camel::core::error::RuntimeFault &fault) {
                require(fault.diag() == camel::core::error::RuntimeDiag::IndexOutOfRange,
                        "take completion reported the wrong fault");
                const std::vector<std::string> expected = {
                    "-9007199254740995", "the first dimension of the input tensor", "3"};
                require(
                    fault.formatArgs() == expected,
                    "take completion lost the first bad index or extent");
                return;
            }
            throw std::runtime_error("take completion did not report its ancestor's bounds fault");
        };
        expectFirstIndex([&] { consumer.completion->wait(); });
        expectFirstIndex([&] { (void)consumer.completion->ready(); });
    };
    run(true);
    run(false);
    std::cout << "tiles async take: wait and ready preserve the first invalid i64 index on empty rows\n";
}

// Function-pointer probes apply only to this test's private Backend. Each thread
// explicitly binds its probe; no process/shared-backend API is changed.
struct CleanupProbe {
    Api &api;
    decltype(Api::cuMemFree) freeDevice;
    decltype(Api::cuMemFreeHost) freeHost;
    decltype(Api::cuStreamDestroy) destroyStream;
    decltype(Api::cuEventDestroy) destroyEvent;
    std::atomic<int> devices{0}, hosts{0}, streams{0}, events{0};
    inline static thread_local CleanupProbe *active = nullptr;
    explicit CleanupProbe(Api &a)
        : api(a), freeDevice(a.cuMemFree), freeHost(a.cuMemFreeHost),
          destroyStream(a.cuStreamDestroy), destroyEvent(a.cuEventDestroy) {
        active              = this;
        api.cuMemFree       = device;
        api.cuMemFreeHost   = host;
        api.cuStreamDestroy = stream;
        api.cuEventDestroy  = event;
    }
    ~CleanupProbe() {
        api.cuMemFree       = freeDevice;
        api.cuMemFreeHost   = freeHost;
        api.cuStreamDestroy = destroyStream;
        api.cuEventDestroy  = destroyEvent;
        active              = nullptr;
    }
    static CUresult CUDAAPI device(CUdeviceptr pointer) {
        auto &p     = *active;
        auto result = p.freeDevice(pointer);
        if (result == CUDA_SUCCESS)
            ++p.devices;
        return result;
    }
    static CUresult CUDAAPI host(void *pointer) {
        auto &p     = *active;
        auto result = p.freeHost(pointer);
        if (result == CUDA_SUCCESS)
            ++p.hosts;
        return result;
    }
    static CUresult CUDAAPI stream(CUstream handle) {
        auto &p     = *active;
        auto result = p.destroyStream(handle);
        if (result == CUDA_SUCCESS)
            ++p.streams;
        return result;
    }
    static CUresult CUDAAPI event(CUevent handle) {
        auto &p     = *active;
        auto result = p.destroyEvent(handle);
        if (result == CUDA_SUCCESS)
            ++p.events;
        return result;
    }
};

void testOwnershipAndFaultWithoutOutputs() {
    // Caching is disabled for this private backend so the exact native cleanup
    // counts below do not depend on pool budgets or trim timing. Pooled reuse is
    // covered separately by memory_pool_check.cpp.
    auto backend = std::make_shared<Backend>(MemoryPolicy::uncached());
    auto &api    = backend->api;
    CleanupProbe cleanup(api);
    ModuleLease module = [&] {
        Current current(api, backend->context);
        return backend->module("extern \"C\" __global__ void fault_probe(unsigned* p){*p=17;}");
    }();
    std::weak_ptr<Compiled> moduleLifetime       = module.compiled;
    Program faultProgram;
    faultProgram.nodes.resize(18);
    faultProgram.nodes.back().op = "scalar_div";
    auto program = std::make_shared<const Program>(std::move(faultProgram));
    std::weak_ptr<const Program> programLifetime = program;
    auto marker                                  = std::make_shared<int>(42);
    std::weak_ptr<int> ownerLifetime             = marker;
    auto resources                               = std::make_unique<Resources>(backend);
    auto fault = resources->allocate(sizeof(kernel::FaultRecord));
    auto initial = static_cast<kernel::FaultRecord *>(resources->allocateHost(sizeof(kernel::FaultRecord)));
    *initial = {};
    {
        Current current(api, backend->context);
        api.check(
            api.cuMemcpyHtoDAsync(fault, initial, sizeof(*initial), resources->stream),
            "initialize pending scalar fault");
        CUfunction kernel;
        api.check(
            api.cuModuleGetFunction(&kernel, module.compiled->module, "fault_probe"),
            "resolve pending fault probe");
        void *args[] = {&fault};
        api.check(
            api.cuLaunchKernel(kernel, 1, 1, 1, 1, 1, 1, 0, resources->stream, args, nullptr),
            "enqueue pending fault probe");
    }
    // Keep a lease for the two empty consumers; none has an arithmetic launch.
    auto consumerModule = module;
    auto producer =
        std::make_shared<Submission>(backend, std::move(resources), program, std::move(module));
    producer->keepAlive(marker);
    producer->finish(fault);
    auto middle = std::make_shared<Submission>(
        backend,
        std::make_unique<Resources>(backend),
        program,
        consumerModule);
    middle->depend(producer);
    middle->finish();
    auto consumer = std::make_shared<Submission>(
        backend,
        std::make_unique<Resources>(backend),
        program,
        std::move(consumerModule));
    consumer->depend(middle);
    consumer->finish();
    // Evict the actual compiled module while its recorded work remains owned.
    backend->cache.clear();
    marker.reset();
    program.reset();
    producer.reset();
    middle.reset();
    auto getCurrent = api.driver.symbol<decltype(&::cuCtxGetCurrent)>("cuCtxGetCurrent");
    bool restored   = false;
    std::exception_ptr failure;
    std::thread worker(
        [owned = std::move(consumer), &cleanup, getCurrent, &restored, &failure]() mutable {
            CleanupProbe::active = &cleanup;
            try {
                CUcontext before = nullptr, after = nullptr;
                require(getCurrent(&before) == CUDA_SUCCESS, "query worker CUDA context");
                expectFault(owned);
                owned.reset();
                require(getCurrent(&after) == CUDA_SUCCESS, "query restored worker CUDA context");
                restored = before == after;
            } catch (...) {
                failure = std::current_exception();
            }
            owned.reset();
            CleanupProbe::active = nullptr;
        });
    worker.join();
    if (failure)
        std::rethrow_exception(failure);
    require(restored, "submission completion did not restore the worker context");
    require(
        ownerLifetime.expired() && programLifetime.expired() && moduleLifetime.expired(),
        "completed dependency retained owners, program or evicted module");
    require(
        cleanup.devices == 1 && cleanup.hosts == 2 && cleanup.streams == 3 && cleanup.events == 3,
        "submission chain failed to release its device, pinned, stream or event resources");
    std::cout << "tiles async ownership: empty consumers, eviction, early drop and cross-thread "
                 "cleanup passed\n";
}
void testGeneratedModuleCache() {
    auto backend = std::make_shared<Backend>();
    Current current(backend->api, backend->context);
    Program program;
    program.nodes = {
        {.op = "input", .scalarBits = std::bit_cast<uint64_t>(2.0), .dtype = DType::F64},
        {.op = "constant64", .attributes = {std::bit_cast<int64_t>(3.0)}, .dtype = DType::F64},
        {.op = "scalar_add", .inputs = {0, 1}, .dtype = DType::F64}};
    program.outputs = {2};
    generate(program);
    const auto original = backend->module(program);

    auto rebound = program;
    rebound.nodes[0].scalarBits = std::bit_cast<uint64_t>(-7.0);
    generate(rebound);
    require(rebound.generatedCuda() == program.generatedCuda() && backend->cached(rebound) &&
                backend->module(rebound).compiled == original.compiled,
            "generated module cache depended on invocation data");

    auto alternate = program;
    generate(alternate, {.parallelMax = false});
    require(alternate.source() == program.source() && !backend->cached(alternate) &&
                backend->module(alternate).compiled != original.compiled,
            "same CUDA source aliased a different structural compilation key");

    auto raw = program;
    raw.replaceSource(raw.source());
    require(!raw.generatedCuda() && !backend->cached(raw) &&
                backend->module(raw).compiled != original.compiled,
            "manual CUDA source reused generated module identity");
    raw.replaceSource(raw.source() + "\n// raw replacement\n");
    const auto manual = backend->module(raw);
    require(manual.compiled->source() == raw.source() && backend->module(raw).compiled == manual.compiled,
            "manual CUDA source did not retain the raw fallback");

    auto other = program;
    for (int64_t i = 0; i < 34; ++i) {
        other.nodes[1].attributes[0] = std::bit_cast<int64_t>(static_cast<double>(100 + i));
        generate(other);
    }
    auto regenerated = program;
    generate(regenerated);
    require(regenerated.generatedCuda() != program.generatedCuda() && backend->cached(regenerated) &&
                backend->module(regenerated).compiled == original.compiled,
            "regenerating an evicted artifact changed its module key");

    original.compiled->options.back() = "--ftz=true";
    require(!backend->cached(program) && backend->module(program).compiled != original.compiled,
            "generated identity allowed reuse across NVRTC options");
    std::cout << "tiles module cache: structural identities, invocation binding and raw fallback passed\n";
}
} // namespace

int main(int argc, char **argv) {
    try {
        if (argc == 2 && std::string_view(argv[1]) == "--capture-storage-failure") {
            testCaptureStorageAllocationFailure();
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--allocation-failures") {
            runMemoryPoolChecks();
            testGemmAllocationFailure(testGemmProgram());
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--adam-temporaries") {
            testAdamTemporarySlots();
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--resident-view") {
            testResidentView();
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--scalar-cache") {
            testScalarUploadCache();
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--adam-rates") {
            testAdamRatesGuard();
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--generated-module-cache") {
            testGeneratedModuleCache();
            return 0;
        }
        if (argc != 1)
            throw std::invalid_argument(
                "usage: tiles-async-check [--allocation-failures|--capture-storage-failure|--adam-temporaries|"
                "--resident-view|--scalar-cache|--adam-rates|--generated-module-cache]");
        testCaptureStorageAllocationFailure();
        runMemoryPoolChecks();
        testAdamTemporarySlots();
        testNativeGemm();
        testMissingGemmLibrary();
        testNativeChain();
        testRegionHandoff();
        testResidentView();
        testScalarUploadCache();
        testAdamRatesGuard();
        testGeneratedModuleCache();
        testFaultChain();
        testTakeFaultCompletion();
        testOwnershipAndFaultWithoutOutputs();
        testAsyncFailuresAndConcurrency();
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
