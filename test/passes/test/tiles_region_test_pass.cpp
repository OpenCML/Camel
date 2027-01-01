// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Test region rewriting through ordinary CPU calls and explicit GPU execution.

#include "camel/core/context/context.h"
#include "camel/core/context/context_runtime_facts.h"
#include "camel/core/mm/gen.h"
#include "camel/core/rtdata/foreign.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/struct.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/tree.h"
#include "camel/execute/function_call.h"
#include "camel/execute/pass/opt.h"
#include "camel/execute/pass/params.h"
#include "camel/runtime/committed_graphs.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/frozen_resource_owner.h"
#include "camel/runtime/program.h"
#include "camel/runtime/program_env_tables.h"
#include "camel/facts/facts.h"
#include "src/stdlib/tensor/ops/support.h"
#include "src/stdlib/tensor/tensor.h"
#include "src/stdlib/tensor/type.h"
#include "tiles/device.h"
#include "tiles/internal/compiled_scope.h"
#include "tiles/internal/graph_values.h"
#include "tiles/internal/regions.h"
#include "tiles/internal/scalar_expr.h"
#include "tiles/internal/tree_transfer.h"
#include "tiles/program.h"
#include <algorithm>
#include <bit>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <optional>
#include <ostream>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>
namespace camel::tiles {
namespace {
core::rtdata::ForeignResourceObject *testResidentValue(const std::shared_ptr<DeviceValue> &value) {
    core::rtdata::ForeignResourceDescriptor descriptor;
    descriptor.kind    = "tiles.test.binding";
    descriptor.deleter = [](void *p) { delete static_cast<std::shared_ptr<DeviceValue> *>(p); };
    return core::rtdata::ForeignResourceObject::create(
        core::mm::autoSpace(),
        std::move(descriptor),
        new std::shared_ptr<DeviceValue>(value));
}

/// Makes the program a test graph is checked in and the table the graph reads its names in; the
/// program derives the table of a graph it holds from its table set and root table.
const camel::runtime::EnvTable *tableForTestGraph(
    core::context::Context &context, camel::runtime::GCGraph *graph) {
    auto *program = const_cast<camel::runtime::Program *>(
        camel::runtime::makeProgram(context, nullptr, std::span(&graph, 1)));
    camel::runtime::EnvTableSetBuilder builder;
    builder.addModule("test$graph");
    camel::runtime::EnvEntryKey key;
    key.module        = "test$graph";
    key.qualifiedName = graph->name();
    key.signature     = "i64";
    key.overload      = "0";
    builder.addEntry(key, graph);
    camel::runtime::EnvTableSet *set = builder.build();
    if (set == nullptr || set->all().empty()) {
        throw std::runtime_error("a test graph's table could not be made");
    }
    const auto *table = set->all().front();
    camel::runtime::ProgramEnvTables(*program).setEnvTables(set, table);
    return table;
}

void checkBindingKinds(core::context::Context &context) {
    namespace ty = core::type;
    namespace td = core::rtdata;
    // The graph this check builds has an owner: the transaction hands the draft out and keeps
    // the id, so the check cannot leave a draft behind that nobody named.
    auto transaction = runtime::GraphTransaction::open(context.graphIds().allocate());
    auto &draft      = transaction->edit();
    auto *scalar     = ty::Type::Float64();
    auto input   = draft.addPortNode(scalar, draft.allocateRuntimeSlot(scalar));
    draft.appendNormPort(input);
    const auto constant = draft.materializeStaticValue(td::toSlot(3.5), scalar);
    const runtime::gc_node_ref_t fields[]{input, constant};
    const auto output = packGraphTuple(draft, fields);
    ty::FunctionTypeFactory signature;
    signature.addNormArg("value", scalar, false);
    signature.setExitType(draft.header(output)->dataType);
    draft.setFuncType(signature.build());
    draft.setOutputNode(output);
    draft.setExitNode(output);
    draft.setReturnNode(output, runtime::GCReturnKind::Self);
    auto *graph    = draft.encode("tiles.test.binding", "tiles.test.binding");
    auto *function = ::Function::create(
        graph,
        ty::TupleType::create(std::vector<ty::Type *>{}),
        core::mm::autoSpace(),
        tableForTestGraph(context, graph));
    const auto prototype = compileTypes(function, context.factsStore(), context);
    const auto before    = compilationExtractions();
    for (uint64_t bits : {0x8000000000000000ULL, 0x7ff8000000001234ULL, 0x3ff0000000000001ULL}) {
        const double value = std::bit_cast<double>(bits);
        const auto host =
            prepareProgram(function, {{td::toSlot(value), scalar}}, context.factsStore(), context, true);
        if (host.nodes.at(host.parameterInputs.at(0)).scalarBits != bits ||
            host.nodes.at(host.outputs.at(1)).attributes !=
                std::vector<int64_t>{std::bit_cast<int64_t>(3.5)})
            throw std::runtime_error("compiled f64 binding changed input bits or embedded literal");
        auto resident = retainHostValue({}, DType::F64, std::as_bytes(std::span(&value, 1)));
        std::weak_ptr<DeviceStorage> owner = resident->owner;
        auto *wrapper                      = testResidentValue(resident);
        {
            const auto bound = prepareProgram(
                function,
                {{td::toSlot(wrapper), DeviceType::get(scalar)}},
                context.factsStore(),
                context,
                true);
            if (bound.nodes.at(bound.parameterInputs.at(0)).resident != resident ||
                bound.nodes.at(bound.outputs.at(1)).attributes !=
                    prototype.nodes.at(prototype.outputs.at(1)).attributes)
                throw std::runtime_error("compiled resident binding retained an earlier owner");
        }
        wrapper->dispose();
        resident.reset();
        if (!owner.expired())
            throw std::runtime_error("compiled template retained resident storage after the call");
    }
    if (compilationExtractions() != before)
        throw std::runtime_error("f64/resident template bindings extracted the graph again");
    const auto unbound = compileTypes(function, context.factsStore(), context);
    for (auto inputNode : unbound.parameterInputs) {
        const auto &node = unbound.nodes.at(inputNode);
        if (hostData(node) || node.resident)
            throw std::runtime_error("compiled template acquired invocation data");
    }
}

// Concrete-shape templates own no invocation bytes. Two values of one shape bind to
// the same graph extraction, while a changed shape replaces the one bounded entry.
void checkInvocationTemplate(core::context::Context &context) {
    namespace ty     = core::type;
    auto *type       = ty::ArrayType::openRank(ty::Type::Float32());
    auto transaction = runtime::GraphTransaction::open(context.graphIds().allocate());
    auto &draft      = transaction->edit();
    const auto input = draft.addPortNode(type, draft.allocateRuntimeSlot(type));
    draft.appendNormPort(input);
    ty::FunctionTypeFactory signature;
    signature.addNormArg("samples", type, false);
    signature.setExitType(type);
    draft.setFuncType(signature.build());
    draft.setOutputNode(input);
    draft.setExitNode(input);
    draft.setReturnNode(input, runtime::GCReturnKind::Self);
    auto *graph    = draft.encode("tiles.test.open_shape", "tiles.test.open_shape");
    auto *function = ::Function::create(
        graph,
        ty::TupleType::create(std::vector<ty::Type *>{}),
        core::mm::autoSpace(),
        tableForTestGraph(context, graph));
    markQueuedRegion(function, context.factsStore());

    const auto before = compilationExtractions();
    auto check        = [&](std::vector<float> values, size_t extractions) {
        const Shape shape{static_cast<int64_t>(values.size())};
        auto input       = hostLeafValue(type, shape, DType::F32, std::as_bytes(std::span(values)));
        const auto bound = prepareProgram(function, {{input, type}}, context.factsStore(), context);
        const auto &output = bound.nodes.at(bound.outputs.at(0));
        if (output.data != values || output.shape != shape ||
            compilationExtractions() != before + extractions)
            throw std::runtime_error("concrete region shape did not rebind its current input");
    };
    check({1.0f, 2.0f}, 1);
    check({3.0f, 4.0f}, 1);
    check({5.0f}, 2);
    check({6.0f, 7.0f}, 3);
    context.factsStore().invalidateGraph(graph);
    markQueuedRegion(function, context.factsStore());
    check({8.0f, 9.0f}, 4);
}

void checkIntegerArrayBindings(core::context::Context &context) {
    namespace ty          = core::type;
    namespace td          = core::rtdata;
    const int64_t number  = 9007199254740993LL;
    auto *arrayType       = ty::ArrayType::openRank(ty::Type::Int64());
    auto *scalar          = ty::Type::Float64();
    auto transaction      = runtime::GraphTransaction::open(context.graphIds().allocate());
    auto &draft           = transaction->edit();
    const auto arrayPort  = draft.addPortNode(arrayType, draft.allocateRuntimeSlot(arrayType));
    const auto scalarPort = draft.addPortNode(scalar, draft.allocateRuntimeSlot(scalar));
    draft.appendNormPort(arrayPort);
    draft.appendNormPort(scalarPort);
    const runtime::gc_node_ref_t fields[]{arrayPort, scalarPort};
    const auto output = packGraphTuple(draft, fields);
    ty::FunctionTypeFactory signature;
    signature.addNormArg("positions", arrayType, false);
    signature.addNormArg("rate", scalar, false);
    signature.setExitType(draft.header(output)->dataType);
    draft.setFuncType(signature.build());
    draft.setOutputNode(output);
    draft.setExitNode(output);
    draft.setReturnNode(output, runtime::GCReturnKind::Self);
    auto *graph    = draft.encode("tiles.test.i64_binding", "tiles.test.i64_binding");
    auto *function = ::Function::create(
        graph,
        ty::TupleType::create(std::vector<ty::Type *>{}),
        core::mm::autoSpace(),
        tableForTestGraph(context, graph));

    const auto bytes         = std::as_bytes(std::span(&number, 1));
    const auto hostValue     = hostLeafValue(arrayType, {1}, DType::I64, bytes);
    const auto resident      = retainHostValue({1}, DType::I64, bytes);
    const auto residentValue = td::toSlot(testResidentValue(resident));
    const Argument rate{td::toSlot(0.125), scalar};
    const auto host = compile(function, {{hostValue, arrayType}, rate}, context.factsStore(), context);
    const auto bound =
        compile(function, {{residentValue, DeviceType::get(arrayType)}, rate}, context.factsStore(), context);
    if (host.parameterInputs != bound.parameterInputs || host.outputs != bound.outputs ||
        host.source() != bound.source() ||
        host.nodes.at(host.parameterInputs.at(0)).integerData != std::vector<int64_t>{number} ||
        bound.nodes.at(bound.parameterInputs.at(0)).resident != resident)
        throw std::runtime_error("integer array placement changed the region's input slots");
}

void checkNestedBindings(core::context::Context &context) {
    namespace ty     = core::type;
    namespace td     = core::rtdata;
    auto transaction = runtime::GraphTransaction::open(context.graphIds().allocate());
    auto &draft      = transaction->edit();
    auto *wide       = ty::Type::Float64();
    auto *pairType   = ty::TupleType::create({ty::Type::Int64(), ty::Type::Float32()});
    ty::StructTypeFactory fields;
    fields.add("wide", wide);
    fields.add("pair", pairType);
    auto *treeType    = fields.build();
    const auto tree   = draft.addPortNode(treeType, draft.allocateRuntimeSlot(treeType));
    const auto scalar = draft.addPortNode(wide, draft.allocateRuntimeSlot(wide));
    draft.appendNormPort(tree);
    draft.appendNormPort(scalar);
    const runtime::gc_node_ref_t reordered[]{scalar, tree};
    const auto output = packGraphTuple(draft, reordered);
    ty::FunctionTypeFactory signature;
    signature.addNormArg("tree", treeType, false);
    signature.addNormArg("scalar", wide, false);
    signature.setExitType(draft.header(output)->dataType);
    draft.setFuncType(signature.build());
    draft.setOutputNode(output);
    draft.setExitNode(output);
    draft.setReturnNode(output, runtime::GCReturnKind::Self);
    auto *graph    = draft.encode("tiles.test.tree_binding", "tiles.test.tree_binding");
    auto *function = ::Function::create(
        graph,
        ty::TupleType::create(std::vector<ty::Type *>{}),
        core::mm::autoSpace(),
        tableForTestGraph(context, graph));
    const auto prototype = compileTypes(function, context.factsStore(), context);
    if (prototype.parameterInputCounts != std::vector<size_t>{3, 1} ||
        prototype.outputs != std::vector<size_t>{
                                 prototype.parameterInputs.at(3),
                                 prototype.parameterInputs.at(0),
                                 prototype.parameterInputs.at(1),
                                 prototype.parameterInputs.at(2)})
        throw std::runtime_error("compiled parameter tree flattened in the wrong order");
    const auto before = compilationExtractions();
    auto bind         = [&](double first, int64_t second, float third, double fourth) {
        auto *pair = ::Tuple::create(2, core::mm::autoSpace());
        pair->set(0, td::toSlot(second), pairType);
        pair->set(1, td::toSlot(third), pairType);
        auto *record = ::Struct::create(2, core::mm::autoSpace());
        record->set(0, td::toSlot(first), treeType);
        record->set(1, td::toSlot(pair), treeType);
        auto bound = prepareProgram(
            function,
            {{td::toSlot(record), treeType}, {td::toSlot(fourth), wide}},
            context.factsStore(),
            context,
            true);
        const auto &inputs = bound.parameterInputs;
        if (bound.nodes.at(inputs.at(0)).scalarBits != std::bit_cast<uint64_t>(first) ||
            bound.nodes.at(inputs.at(1)).integerData != std::vector<int64_t>{second} ||
            bound.nodes.at(inputs.at(2)).data != std::vector<float>{third} ||
            bound.nodes.at(inputs.at(3)).scalarBits != std::bit_cast<uint64_t>(fourth))
            throw std::runtime_error("compiled parameter tree bound the wrong leaf value");
    };
    bind(-0.0, 9007199254740993LL, 3.0f, 5.0);
    bind(6.0, -9007199254740993LL, 8.0f, 10.0);
    if (compilationExtractions() != before)
        throw std::runtime_error("compiled parameter tree reread its graph when rebinding");
    const auto unbound = compileTypes(function, context.factsStore(), context);
    for (size_t input : unbound.parameterInputs)
        if (hostData(unbound.nodes.at(input)) || unbound.nodes.at(input).resident)
            throw std::runtime_error("compiled parameter tree retained invocation data");
}

void checkInvalidation(::Function *function, core::context::Context &context) {
    namespace ty     = core::type;
    namespace td     = core::rtdata;
    const auto first = compileTypes(function, context.factsStore(), context);
    size_t leaf      = 0;
    auto zero        = [&](auto &&self, ty::Type *type) -> slot_t {
        if (!ty::tree::isInternal(type)) {
            const auto &node = first.nodes.at(first.parameterInputs.at(leaf++));
            return hostLeafValue(type, node.shape, node.dtype, std::vector<std::byte>(bytes(node)));
        }
        const size_t count = *ty::tree::arity(type);
        if (type->code() == ty::TypeCode::Struct) {
            auto *record = ::Struct::create(count, core::mm::autoSpace());
            auto *types  = static_cast<ty::StructType *>(type);
            for (size_t i = 0; i < count; ++i)
                record->set(i, self(self, types->typeAt(i)), types);
            return td::toSlot(record);
        }
        auto *tuple = ::Tuple::create(count, core::mm::autoSpace());
        auto *types = static_cast<ty::TupleType *>(type);
        for (size_t i = 0; i < count; ++i)
            tuple->set(i, self(self, types->typeAt(i)), types);
        return td::toSlot(tuple);
    };
    std::vector<Argument> args;
    auto *signature = function->graph()->funcType();
    for (size_t i = 0; i < signature->normTypesCount(); ++i) {
        auto *type = signature->normTypeAt(i);
        args.push_back({zero(zero, type), type});
    }
    const auto before = compilationExtractions();
    context.factsStore().invalidateGraph(function->graph());
    (void)prepareProgram(function, args, context.factsStore(), context, true);
    (void)prepareProgram(function, args, context.factsStore(), context, true);
    if (compilationExtractions() != before + 1)
        throw std::runtime_error("compiled region invalidation failed to rebuild once");
    auto &operators      = core::OperatorTable::instance();
    const auto &contract = first.contracts.at(0);
    operators.declareSemantics(contract.uri, *contract.declaration);
    if (hasCompiledScope(function, context.factsStore()))
        throw std::runtime_error("declaration epoch did not invalidate the template");
    (void)prepareProgram(function, args, context.factsStore(), context, true);
    (void)prepareProgram(function, args, context.factsStore(), context, true);
    if (compilationExtractions() != before + 2)
        throw std::runtime_error("compiled region declaration epoch failed to rebuild once");
    runtime::RuntimeGraphDraftSession session(
        context.shared_from_this(),
        camel::core::context::ContextRuntimeFacts(context).programOfRuntimeGraphForFacts(*function->graph(), function->envTable()),
        function->graph());
    auto &draft  = session.rootDraft().edit();
    bool changed = false;
    for (runtime::gc_node_ref_t id = 0; id < function->graph()->nodeCount(); ++id) {
        if (function->graph()->node(id)->kind == runtime::GCNodeKind::Oper) {
            draft.setNodePermissions(
                id,
                function->graph()->nodePermissions(id) ^ core::sem::kContract);
            changed = true;
            break;
        }
    }
    if (!changed)
        throw std::runtime_error("compiled region revision test has no operator");
    const auto *revised   = session.commit();
    auto *revisedFunction = ::Function::create(
        revised->root(),
        function->tupleType(),
        core::mm::autoSpace(),
        revised->valueTable(revised->root()));
    if (hasCompiledScope(revisedFunction, context.factsStore()))
        throw std::runtime_error("numeric permissions did not invalidate the template");
    (void)prepareProgram(revisedFunction, args, context.factsStore(), context, true);
    (void)prepareProgram(revisedFunction, args, context.factsStore(), context, true);
    if (compilationExtractions() != before + 3)
        throw std::runtime_error("compiled region numeric permission revision was reused");
    // Leave the original graph's template usable by subsequent calls.
    (void)compileTypes(function, context.factsStore(), context);
}
// What an i64 element does before a position can live on the device: eight bytes an element in a
// plan, i64 values in the kernel expression layer (that layer carries i64 for loop-domain elements
// and refuses i64 arithmetic on purpose -- an index is not accumulated), and a device leaf whose
// bytes read back as the host tensor [3, 5] of its own element type. The leaf is resident storage,
// so no device is touched; the env variable keeps the line out of the cases that assert their whole
// output.
std::string i64LeafReport() {
    namespace td       = core::rtdata;
    const size_t width = bytes(Node{.shape = {2}, .dtype = DType::I64});
    if (width != 2 * sizeof(int64_t))
        throw std::runtime_error("an i64 value is not eight bytes per element");
    const auto third = kernel::ScalarExpr::literal(kernel::ScalarValue::i64(3)).evaluate({});
    const auto fifth = kernel::ScalarExpr::literal(kernel::ScalarValue::i64(5)).evaluate({});
    if (third.asI64() != 3 || fifth.asI64() != 5)
        throw std::runtime_error("the kernel expression layer lost an i64 value");
    const std::vector<int64_t> expected{third.asI64(), fifth.asI64()};
    std::vector<std::byte> held(expected.size() * sizeof(int64_t));
    std::memcpy(held.data(), expected.data(), held.size());
    const auto resident = retainHostValue({2}, DType::I64, held);
    const auto readback = downloadValue(*resident);
    if (readback != held)
        throw std::runtime_error("a resident i64 leaf did not read back the bytes it holds");
    auto *int64x2 = tensor::ops::tensorOf(core::type::TypeCode::Int64, tensor::knownShape({2}));
    auto *value   = td::fromSlot<tensor::Array *>(
        hostLeafValue(int64x2, {2}, DType::I64, readback));
    if (value->dtype() != core::type::TypeCode::Int64 || value->shapeVector() != Shape{2})
        throw std::runtime_error("the readback did not answer in the leaf's element type");
    std::vector<int64_t> host(expected.size());
    std::memcpy(host.data(), value->rawData(), held.size());
    if (host != expected)
        throw std::runtime_error("the readback of an i64 leaf changed a position");
    return "{\"device\":[3,5],\"host\":[3,5],\"equal\":true}";
}

void checkContentGuard(core::context::Context &context, const runtime::Program *compiled) {
    namespace ty = core::type;
    auto &facts  = context.factsStore();
    const auto functionOf = [&](const runtime::Program *program, runtime::GCGraph *graph) {
        return ::Function::create(
            graph,
            ty::TupleType::create(std::vector<ty::Type *>{}),
            core::mm::autoSpace(),
            program != nullptr ? program->valueTable(graph) : nullptr);
    };
    const auto operatorOf = [](runtime::GCGraph *graph) -> std::optional<runtime::gc_node_ref_t> {
        for (runtime::gc_node_ref_t id = 0; id < graph->nodeCount(); ++id) {
            if (graph->node(id)->kind == runtime::GCNodeKind::Oper)
                return id;
        }
        return std::nullopt;
    };
    std::vector<runtime::GCGraph *> scoped;
    for (auto *graph : compiled->graphs()) {
        auto *function = functionOf(compiled, graph);
        if (hasCompiledScope(function, facts) && operatorOf(graph))
            scoped.push_back(graph);
    }
    if (scoped.size() < 2)
        throw std::runtime_error("content guard needs two operator graphs with a compiled scope");
    auto *changed   = scoped[0];
    auto *unchanged = scoped[1];
    for (auto *graph : {changed, unchanged}) {
        auto *function = functionOf(compiled, graph);
        markShapeParameters(function, facts, {0});
        markQueuedRegion(function, facts);
    }
    const auto changedNode   = operatorOf(changed);
    const auto unchangedNode = operatorOf(unchanged);
    runtime::RuntimeGraphDraftSession session(context.shared_from_this(), compiled);
    {
        auto &draft = session.edit(changed).edit();
        draft.setNodePermissions(
            *changedNode, changed->nodePermissions(*changedNode) ^ core::sem::kContract);
    }
    {
        auto &draft = session.edit(unchanged).edit();
        const auto permissions = unchanged->nodePermissions(*unchangedNode);
        draft.setNodePermissions(*unchangedNode, permissions ^ core::sem::kContract);
        draft.setNodePermissions(*unchangedNode, permissions);
    }
    runtime::CommittedGraphs moved;
    const auto *revised = session.commit(nullptr, false, &moved);
    if (revised == nullptr)
        throw std::runtime_error("content guard commit delivered no program");
    runtime::ProgramHold revisedHold(context, revised);
    const auto delivered = [&](runtime::GCGraph *before) {
        const auto found = moved.find(before);
        if (found == moved.end() || found->second == before)
            throw std::runtime_error("content guard commit delivered no version of an edited graph");
        return found->second;
    };
    auto *changedAfter   = delivered(changed);
    auto *unchangedAfter = delivered(unchanged);
    if (runtime::sameContent(*changed, *changedAfter))
        throw std::runtime_error("content guard's changed graph encoded back to the same content");
    if (!runtime::sameContent(*unchanged, *unchangedAfter))
        throw std::runtime_error(
            "content guard's unchanged graph did not encode back to its content");
    carryTargetFacts(facts, moved);
    auto *changedBeforeFn   = functionOf(compiled, changed);
    auto *unchangedBeforeFn = functionOf(compiled, unchanged);
    if (!hasCompiledScope(changedBeforeFn, facts) ||
        shapeParameters(changedBeforeFn, facts) != std::vector<size_t>{0} ||
        !isQueuedRegion(changedBeforeFn, facts))
        throw std::runtime_error("content guard did not put all three facts on the old changed graph");
    if (!hasCompiledScope(unchangedBeforeFn, facts) ||
        shapeParameters(unchangedBeforeFn, facts) != std::vector<size_t>{0} ||
        !isQueuedRegion(unchangedBeforeFn, facts))
        throw std::runtime_error(
            "content guard did not put all three facts on the old unchanged graph");
    auto *changedAfterFn   = functionOf(revised, changedAfter);
    auto *unchangedAfterFn = functionOf(revised, unchangedAfter);
    if (hasCompiledScope(changedAfterFn, facts) ||
        !shapeParameters(changedAfterFn, facts).empty() ||
        isQueuedRegion(changedAfterFn, facts))
        throw std::runtime_error("a content-changed graph received region facts from the commit");
    if (!hasCompiledScope(unchangedAfterFn, facts) ||
        shapeParameters(unchangedAfterFn, facts) != std::vector<size_t>{0} ||
        !isQueuedRegion(unchangedAfterFn, facts))
        throw std::runtime_error("a same-content graph lost region facts across the commit");
}

class RegionOutlineTestPass final : public RuntimeGraphRewritePass {
    operator_t run_;
    // The URI the outlined call is written under, and whether this pass is the compiled-call
    // variant whose invalidation checks run under CAMEL_TILES_TEST_INVALIDATION. Both are named
    // by the registration of each pass: a callback's address is not a name across the module
    // boundary, since the tiles and test objects need not resolve one symbol to one address.
    std::string runUri_;
    bool compiledCall_;
    std::optional<SegmentDeviceOps> device_;
    bool reasons_;
    bool declarations_;
    bool outlinesForDevice_;
    bool contentGuard_;
    static inline bool i64Reported = false;

  public:
    RegionOutlineTestPass(
        const core::context::context_ptr_t &context, operator_t run = nullptr,
        std::optional<SegmentDeviceOps> device = {}, bool reasons = false,
        bool declarations = false, bool outlinesForDevice = false, bool contentGuard = false,
        std::string runUri = "tiles:run_compiled", bool compiledCall = false)
        : RuntimeGraphRewritePass(context), run_(run), runUri_(std::move(runUri)),
          compiledCall_(compiledCall), device_(device), reasons_(reasons),
          declarations_(declarations), outlinesForDevice_(outlinesForDevice),
          contentGuard_(contentGuard) {}
    const Function *apply(const runtime::Program *program, std::ostream &os) override {
        size_t count = 0;
        auto *result = outlineRegions(
            *context_,
            program,
            program->root(),
            run_,
            runUri_,
            count,
            device_ ? &*device_ : nullptr,
            /*refuseGpuScopes=*/false,
            /*error=*/nullptr,
            outlinesForDevice_);
        runtime::ProgramHold resultHold(*context_, result);
        // Global declaration replacement and detached graph publication happen
        // before scheduler execution, never in a PRL worker or concurrent call.
        if (compiledCall_ && std::getenv("CAMEL_TILES_TEST_INVALIDATION")) {
            core::mm::NoCollectionScope noCollection;
            checkBindingKinds(*context_);
            checkInvocationTemplate(*context_);
            checkIntegerArrayBindings(*context_);
            checkNestedBindings(*context_);
            runtime::RuntimeGraphDraftSession session(context_, result);
            std::vector<::Function *> templates;
            for (auto *graph : session.collectReachableRuntimeGraphs()) {
                auto *function = ::Function::create(
                    graph,
                    core::type::TupleType::create(std::vector<core::type::Type *>{}),
                    core::mm::autoSpace(),
                    result != nullptr ? result->valueTable(graph) : nullptr);
                if (hasCompiledScope(function, context_->factsStore()))
                    templates.push_back(function);
            }
            if (templates.empty())
                throw std::runtime_error("outlined callee lost its compiled graph fact");
            checkInvalidation(templates.front(), *context_);
            for (auto *function : templates)
                (void)compileTypes(function, context_->factsStore(), *context_);
        }
        os << "TILES_OUTLINED " << count << '\n';
        // Why each operator node of the result is in no region, in the analysis's own words. The
        // count alone says a scope was not planned; it does not say which node refused it.
        if (reasons_) {
            runtime::RuntimeGraphDraftSession session(context_, result);
            for (auto *graph : session.collectReachableRuntimeGraphs()) {
                const auto owner = camel::runtime::frozenResourceOwner(*result);
                const auto analysis =
                    analyzeRegions(owner, context_, *graph, context_->factsStore(), nullptr);
                for (size_t id = 0; id < graph->nodeCount(); ++id) {
                    if (graph->node(id)->kind != runtime::GCNodeKind::Oper)
                        continue;
                    const auto &oper = graph->nodeBodyAs<runtime::GCOperBody>(id)->oper;
                    const std::string name(core::OperatorTable::instance().uri(oper));
                    const auto &reason = analysis.exclusions[id];
                    // The two halves of `!decl || major != 1` reported apart: no declaration and
                    // the wrong contract version are different repairs, and a reason string that
                    // says only "semantic_declaration" leaves that unsaid.
                    const auto *semantics = core::OperatorTable::instance().semantics(oper);
                    os << "TILES_OPERATOR_DECLARATION " << name << ' '
                       << (semantics ? "declared" : "undeclared") << " major="
                       << (semantics ? static_cast<long long>(semantics->key.major) : -1LL) << '\n';
                    // Whether one operator is spelled two ways: the id a node carries, and the id
                    // the same name interns under another module's prefix. Two ids means the
                    // declaration registered for one of them is invisible to the other.
                    const auto tensorSpelling =
                        core::OperatorTable::instance().lookup("tensor:argmax_axis");
                    os << "TILES_OPERATOR_ID " << name
                       << " id=" << static_cast<long long>(oper) << " tensor_spelling="
                       << (tensorSpelling ? std::to_string(static_cast<long long>(*tensorSpelling))
                                          : std::string("none"))
                       << '\n';
                    os << "TILES_REGION_REASON " << name << ' '
                       << (reason.empty() ? "eligible" : reason) << '\n';
                }
            }
        }
        if (std::getenv("CAMEL_TILES_TEST_I64") && !i64Reported) {
            i64Reported = true;
            os << "TILES_I64 " << i64LeafReport() << '\n';
        }
        // The operators the gap ledger calls the B group, read once: the URI, the id it interns to,
        // whether a semantic declaration is attached and its version. The ledger classifies them by
        // reading the declaration tables in source; this prints the same answer from the table the
        // region analysis actually asks.
        if (declarations_) {
            static const char *const grouped[] = {
                "nn:sgd",
                "nn:adam",
                "nn:adam_state",
                "nn:softmax_cross_entropy_labels",
                "nn:softmax_cross_entropy_labels_grad",
                "tensor:gelu",
                "tensor:gelu_grad",
                "tensor:layer_norm",
                "tensor:layer_norm_grad",
                "tensor:softmax",
                "tensor:softmax_grad",
                "tensor:permute_inverse",
                "tensor:matmul_grad_lhs",
                "tensor:matmul_grad_rhs",
                "tensor:zeros_like",
                "tensor:cast_like",
                "tensor:gt",
                "tensor:strict_eq",
                "tensor:take",
                "tensor:numel",
                "tensor:shape"};
            std::string row;
            size_t pending = 0;
            size_t batch   = 1;
            for (const char *uri : grouped) {
                const auto found = core::OperatorTable::instance().lookup(uri);
                const auto *semantics =
                    found ? core::OperatorTable::instance().semantics(*found) : nullptr;
                // Four per line: the runner's failure dump truncates a long line, and a table split
                // over twenty-one lines loses its head. Six short lines survive whole.
                // No id here: a registered id is a byproduct of the order operators were registered
                // in, so a case that pins one goes red every time an operator is added. What this
                // row is about is the contract -- the name, whether it is declared, and its version.
                row += std::string(uri) + ' ' + (semantics ? "declared" : "undeclared") + " major=" +
                       (semantics ? std::to_string(static_cast<long long>(semantics->key.major))
                                  : std::string("-1")) +
                       "; ";
                if (++pending == 4 || uri == grouped[std::size(grouped) - 1]) {
                    os << "TILES_DECLARATIONS_" << batch << ' ' << row << '\n';
                    row.clear();
                    pending = 0;
                    ++batch;
                }
            }
        }
        // The same step `tiles::compile` takes: the outline moved host bodies to the device, and
        // the type over a body that now runs a device submission has to say so (analysis 4.1).
        // A test pass publishes the program it outlines, and a published program's types are what
        // its callers read, so this is not a report-only path. A commit delivers new graph
        // versions; carry the region facts of `result` to the versions the last commit delivered.
        runtime::CommittedGraphs tracked = trackGraphs(runtime::frozenResourceOwner(*result));
        runtime::CommittedGraphs moved;
        const auto *compiled = settleDeclarations(*context_, result, &moved);
        advanceTrackedGraphs(tracked, moved);
        if (compiled) {
            runtime::ProgramHold compiledHold(*context_, compiled);
            carryTargetFacts(
                context_->factsStore(),
                deliveredGraphs(tracked, runtime::frozenResourceOwner(*compiled)));
            if (contentGuard_) {
                checkContentGuard(*context_, compiled);
                os << "TILES_CONTENT_GUARD changed=absent unchanged=present\n";
            }
        }
        return passResultFunction(compiled);
    }
};
} // namespace
void registerTilesRegionTestPasses() {
    // The test callbacks are operators of the tiles module; registering their metadata with the
    // passes that outline their calls keeps a test run from depending on that module being loaded.
    registerRegionTestOperators();
    const RegionTestKernels kernels = regionTestKernels();
    // `reasons`, `declarations` and `content_guard` are pass parameters, not environment variables:
    // a reading a test cannot pass and assert is a reading no test pins, and a case that turns one
    // on has to say so in its own args.
    {
        PassDescriptor descriptor;
        descriptor.readsTags = true;
        descriptor.params = {
            PassParam{"reasons", PassParamType::Bool, false, "print per-operator region reasons"},
            PassParam{
                "declarations", PassParamType::Bool, false,
                "print the declarations of the operators in no region"},
            PassParam{
                "content_guard", PassParamType::Bool, false,
                "check that a commit carries region facts only to same-content graphs"}};
        descriptor.make = [compiled = kernels.compiledCall](
                              const core::context::context_ptr_t &ctx, const PassArgs &args) {
            return std::make_unique<RegionOutlineTestPass>(
                ctx, compiled, std::optional<SegmentDeviceOps>{}, args.getBool("reasons"),
                args.getBool("declarations"), /*outlinesForDevice=*/false,
                args.getBool("content_guard"), "tiles:test_compiled_call",
                /*compiledCall=*/true);
        };
        registerModulePass("test:test_outline_compiled", std::move(descriptor));
    }
    registerModulePass(
        "test:test_outline_preferred",
        [preferred = kernels.preferred](const core::context::context_ptr_t &ctx) {
            return std::make_unique<RegionOutlineTestPass>(ctx, preferred.execute, preferred);
        });
    registerModulePass(
        "test:test_outline_host_resident",
        [host = kernels.host](const core::context::context_ptr_t &ctx) {
            return std::make_unique<RegionOutlineTestPass>(ctx, host.execute, host);
        });
    registerModulePass(
        "test:test_outline_resident",
        [device = kernels.device](const core::context::context_ptr_t &ctx) {
            return std::make_unique<RegionOutlineTestPass>(ctx, device.execute, device);
        });
    registerModulePass(
        "test:test_outline_native",
        [native = kernels.nativeCall](const core::context::context_ptr_t &ctx) {
            return std::make_unique<RegionOutlineTestPass>(
                ctx, native, std::optional<SegmentDeviceOps>{}, /*reasons=*/false,
                /*declarations=*/false, /*outlinesForDevice=*/false, /*contentGuard=*/false,
                "tiles:test_call");
        });
    registerModulePass("test:test_outline", [](const core::context::context_ptr_t &ctx) {
        return std::make_unique<RegionOutlineTestPass>(ctx);
    });
    registerModulePass(
        "test:test_outline_gpu",
        [run = kernels.run](const core::context::context_ptr_t &ctx) {
            return std::make_unique<RegionOutlineTestPass>(
                ctx, run, std::optional<SegmentDeviceOps>{}, /*reasons=*/false,
                /*declarations=*/false, /*outlinesForDevice=*/true);
        });
}
} // namespace camel::tiles
