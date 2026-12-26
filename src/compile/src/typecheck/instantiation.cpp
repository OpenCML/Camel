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
#include "const_eval.h"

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

std::string constasTextOf(const data_ptr_t &data) {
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
    if (std::dynamic_pointer_cast<camel::compile::const_eval::ClosureData>(data) != nullptr) {
        return "<closure>";
    }
    // A constant's text is its value and never a printed form that cuts it down: a float is its
    // bits in hex, so `1e-8` and `1e-9`, or two floats a decimal print rounds to the same three
    // digits, are two texts. A value built from values is the text of its members by the same
    // rule, so `(1e-8, 0.0)` and `(1e-9, 0.0)` are two texts as are the two floats themselves.
    if (const auto tuple = std::dynamic_pointer_cast<TupleData>(data)) {
        std::string text = "(";
        for (std::size_t i = 0; i < tuple->size(); ++i) {
            text += i == 0 ? "" : ", ";
            text += constasTextOf(tuple->get(i));
        }
        return text + ")";
    }
    if (const auto array = std::dynamic_pointer_cast<ArrayData>(data)) {
        const std::vector<data_ptr_t> &items = array->raw();
        if (array->isRankZero()) {
            GUARD(items.size() == 1, "a rank-zero array holds the one element it stands for");
            return constasTextOf(items.front());
        }
        std::string text = "[";
        for (std::size_t i = 0; i < items.size(); ++i) {
            text += i == 0 ? "" : ", ";
            text += constasTextOf(items[i]);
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
            text += name + ": " + constasTextOf(value);
        }
        return text + " }";
    }
    const TypeCode code = data->type()->code();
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
            return hexBits(std::bit_cast<std::uint32_t>(value->data()), 8);
        }
        break;
    case TypeCode::Float64:
        if (const auto value = std::dynamic_pointer_cast<PrimaryData<double>>(data)) {
            return hexBits(std::bit_cast<std::uint64_t>(value->data()), 16);
        }
        break;
    case TypeCode::BFloat16:
    case TypeCode::Float16:
        if (const auto half = std::dynamic_pointer_cast<HalfData>(data)) {
            return hexBits(half->bits(), 4);
        }
        break;
    case TypeCode::Complex64:
        if (const auto value = std::dynamic_pointer_cast<ComplexData>(data)) {
            return "c64(" +
                   hexBits(std::bit_cast<std::uint32_t>(static_cast<float>(value->real())), 8) +
                   ", " +
                   hexBits(
                       std::bit_cast<std::uint32_t>(static_cast<float>(value->imaginary())),
                       8) +
                   ")";
        }
        break;
    case TypeCode::Complex128:
        if (const auto value = std::dynamic_pointer_cast<ComplexData>(data)) {
            return "c128(" + hexBits(std::bit_cast<std::uint64_t>(value->real()), 16) + ", " +
                   hexBits(std::bit_cast<std::uint64_t>(value->imaginary()), 16) + ")";
        }
        break;
    default:
        break;
    }
    valueHasNoText("constas key text", data);
}

std::string constasDisplayTextOf(const data_ptr_t &data) {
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
    if (std::dynamic_pointer_cast<camel::compile::const_eval::ClosureData>(data) != nullptr) {
        return "<closure>";
    }
    // A value a person reads: a float is the shortest decimal that reads back as the same value
    // of its own type (`camel::utils::floatText`), never the bits its key carries.
    if (const auto tuple = std::dynamic_pointer_cast<TupleData>(data)) {
        std::string text = "(";
        for (std::size_t i = 0; i < tuple->size(); ++i) {
            text += i == 0 ? "" : ", ";
            text += constasDisplayTextOf(tuple->get(i));
        }
        return text + ")";
    }
    if (const auto array = std::dynamic_pointer_cast<ArrayData>(data)) {
        const std::vector<data_ptr_t> &items = array->raw();
        if (array->isRankZero()) {
            GUARD(items.size() == 1, "a rank-zero array holds the one element it stands for");
            return constasDisplayTextOf(items.front());
        }
        std::string text = "[";
        for (std::size_t i = 0; i < items.size(); ++i) {
            text += i == 0 ? "" : ", ";
            text += constasDisplayTextOf(items[i]);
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
            text += name + ": " + constasDisplayTextOf(value);
        }
        return text + " }";
    }
    const TypeCode code = data->type()->code();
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
            return camel::utils::floatText<float>(value->data());
        }
        break;
    case TypeCode::Float64:
        if (const auto value = std::dynamic_pointer_cast<PrimaryData<double>>(data)) {
            return camel::utils::floatText<double>(value->data());
        }
        break;
    case TypeCode::BFloat16:
    case TypeCode::Float16:
        if (const auto half = std::dynamic_pointer_cast<HalfData>(data)) {
            // `HalfData::toString` is the shortest text that reads back as the half value.
            return half->toString();
        }
        break;
    case TypeCode::Complex64:
        if (const auto value = std::dynamic_pointer_cast<ComplexData>(data)) {
            return camel::utils::complexText<float>(
                static_cast<float>(value->real()),
                static_cast<float>(value->imaginary()));
        }
        break;
    case TypeCode::Complex128:
        if (const auto value = std::dynamic_pointer_cast<ComplexData>(data)) {
            return camel::utils::complexText<double>(value->real(), value->imaginary());
        }
        break;
    default:
        break;
    }
    valueHasNoText("constas display text", data);
}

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