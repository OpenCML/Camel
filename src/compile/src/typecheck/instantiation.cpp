// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The one spelling of a generic instance's argument texts and key; see instantiation.h.
 */

#include "instantiation.h"

#include "camel/core/data/composite/array.h"
#include "camel/core/data/composite/struct.h"
#include "camel/core/data/composite/tuple.h"
#include "camel/core/data/null.h"
#include "camel/core/data/primary.h"
#include "camel/core/data/ref.h"
#include "camel/core/type/members.h"
#include "camel/utils/assert.h"
#include "camel/utils/number_text.h"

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
        std::string text = "(";
        for (std::size_t i = 0; i < tuple->size(); ++i) {
            text += i == 0 ? "" : ", ";
            text += constasValueText(tuple->get(i), key);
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

void instanceArgumentsOf(
    const FunctionType *funcType, const type_bindings_t &outerBindings,
    const type_bindings_t &bindings, const std::map<std::string, data_ptr_t> *constas,
    std::vector<std::string> &typeArgs, std::vector<std::string> &constArgs) {
    for (const auto &[name, bound] : bindings) {
        if (camel::core::type::findTypeBinding(outerBindings, name) != nullptr) {
            continue;
        }
        if (name.rfind(kValueBindingPrefix, 0) == 0 || name.rfind(kValueKeyBindingPrefix, 0) == 0) {
            continue;
        }
        if (name.rfind("$resources:", 0) == 0) {
            typeArgs.push_back(camel::core::type::resourceBindingText(bound));
        } else {
            typeArgs.push_back(bound->toString());
        }
    }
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

InstanceKey instanceKeyOf(
    std::string_view moduleIdentity, std::string_view qualifiedName, const FunctionType *funcType,
    std::string_view overload, const type_bindings_t &outerBindings,
    const type_bindings_t &bindings, const std::map<std::string, data_ptr_t> *constas,
    std::string_view declarationIdentity, std::string_view enclosingInstance) {
    if (funcType == nullptr) {
        return {};
    }
    InstanceKey key;
    instanceArgumentsOf(funcType, outerBindings, bindings, constas, key.typeArgs, key.constArgs);
    key.text = encodeInstanceKey(
        moduleIdentity,
        qualifiedName,
        funcType->toString(),
        overload,
        key.typeArgs,
        key.constArgs,
        declarationIdentity,
        enclosingInstance);
    return key;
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
