// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * OpRegistry: storage of OpDefs and derivation of operator groups and kernel
 * maps. The resolver built for each OpDef performs the generic part of
 * overload matching (arity and parameter kinds) and then defers to the
 * OpDef's inference function, passing the values of constant arguments.
 */

#include "registry.h"
#include "camel/core/context/context.h"

#include "op_stats.h"

#include "indexing.h"

#include "../dtype.h"
#include "camel/core/derivative.h"
#include "camel/core/error/diagnostics/messages/semantic.h"
#include "camel/core/operator_traits.h"
#include "camel/core/type/bytes.h"
#include "camel/core/type/resolver.h"
#include "support.h"

#include <stdexcept>

namespace camel::tensor::ops {

using namespace camel::core::type;

namespace {

bool isNumericScalar(Type *type) { return type && isSupportedTensorScalar(type->code()); }

bool isIntScalar(Type *type) {
    return type && (type->code() == TypeCode::Int32 || type->code() == TypeCode::Int64);
}

bool isIntArray(Type *type) {
    if (!type || type->code() != TypeCode::Array) {
        return false;
    }
    return isIntScalar(static_cast<ArrayType *>(type)->elemType());
}

bool matchesKind(ParamKind kind, Type *type) {
    // A tensor is a numeric array, and the alias `Tensor` is one spelling of it, so the kind of
    // an argument is read through the one predicate that answers for both.
    const bool tensor = isTensorType(type);
    switch (kind) {
    case ParamKind::Tensor:
        return tensor;
    case ParamKind::TensorLike:
        return tensor || (type && type->code() == TypeCode::Array);
    case ParamKind::TensorOrScalar:
        return tensor || isNumericScalar(type);
    case ParamKind::TensorLikeOrScalar:
        return tensor || isNumericScalar(type) || (type && type->code() == TypeCode::Array);
    case ParamKind::Int:
        return isIntScalar(type);
    case ParamKind::Number:
        return isNumericScalar(type);
    case ParamKind::Bool:
        return type && type->code() == TypeCode::Bool;
    case ParamKind::String:
        return type && type->code() == TypeCode::String;
    case ParamKind::Bytes:
        return type && BytesType::get()->equals(type);
    case ParamKind::IntArray:
        return isIntArray(type);
    case ParamKind::AnyArray:
        return type && type->code() == TypeCode::Array;
    case ParamKind::BoolArray:
        return type && type->code() == TypeCode::Array &&
               static_cast<ArrayType *>(type)->elemType() != nullptr &&
               static_cast<ArrayType *>(type)->elemType()->code() == TypeCode::Bool;
    }
    return false;
}

/// True when the argument count and every argument's kind fit the definition's parameters.
bool argumentsFit(const OpDef &def, const type_vec_t &with, const type_vec_t &norm) {
    if (!with.empty() || norm.size() > def.params.size()) {
        return false;
    }
    for (size_t i = 0; i < def.params.size(); ++i) {
        if (i >= norm.size()) {
            if (!def.params[i].optional) {
                return false;
            }
            continue;
        }
        if (!matchesKind(def.params[i].kind, norm[i])) {
            return false;
        }
    }
    return true;
}

/**
 * Overload resolution for one OpDef: arity and parameter kinds are matched generically, then
 * the definition's inference computes the result type. Constant argument values (shape
 * literals, axes) are passed to inference, so results such as zeros([2, 3]) get a static shape.
 */
class OpDefResolver final : public FuncTypeResolver {
  public:
    explicit OpDefResolver(std::shared_ptr<const OpDef> def)
        : def_(std::move(def)), signature_(def_->signature()) {}

    std::optional<FunctionType *> resolve(
        const type_vec_t &with, const type_vec_t &norm) const override {
        return resolveWith(with, norm, {});
    }

    std::optional<FunctionType *> resolveWith(
        const type_vec_t &with, const type_vec_t &norm, static_args_t normStatics) const override {
        // An operator whose element type only the call can give has no answer without one.
        if (def_->elementFromCall) {
            return std::nullopt;
        }
        return resolveFor(with, norm, normStatics, std::nullopt);
    }

    /// The element type of a creation operator is written (`zeros::<f32>(shape)`) or comes from
    /// the position of the call; neither is a default.
    std::optional<FunctionType *> resolveForCall(
        const type_vec_t &types, Type *expectedResult, const type_vec_t &with,
        const type_vec_t &norm, static_args_t normStatics) const override {
        // A call the program writes puts the configuration in angle brackets; the same operator
        // in the ordinary list is how a pass or a derivative rule builds a node, and those are
        // resolved by resolveWith, not here.
        if (def_->withAfterNorm && def_->ordinaryParams != 0 && norm.size() > def_->ordinaryParams) {
            return std::nullopt;
        }
        if (!def_->elementFromCall) {
            // A call may name the element type of the tensor it works on without the operator
            // taking a type parameter -- `sum_axis::<float>(xs, 0, false)`, which is how
            // `stdlib/rulesets/vmap.cml` writes the bodies of its batching rules (the declaration
            // these operators had was generic in `T`, and this is the same statement). It is a
            // statement about the *operand*: `xs: T[..]` means the first array argument is a
            // tensor of that element type, so a call that names another one is refused. What the
            // call reads back is still the operator's own inference, never the stated type.
            if (types.empty()) {
                return resolveFor(with, norm, normStatics, std::nullopt);
            }
            if (types.size() != 1 || types[0] == nullptr) {
                return std::nullopt;
            }
            for (const Type *argument : norm) {
                if (const ArrayType *array =
                        argument != nullptr ? asArrayType(argument) : nullptr;
                    array != nullptr) {
                    return array->elemTypeCode() == types[0]->code()
                               ? resolveFor(with, norm, normStatics, std::nullopt)
                               : std::nullopt;
                }
            }
            return std::nullopt;
        }
        std::optional<TypeCode> element;
        if (types.size() == 1 && types[0] != nullptr) {
            element = types[0]->code();
        } else if (types.empty()) {
            if (const ArrayType *array = expectedResult != nullptr
                                             ? asArrayType(valueTypeOf(expectedResult))
                                             : nullptr) {
                element = array->elemTypeCode();
            } else if (
                def_->elementParam >= 0 && static_cast<size_t>(def_->elementParam) < norm.size() &&
                norm[static_cast<size_t>(def_->elementParam)] != nullptr) {
                // `full(shape, value)`: the element type is the value's. A call that states
                // neither the type nor the position (`full([2], 3)`) reads it here, so the result
                // type is the one the operator's inference computes, static extents included;
                // without it the call falls back to the declared `T[...]` and forgets them.
                element = norm[static_cast<size_t>(def_->elementParam)]->code();
            }
        }
        // The element the call states must be one a tensor stores, which is this module's own
        // question: its list, not the core's `isNumericScalar`, which names the real numbers
        // (`include/camel/core/type/base.h`) and so leaves the complex types out. The language's
        // `is_numeric` is `is_real || is_complex`, and the creation operators' signatures are
        // written with it: the signature is the target, so a call that states a complex element
        // gets past this gate and meets whatever the storage layer does next.
        if (!element || !isSupportedTensorScalar(*element)) {
            return std::nullopt;
        }
        return resolveFor(with, norm, normStatics, element);
    }

    std::optional<FunctionType *> resolveFor(
        const type_vec_t &with, const type_vec_t &norm, static_args_t normStatics,
        std::optional<TypeCode> element) const {
        // An operator whose kernel takes the with-arguments after the ordinary ones is asked about
        // the joined list, its statics aligned with it (norm, then with).
        if (!with.empty() && !def_->withAfterNorm) {
            return std::nullopt;
        }
        const type_vec_t all = kernelArguments(with, norm);
        if (!argumentsFit(*def_, {}, all)) {
            return std::nullopt;
        }
        std::optional<Type *> result;
        try {
            result = infer(all, normStatics, element);
        } catch (const std::invalid_argument &) {
            return std::nullopt; // statically known shapes or dtypes conflict (see explain)
        }
        if (!result) {
            return std::nullopt;
        }
        param_vec_t withParams, normParams;
        for (Type *t : with) {
            withParams.emplace_back(t, false);
        }
        for (Type *t : norm) {
            normParams.emplace_back(t, false);
        }
        return FunctionType::create(withParams, normParams, *result);
    }

    std::optional<std::string> explainRejection(
        const type_vec_t &with, const type_vec_t &norm, static_args_t normStatics) const override {
        if (!with.empty() && !def_->withAfterNorm) {
            return std::nullopt;
        }
        const type_vec_t all = kernelArguments(with, norm);
        if (!argumentsFit(*def_, {}, all)) {
            return std::nullopt;
        }
        try {
            (void)infer(all, normStatics);
        } catch (const std::invalid_argument &e) {
            return std::string(e.what());
        }
        return std::nullopt;
    }

    /// A broadcast conflict is reported as `DimensionMismatch`, the name the run-time path gives
    /// the same conflict, and that message names the two extents beside the reason: inference
    /// knows them where it refuses them (`ShapeError`), and no sentence can be read back into
    /// them. Every other rejection keeps the generic report.
    std::optional<Rejection> explainCallRejection(
        const type_vec_t &types, Type *expectedResult, const type_vec_t &with,
        const type_vec_t &norm, static_args_t normStatics) const override {
        (void)expectedResult;
        if (!types.empty() || (!with.empty() && !def_->withAfterNorm)) {
            return std::nullopt;
        }
        const type_vec_t all = kernelArguments(with, norm);
        if (!argumentsFit(*def_, {}, all)) {
            return std::nullopt;
        }
        try {
            (void)infer(all, normStatics);
        } catch (const ShapeError &e) {
            if (e.broadcastExtents) {
                const auto [first, second] = *e.broadcastExtents;
                return Rejection{
                    std::string(e.what()),
                    camel::core::error::SemanticDiag::DimensionMismatch,
                    {"The broadcast in this call",
                     std::to_string(first),
                     "the other operand has extent " + std::to_string(second)}};
            }
            return Rejection{std::string(e.what()), std::nullopt, {}};
        } catch (const std::invalid_argument &e) {
            return Rejection{std::string(e.what()), std::nullopt, {}};
        }
        return std::nullopt;
    }

    std::string signature() const override { return signature_; }

  private:
    /// The arguments in kernel order: the ordinary ones, then the with-arguments when the kernel
    /// takes them so.
    type_vec_t kernelArguments(const type_vec_t &with, const type_vec_t &norm) const {
        type_vec_t all = norm;
        if (def_->withAfterNorm) {
            all.insert(all.end(), with.begin(), with.end());
        }
        return all;
    }

    std::optional<Type *> infer(
        const type_vec_t &norm, static_args_t normStatics,
        std::optional<TypeCode> element = std::nullopt) const {
        const StaticFacts facts(norm, normStatics);
        // A call the program wrote: design principles 7.1's literal rule has run, so a scalar of
        // another type than the element type is a value to report.
        return def_->infer(
            InferContext(norm, facts.constants, facts.partials, true).withCallElement(element));
    }

    std::shared_ptr<const OpDef> def_;
    std::string signature_;
};

} // namespace

OpRegistry &OpRegistry::instance() {
    static OpRegistry registry;
    return registry;
}

void OpRegistry::add(std::string_view protocol, std::vector<OpDef> defs) {
    std::lock_guard guard(mutex_);
    for (OpDef &def : defs) {
        std::string uri = std::string(protocol) + ":" + std::string(def.name);
        if (byUri_.contains(uri)) {
            throw std::logic_error("Operator registered twice: " + uri);
        }
        byUri_.emplace(uri, entries_.size());
        // Generic graph passes and autodiff engines see the definition through the core
        // registries.
        camel::core::OperatorTable::instance().set(
            uri,
            {.pure = def.traits.pure,
             .elementwise   = def.traits.elementwise,
             .withAfterNorm = def.withAfterNorm});
        if (def.cost) {
            // The price is one item of the operator's record, stated at the C++ entrance beside the
            // constant prices of the core's arithmetic. A formula reads the call's operand and
            // result types; the cost function reads the same record whichever form it states.
            camel::ops::CppRegistration registration(uri);
            registration.relativeCost(std::move(def.cost));
            try {
                camel::ops::Registry::instance().registerOperator(registration);
            } catch (const std::invalid_argument &e) {
                throw std::logic_error("module " + std::string(protocol) + ": " + e.what());
            }
        }
        if (def.semantics) {
            // After the traits, which the declaration is checked against. A rejected
            // declaration is a defect of this module: say so with the module's name.
            core::sem::OperatorSemantics semantics = *def.semantics;
            if (semantics.key.name == core::kEmptySym) {
                semantics.key =
                    core::sem::OperatorKey::of(uri, semantics.key.major, semantics.key.minor);
            }
            if (def.index) {
                semantics.indexing = indexingFrom(def.index);
            }
            try {
                camel::core::OperatorTable::instance().declareSemantics(uri, std::move(semantics));
            } catch (const std::invalid_argument &e) {
                throw std::logic_error("module " + std::string(protocol) + ": " + e.what());
            }
        }
        if (def.vjp) {
            camel::core::DerivativeRegistry::instance().setRule(uri, def.vjp);
        }
        if (def.noTangentInputs) {
            // Every input is discrete: state the fact on the operator itself, so a derivative
            // comparison reads it there rather than naming the operator.
            camel::core::OperatorTable::instance().declareNoTangentInputs(uri);
        }
        if (def.foldFromTypes) {
            camel::core::OperatorTable::instance().setTypeFolder(
                uri,
                [fold = def.foldFromTypes](
                    std::span<Type *const>
                        types,
                    static_args_t statics,
                    mm::IAllocator &allocator) -> std::optional<slot_t> {
                    const StaticFacts facts(types, statics);
                    try {
                        return fold(
                            InferContext(types, facts.constants, facts.partials),
                            allocator);
                    } catch (const std::exception &) {
                        return std::nullopt; // left to the program to report when it runs
                    }
                });
        }
        entries_.push_back(
            Entry{
                std::string(protocol),
                std::move(uri),
                std::make_shared<const OpDef>(std::move(def))});
        // How a call of this operator is written is a fact of this definition, so it is declared
        // here beside the traits instead of being guessed by a reader of the graph. A module of the
        // core states its shapes in a Camel declaration and the builder records them there
        // (`builder_modules.cpp`); an operator registered as data has no such declaration, and
        // without an entry here the printer saw "no call shape" and refused every call of one --
        // which is why `tensor:sum`, `tensor:tanh` and the rest of the family were refused while the
        // operators themselves were registered and ran.
        //
        // The counts come from the definition's own parameters: `withAfterNorm` marks the
        // parameters past `ordinaryParams` as the ones a call carries in `<>`. An operator whose element type is
        // stated in the call (`zeros::<f32>([2, 2])`) is left without a shape: a call printed
        // without `::<T>` is a different program, and that fact has nowhere to be recorded yet, so
        // those keep being refused by name instead of being printed wrongly.
        //
        // `withAfterNorm` alone was this test, and it stood for "some parameter is written in
        // `<>`" -- which is not the same question. An axis reduction is registered with it because
        // a pass hands it the axis that way (`argmin<0, true>(rows)`), while the same operator has
        // a spelling a program writes in the parentheses (`mean_axis(xs, 0, false)`) and a node
        // built that way is printed as it was written: leaving the name unregistered refused it by
        // name. What the printer needs to know is whether the call's parameters all sit in the
        // parentheses, which is `ordinary == params.size()` and nothing about how a pass writes it.
        const auto &callable         = *entries_.back().def;
        const size_t callableOrdinary =
            callable.withAfterNorm ? callable.ordinaryParams : callable.params.size();
        if (!callable.elementFromCall && callableOrdinary == callable.params.size()) {
            for (std::string_view exported : callable.exports) {
                // A group name (`__mat__`, `__idx__`) is not a name a program writes: those are the
                // language's own operators, and the printer writes their sign.
                if (exported.starts_with("__") && exported.ends_with("__")) {
                    continue;
                }
                const size_t ordinary = callableOrdinary;
                camel::core::OperatorTable::instance().declareCallForm(
                    entries_.back().uri,
                    {.name              = std::string(exported),
                     .minArgs           = ordinary,
                     .withCount         = callable.params.size() - ordinary,
                     .declaredByModule  = true,
                     .kernelDeclaration = false,
                     .exported          = true});
                break;
            }
        }
        // An operator without an export name belongs to no operator group, which is what a
        // group publishes. Such an operator still needs its result type to follow its arguments
        // when types are re-inferred (specialization to an export's input shapes); otherwise
        // everything downstream of it loses its static shape. The rule is the module's own, and a
        // module's rules are its context's: registerResolvers hands them over at load.
        const Entry &entry = entries_.back();
        byId_.emplace(
            camel::core::OperatorTable::instance().intern(entry.uri),
            entries_.size() - 1);
    }
}

void OpRegistry::registerResolvers(
    const std::shared_ptr<camel::core::context::Context> &context) const {
    if (context == nullptr) {
        return;
    }
    std::lock_guard guard(mutex_);
    for (const Entry &entry : entries_) {
        // A declared operator whose C++ rule still computes the result (`full`: the element type
        // follows the value and the extents follow the shape argument, which the declaration
        // cannot write) hands its rule over too, so the declaration's rule can read the result
        // its own signature leaves open (`resultInference`).
        const bool declaredInference = entry.def->elementParam >= 0;
        if ((entry.def->exports.empty() || declaredInference) && entry.def->infer) {
            context->registerResolver(entry.uri, std::make_shared<OpDefResolver>(entry.def));
        }
    }
}

const OpDef *OpRegistry::find(std::string_view uri) const {
    std::lock_guard guard(mutex_);
    auto it = byUri_.find(std::string(uri));
    return it == byUri_.end() ? nullptr : entries_[it->second].def.get();
}
const OpDef *OpRegistry::find(core::OperId id) const {
    std::lock_guard guard(mutex_);
    auto it = byId_.find(id);
    return it == byId_.end() ? nullptr : entries_[it->second].def.get();
}

std::vector<oper_group_ptr_t> OpRegistry::operatorGroups(std::string_view protocol) const {
    std::lock_guard guard(mutex_);
    // Preserve the order in which export names first appear.
    std::vector<std::string> order;
    std::unordered_map<std::string, std::vector<std::pair<std::string, resolver_ptr_t>>> grouped;
    for (const Entry &entry : entries_) {
        if (entry.protocol != protocol) {
            continue;
        }
        for (std::string_view name : entry.def->exports) {
            std::string key(name);
            auto [it, inserted] = grouped.try_emplace(key);
            if (inserted) {
                order.push_back(key);
            }
            it->second.emplace_back(entry.uri, std::make_shared<OpDefResolver>(entry.def));
        }
    }
    std::vector<oper_group_ptr_t> groups;
    groups.reserve(order.size());
    for (const std::string &name : order) {
        groups.push_back(OperatorGroup::create(name, std::move(grouped[name])));
    }
    return groups;
}

std::unordered_map<std::string, operator_t> OpRegistry::kernelMap(std::string_view protocol) const {
    std::lock_guard guard(mutex_);
    std::unordered_map<std::string, operator_t> kernels;
    for (const Entry &entry : entries_) {
        if (entry.protocol == protocol) {
            const std::string name(entry.def->name);
            kernels.emplace(
                name,
                opStatsEnabled() ? timedKernel(name, entry.def->kernel) : entry.def->kernel);
        }
    }
    return kernels;
}

} // namespace camel::tensor::ops
