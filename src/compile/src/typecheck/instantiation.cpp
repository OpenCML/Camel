// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The one spelling of a generic instance's argument texts and key; see instantiation.h.
 */

#include "instantiation.h"

#include "camel/compile/gct/types.h"
#include "camel/core/data/composite/array.h"
#include "camel/core/data/composite/struct.h"
#include "camel/core/data/composite/tuple.h"
#include "camel/core/data/null.h"
#include "camel/core/data/primary.h"
#include "camel/core/data/ref.h"
#include "camel/core/type/members.h"
#include "camel/core/type/text.h"
#include "camel/utils/assert.h"
#include "camel/utils/number_text.h"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace camel::compile::typecheck {

using namespace camel::core::data;
using camel::core::type::TypeCode;

namespace {

constexpr std::string_view kValueBindingPrefix    = "$value:";
constexpr std::string_view kValueKeyBindingPrefix = "$valuekey:";

constexpr std::size_t kMaxOpenInstancesPerTemplate = 8;
constexpr std::size_t kMaxInstanceWalkDepth        = 128;

thread_local InstanceRequestOrigin requestOrigin = InstanceRequestOrigin::Gir;

struct OpenInstances {
    std::unordered_set<std::string> keys;
    std::unordered_map<const camel::compile::Template *, std::size_t> byTemplate;
    std::size_t depth = 0;
};

thread_local OpenInstances openInstances;

/// The low `digits` hex digits of `bits`, in lowercase, after a `0x`.
std::string hexBits(std::uint64_t bits, int digits) {
    char text[24];
    std::snprintf(text, sizeof(text), "0x%0*llx", digits, static_cast<unsigned long long>(bits));
    return std::string(text);
}

/// A value of a kind the closed set of compile-time values does not know: a compiler fault. The
/// text of a value is written from the value kind it is, never from a printed form that would
/// read as some other value.
[[noreturn]] void valueHasNoText(const char *where, const data_ptr_t &data) {
    const std::string type =
        data != nullptr && data->type() != nullptr ? data->type()->toString() : "nothing";
    GUARD(false, std::string(where) + " has no text for a value of type '" + type + "'");
}

} // namespace

namespace {

/// The text of a scalar leaf of a compile-time value. `key` writes the identity an instance key
/// carries: a float is its bits in hex, so `1e-8` and `1e-9`, or two floats a decimal print rounds
/// to the same digits, are two texts. Not `key` writes the text a person reads: the shortest
/// decimal that reads back as the same value of its own type (`camel::utils::floatText`), never
/// the bits its key carries. Every other scalar reads the same both ways.
std::string constasLeafText(const data_ptr_t &data, TypeCode code, bool key) {
    switch (code) {
    case TypeCode::Bool:
        if (const auto flag = std::dynamic_pointer_cast<PrimaryData<bool>>(data)) {
            return flag->data() ? "true" : "false";
        }
        break;
    case TypeCode::Int8:
        if (const auto value = std::dynamic_pointer_cast<PrimaryData<int8_t>>(data)) {
            return std::to_string(static_cast<int>(value->data()));
        }
        break;
    case TypeCode::Int16:
        if (const auto value = std::dynamic_pointer_cast<PrimaryData<int16_t>>(data)) {
            return std::to_string(static_cast<int>(value->data()));
        }
        break;
    case TypeCode::Int32:
        if (const auto value = std::dynamic_pointer_cast<PrimaryData<int32_t>>(data)) {
            return std::to_string(value->data());
        }
        break;
    case TypeCode::Int64:
        if (const auto value = std::dynamic_pointer_cast<PrimaryData<int64_t>>(data)) {
            return std::to_string(value->data());
        }
        break;
    case TypeCode::UInt8:
        if (const auto value = std::dynamic_pointer_cast<PrimaryData<uint8_t>>(data)) {
            return std::to_string(static_cast<unsigned>(value->data()));
        }
        break;
    case TypeCode::UInt16:
        if (const auto value = std::dynamic_pointer_cast<PrimaryData<uint16_t>>(data)) {
            return std::to_string(static_cast<unsigned>(value->data()));
        }
        break;
    case TypeCode::UInt32:
        if (const auto value = std::dynamic_pointer_cast<PrimaryData<uint32_t>>(data)) {
            return std::to_string(value->data());
        }
        break;
    case TypeCode::UInt64:
        if (const auto value = std::dynamic_pointer_cast<PrimaryData<uint64_t>>(data)) {
            return std::to_string(value->data());
        }
        break;
    case TypeCode::Float32:
        if (const auto value = std::dynamic_pointer_cast<PrimaryData<float>>(data)) {
            return key ? hexBits(std::bit_cast<std::uint32_t>(value->data()), 8)
                       : camel::utils::floatText<float>(value->data());
        }
        break;
    case TypeCode::Float64:
        if (const auto value = std::dynamic_pointer_cast<PrimaryData<double>>(data)) {
            return key ? hexBits(std::bit_cast<std::uint64_t>(value->data()), 16)
                       : camel::utils::floatText<double>(value->data());
        }
        break;
    case TypeCode::BFloat16:
    case TypeCode::Float16:
        if (const auto half = std::dynamic_pointer_cast<HalfData>(data)) {
            // `HalfData::toString` is the shortest text that reads back as the half value.
            return key ? hexBits(half->bits(), 4) : half->toString();
        }
        break;
    case TypeCode::Complex64:
        if (const auto value = std::dynamic_pointer_cast<ComplexData>(data)) {
            if (key) {
                return "c64(" +
                       hexBits(std::bit_cast<std::uint32_t>(static_cast<float>(value->real())), 8) +
                       ", " +
                       hexBits(
                           std::bit_cast<std::uint32_t>(static_cast<float>(value->imaginary())),
                           8) +
                       ")";
            }
            return camel::utils::complexText<float>(
                static_cast<float>(value->real()),
                static_cast<float>(value->imaginary()));
        }
        break;
    case TypeCode::Complex128:
        if (const auto value = std::dynamic_pointer_cast<ComplexData>(data)) {
            if (key) {
                return "c128(" + hexBits(std::bit_cast<std::uint64_t>(value->real()), 16) + ", " +
                       hexBits(std::bit_cast<std::uint64_t>(value->imaginary()), 16) + ")";
            }
            return camel::utils::complexText<double>(value->real(), value->imaginary());
        }
        break;
    default:
        break;
    }
    valueHasNoText(key ? "constas key text" : "constas display text", data);
}

/// The one walk over a compile-time value that writes its text, for both uses. A value built from
/// values -- a tuple, an array, a struct -- reads the same in an instance key and in the text a
/// person reads; only a scalar leaf is spelled by `key` (see `constasLeafText`). A kind the closed
/// set of values gains is written here once: a scalar in the leaf switch, a composite beside the
/// three below.
std::string constasValueText(const data_ptr_t &data, bool key) {
    if (data == nullptr || data->type() == nullptr) {
        return "?";
    }
    if (data->isNull()) {
        return "null";
    }
    if (std::dynamic_pointer_cast<StringData>(data) != nullptr) {
        return data->toString();
    }
    if (const auto ref = std::dynamic_pointer_cast<RefData>(data)) {
        return "DREF<" + ref->ref() + ">";
    }
    // A closure has no text here, and no text it could carry: a `constas` argument written as a
    // function literal, a name, a folded call or a default is refused (`ConstasValueNotConstant`),
    // a rule value carries templates rather than closures, and a text two closures would share
    // would put two values under one instance. One that reaches here is a value without text. A
    // float's bits in hex keep `1e-8` and `1e-9` apart, and a value built from values is its
    // members' texts by the same rule, so `(1e-8, 0.0)` and `(1e-9, 0.0)` are two texts too.
    if (const auto tuple = std::dynamic_pointer_cast<TupleData>(data)) {
        // The members are read as they are, like an array's: a tuple of graph values is not
        // resolved until the graph runs (its members are holes), and the interface text of a
        // template whose body holds one writes its members' texts. `get` refused that tuple.
        const std::vector<data_ptr_t> &members = tuple->raw();
        std::string text = "(";
        for (std::size_t i = 0; i < members.size(); ++i) {
            text += i == 0 ? "" : ", ";
            text += constasValueText(members[i], key);
        }
        return text + ")";
    }
    if (const auto array = std::dynamic_pointer_cast<ArrayData>(data)) {
        const std::vector<data_ptr_t> &items = array->raw();
        if (array->isRankZero()) {
            GUARD(items.size() == 1, "a rank-zero array holds the one element it stands for");
            return constasValueText(items.front(), key);
        }
        std::string text = "[";
        for (std::size_t i = 0; i < items.size(); ++i) {
            text += i == 0 ? "" : ", ";
            text += constasValueText(items[i], key);
        }
        return text + "]";
    }
    if (const auto structure = std::dynamic_pointer_cast<StructData>(data)) {
        const std::map<std::string, data_ptr_t> &fields = structure->raw();
        if (fields.empty()) {
            return "{}";
        }
        std::string text = "{ ";
        bool first       = true;
        for (const auto &[name, value] : fields) {
            text += first ? "" : ", ";
            first = false;
            text += name + ": " + constasValueText(value, key);
        }
        return text + " }";
    }
    return constasLeafText(data, data->type()->code(), key);
}

} // namespace

std::string constasTextOf(const data_ptr_t &data) { return constasValueText(data, true); }

std::string constasDisplayTextOf(const data_ptr_t &data) { return constasValueText(data, false); }

std::vector<std::string>
declarationTypeParametersOf(const std::vector<std::string> &headParams, FunctionType *funcType) {
    std::vector<std::string> names = headParams;
    if (funcType != nullptr) {
        std::vector<std::string> fromSignature;
        camel::compile::gct::collectTypeVarsWithoutPlaceholders(funcType, fromSignature);
        for (const std::string &name : fromSignature) {
            if (std::find(names.begin(), names.end(), name) == names.end()) {
                names.push_back(name);
            }
        }
    }
    return names;
}

std::vector<std::pair<std::string, Type *>> instanceOrderedBindings(
    const FunctionType *funcType, const std::vector<std::string> &typeParameterNames,
    const type_bindings_t &outerBindings, const type_bindings_t &bindings) {
    std::vector<std::pair<std::string, Type *>> ordered;
    const auto take = [&](const std::string &name) {
        if (camel::core::type::findTypeBinding(outerBindings, name) != nullptr ||
            camel::core::type::findTypeBinding(ordered, name) != nullptr) {
            return;
        }
        if (Type *bound = camel::core::type::findTypeBinding(bindings, name); bound != nullptr) {
            ordered.emplace_back(name, bound);
        }
    };
    for (const std::string &name : typeParameterNames) {
        take(name);
    }
    // A parameter's template and resource bindings, at the position the declaration gives the
    // parameter (`with` parameters first, then the ordinary ones). The template binding comes
    // before the resource one, as it does when a call binds them.
    if (funcType != nullptr) {
        const size_t withParams = funcType->withTypesCount();
        for (size_t i = 0; i < withParams + funcType->normTypesCount(); ++i) {
            const std::string param(funcType->argNameAt(i));
            if (param.empty()) {
                continue;
            }
            take("$template:" + param);
            take("$resources:" + param);
        }
    }
    for (const auto &[name, bound] : bindings) {
        if (camel::core::type::findTypeBinding(outerBindings, name) != nullptr ||
            name.rfind(kValueBindingPrefix, 0) == 0 || name.rfind(kValueKeyBindingPrefix, 0) == 0) {
            continue;
        }
        take(name);
    }
    return ordered;
}

namespace {

/// The type arguments of an instance, one text per own binding, in the order the declaration
/// writes them, by the spelling `boundText` gives a binding: the key's identity text, or the name
/// a report shows a reader.
template <typename BoundText>
void appendInstanceTypeArguments(
    const FunctionType *funcType, const std::vector<std::string> &typeParameterNames,
    const type_bindings_t &outerBindings, const type_bindings_t &bindings,
    std::vector<std::string> &typeArgs, BoundText boundText) {
    for (const auto &[name, bound] :
         instanceOrderedBindings(funcType, typeParameterNames, outerBindings, bindings)) {
        typeArgs.push_back(boundText(name, bound));
    }
}

} // namespace

void instanceArgumentsOf(
    const FunctionType *funcType, const std::vector<std::string> &typeParameterNames,
    const type_bindings_t &outerBindings, const type_bindings_t &bindings,
    const std::map<std::string, data_ptr_t> *constas, std::vector<std::string> &typeArgs,
    std::vector<std::string> &constArgs) {
    appendInstanceTypeArguments(
        funcType,
        typeParameterNames,
        outerBindings,
        bindings,
        typeArgs,
        [](const std::string &name, const camel::core::type::Type *bound) {
            if (name.rfind("$resources:", 0) == 0) {
                return camel::core::type::resourceBindingIdentityText(bound);
            }
            return camel::core::type::typeIdentityText(bound);
        });
    if (constas == nullptr || funcType == nullptr) {
        return;
    }
    const size_t withParams = funcType->withTypesCount();
    for (size_t i = 0; i < withParams + funcType->normTypesCount(); ++i) {
        if (i < withParams ? !funcType->withIsConstasAt(i)
                           : !funcType->normIsConstasAt(i - withParams)) {
            continue;
        }
        const std::string name(funcType->argNameAt(i));
        const auto found = constas->find(name);
        if (found != constas->end()) {
            constArgs.push_back(constasTextOf(found->second));
        }
    }
}

void instanceDisplayArgumentsOf(
    const FunctionType *funcType, const std::vector<std::string> &typeParameterNames,
    const type_bindings_t &outerBindings, const type_bindings_t &bindings,
    std::vector<std::string> &typeArgs) {
    appendInstanceTypeArguments(
        funcType,
        typeParameterNames,
        outerBindings,
        bindings,
        typeArgs,
        [](const std::string &name, const camel::core::type::Type *bound) {
            if (name.rfind("$resources:", 0) == 0) {
                return camel::core::type::resourceBindingText(bound);
            }
            return bound->toString();
        });
}

InstanceKey instanceKeyOf(
    std::string_view moduleIdentity, std::string_view qualifiedName, const FunctionType *funcType,
    std::string_view overload, const type_bindings_t &outerBindings,
    const type_bindings_t &bindings, const std::map<std::string, data_ptr_t> *constas,
    const std::vector<std::string> &typeParameterNames, std::string_view declarationIdentity,
    std::string_view enclosingInstance, const std::vector<std::string> *expandedArgs) {
    if (funcType == nullptr) {
        return {};
    }
    InstanceKey key;
    instanceArgumentsOf(
        funcType,
        typeParameterNames,
        outerBindings,
        bindings,
        constas,
        key.typeArgs,
        key.constArgs);
    if (expandedArgs != nullptr) {
        key.expandedArgs = *expandedArgs;
    }
    key.text = encodeInstanceKey(
        moduleIdentity,
        qualifiedName,
        funcType->toString(),
        overload,
        key.typeArgs,
        key.constArgs,
        declarationIdentity,
        enclosingInstance,
        key.expandedArgs);
    return key;
}

camel::core::type::OpenFunctionType *restCallSignature(
    const FunctionType *signature, const type_bindings_t &bindings,
    const camel::core::type::ExtentValues &extents,
    const std::vector<camel::core::type::Type *> &withPackTypes,
    const std::vector<camel::core::type::Type *> &restPackTypes,
    const std::map<std::string, data_ptr_t> &constas, camel::core::type::Type *exitType) {
    using namespace camel::core::type;
    if (signature == nullptr) {
        return nullptr;
    }
    OpenFunctionType *instanceType =
        instantiateFunctionType(const_cast<FunctionType *>(signature), bindings, &extents);
    if (instanceType == nullptr) {
        return nullptr;
    }
    const size_t withCount = signature->withTypesCount();
    const size_t normCount = signature->normTypesCount();
    const bool withPack    = signature->hasWithRest();
    const bool hasRest     = signature->hasRest();
    const auto concrete    = [](Type *type) {
        return type != nullptr && !containsTypeVar(type) && !containsTypeCall(type) &&
               !gct::hasTypeOfPlaceholder(type);
    };
    const auto tupleOf = [&](const std::vector<Type *> &members, TupleType *&tuple) {
        for (Type *member : members) {
            if (!concrete(member)) {
                return false;
            }
        }
        tuple = TupleType::create(members);
        return true;
    };
    FunctionTypeFactory factory;
    factory.setHasCompileInfo(signature->hasArgNames());
    if (exitType != nullptr) {
        factory.setExitType(exitType);
    }
    for (size_t i = 0; i < withCount; ++i) {
        const std::string name(signature->argNameAt(i));
        if (withPack && i + 1 == withCount) {
            TupleType *tuple = nullptr;
            if (!tupleOf(withPackTypes, tuple)) {
                return nullptr;
            }
            factory.addWithArg(name, tuple, false);
            continue;
        }
        Type *type = instanceType->withTypeAt(i);
        if (!concrete(type)) {
            return nullptr;
        }
        factory.addWithArg(
            name,
            type,
            instanceType->withIsVarAt(i),
            instanceType->withNeedsCompileTimeAt(i));
    }
    // The ordinary parameters: the `constas` ones are compile-time values the signature states
    // with their parameter type, the runtime ones are the instance's own parameters; a pack takes
    // the tuple of the types its arguments gave.
    const size_t runtimeCount = instanceType->normTypesCount();
    size_t runtimeIndex       = 0;
    for (size_t p = 0; p < normCount; ++p) {
        const std::string name(signature->argNameAt(withCount + p));
        if (signature->normIsConstasAt(p)) {
            Type *type = substituteTypeVars(signature->normTypeAt(p), bindings);
            if (type != nullptr && !extents.empty()) {
                type = substituteExtentValues(type, extents);
            }
            if (!concrete(type) || !constas.contains(name)) {
                return nullptr;
            }
            factory.addConstasArg(name, type);
            continue;
        }
        if (hasRest && p + 1 == normCount) {
            TupleType *tuple = nullptr;
            if (!tupleOf(restPackTypes, tuple)) {
                return nullptr;
            }
            factory.addNormArg(name, tuple, false);
            continue;
        }
        if (runtimeIndex >= runtimeCount) {
            return nullptr;
        }
        Type *type = instanceType->normTypeAt(runtimeIndex);
        if (!concrete(type)) {
            return nullptr;
        }
        factory.addNormArg(name, type, instanceType->normIsVarAt(runtimeIndex));
        ++runtimeIndex;
    }
    return factory.buildOpen();
}

InstanceRequestOrigin currentInstanceRequestOrigin() { return requestOrigin; }

InstanceRequestScope::InstanceRequestScope(InstanceRequestOrigin origin)
    : previous_(requestOrigin) {
    requestOrigin = origin;
}

InstanceRequestScope::~InstanceRequestScope() { requestOrigin = previous_; }

bool canWalkInstance(const std::string &key, const camel::compile::Template *tmpl) {
    if (key.empty() || tmpl == nullptr || openInstances.depth >= kMaxInstanceWalkDepth) {
        return false;
    }
    if (openInstances.keys.contains(key)) {
        return false;
    }
    const auto found = openInstances.byTemplate.find(tmpl);
    return found == openInstances.byTemplate.end() || found->second < kMaxOpenInstancesPerTemplate;
}

InstanceWalkScope::InstanceWalkScope(const std::string &key, const camel::compile::Template *tmpl)
    : key_(key), tmpl_(tmpl) {
    openInstances.keys.insert(key_);
    ++openInstances.byTemplate[tmpl_];
    ++openInstances.depth;
}

InstanceWalkScope::~InstanceWalkScope() {
    --openInstances.depth;
    if (const auto found = openInstances.byTemplate.find(tmpl_);
        found != openInstances.byTemplate.end()) {
        if (--found->second == 0) {
            openInstances.byTemplate.erase(found);
        }
    }
    openInstances.keys.erase(key_);
}

} // namespace camel::compile::typecheck
