// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/type/typecall.h"

#include "camel/core/derivative.h"
#include "camel/core/mm.h"
#include "camel/core/type/collection.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/stream.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/intern.h"
#include "camel/core/type/text.h"
#include "camel/core/type/typevar.h"
#include "camel/utils/assert.h"
#include "camel/utils/type.h"

#include <algorithm>
#include <format>
#include <map>
#include <memory>
#include <mutex>
#include <vector>

namespace camel::core::type {

TypeCode TypeCallType::typeCode() {
    static TypeCode code = registerOtherType("TypeCall", TypeFlag::Auxiliary);
    return code;
}

namespace {

constexpr std::string_view kPackName      = "$pack";
constexpr std::string_view kExpandName    = "$expand";
constexpr std::string_view kLengthsTag    = "$lengths:";
constexpr std::string_view kTypeApplyName = "$type_function";

/// The fields of two struct types, in the order the two write them (design principles 7.6: `merge`
/// is a type function the library writes with `fields T` and `static for`; until that spelling
/// lands, the same calculation is answered here). A field name both write is refused rather than
/// silently taken from one side.
Type *mergeStructFields(std::span<Type *const> arguments, std::string &error) {
    if (arguments.size() != 2 || arguments[0] == nullptr || arguments[1] == nullptr) {
        error = "it takes two struct types";
        return nullptr;
    }
    const auto *left  = arguments[0]->code() == TypeCode::Struct
                            ? static_cast<const StructType *>(arguments[0])
                            : nullptr;
    const auto *right = arguments[1]->code() == TypeCode::Struct
                            ? static_cast<const StructType *>(arguments[1])
                            : nullptr;
    if (left == nullptr || right == nullptr) {
        error = "it takes two struct types";
        return nullptr;
    }
    StructTypeFactory fields;
    for (size_t i = 0; i < left->size(); ++i) {
        fields.add(std::string(left->fieldName(i)), left->typeAt(i));
    }
    for (size_t i = 0; i < right->size(); ++i) {
        const std::string name(right->fieldName(i));
        if (fields.has(name)) {
            error = "both types have a field named '" + name + "'";
            return nullptr;
        }
        fields.add(name, right->typeAt(i));
    }
    return fields.build();
}

/// The fields of one struct type with the field at `position` left out (design principles 7.6:
/// `omit`).
Type *omitStructField(std::span<Type *const> arguments, int64_t position, std::string &error) {
    if (arguments.size() != 1 || arguments[0] == nullptr ||
        arguments[0]->code() != TypeCode::Struct) {
        error = "it takes a struct type";
        return nullptr;
    }
    const auto *record = static_cast<const StructType *>(arguments[0]);
    if (position < 0 || static_cast<size_t>(position) >= record->size()) {
        error = std::format(
            "there is no field at position {} (the struct has {})",
            position,
            record->size());
        return nullptr;
    }
    StructTypeFactory fields;
    for (size_t i = 0; i < record->size(); ++i) {
        if (static_cast<int64_t>(i) == position) {
            continue;
        }
        fields.add(std::string(record->fieldName(i)), record->typeAt(i));
    }
    return fields.build();
}

/// The tangent space of a value, as the **user** reads it (design principles 12.1): a number and a
/// boolean are their own tangent space, at the value zero -- their derivative is zero by definition
/// and the gradient of such a parameter is the zero of that parameter's own type -- a tensor takes
/// its own shape, and a tuple and a struct take each member's tangent in that member's own place.
///
/// A type with no gradient at all -- a `string`, a function -- takes the empty tuple: the value
/// that carries no data and that a rule ignores. The empty tuple is the answer for such a type, so
/// a tangent type is always a type a program can write: a parameter the user differentiates never
/// meets a "no tangent" hole, it meets a value of no data.
///
/// One law, two readers: this is `gradientTypeOf`'s answer, and the machinery's
/// (`machineryTangentTypeOf`) is a different question -- where a *cotangent accumulates*, which a
/// discrete value needs no place for. The type a program writes as `Tangent<T>` is the user's, and
/// a space that exists is not the same statement as a space with a place to accumulate in.
Type *tangentSpaceOf(Type *type) {
    if (Type *const gradient = camel::core::gradientTypeOf(type)) {
        return gradient;
    }
    return TupleType::create(std::vector<Type *>{});
}

/// The result of a type function application keeps the application's identity when it is a
/// function type that does not already carry one. An inner application keeps its own identity:
/// an alias that forwards to another application is that other application, not a second one.
Type *labelApplication(
    std::string_view name, std::span<Type *const> arguments, Type *result,
    std::span<const TypeValue> values = {}) {
    if (result == nullptr || result->code() != TypeCode::Function) {
        return result;
    }
    auto *function = static_cast<FunctionType *>(result);
    if (function->hasNominalApplication()) {
        return result;
    }
    return values.empty() ? function->withNominalApplication(name, arguments)
                          : function->withNominalApplication(name, arguments, values);
}

std::mutex &registryMutex() {
    static std::mutex mutex;
    return mutex;
}

std::map<std::string, TypeCallType::TypeFunctionEvaluator, std::less<>> &registry() {
    static std::map<std::string, TypeCallType::TypeFunctionEvaluator, std::less<>> table;
    return table;
}

std::map<std::string, TypeCallType::ValueTypeFunctionEvaluator, std::less<>> &valueRegistry() {
    static std::map<std::string, TypeCallType::ValueTypeFunctionEvaluator, std::less<>> table;
    return table;
}

/// The evaluator a module registered under `name`; empty when there is none.
TypeCallType::TypeFunctionEvaluator registeredEvaluator(std::string_view name) {
    std::lock_guard<std::mutex> lock(registryMutex());
    const auto found = registry().find(name);
    return found == registry().end() ? TypeCallType::TypeFunctionEvaluator{} : found->second;
}

TypeCallType::ValueTypeFunctionEvaluator registeredValueEvaluator(std::string_view name) {
    std::lock_guard<std::mutex> lock(registryMutex());
    const auto found = valueRegistry().find(name);
    return found == valueRegistry().end() ? TypeCallType::ValueTypeFunctionEvaluator{}
                                          : found->second;
}

} // namespace

std::string writtenApplicationText(
    std::string_view name, std::span<Type *const> types, std::span<const TypeValue> values) {
    std::string text = std::string(name) + "<";
    bool first       = true;
    for (Type *type : types) {
        text += (first ? "" : ", ") + (type != nullptr ? type->toString() : std::string("?"));
        first = false;
    }
    for (const TypeValue &value : values) {
        // A static value (`Match<[rules]>`) is written as itself, without the `const` a
        // compile-time extent parameter is written with.
        text +=
            std::string(first ? "" : ", ") + (value.isStatic() ? "" : "const ") + value.toString();
        first = false;
    }
    return text + ">";
}

void TypeCallType::registerTypeFunction(std::string_view name, TypeFunctionEvaluator evaluator) {
    std::lock_guard<std::mutex> lock(registryMutex());
    registry()[std::string(name)] = std::move(evaluator);
}

void TypeCallType::registerValueTypeFunction(
    std::string_view name, ValueTypeFunctionEvaluator evaluator) {
    std::lock_guard<std::mutex> lock(registryMutex());
    valueRegistry()[std::string(name)] = std::move(evaluator);
}

bool TypeCallType::hasValueTypeFunction(std::string_view name) {
    if (name == "Omit") {
        return true;
    }
    return static_cast<bool>(registeredValueEvaluator(name));
}

Type *TypeCallType::evaluateWithValues(
    std::string_view name, std::span<Type *const> arguments, std::span<const TypeValue> values,
    std::string &error, camel::core::context::Context *context) {
    if (name == kTypeApplyName) {
        // A source type function is evaluated by the application that holds its declaration.
        error = "a source type function is evaluated from its declaration";
        return nullptr;
    }
    if (name == "Omit") {
        const int64_t position =
            !values.empty() && values.front().isInt() ? values.front().number : 0;
        if (Type *result = omitStructField(arguments, position, error); result != nullptr) {
            return labelApplication(name, arguments, result, values);
        }
        return nullptr;
    }
    if (auto evaluator = registeredValueEvaluator(name)) {
        Type *result = evaluator(arguments, values, context, error);
        // The application's identity is its type function, its type arguments and its compile-time
        // values; an application of a value type function that expands to a function type keeps
        // all three (`Jvp<F, m>`).
        return labelApplication(name, arguments, result, values);
    }
    error = "it is not a type function that reads compile-time values";
    return nullptr;
}

Type *TypeCallType::evaluate(
    std::string_view name, std::span<Type *const> arguments, std::string &error) {
    if (name == kTypeApplyName) {
        // A source type function whose arguments were not concrete was kept as an application
        // instead of being applied before the argument's type was known. Its declaration is the
        // first, internal parameter; the written arguments follow it.
        if (arguments.empty() || arguments.front() == nullptr ||
            arguments.front()->code() != TypeCode::TypeFunc) {
            error = "its type function declaration is missing";
            return nullptr;
        }
        auto *function = static_cast<TypeFunctionType *>(arguments.front());
        // A `constas` parameter of the declaration is not a type argument: what a use writes for it
        // is a value the application keeps beside its types (`valuesSpan`), so counting it among
        // the types would refuse an application the use wrote correctly. The application stands as
        // it is and the value a call binds computes it (`evaluateWithValues`, reached from
        // `substituteTypeValues`).
        if (!function->valueParamDefs().empty()) {
            const size_t typeParams = function->params().size() - function->valueParamDefs().size();
            if (arguments.size() != typeParams + 1) {
                error = "it takes " + std::to_string(typeParams) + " type argument(s), and " +
                        std::to_string(arguments.size() - 1) + " were given";
            } else {
                // The application is well written and is waiting for a value only a call can give
                // (`evaluateWithValues`): say so rather than leave the reason empty, because the
                // caller prints this text as the reason the application has no type yet.
                error = "it waits for the value a call gives its 'constas' parameters";
            }
            return nullptr;
        }
        if (arguments.size() != function->params().size() + 1) {
            error = "it takes " + std::to_string(function->params().size()) +
                    " type argument(s), and " + std::to_string(arguments.size() - 1) +
                    " were given";
            return nullptr;
        }
        const type_vec_t written(arguments.begin() + 1, arguments.end());
        Type *applied = function->apply(written);
        if (applied != nullptr && applied->code() == StaticErrorType::typeCode()) {
            // The body gave a `static error`: the failure names the application the program wrote,
            // after the applications the body itself reached (reference/types.cn.md 8.3).
            applied = annotateStaticErrorApplication(
                applied,
                writtenApplicationText(function->name(), written, {}));
        }
        return labelApplication(function->name(), written, applied);
    }
    if (name == "Merge") {
        Type *result = mergeStructFields(arguments, error);
        return result != nullptr ? labelApplication(name, arguments, result) : nullptr;
    }
    if (name == "Omit") {
        Type *result = omitStructField(arguments, 0, error);
        return result != nullptr ? labelApplication(name, arguments, result) : nullptr;
    }
    // A type function a module registered is answered by that module, with the arguments as they
    // are: what it takes is its own business (`Jvp<F>` takes a function type).
    if (const TypeFunctionEvaluator evaluator = registeredEvaluator(name)) {
        Type *result = evaluator(arguments, error);
        return labelApplication(name, arguments, result);
    }
    // The second member of a tuple type: the auxiliary value of a result that is the pair
    // (value, aux), which a gradient hands back beside the gradient.
    if (name == "AuxOf") {
        if (arguments.size() != 1 || arguments.front() == nullptr ||
            arguments.front()->code() != TypeCode::Tuple ||
            static_cast<TupleType *>(arguments.front())->size() < 2) {
            error = "it takes a tuple type of at least two members";
            return nullptr;
        }
        return static_cast<TupleType *>(arguments.front())->typeAt(1);
    }
    // The two projections of a pack (`lib/types/types.cml#HeadOf`, `#RestOf`): the member at its head,
    // and the pack of the members after it. They are read **before** the member-wise rule below,
    // because their answer is about the pack itself and not about each member of it: mapped over
    // the members, `HeadOf<(float, int)>` would ask `HeadOf<float>` for every one of them.
    //
    // They are primitives where `FirstOf<P>` is the `match type` a program writes, and the
    // difference is not the answer -- both answer the type at the head -- but where the answer is
    // *read*: a `match type` written into the result of a generic function leaves its two names
    // (`W`, `Rest`) as type variables of that call, which no argument binds, so a library function
    // whose answer moves a pack's first member onto another list cannot be called at all
    // (`lib/vjp/vjp.cml#grad`). A primitive is evaluated with the pack in hand.
    if (name == "HeadOf" || name == "RestOf") {
        if (arguments.size() != 1 || arguments.front() == nullptr) {
            error = "it takes one pack";
            return nullptr;
        }
        Type *pack = arguments.front();
        if (!TypeCallType::isPack(pack)) {
            error = pack->toString() + " is not a pack (`..` of a type is a type expression)";
            return nullptr;
        }
        const std::span<Type *const> members = TypeCallType::packMembers(pack);
        if (name == "HeadOf") {
            if (members.empty()) {
                error = "the pack is empty: it has no first member";
                return nullptr;
            }
            return members.front();
        }
        if (members.empty()) {
            return makePack(std::vector<Type *>{});
        }
        return makePack(std::vector<Type *>(members.begin() + 1, members.end()));
    }
    // A pack is a list of types, and taking it apart is the `match type` case the language writes
    // (design principles 7.6: `case (W, ...Rest)` in a type position binds the member at the head
    // of the pack and the rest of it). No primitive of this file does it: a type function that
    // takes a pack apart is the case written in the standard library, so a program that writes the
    // pattern gets the same answer the library's name gives.
    if (arguments.size() != 1 || arguments.front() == nullptr) {
        error = "it takes one type";
        return nullptr;
    }
    Type *type = arguments.front();
    // A type function applied to a pack of known members is applied to each member, and the pack of
    // the answers is its answer: `Tangent<ParamsOf<F>>` is one tangent per parameter of `F`, and
    // `..Tangent<ParamsOf<F>>` in a parameter list is one parameter per member (design 5.6).
    // Without this rule the pack arrives as a single type that is neither a float nor a tuple, and
    // the empty tuple -- the tangent of an integer -- is the answer for every parameter of `F`; a
    // function whose parameters are arrays then declares no tangent at all, and the call that was
    // typed by this rule is refused for the wrong reason.
    if (TypeCallType::isPack(type)) {
        const std::span<Type *const> members = TypeCallType::packMembers(type);
        std::vector<Type *> mapped;
        mapped.reserve(members.size());
        for (Type *member : members) {
            const std::span<Type *const> one(&member, 1);
            std::string inner;
            Type *computed = TypeCallType::evaluate(name, one, inner);
            if (computed == nullptr) {
                error = inner;
                return nullptr;
            }
            mapped.push_back(computed);
        }
        return makePack(mapped);
    }
    if (name == "Tangent") {
        return tangentSpaceOf(type);
    }
    if (name == "ParamsOf" || name == "WithOf" || name == "ResultOf") {
        if (type->code() != TypeCode::Function) {
            error = type->toString() + " is not a function type";
            return nullptr;
        }
        const auto *function = static_cast<const FunctionType *>(type);
        if (name == "ResultOf") {
            if (!function->hasExitType() || function->exitType() == nullptr) {
                error = type->toString() + " has no result type yet";
                return nullptr;
            }
            return function->exitType();
        }
        // The parameters a call passes: the `constas` values are not among them, and a rest
        // parameter or a `with` pack stands for none that is known.
        std::vector<Type *> members;
        const bool withList = name == "WithOf";
        const size_t count  = withList ? function->withTypesCount() : function->normTypesCount();
        for (size_t i = 0; i < count; ++i) {
            if (withList ? function->hasWithRest() && i + 1 == count
                         : function->hasRest() && i + 1 == count) {
                error = type->toString() + " has a parameter pack, whose members are not known";
                return nullptr;
            }
            if (withList ? function->withIsConstasAt(i) : function->normIsConstasAt(i)) {
                continue;
            }
            members.push_back(withList ? function->withTypeAt(i) : function->normTypeAt(i));
        }
        return makePack(members);
    }
    if (name == "PayloadOf") {
        if (TupleType *tagged = asTagged(type)) {
            return tagged->payloadType();
        }
        error = type->toString() + " is neither a T? nor a T!";
        return nullptr;
    }
    if (name == "KeyOf" || name == "ValueOf") {
        const CollectionType *collection = asCollectionType(type);
        // A map has keys and values; a set has keys and nothing else -- its elements are its keys
        // (`CollectionType::keyType` is the element type of either). So `KeyOf` answers the element
        // type of a set, and `ValueOf` has nothing to answer for one.
        const bool answers = collection != nullptr && collection->complete() &&
                             (name == "KeyOf" || collection->isMap());
        if (!answers) {
            const bool isSet = collection != nullptr && collection->complete();
            error = type->toString() +
                    (isSet ? " is a set, which has keys and no values" : " is not a map");
            return nullptr;
        }
        return name == "KeyOf" ? collection->keyType() : collection->valueType();
    }
    error = "it is not a type function";
    return nullptr;
}

TypeCallType *TypeCallType::makePack(std::span<Type *const> members) {
    return create(kPackName, members);
}

TypeCallType *TypeCallType::makeExpand(Type *pattern) {
    Type *const arguments[] = {pattern};
    return create(kExpandName, arguments);
}

TypeCallType *TypeCallType::makeLengthMismatch(const std::string &description) {
    return create(std::string(kLengthsTag) + description, {});
}

bool TypeCallType::isPack(const Type *type) {
    return type != nullptr && type->code() == typeCode() &&
           static_cast<const TypeCallType *>(type)->name() == kPackName;
}

bool TypeCallType::isExpand(const Type *type) {
    return type != nullptr && type->code() == typeCode() &&
           static_cast<const TypeCallType *>(type)->name() == kExpandName;
}

std::span<Type *const> TypeCallType::packMembers(const Type *type) {
    return isPack(type) ? static_cast<const TypeCallType *>(type)->paramsSpan()
                        : std::span<Type *const>{};
}

TypeValue *TypeCallType::copyValues(std::span<const TypeValue> values) {
    if (values.empty()) {
        return nullptr;
    }
    void *mem = mm::permSpace().alloc(values.size() * sizeof(TypeValue), alignof(TypeValue));
    GUARD(mem != nullptr, "Failed to allocate the values of a TypeCallType from permSpace");
    std::uninitialized_copy(values.begin(), values.end(), static_cast<TypeValue *>(mem));
    return static_cast<TypeValue *>(mem);
}

TypeCallType *TypeCallType::create(
    std::string_view name, std::span<Type *const> arguments, std::span<const TypeValue> values) {
    const std::string *text = TypeTable::instance().internText(name);
    std::vector<uintptr_t> parts;
    parts.reserve(2 + arguments.size() + values.size() * 4);
    parts.push_back(reinterpret_cast<uintptr_t>(text));
    // The word after the name says whether the application keeps values, so that one applied to
    // types only and one that also states values can never intern as the same type.
    parts.push_back(values.empty() ? 0 : 1);
    for (Type *argument : arguments) {
        parts.push_back(typeKeyWord(TypeTable::instance().canonical(argument)));
    }
    for (const TypeValue &value : values) {
        // Four kinds of value: a number, a bool, the name of a value parameter a deferred
        // application waits for, and a static value. The kind is a word of the key; names and
        // the two halves of a static value are interned by content, so two applications that
        // give different values are two types.
        parts.push_back(value.isParam() ? 2 : (value.isBool() ? 1 : (value.isStatic() ? 3 : 0)));
        if (value.isParam()) {
            parts.push_back(
                reinterpret_cast<uintptr_t>(TypeTable::instance().internText(value.parameter)));
        } else if (value.isStatic()) {
            parts.push_back(
                reinterpret_cast<uintptr_t>(TypeTable::instance().internText(value.staticKind)));
            parts.push_back(
                reinterpret_cast<uintptr_t>(TypeTable::instance().internText(value.staticKey)));
            // A static value's printed text is not part of its identity: the same value can be
            // written two ways (`Match<r>` and `Match<[r]>`) and be one type.
            parts.push_back(0);
        } else {
            parts.push_back(
                value.isBool() ? static_cast<uintptr_t>(value.truth)
                               : static_cast<uintptr_t>(value.number));
        }
    }
    return static_cast<TypeCallType *>(
        TypeTable::instance().internOther(typeCode(), parts, [&]() -> Type * {
            Type **params = OtherType::copyParams(arguments);
            void *mem     = mm::permSpace().alloc(sizeof(TypeCallType), alignof(TypeCallType));
            GUARD(mem != nullptr, "Failed to allocate TypeCallType from permSpace");
            return new (mem)
                TypeCallType(text, arguments.size(), params, values.size(), copyValues(values));
        }));
}

TypeCallType *TypeCallType::makeTypeFunctionCall(
    TypeFunctionType *function, std::span<Type *const> arguments,
    std::span<const TypeValue> values) {
    GUARD(function != nullptr, "A deferred type application needs its declaration.");
    type_vec_t deferred;
    deferred.reserve(arguments.size() + 1);
    deferred.push_back(function);
    deferred.insert(deferred.end(), arguments.begin(), arguments.end());
    return create(kTypeApplyName, deferred, values);
}

TypeCallType *
TypeCallType::makeVariableApplication(Type *function, std::span<Type *const> arguments) {
    GUARD(function != nullptr, "A deferred type application needs the type function it applies.");
    type_vec_t deferred;
    deferred.reserve(arguments.size() + 1);
    deferred.push_back(function);
    deferred.insert(deferred.end(), arguments.begin(), arguments.end());
    return create(kTypeApplyName, deferred);
}

Type *TypeCallType::evaluateWithValues(
    std::span<const TypeValue> values, camel::core::context::Context *context) const {
    if (*name_ != kTypeApplyName) {
        // A type function a module computes from compile-time values (`Match<[rules]>`): its
        // evaluator is registered under the name it is written with, and receives the type
        // arguments, the values the application keeps, and the context the type is built in.
        std::string error;
        if (Type *computed =
                TypeCallType::evaluateWithValues(*name_, paramsSpan(), values, error, context)) {
            return computed;
        }
        return nullptr;
    }
    if (paramCount_ == 0 || params_[0] == nullptr || params_[0]->code() != TypeCode::TypeFunc) {
        return nullptr;
    }
    const auto *function = static_cast<const TypeFunctionType *>(params_[0]);
    // The body reads a value where an extent stands, so a number becomes the form the name of its
    // parameter stands for; a bool has no form (it is not a length) and reaches the body as the
    // answer a `match type` case's guard asks for, which the build gives while `apply` selects the
    // case (`typeCaseGuardEvaluator`). The values are in the order the declaration writes its value
    // parameters, which is the order `valueParamDefs` holds them.
    ExtentFormValues forms;
    const auto &defs = function->valueParamDefs();
    for (size_t i = 0; i < values.size() && i < defs.size(); ++i) {
        if (values[i].isInt()) {
            forms[defs[i].name] = ExtentForm::constant(values[i].number);
        }
    }
    type_vec_t typeArguments;
    typeArguments.reserve(paramCount_ > 1 ? paramCount_ - 1 : 0);
    for (size_t i = 1; i < paramCount_; ++i) {
        typeArguments.push_back(params_[i]);
    }
    Type *applied = function->apply(typeArguments, forms, context);
    if (applied != nullptr && applied->code() == StaticErrorType::typeCode()) {
        // The body gave a `static error`: the failure names the application the program wrote,
        // after the applications the body itself reached (reference/types.cn.md 8.3).
        applied = annotateStaticErrorApplication(
            applied,
            writtenApplicationText(function->name(), typeArguments, values));
    }
    return applied;
}

std::string describeTypeWithValues(const Type *type) {
    if (type == nullptr) {
        return {};
    }
    if (type->code() != TypeCallType::typeCode()) {
        return type->toString();
    }
    const auto *call                        = static_cast<const TypeCallType *>(type);
    const std::span<const TypeValue> values = call->valuesSpan();
    if (values.empty()) {
        return type->toString();
    }
    // The text `toString` writes, with the values written the way the declaration and every use
    // write them: `Buf<f32, const 4>` rather than `Buf<f32, 4>`.
    const std::string &name             = call->name();
    const std::span<Type *const> params = call->paramsSpan();
    if (name == kExpandName || name.starts_with(kLengthsTag)) {
        return type->toString();
    }
    if (name == kTypeApplyName && !params.empty() && params.front() != nullptr &&
        params.front()->code() == TypeCode::TypeFunc) {
        return writtenApplicationText(
            static_cast<const TypeFunctionType *>(params.front())->name(),
            params.subspan(1),
            values);
    }
    return writtenApplicationText(name == kPackName ? "pack" : name, params, values);
}

std::string TypeCallType::toString() const {
    if (*name_ == kExpandName) {
        return "..." + (params_[0] != nullptr ? params_[0]->toString() : std::string("?"));
    }
    if (name_->starts_with(kLengthsTag)) {
        return name_->substr(kLengthsTag.size());
    }
    const bool deferred = *name_ == kTypeApplyName;
    std::string text    = deferred && paramCount_ > 0 && params_[0] != nullptr &&
                                  params_[0]->code() == TypeCode::TypeFunc
                              ? static_cast<TypeFunctionType *>(params_[0])->name() + "<"
                              : (*name_ == kPackName ? std::string("pack") : *name_) + "<";
    const size_t first  = deferred ? 1 : 0;
    for (size_t i = first; i < paramCount_; ++i) {
        text += (i > first ? ", " : "") + (params_[i] != nullptr ? params_[i]->toString() : "?");
    }
    // The values the application keeps are written after the types, in the order the declaration
    // writes them: a type that says `Buf<f32>` and one that says `Buf<f32, true>` are two types,
    // and what a report or a graph prints says which one.
    for (size_t i = 0; i < valueCount_; ++i) {
        text += (paramCount_ > first || i > 0 ? ", " : "") + values_[i].toString();
    }
    return text + ">";
}

std::string TypeCallType::identityText() const {
    if (*name_ == kExpandName) {
        return "..." + (params_[0] != nullptr ? typeIdentityText(params_[0]) : std::string("?"));
    }
    if (name_->starts_with(kLengthsTag)) {
        return name_->substr(kLengthsTag.size());
    }
    const bool deferred = *name_ == kTypeApplyName;
    std::string text    = deferred && paramCount_ > 0 && params_[0] != nullptr &&
                                  params_[0]->code() == TypeCode::TypeFunc
                              ? static_cast<TypeFunctionType *>(params_[0])->name() + "<"
                              : (*name_ == kPackName ? std::string("pack") : *name_) + "<";
    const size_t first  = deferred ? 1 : 0;
    for (size_t i = first; i < paramCount_; ++i) {
        text +=
            (i > first ? ", " : "") + (params_[i] != nullptr ? typeIdentityText(params_[i]) : "?");
    }
    for (size_t i = 0; i < valueCount_; ++i) {
        text += (paramCount_ > first || i > 0 ? ", " : "") + values_[i].toString();
    }
    return text + ">";
}

std::string TypeCallType::mangle() const {
    std::string text = "TC" + std::to_string(name_->size()) + *name_;
    for (size_t i = 0; i < paramCount_; ++i) {
        text += "_" + (params_[i] != nullptr ? params_[i]->mangle() : std::string("X"));
    }
    // A value the application keeps is part of what it says, so two applications that differ only
    // in one get two manglings: `TC..._V1_1` is the one that keeps `true`. A parameter the
    // application waits for is spelled with its name, and with the length in front of it so that
    // two names can never run into each other or into the words of a mangled parameter type.
    for (size_t i = 0; i < valueCount_; ++i) {
        if (values_[i].isParam()) {
            text += std::string("_Vp") + std::to_string(values_[i].parameter.size()) + "_" +
                    values_[i].parameter;
            continue;
        }
        if (values_[i].isStatic()) {
            text += std::string("_Vs") + std::to_string(values_[i].staticKind.size()) + "_" +
                    values_[i].staticKind + "_" + std::to_string(values_[i].staticKey.size()) +
                    "_" + values_[i].staticKey;
            continue;
        }
        text += std::string("_V") + (values_[i].isBool() ? "b" : "i") + values_[i].toString();
    }
    return text;
}

Type *TypeCallType::clone(bool) const { return const_cast<TypeCallType *>(this); }

bool TypeCallType::equals(Type *type) const { return type == this; }

bool TypeCallType::assignableFrom(Type *sourceType) const {
    if (sourceType == this) {
        return true;
    }
    if (sourceType == nullptr || sourceType->code() != typeCode()) {
        return false;
    }
    const auto *source = static_cast<const TypeCallType *>(sourceType);
    if (*name_ != *source->name_ || paramCount_ != source->paramCount_ ||
        valueCount_ != source->valueCount_) {
        return false;
    }
    for (size_t i = 0; i < paramCount_; ++i) {
        if (params_[i] == nullptr || source->params_[i] == nullptr ||
            !params_[i]->equals(source->params_[i])) {
            return false;
        }
    }
    // A deferred application (a value parameter where the value stands) is what a declaration
    // writes before any call exists; a concrete application the call writes is compatible with
    // it. The rest of the values have to be the same, and a deferred name only matches where the
    // value actually is one of the kinds a call can give.
    bool deferred = false;
    for (size_t i = 0; i < valueCount_; ++i) {
        const TypeValue &target = values_[i];
        const TypeValue &given  = source->values_[i];
        if (target == given) {
            continue;
        }
        if (target.isParam() && given.isKnown()) {
            deferred = true;
            continue;
        }
        if (target.isKnown() && given.isParam()) {
            deferred = true;
            continue;
        }
        return false;
    }
    return deferred;
}

// A call is not the type of any value: nothing converts to it.
CastSafety TypeCallType::castSafetyFrom(Type *) const { return CastSafety::Forbidden; }

OtherType *TypeCallType::cloneWithParams(std::span<Type *const> params) const {
    return create(*name_, params, valuesSpan());
}

// ---- MatchTypeType ----

uintptr_t typeCaseGuardKey(const TypeCaseGuard &guard) {
    // One identity out of the two things a predicate's meaning depends on: the module its names
    // are looked up in, then the condition as written. The separator is a character that cannot
    // occur in a module name and cannot be written between two spellings of one predicate, so two
    // different guards cannot join into the same text.
    const std::string identity = guard.module + '\x1f' + guard.text;
    // `internText` interns by value and answers one pointer per distinct text, and that text lives
    // in the table for the life of the process: the word is about content, and it stays the same
    // word for the same content, which an object's address is not.
    return reinterpret_cast<uintptr_t>(TypeTable::instance().internText(identity));
}

TypeCode MatchTypeType::typeCode() {
    static TypeCode code = registerOtherType("MatchType", TypeFlag::Auxiliary);
    return code;
}

std::string matchShapeText(uint16_t shapes) {
    const auto bit = [](unsigned shape) { return static_cast<uint16_t>(1u << shape); };
    if ((shapes & bit(3)) != 0) {
        return "_";
    }
    static constexpr std::pair<unsigned, const char *> names[] = {
        {0, "struct"},
        {1, "tuple"},
        {4, "func"},
        {6, "array"},
        {7, "nullable"},
        {8, "fallible"},
        {9, "map"},
        {10, "set"},
    };
    std::string text;
    for (const auto &[shape, name] : names) {
        if ((shapes & bit(shape)) == 0) {
            continue;
        }
        text += (text.empty() ? "" : " | ") + std::string(name);
    }
    return text.empty() ? "..." : text;
}

uint16_t typeShapeBits(const Type *type) {
    const auto bit = [](unsigned shape) { return static_cast<uint16_t>(1u << shape); };
    uint16_t bits  = bit(3); // the wildcard selects every type
    if (type == nullptr) {
        return bits;
    }
    switch (type->code()) {
    case TypeCode::Struct:
        bits |= bit(0);
        break;
    case TypeCode::Array:
        bits |= bit(6);
        break;
    case TypeCode::Function:
        bits |= bit(4);
        break;
    case TypeCode::Tuple: {
        const auto *tuple = static_cast<const TupleType *>(type);
        if (tuple->isNullable()) {
            bits |= bit(7);
        } else if (tuple->isFallible()) {
            bits |= bit(8);
        } else if (!tuple->isCell()) {
            bits |= bit(1);
        }
        break;
    }
    default:
        if (const CollectionType *collection = asCollectionType(type)) {
            bits |= bit(collection->isMap() ? 9 : 10);
        }
        break;
    }
    // Nothing is added for a type that is neither a structure nor an ordinary tuple: being a leaf
    // is not a shape of the type, it is a tag a declaration states, and a case that names it asks
    // the build (design principles 9.2). Bit 2 stays unused.
    return bits;
}

MatchTypeType *MatchTypeType::create(
    Type *subject, std::span<const MatchTypeArm> arms,
    std::span<const std::pair<std::string, Type *>> pendingGuardBindings) {
    std::vector<Type *> params{subject};
    std::vector<uint16_t> shapes;
    std::vector<uint32_t> identityCounts;
    std::vector<uint32_t> packCounts;
    std::vector<uint32_t> arrayCounts;
    std::vector<uint32_t> tagCounts;
    std::vector<std::string> tags;
    std::vector<std::shared_ptr<const TypeCaseGuard>> guards;
    guards.reserve(arms.size());
    std::vector<uintptr_t> key{typeKeyWord(TypeTable::instance().canonical(subject))};
    for (const MatchTypeArm &arm : arms) {
        shapes.push_back(arm.shapes);
        identityCounts.push_back(static_cast<uint32_t>(arm.identities.size()));
        packCounts.push_back(static_cast<uint32_t>(arm.packPatterns.size()));
        arrayCounts.push_back(static_cast<uint32_t>(arm.arrayPatterns.size()));
        tagCounts.push_back(static_cast<uint32_t>(arm.tags.size()));
        // A guard is part of what this case says, so two cases that differ in it are two
        // different types -- and the word that tells them apart is what the guard says
        // (`typeCaseGuardKey`), never the address of the object that says it: an object's address
        // is a fact about this process's memory, not about the case, and two cases with one guard
        // written in two places are one case.
        guards.push_back(arm.guard);
        key.push_back(arm.guard != nullptr ? typeCaseGuardKey(*arm.guard) : 0);
        key.push_back(arm.shapes);
        key.push_back(arm.identities.size());
        key.push_back(arm.packPatterns.size());
        key.push_back(arm.arrayPatterns.size());
        key.push_back(arm.tags.size());
        // A tag is part of what the case says for the same reason a guard is: `case #leaf` and
        // `case #mine` select what their declarations marked, and they are two cases. The name
        // is written into the key, not an address of it, so two cases that name one tag written
        // in two places are one case. What the name resolves to is the build's to say, and a build
        // resolves it in the module it is reading: two modules that write one name for two
        // different tags therefore share this object, and each answers the name its own way.
        for (const std::string &tag : arm.tags) {
            tags.push_back(tag);
            key.push_back(reinterpret_cast<uintptr_t>(TypeTable::instance().internText(tag)));
        }
        for (Type *identity : arm.identities) {
            params.push_back(identity);
            key.push_back(typeKeyWord(TypeTable::instance().canonical(identity)));
        }
        for (Type *pattern : arm.packPatterns) {
            params.push_back(pattern);
            key.push_back(typeKeyWord(TypeTable::instance().canonical(pattern)));
        }
        // An array pattern's identity is the object itself, not its canonical twin: the twin
        // erases the pack name, and the name is what the case binds (`E[...Dims]` and `E[...]`
        // are one shape and two different cases).
        for (Type *pattern : arm.arrayPatterns) {
            params.push_back(pattern);
            key.push_back(typeKeyWord(pattern));
        }
        params.push_back(arm.result);
        key.push_back(typeKeyWord(TypeTable::instance().canonical(arm.result)));
    }
    return static_cast<MatchTypeType *>(
        TypeTable::instance().internOther(typeCode(), key, [&]() -> Type * {
            Type **copy = OtherType::copyParams(params);
            void *mem   = mm::permSpace().alloc(sizeof(MatchTypeType), alignof(MatchTypeType));
            GUARD(mem != nullptr, "Failed to allocate MatchTypeType from permSpace");
            return new (mem) MatchTypeType(
                shapes,
                identityCounts,
                packCounts,
                arrayCounts,
                tagCounts,
                tags,
                params.size(),
                copy,
                std::move(guards),
                std::vector<std::pair<std::string, Type *>>(
                    pendingGuardBindings.begin(),
                    pendingGuardBindings.end()));
        }));
}

size_t MatchTypeType::firstParamOf(size_t arm) const {
    size_t at = 1;
    for (size_t i = 0; i < arm; ++i) {
        at += identityCounts_[i] + packCounts_[i] + arrayCounts_[i] + 1;
    }
    return at;
}

std::span<Type *const> MatchTypeType::armIdentities(size_t arm) const {
    return std::span<Type *const>(params_ + firstParamOf(arm), identityCounts_[arm]);
}

std::span<Type *const> MatchTypeType::armPackPatterns(size_t arm) const {
    return std::span<Type *const>(
        params_ + firstParamOf(arm) + identityCounts_[arm],
        packCounts_[arm]);
}

std::span<Type *const> MatchTypeType::armArrayPatterns(size_t arm) const {
    return std::span<Type *const>(
        params_ + firstParamOf(arm) + identityCounts_[arm] + packCounts_[arm],
        arrayCounts_[arm]);
}

size_t MatchTypeType::firstTagOf(size_t arm) const {
    size_t at = 0;
    for (size_t i = 0; i < arm; ++i) {
        at += tagCounts_[i];
    }
    return at;
}

std::span<const std::string> MatchTypeType::armTags(size_t arm) const {
    const size_t count = tagCounts_[arm];
    if (count == 0) {
        return {};
    }
    return std::span<const std::string>(tags_.data() + firstTagOf(arm), count);
}

void MatchTypeType::armBoundNames(size_t arm, std::vector<std::string> &names) const {
    const auto add = [&names](std::string_view name) {
        if (!name.empty() && std::find(names.begin(), names.end(), name) == names.end()) {
            names.emplace_back(name);
        }
    };
    // A pack pattern is written out of type variables -- `(W, ...Rest)` -- and the ones it holds
    // are the ones taking it apart binds. An array pattern binds the type variable written where
    // the element stands, and the pack it names for the dimensions.
    for (Type *pattern : armPackPatterns(arm)) {
        collectTypeVars(pattern, names);
    }
    for (Type *pattern : armArrayPatterns(arm)) {
        collectTypeVars(pattern, names);
        if (const ArrayType *array = asArrayType(pattern)) {
            add(array->packName());
        }
    }
}

Type *MatchTypeType::armResult(size_t arm) const {
    return params_[firstParamOf(arm) + identityCounts_[arm] + packCounts_[arm] + arrayCounts_[arm]];
}

std::string MatchTypeType::toString() const {
    std::string text = "match type " + subject()->toString() + " {";
    for (size_t i = 0; i < armCount(); ++i) {
        const std::span<Type *const> identities = armIdentities(i);
        const std::span<Type *const> pack       = armPackPatterns(i);
        const std::span<Type *const> arrays     = armArrayPatterns(i);
        const std::span<const std::string> tags = armTags(i);
        text += " case ";
        if (identities.empty() && pack.empty() && arrays.empty() && tags.empty()) {
            text += matchShapeText(armShapes(i));
        }
        size_t written = 0;
        for (const std::string &tag : tags) {
            text += (written++ == 0 ? std::string() : std::string(" | ")) + "#" + tag;
        }
        for (Type *identity : identities) {
            text += (written++ == 0 ? "" : " | ") + identity->toString();
        }
        for (Type *pattern : pack) {
            text += (written++ == 0 ? "" : " | ") + pattern->toString();
        }
        for (Type *pattern : arrays) {
            text += (written++ == 0 ? "" : " | ") + pattern->toString();
        }
        if (const auto &guard = armGuard(i)) {
            // The guard is written before the type the case gives: `case _ when c => T`.
            text += " when " + (guard->text.empty() ? std::string("...") : guard->text);
        }
        text += " => " + armResult(i)->toString() + ";";
    }
    return text + " }";
}

std::string MatchTypeType::mangle() const {
    std::string text = "MT" + subject()->mangle();
    for (size_t i = 0; i < armCount(); ++i) {
        text += "_" + std::to_string(shapes_[i]) + "_" + std::to_string(identityCounts_[i]) + "_" +
                std::to_string(packCounts_[i]) + "_" + std::to_string(arrayCounts_[i]) + "_" +
                std::to_string(tagCounts_[i]);
        // A tag's own name is part of the type it selects with: `case #leaf` and `case #mine` are
        // two cases and have to mangle apart. The name is written with its length, so that two
        // names cannot run together into a third (`ab`, `c` against `a`, `bc`).
        for (const std::string &tag : armTags(i)) {
            text += "T" + std::to_string(tag.size()) + tag;
        }
        for (Type *pattern : armPackPatterns(i)) {
            text += "P" + pattern->mangle();
        }
        for (Type *pattern : armArrayPatterns(i)) {
            text += "A" + pattern->mangle();
        }
        text += "_" + armResult(i)->mangle();
    }
    return text;
}

Type *MatchTypeType::clone(bool) const { return const_cast<MatchTypeType *>(this); }

bool MatchTypeType::equals(Type *type) const { return type == this; }

bool MatchTypeType::assignableFrom(Type *sourceType) const { return sourceType == this; }

CastSafety MatchTypeType::castSafetyFrom(Type *) const { return CastSafety::Forbidden; }

OtherType *MatchTypeType::cloneWithParams(std::span<Type *const> params) const {
    std::vector<MatchTypeArm> arms = armsFrom(params);
    // The guards are this case's own and are not among the params: a substitution of the
    // parameters keeps them, and keeps what they wait for, or a match that still waits for its
    // subject would lose the predicate it has to run once the subject is known.
    return create(
        params[0],
        arms,
        std::span<const std::pair<std::string, Type *>>(
            pendingGuardBindings_.data(),
            pendingGuardBindings_.size()));
}

MatchTypeType *MatchTypeType::withPendingGuardBindings(
    std::span<Type *const> params, std::span<const std::pair<std::string, Type *>> pending) const {
    std::vector<std::pair<std::string, Type *>> merged = pendingGuardBindings_;
    for (const auto &entry : pending) {
        if (std::none_of(merged.begin(), merged.end(), [&](const auto &held) {
                return held.first == entry.first;
            })) {
            merged.push_back(entry);
        }
    }
    if (merged.size() == pendingGuardBindings_.size()) {
        // Nothing new was bound: the match is what it was, with its params as substituted.
        return static_cast<MatchTypeType *>(cloneWithParams(params));
    }
    std::vector<MatchTypeArm> arms = armsFrom(params);
    return create(params[0], arms, merged);
}

std::vector<MatchTypeArm> MatchTypeType::armsFrom(std::span<Type *const> params) const {
    std::vector<MatchTypeArm> arms;
    size_t at = 1;
    for (size_t i = 0; i < armCount(); ++i) {
        MatchTypeArm arm;
        arm.shapes = shapes_[i];
        // Tags are names and not params: they keep nothing that a substitution would replace.
        arm.tags.assign(armTags(i).begin(), armTags(i).end());
        for (uint32_t k = 0; k < identityCounts_[i]; ++k) {
            arm.identities.push_back(params[at++]);
        }
        for (uint32_t k = 0; k < packCounts_[i]; ++k) {
            arm.packPatterns.push_back(params[at++]);
        }
        for (uint32_t k = 0; k < arrayCounts_[i]; ++k) {
            arm.arrayPatterns.push_back(params[at++]);
        }
        arm.result = params[at++];
        arm.guard  = armGuard(i);
        arms.push_back(std::move(arm));
    }
    return arms;
}

// ---- StaticErrorType ----

TypeCode StaticErrorType::typeCode() {
    static const TypeCode code = registerOtherType("StaticError", TypeFlag::Auxiliary);
    return code;
}

StaticErrorType *
StaticErrorType::create(std::string_view message, std::vector<std::string> functions) {
    std::vector<uintptr_t> key;
    key.reserve(2 + functions.size());
    // Both the text and the chain are interned by content: two failures the library wrote the same
    // way and reached through the same applications are one type, whatever their objects.
    key.push_back(reinterpret_cast<uintptr_t>(TypeTable::instance().internText(message)));
    key.push_back(functions.size());
    for (const std::string &function : functions) {
        key.push_back(reinterpret_cast<uintptr_t>(TypeTable::instance().internText(function)));
    }
    return static_cast<StaticErrorType *>(
        TypeTable::instance().internOther(typeCode(), key, [&]() -> Type * {
            void *mem = mm::permSpace().alloc(sizeof(StaticErrorType), alignof(StaticErrorType));
            GUARD(mem != nullptr, "Failed to allocate StaticErrorType from permSpace");
            return new (mem) StaticErrorType(std::string(message), std::move(functions));
        }));
}

StaticErrorType *StaticErrorType::withFunction(std::string_view function) const {
    if (!functions_.empty() && functions_.back() == function) {
        return const_cast<StaticErrorType *>(this);
    }
    std::vector<std::string> functions = functions_;
    functions.emplace_back(function);
    return create(message_, std::move(functions));
}

std::string StaticErrorType::toString() const { return "static error \"" + message_ + "\""; }

std::string StaticErrorType::mangle() const {
    // A failure is not the type of any value, so nothing code-generates it; a mangling still names
    // what it is and the applications that reached it, the way the other computed types do.
    std::string text = "SE" + std::to_string(message_.size()) + message_;
    for (const std::string &function : functions_) {
        text += "_" + std::to_string(function.size()) + function;
    }
    return text;
}

Type *StaticErrorType::clone(bool) const { return const_cast<StaticErrorType *>(this); }

bool StaticErrorType::equals(Type *type) const { return type == this; }

bool StaticErrorType::assignableFrom(Type *sourceType) const { return sourceType == this; }

CastSafety StaticErrorType::castSafetyFrom(Type *) const { return CastSafety::Forbidden; }

OtherType *StaticErrorType::cloneWithParams(std::span<Type *const>) const {
    return const_cast<StaticErrorType *>(this);
}

const StaticErrorType *findStaticErrorType(const Type *type) {
    if (type == nullptr) {
        return nullptr;
    }
    if (type->code() == StaticErrorType::typeCode()) {
        return static_cast<const StaticErrorType *>(type);
    }
    switch (type->code()) {
    case TypeCode::Array:
        return findStaticErrorType(static_cast<const ArrayType *>(type)->elemType());
    case TypeCode::Stream: {
        const auto *stream = static_cast<const StreamType *>(type);
        if (const StaticErrorType *elem = findStaticErrorType(stream->elemType())) {
            return elem;
        }
        return stream->terminalType() != nullptr ? findStaticErrorType(stream->terminalType())
                                                 : nullptr;
    }
    case TypeCode::Tuple: {
        for (Type *member : static_cast<const TupleType *>(type)->types()) {
            if (const StaticErrorType *failure = findStaticErrorType(member)) {
                return failure;
            }
        }
        return nullptr;
    }
    case TypeCode::Struct: {
        const auto *record = static_cast<const StructType *>(type);
        const auto members = record->named() ? record->typeArgs() : record->types();
        for (Type *member : members) {
            if (const StaticErrorType *failure = findStaticErrorType(member)) {
                return failure;
            }
        }
        return nullptr;
    }
    case TypeCode::Function: {
        const auto *function = static_cast<const FunctionType *>(type);
        for (Type *member : function->withTypesSpan()) {
            if (const StaticErrorType *failure = findStaticErrorType(member)) {
                return failure;
            }
        }
        for (Type *member : function->normTypesSpan()) {
            if (const StaticErrorType *failure = findStaticErrorType(member)) {
                return failure;
            }
        }
        return function->hasExitType() ? findStaticErrorType(function->exitType()) : nullptr;
    }
    default:
        break;
    }
    if (type->isOtherType() && type->code() != MatchTypeType::typeCode() &&
        type->code() != TypeCallType::typeCode() && type->code() != TypeCode::TypeFunc) {
        for (Type *param : static_cast<const OtherType *>(type)->paramsSpan()) {
            if (const StaticErrorType *failure = findStaticErrorType(param)) {
                return failure;
            }
        }
    }
    return nullptr;
}

bool mayYieldStaticError(const Type *type) {
    if (type == nullptr) {
        return false;
    }
    if (type->code() == StaticErrorType::typeCode()) {
        return true;
    }
    switch (type->code()) {
    case TypeCode::Array:
        return mayYieldStaticError(static_cast<const ArrayType *>(type)->elemType());
    case TypeCode::Stream: {
        const auto *stream = static_cast<const StreamType *>(type);
        return mayYieldStaticError(stream->elemType()) ||
               (stream->terminalType() != nullptr && mayYieldStaticError(stream->terminalType()));
    }
    case TypeCode::Tuple: {
        for (Type *member : static_cast<const TupleType *>(type)->types()) {
            if (mayYieldStaticError(member)) {
                return true;
            }
        }
        return false;
    }
    case TypeCode::Struct: {
        const auto *record = static_cast<const StructType *>(type);
        const auto members = record->named() ? record->typeArgs() : record->types();
        for (Type *member : members) {
            if (mayYieldStaticError(member)) {
                return true;
            }
        }
        return false;
    }
    case TypeCode::Function: {
        const auto *function = static_cast<const FunctionType *>(type);
        for (Type *member : function->withTypesSpan()) {
            if (mayYieldStaticError(member)) {
                return true;
            }
        }
        for (Type *member : function->normTypesSpan()) {
            if (mayYieldStaticError(member)) {
                return true;
            }
        }
        return function->hasExitType() && mayYieldStaticError(function->exitType());
    }
    default:
        break;
    }
    if (type->isOtherType() && type->code() != TypeCallType::typeCode() &&
        type->code() != TypeCode::TypeFunc) {
        // A `match type`'s params are its subject and its cases' results: a case the subject
        // selects may be the failure, so it counts here though it is no part of the type yet.
        for (Type *param : static_cast<const OtherType *>(type)->paramsSpan()) {
            if (mayYieldStaticError(param)) {
                return true;
            }
        }
    }
    return false;
}

Type *annotateStaticErrorApplication(Type *type, std::string_view function) {
    if (type != nullptr && type->code() == StaticErrorType::typeCode()) {
        return static_cast<StaticErrorType *>(type)->withFunction(function);
    }
    return type;
}

bool describeUnevaluatedTypeCall(Type *type, std::string &what, std::string &why) {
    if (type == nullptr) {
        return false;
    }
    const auto concrete = [](Type *t) { return !containsTypeVar(t); };
    if (type->code() == TypeCallType::typeCode()) {
        const auto *call = static_cast<TypeCallType *>(type);
        if (call->name().starts_with(kLengthsTag)) {
            // The tag holds the expansion, then `|`, then the lengths of the packs it expands.
            const std::string text = call->toString();
            const size_t bar       = text.find('|');
            what                   = text.substr(0, bar);
            why = "the packs it expands have different lengths (" +
                  (bar == std::string::npos ? std::string() : text.substr(bar + 1)) + ")";
            return true;
        }
        // An argument that is itself a computation which failed is the cause.
        for (Type *argument : call->paramsSpan()) {
            if (describeUnevaluatedTypeCall(argument, what, why)) {
                return true;
            }
        }
        if (std::all_of(call->paramsSpan().begin(), call->paramsSpan().end(), concrete)) {
            if (TypeCallType::isPack(call)) {
                what = call->toString();
                why  = "a type pack is a list of types, and `...` writes its members where a type "
                       "list is";
                return true;
            }
            if (TypeCallType::isExpand(call)) {
                what = call->toString();
                why  = "`...` expands a type pack, and the type after it uses none";
                return true;
            }
            std::string error;
            if (TypeCallType::evaluate(call->name(), call->paramsSpan(), error) == nullptr) {
                what = call->toString();
                why  = error;
                return true;
            }
        }
        return false;
    }
    if (type->code() == MatchTypeType::typeCode()) {
        const auto *match = static_cast<MatchTypeType *>(type);
        if (describeUnevaluatedTypeCall(match->subject(), what, why)) {
            return true;
        }
        if (concrete(match->subject())) {
            what         = "match type " + match->subject()->toString();
            why          = "no case selects " + match->subject()->toString();
            bool guarded = false;
            for (size_t arm = 0; arm < match->armCount(); ++arm) {
                guarded = guarded || match->armGuard(arm) != nullptr;
            }
            if (guarded && typeCaseGuardEvaluator()) {
                // Some cases were tried and their predicates did not hold: say so, rather than
                // leave a reader looking for the case that should have taken the type.
                why += ", and the guard of every case that matched it did not hold";
            }
            return true;
        }
        return false;
    }
    if (type->isOtherType()) {
        for (Type *param : static_cast<OtherType *>(type)->paramsSpan()) {
            if (describeUnevaluatedTypeCall(param, what, why)) {
                return true;
            }
        }
    }
    switch (type->code()) {
    case TypeCode::Array:
        return describeUnevaluatedTypeCall(static_cast<ArrayType *>(type)->elemType(), what, why);
    case TypeCode::Stream:
        return describeUnevaluatedTypeCall(static_cast<StreamType *>(type)->elemType(), what, why);
    case TypeCode::Tuple:
        for (Type *member : static_cast<TupleType *>(type)->types()) {
            if (describeUnevaluatedTypeCall(member, what, why)) {
                return true;
            }
        }
        return false;
    case TypeCode::Struct: {
        auto *record     = static_cast<StructType *>(type);
        const auto types = record->named() ? record->typeArgs() : record->types();
        for (Type *member : types) {
            if (describeUnevaluatedTypeCall(member, what, why)) {
                return true;
            }
        }
        return false;
    }
    case TypeCode::Function: {
        // A function type holds types too -- the `with` list, the parameters and the one it
        // answers -- and a type function left unevaluated in any of them is a type the program did
        // not ask for. Without this the check stopped at the edge of a function type, so
        // `Gradient<F>` for a function with no `with` parameter was a type the compiler accepted
        // while the same empty pack, written where a type stands, was refused.
        auto *func = static_cast<FunctionType *>(type);
        for (Type *member : func->withTypesSpan()) {
            if (describeUnevaluatedTypeCall(member, what, why)) {
                return true;
            }
        }
        for (Type *member : func->normTypesSpan()) {
            if (describeUnevaluatedTypeCall(member, what, why)) {
                return true;
            }
        }
        return func->hasExitType() && describeUnevaluatedTypeCall(func->exitType(), what, why);
    }
    default:
        return false;
    }
}

bool containsTypeCall(Type *type) {
    if (type == nullptr) {
        return false;
    }
    switch (type->code()) {
    case TypeCode::Array:
        return containsTypeCall(static_cast<ArrayType *>(type)->elemType());
    case TypeCode::Stream:
        return containsTypeCall(static_cast<StreamType *>(type)->elemType());
    case TypeCode::Tuple: {
        const auto types = static_cast<TupleType *>(type)->types();
        return std::any_of(types.begin(), types.end(), containsTypeCall);
    }
    case TypeCode::Struct: {
        auto *record     = static_cast<StructType *>(type);
        const auto types = record->named() ? record->typeArgs() : record->types();
        return std::any_of(types.begin(), types.end(), containsTypeCall);
    }
    case TypeCode::Function: {
        // A function type is a type like a tuple is: what it is computed from is computed too.
        auto *func       = static_cast<FunctionType *>(type);
        const auto withs = func->withTypesSpan();
        const auto norms = func->normTypesSpan();
        return std::any_of(withs.begin(), withs.end(), containsTypeCall) ||
               std::any_of(norms.begin(), norms.end(), containsTypeCall) ||
               (func->hasExitType() && containsTypeCall(func->exitType()));
    }
    default:
        break;
    }
    if (type->code() == TypeCallType::typeCode() || type->code() == MatchTypeType::typeCode() ||
        type->code() == StaticErrorType::typeCode()) {
        return true;
    }
    if (type->isOtherType()) {
        const auto params = static_cast<OtherType *>(type)->paramsSpan();
        return std::any_of(params.begin(), params.end(), containsTypeCall);
    }
    return false;
}

bool containsGuardedTypeMatch(Type *type) {
    if (type == nullptr) {
        return false;
    }
    switch (type->code()) {
    case TypeCode::Array:
        return containsGuardedTypeMatch(static_cast<ArrayType *>(type)->elemType());
    case TypeCode::Stream:
        return containsGuardedTypeMatch(static_cast<StreamType *>(type)->elemType());
    case TypeCode::Tuple: {
        const auto types = static_cast<TupleType *>(type)->types();
        return std::any_of(types.begin(), types.end(), containsGuardedTypeMatch);
    }
    case TypeCode::Struct: {
        auto *record     = static_cast<StructType *>(type);
        const auto types = record->named() ? record->typeArgs() : record->types();
        return std::any_of(types.begin(), types.end(), containsGuardedTypeMatch);
    }
    case TypeCode::Function: {
        auto *func       = static_cast<FunctionType *>(type);
        const auto withs = func->withTypesSpan();
        const auto norms = func->normTypesSpan();
        return std::any_of(withs.begin(), withs.end(), containsGuardedTypeMatch) ||
               std::any_of(norms.begin(), norms.end(), containsGuardedTypeMatch) ||
               (func->hasExitType() && containsGuardedTypeMatch(func->exitType()));
    }
    default:
        break;
    }
    if (type->code() == MatchTypeType::typeCode()) {
        const auto *match = static_cast<const MatchTypeType *>(type);
        for (size_t arm = 0; arm < match->armCount(); ++arm) {
            // A tag pattern waits for the build the same way a guard does: whether a type carries
            // the tag is the declaration's fact, and this layer does not read it.
            if (match->armGuard(arm) != nullptr || !match->armTags(arm).empty()) {
                return true;
            }
        }
        return false;
    }
    if (type->isOtherType()) {
        for (Type *param : static_cast<OtherType *>(type)->paramsSpan()) {
            if (containsGuardedTypeMatch(param)) {
                return true;
            }
        }
    }
    return false;
}

} // namespace camel::core::type
