// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Tensor module wiring: exports the operator groups and types derived from
 * the operator registry, serves the registry's kernels through the module
 * executor, and contributes the tensor graph passes (tensor::fuse).
 */

#include "module.h"

#include <algorithm>
#include <string>
#include <string_view>
#include <utility>

#include "attrs.h"
#include "camel/core/context/context.h"
#include "camel/core/forward.h"
#include "camel/core/module/module.h"
#include "camel/core/operator_table.h"
#include "camel/core/operator_traits.h"
#include "camel/core/rtdata/equality.h"
#include "camel/execute/entry_args.h"
#include "camel/execute/executor.h"
#include "camel/runtime/node_roles.h"
#include "camel/utils/path.h"
#include "dtype.h"
#include "fusion_group.h"
#include "kernels/gemm.h"
#include "kernels/parallel.h"
#include "npy.h"
#include "ops/binary_ops.h"
#include "ops/catalog.h"
#include "ops/registry.h"
#include "passes/fuse.h"
#include "registrations.gen.h"
#include "tensor.h"
#include "type.h"

using namespace camel::core::context;
using namespace camel::core::module;
using camel::tensor::ops::OpRegistry;

namespace {

class TensorExecutor : public Executor {
  public:
    TensorExecutor(context_ptr_t ctx, std::unordered_map<std::string, operator_t> ops)
        : Executor(std::move(ctx), std::move(ops)) {}
};

/// The operators whose signatures `stdlib/tensor.cml` declares. The C++
/// side keeps their kernels, executors, traits, resources and folds; the declaration is the
/// module's signature, so their groups are not exported here. Every operator, declared or
/// computed, is also exported under the type namespace (`Tensor.shape`): a declaration cannot
/// write that alias, and the compiler points it at the declaration when the declaration
/// replaces the module's entity for the name (Module::replaceTypeQualifiedAliases).
/// `load_npy` is not among them: the element type of its result is the one the call declares
/// (`load_npy::<f32>(p)`), and a declaration's parameters cannot mention a type variable that is
/// the result's element type, so its signature is computed (`loadNpyOperatorGroup`, recorded in
/// `stdlib/signatures/tensor.cml`).
///
/// `mean_axis_stated` is not among them for the same kind of reason and one step further: its
/// result's extents are the operand's with the `axis` removed -- or `keepdims` keeps --
/// so they follow from a *value*, and the only type a declaration could write is `T[..]`. That
/// type is a claim the value can contradict: the answer is the element itself when the reduction
/// leaves rank 0 (design principles 7.4), and a cotangent typed array over a value that has no
/// rank is read as a pointer (`modules/tensor/ops/reduction_ops.cpp#meanAxisStatedInfer`). Its
/// signature is computed, and it is recorded in `stdlib/signatures/tensor.cml`.
///
/// `sum_stated` and `take_stated` stay declared: neither can answer an element. A stated sum is
/// one number whatever the extents are (`T`), and a stated take always answers at least the rows
/// it read (`T[..]`, rank one or more), so their declared results are the results.
///
/// `mul_stated` and `matmul_stated` are declared for the same reason and one step further: their
/// results' extents are a *function of the values* the two lists carry (a product's shape is the
/// broadcast of the two, a matrix product's is neither), so the only type a declaration can write
/// is `T[..]` and that is the honest one. The declared result is what a program sees; the walk
/// reads the lists and never the result's extents.
///
/// `add_stated` and `subtract_stated` are the same shape as `mul_stated` for the same reason: the
/// sum of two arrays broadcasts, so its result's extents are a function of the two lists and
/// `T[..]` is the only type a declaration can write. They exist because a forward rule's
/// **tangent** is where the problem bites -- `jvp_add_tensor` and `jvp_subtract` write them, and on
/// the reverse side the position a cotangent is answered for is a tangent, whose type states no
/// extents
/// (`stdlib/rulesets/jvp.cml#jvp_subtract` and `stdlib/rulesets/transpose.cml#subtract_stated_t`).
///
/// `div_stated` is the fourth of that family and the one a **division** needs: `jvp_sqrt`,
/// `jvp_log` and `jvp_divide` write their tangent as a quotient, and the quotient's transpose law
/// has to reduce each cotangent to its own operand's shape, which on the reverse side is a
/// tangent's and therefore not in a type (`stdlib/rulesets/jvp.cml#jvp_divide`,
/// `stdlib/rulesets/transpose.cml#div_stated_t`).
///
/// `full` states its element type in the declaration (`full::<T>(shape: int[], value: T) =>
/// T[...]`): the element type follows the value, so a declaration can write it. The kernel still
/// reads the element type from the value and the static extents from the shape argument
/// (`fullInfer`), which the declaration cannot write; the rule the declaration stands for reads
/// that answer for its result (`resultInference`), and the operator's rule is handed to the
/// context (`OpRegistry::registerResolvers`) because the module does not export its group.
constexpr std::string_view kDeclaredOperators[] = {
    "broadcast_like",
    "dim",
    "full",
    "fuse",
    "pick_at",
    "gemm_backend",
    "gemm_library",
    "gemm_library_status",
    "gemm_library_threads",
    "gemm_threads",
    "num_threads",
    "matmul_stated",
    "max_axis_stated",
    "mean_stated",
    "min_axis_stated",
    "mul_stated",
    "numel",
    "save_npy",
    "set_num_threads",
    "shape",
    "sum_axis_stated",
    "sum_stated",
    "sum_to",
    "sum_to_stated",
    "take_stated",
    "show",
    "reshape_stated",
    "concat_stated",
    "add_stated",
    "subtract_stated",
    "div_stated",
    "to_bytes",
};

bool isScalarConversion(std::string_view name) {
    constexpr std::string_view names[] =
        {"i32", "i64", "int", "f32", "f64", "float", "bf16", "f16"};
    return std::find(std::begin(names), std::end(names), name) != std::end(names);
}

bool isDeclaredOperator(std::string_view name) {
    return std::find(std::begin(kDeclaredOperators), std::end(kDeclaredOperators), name) !=
           std::end(kDeclaredOperators);
}

} // namespace

TensorModule::TensorModule(context_ptr_t ctx) : BuiltinModule("tensor", ctx) {
    camel::tensor::registerTensorAttrKeys();
    camel::tensor::registerDivideMulNegFusion();
    camel::tensor::registerMulNegFusion();
    // The affine transform's groups: `tensor::fuse` writes `tensor.fusion` on the `x @ w + b` and
    // `relu(x @ w + b)` nodes, and these two kernels are what a back end runs them with.
    camel::tensor::registerLinearFusion();
    camel::tensor::registerLinearReluFusion();
    camel::tensor::ops::registerTensorOps();

    // The rules of the operators that answer for no group are this module's, and this module is
    // this context's: hand them over, so a rewrite types their calls with this context's types.
    camel::tensor::ops::OpRegistry::instance().registerResolvers(context_);
    camel::tensor::passes::registerTensorPasses();
    // `tensor:multiply`'s batching rule is a `rule` in `stdlib/rulesets/vmap.cml` whose left side
    // is `mul_tensor(x, w)`, and nothing here says so: the array product has no token of its own --
    // `*` at two operands is the scalar product's key -- so its key is one of the two that cannot
    // be derived from the operator's name, and it is named, with this reason, in
    // `camel/core/forward.h#ruleKeyExceptions()`.
    // `Tensor` is no type name: a tensor's type is the array spelling that states its element type
    // (`f32[..]`, `f32[2, 3]`, docs/design/values/arrays.cn.md section 1), and a program
    // that writes the old name writes an unknown name. The name qualifies nothing either: the
    // constructors and loaders this module exports stand under their own names (`ones`,
    // `from_bytes`), as every module's exports do.
    const auto binary = camel::tensor::ops::fromBytesOperatorGroup();
    exportEntity(Reference("from_bytes"), binary);
    const auto npyLoad = camel::tensor::ops::loadNpyOperatorGroup();
    exportEntity(Reference("load_npy"), npyLoad);
    for (const auto &group : OpRegistry::instance().operatorGroups("tensor")) {
        if (!isDeclaredOperator(group->name())) {
            exportEntity(group->name(), group);
        }
        // The operators of the core and the conversions of the scalar types (`f32(xs)`) are read
        // together with this module's entries as soon as the module is imported.
        if (group->name().starts_with("__") || isScalarConversion(group->name())) {
            exportDefaultImportRef(group->name());
        }
        // A group named with a sign (`__mul__`) is a name no program writes, and the operator
        // behind it has a name of its own -- the definition's `name` (`multiply`, `add`): that is
        // the name a program writes, so the same group is exported under it too. The group is the
        // one object above, so its own name, its registration and the call shape the printer writes
        // stay the sign's; what this adds is a name beside it (`import { multiply } from tensor`,
        // `multiply(x, w)` answering as `x * w` does, a law's left side written as the call). A
        // sign with more than one operator behind it (`__idx__`, the subscript forms) has no one
        // name of its own, and a name the definition already exports (`matmul`) is a group already.
        if (group->name().starts_with("__") && group->resolvers().size() == 1) {
            const auto *definition = OpRegistry::instance().find(group->resolvers().front().first);
            if (definition != nullptr && !definition->name.empty() &&
                !isDeclaredOperator(definition->name) &&
                std::find(
                    definition->exports.begin(),
                    definition->exports.end(),
                    definition->name) == definition->exports.end()) {
                exportEntity(Reference(std::string(definition->name)), group);
            }
        }
    }
}

module_ptr_t TensorModule::create(context_ptr_t ctx) { return std::make_shared<TensorModule>(ctx); }

bool TensorModule::load() {
    if (loaded_)
        return true;
    // The run's thread limit, installed once into the kernel pool before any kernel can size it:
    // `-t` sets every pool of the run, the schedulers and the modules alike, and nothing else
    // does (design principles 10.3: a setting is not an environment variable). Without `-t` this
    // is the hardware concurrency.
    camel::tensor::kernels::setNumThreads(static_cast<int>(context_->threadLimit()));
    // The GEMM's library pool is recorded from the run's own number, never from the resolved
    // limit: with no `-t` the limit is the hardware concurrency, and a run that named no number
    // must not start that many library workers for a product it may never compute. One thread is
    // what the library starts with; a product that runs is what creates more (gemm.cpp).
    camel::tensor::kernels::setGemmBudget(
        context_->maxThreads() > 0 ? static_cast<int>(context_->maxThreads()) : 1);
    ::camel::registrations::tensor::installExecutorFactories(context_);
    // The results of these operators may cross the bridge into a generated program as runtime
    // objects (docs/design/targets/cpp.cn.md 8). The signature here says only what kind
    // of value they return; one call's concrete type depends on the type argument and on the
    // shape it is given, and is described by the call site.
    context_->execMgr().declareBridgeSignature("tensor:ones", "T[...]");
    context_->execMgr().declareBridgeSignature("tensor:zeros", "T[...]");
    // A tensor constant's exact type carries its dtype and shape.
    static const bool refinerAdded = [] {
        camel::core::ValueTypeRefinerRegistry::instance().add(
            [](slot_t value, camel::core::type::Type *type) -> camel::core::type::Type * {
                namespace tensor = camel::tensor;
                if (!tensor::isTensorType(type) || value == NullSlot) {
                    return nullptr;
                }
                const auto *t   = camel::core::rtdata::fromSlot<tensor::Array *>(value);
                const auto dims = t->shapeSpan();
                camel::core::type::Type *elem = camel::core::type::Type::create(t->dtype());
                if (dims.empty()) {
                    // No dimension at all: the element type itself: a value with no dimension is
                    // the scalar it holds, not a rank-0 array.
                    return elem;
                }
                return camel::core::type::ArrayType::create(elem, dims);
            });
        return true;
    }();
    (void)refinerAdded;
    // A tensor is a numeric array: `==` compares two of them by shape and by element, as it does
    // for any array (design principles 6.2), and the core reaches that comparison through the
    // array type itself -- a tensor's element type is written, so the array's own rule answers.
    // A Tensor parameter of `main` given on the command line is a .npy file (the extension
    // may be left out, as in the layout nn.save_params writes). The tensor is checked against
    // the declared element type and shape, like `as`. A Tensor is a numeric array, so the
    // loader answers for the array type: another array (`string[]`, an array of arrays) has no
    // file to read and says so, rather than reading a .npy into it.
    static const bool loaderAdded = [] {
        camel::execute::registerEntryArgumentLoader(
            camel::core::type::TypeCode::Array,
            [](const std::string &text,
               camel::core::type::Type *declared,
               camel::core::type::Type *&valueType) -> slot_t {
                namespace tensor = camel::tensor;
                if (!tensor::isTensorType(declared)) {
                    // The .npy format holds a numeric array. Another array — an array of arrays,
                    //`string[]` — is not one, and this loader does not take it: the caller
                    // reports it the way it reports any type no loader takes.
                    return NullSlot;
                }
                std::filesystem::path path = camel::utils::pathFromUtf8(text);
                if (!std::filesystem::exists(path) && path.extension() != ".npy") {
                    path += ".npy";
                }
                if (!std::filesystem::exists(path)) {
                    throw std::runtime_error(
                        "an array parameter takes a .npy file, and '" + text + "' does not exist");
                }
                tensor::Array *t = tensor::loadNpy(path, camel::core::mm::autoSpace());
                const slot_t value =
                    camel::core::rtdata::toSlot(static_cast<camel::core::rtdata::Object *>(t));
                // The value the file holds is a numeric array whose dtype and shape the file
                // names; the declared type is what it has to fit. The source type of the checked
                // conversion states the declared element type with the rank left open, so the
                // check reads the value's own dtype and shape and reports the fault at the call.
                (void)declared->castSlotFrom(
                    value,
                    camel::core::type::ArrayType::openRank(
                        camel::core::type::asArrayType(declared)->elemType()));
                const auto dims               = t->shapeSpan();
                camel::core::type::Type *elem = camel::core::type::Type::create(t->dtype());
                valueType = dims.empty() ? elem : camel::core::type::ArrayType::create(elem, dims);
                return value;
            });
        return true;
    }();
    (void)loaderAdded;
    // The counterpart: a Tensor that `main` returns is written as a .npy file. As above, the
    // saver answers for the array type and refuses an array a .npy file cannot hold.
    static const bool saverAdded = [] {
        camel::execute::registerEntryResultSaver(
            camel::core::type::TypeCode::Array,
            [](slot_t value,
               camel::core::type::Type *type,
               const std::string &text) -> std::string {
                if (!camel::tensor::isTensorType(type)) {
                    // As above: a .npy file holds a numeric array, and this saver does not write
                    // the other arrays (`string[]`, an array of arrays).
                    return std::string();
                }
                std::filesystem::path path = camel::utils::pathFromUtf8(text);
                if (path.extension() != ".npy") {
                    path += ".npy";
                }
                const auto *array = camel::core::rtdata::fromSlot<camel::tensor::Array *>(value);
                array->requireHostElements("main result saver");
                camel::tensor::saveNpy(array, path);
                return camel::utils::pathToUtf8(path);
            });
        return true;
    }();
    (void)saverAdded;
    // Where a value crosses between tensors and host numbers: reading an element or a reduction
    // back to the host, or a computed host number entering tensor math.
    camel::runtime::NodeRoleRegistry::instance().add(
        {"scalar-boundary", "scalar boundary (tensor <-> host number)", "#fff2cc"},
        [](const camel::runtime::NodeRoleSite &site,
           camel::graph::NodeRef ref) -> std::optional<std::string> {
            const camel::graph::GraphView &graph = site.view;
            namespace rt = camel::runtime;
            // An operator that names an operator: the four kinds the view folds into
            // `NodeKind::Oper` keep their own payload in both representations today, so they answer
            // `kNoOper`, and the role the old reading gave (a stored OPER) is this condition.
            if (graph.kindOf(ref) != camel::graph::NodeKind::Oper ||
                graph.operatorOf(ref) == camel::core::kNoOper) {
                return std::nullopt;
            }
            const camel::core::type::Type *own = graph.typeOf(ref);
            if (own == nullptr) {
                return std::nullopt;
            }
            const auto isTensor = [](const camel::core::type::Type *t) {
                return t != nullptr && camel::tensor::isTensorType(t);
            };
            const auto isNumber = [](const camel::core::type::Type *t) {
                return t && camel::tensor::isSupportedTensorScalar(t->code());
            };
            const auto inputs = graph.inputs(ref, camel::graph::PortGroup::Normal);
            if (isNumber(own)) {
                for (camel::graph::NodeRef in : inputs) {
                    if (isTensor(graph.typeOf(in))) {
                        return "tensor -> host " + own->toString();
                    }
                }
                return std::nullopt;
            }
            if (!isTensor(own)) {
                return std::nullopt;
            }
            for (camel::graph::NodeRef in : inputs) {
                const camel::core::type::Type *inputType = graph.typeOf(in);
                if (graph.kindOf(in) != camel::graph::NodeKind::Data && isNumber(inputType)) {
                    return "host " + inputType->toString() + " -> tensor";
                }
            }
            return std::nullopt;
        });
    loaded_ = true;
    return true;
}

extern "C" {
Module *camel_module_create_tensor(Context *ctx) {
    return new TensorModule(ctx->shared_from_this());
}
}

// The executor factory of this module: the protocol it answers and how its executor is built. The
// table generated from this macro registers it when the module loads.
CAMEL_EXECUTOR_FACTORY(tensor, "tensor", [](::camel::core::context::context_ptr_t ctx) {
    return std::make_shared<TensorExecutor>(ctx, OpRegistry::instance().kernelMap("tensor"));
});
