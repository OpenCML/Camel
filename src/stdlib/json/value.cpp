// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The type `Json` and its object (see value.h for the layout and how it is traced).
 */

#include "value.h"

#include "camel/core/rt/make.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/collection.h"
#include "camel/core/rtdata/string.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/intern.h"
#include "camel/core/type/stable.h"
#include "camel/utils/assert.h"

#include <algorithm>
#include <cstdint>
#include <ostream>
#include <string>
#include <utility>
#include <vector>

namespace camel::json {

using namespace camel::core::type;
using namespace camel::core::rtdata;

// ---- the type ----

JsonType::JsonType() : OtherType(typeCode()) {}

TypeCode JsonType::typeCode() {
    static TypeCode code = registerOtherType("Json", TypeFlag::GC_Traced);
    return code;
}

JsonType *JsonType::get() {
    // One object for the one `Json` code, from the type table (see intern.h).
    static JsonType *type = static_cast<JsonType *>(type::TypeTable::instance().internOther(
        typeCode(), std::span<const uintptr_t>(), [&]() -> type::Type * {
            void *mem = mm::permSpace().alloc(sizeof(JsonType), alignof(JsonType));
            ASSERT(mem != nullptr, "Failed to allocate JsonType from permSpace");
            return new (mem) JsonType();
        }));
    return type;
}

std::string JsonType::toString() const { return "Json"; }

std::string JsonType::mangle() const { return "Json"; }

Type *JsonType::clone(bool deep) const {
    (void)deep;
    return get();
}

bool JsonType::equals(Type *type) const { return isJsonType(type); }

CastSafety JsonType::castSafetyFrom(Type *sourceType) const {
    // Nothing converts into a Json: decode makes one from text.
    return isJsonType(sourceType) ? CastSafety::Safe : CastSafety::Forbidden;
}

bool JsonType::assignableFrom(Type *sourceType) const { return isJsonType(sourceType); }

OtherType *JsonType::cloneWithParams(std::span<Type *const> params) const {
    (void)params;
    return get();
}

bool isJsonType(const Type *type) { return type != nullptr && type->code() == JsonType::typeCode(); }

ArrayType *jsonArrayType() {
    static ArrayType *type = ArrayType::create(JsonType::get());
    return type;
}

MapType *jsonObjectType() {
    static MapType *type = MapType::get(Type::String(), JsonType::get());
    return type;
}

// ---- the object ----

JsonValue *JsonValue::createAt(
    const std::source_location &site, Kind kind, slot_t payload, mm::IAllocator &allocator) {
    return camel::rt::makeSizedAt<JsonValue>(
        site,
        sizeof(JsonValue),
        alignof(JsonValue),
        [kind, payload](void *mem) -> JsonValue * { return new (mem) JsonValue(kind, payload); },
        allocator);
}

JsonValue *JsonValue::create(
    Kind kind, slot_t payload, mm::IAllocator &allocator, const std::source_location &site) {
    return createAt(site, kind, payload, allocator);
}

JsonValue *JsonValue::fromJson(const nlohmann::json &document) {
    mm::IAllocator &space = camel::rt::detail::valueAllocator();
    if (document.is_null()) {
        return createAt(std::source_location::current(), Kind::Null, NullSlot, space);
    }
    if (document.is_boolean()) {
        return createAt(
            std::source_location::current(),
            Kind::Bool,
            toSlot<Bool>(document.get<bool>()),
            space);
    }
    if (document.is_number_unsigned() && document.get<uint64_t>() > INT64_MAX) {
        return createAt(
            std::source_location::current(),
            Kind::Float,
            toSlot<Float64>(document.get<Float64>()),
            space);
    }
    if (document.is_number_integer()) {
        return createAt(
            std::source_location::current(),
            Kind::Int,
            toSlot<Int64>(document.get<Int64>()),
            space);
    }
    if (document.is_number()) {
        return createAt(
            std::source_location::current(),
            Kind::Float,
            toSlot<Float64>(document.get<Float64>()),
            space);
    }
    if (document.is_string()) {
        return createAt(
            std::source_location::current(),
            Kind::String,
            toSlot(
                String::fromAt(
                    std::source_location::current(),
                    document.get<std::string>(),
                    space)),
            space);
    }
    if (document.is_array()) {
        // Every object here is created in this call: typed stores, no safepoint in between.
        Array *elements = Array::createAt(std::source_location::current(), space, document.size());
        for (size_t i = 0; i < document.size(); ++i) {
            elements->set<Object *>(i, fromJson(document[i]), jsonArrayType());
        }
        return createAt(std::source_location::current(), Kind::Array, toSlot(elements), space);
    }
    // An object: its members as the items of a Map<string, Json>, built the way `as` builds
    // a map (one sort; of two equal keys the later one is kept).
    MapType *objectType   = jsonObjectType();
    TupleType *itemType   = objectType->itemType();
    ArrayType *sourceType = objectType->sourceArrayType();
    Array *items = Array::createAt(std::source_location::current(), space, document.size());
    size_t index          = 0;
    for (const auto &[name, member] : document.items()) {
        ::Tuple *item = ::Tuple::createAt(std::source_location::current(), 2, space);
        item->set<Object *>(
            0,
            String::fromAt(std::source_location::current(), name, space),
            itemType);
        item->set<Object *>(1, fromJson(member), itemType);
        items->set<Object *>(index++, item, sourceType);
    }
    return createAt(
        std::source_location::current(),
        Kind::Object,
        toSlot(table::fromArray(items, objectType)),
        space);
}

nlohmann::json JsonValue::toJson() const {
    switch (kind_) {
    case Kind::Null:
        return nullptr;
    case Kind::Bool:
        return fromSlot<Bool>(payload_);
    case Kind::Int:
        return fromSlot<Int64>(payload_);
    case Kind::Float:
        return fromSlot<Float64>(payload_);
    case Kind::String:
        return fromSlot<String *>(payload_)->toString();
    case Kind::Array: {
        const Array *elements = fromSlot<Array *>(payload_);
        nlohmann::json out    = nlohmann::json::array();
        for (size_t i = 0; i < elements->size(); ++i) {
            out.push_back(fromSlot<JsonValue *>(elements->getSlot(i))->toJson());
        }
        return out;
    }
    case Kind::Object: {
        nlohmann::json out = nlohmann::json::object();
        table::forEachEntry(fromSlot<Table *>(payload_), jsonObjectType(), [&](slot_t k, slot_t v) {
            out[fromSlot<String *>(k)->toString()] = fromSlot<JsonValue *>(v)->toJson();
        });
        return out;
    }
    }
    ASSERT(false, "Unknown JSON kind");
    return nullptr;
}

const char *JsonValue::kindName(Kind kind) {
    switch (kind) {
    case Kind::Null:
        return "null";
    case Kind::Bool:
        return "bool";
    case Kind::Int:
        return "int";
    case Kind::Float:
        return "float";
    case Kind::String:
        return "string";
    case Kind::Array:
        return "array";
    case Kind::Object:
        return "object";
    }
    return "null";
}

Type *JsonValue::payloadType(Kind kind) {
    switch (kind) {
    case Kind::Null:
        return nullptr;
    case Kind::Bool:
        return Type::Bool();
    case Kind::Int:
        return Type::Int64();
    case Kind::Float:
        return Type::Float64();
    case Kind::String:
        return Type::String();
    case Kind::Array:
        return jsonArrayType();
    case Kind::Object:
        return jsonObjectType();
    }
    return nullptr;
}

bool JsonValue::equals(const Object *other, const Type *type, bool deep) const {
    (void)type;
    (void)deep;
    const auto *rhs = dynamic_cast<const JsonValue *>(other);
    if (rhs == nullptr) {
        return false;
    }
    // By content, as JSON compares (1 and 1.0 are equal numbers).
    return this == rhs || toJson() == rhs->toJson();
}

Object *JsonValue::clone(mm::IAllocator &allocator, const Type *type, bool deep) const {
    (void)type;
    slot_t payload    = payload_;
    Type *payloadType = JsonValue::payloadType(kind_);
    // The payload is immutable and has no identity: a shallow copy shares it.
    if (deep && payloadType != nullptr && payloadType->isGCTraced()) {
        payload = toSlot(Object::clone(fromSlot<Object *>(payload_), allocator, payloadType, true));
    }
    return createAt(std::source_location::current(), kind_, payload, allocator);
}

namespace {

/// The JSON text of a value, on one line, written with an explicit stack.
///
/// A document is walked by recursion in two places: `toJson()` builds the document by visiting
/// each member, and nlohmann's serializer writes it the same way. A value deep enough therefore
/// runs out of native stack before anything is written, and how deep a value may be is not
/// bounded by anything a program does: the limit on reading a text bounds the text of a
/// document, and the value of a document at that limit is a value a program holds and prints.
///
/// So the containers are walked here, one entry per stack frame, and only the leaves go through
/// the serializer -- that is where the spelling of a number and of a string lives, and a leaf
/// costs no recursion. The text is the one `dump()` writes: the members of an object in the
/// order of its keys, a `,` between the elements of a container, no space anywhere.
class Writer {
  public:
    explicit Writer(std::ostream &os) : os_(os) {}

    void write(const JsonValue &value) {
        if (!isContainer(value)) {
            os_ << value.toJson().dump();
            return;
        }
        stack_.push_back(Frame{&value, 0, false, {}});
        while (!stack_.empty()) {
            Frame &frame      = stack_.back();
            const bool object = frame.value->kind() == JsonValue::Kind::Object;
            if (!frame.opened) {
                os_ << (object ? '{' : '[');
                if (object) {
                    frame.members = membersOf(*frame.value);
                }
                frame.opened = true;
            }
            const std::size_t count = object ? frame.members.size() : arraySize(*frame.value);
            if (frame.index == count) {
                os_ << (object ? '}' : ']');
                stack_.pop_back();
                continue;
            }
            if (frame.index > 0) {
                os_ << ',';
            }
            const JsonValue *child = nullptr;
            if (object) {
                os_ << nlohmann::json(frame.members[frame.index].first).dump() << ':';
                child = frame.members[frame.index].second;
            } else {
                child = arrayAt(*frame.value, frame.index);
            }
            ++frame.index;
            if (isContainer(*child)) {
                stack_.push_back(Frame{child, 0, false, {}});
            } else {
                os_ << child->toJson().dump();
            }
        }
    }

  private:
    struct Frame {
        const JsonValue *value;
        std::size_t index;
        bool opened;
        std::vector<std::pair<std::string, const JsonValue *>> members;
    };

    static bool isContainer(const JsonValue &value) {
        return value.kind() == JsonValue::Kind::Array || value.kind() == JsonValue::Kind::Object;
    }

    static std::size_t arraySize(const JsonValue &value) {
        return fromSlot<Array *>(value.payload())->size();
    }

    static const JsonValue *arrayAt(const JsonValue &value, std::size_t index) {
        return fromSlot<JsonValue *>(fromSlot<Array *>(value.payload())->getSlot(index));
    }

    /// The members of an object, ordered by key.
    ///
    /// The map keeps its entries in that order and `dump()` writes them in it, so the order is
    /// taken from the keys rather than from whatever order the table's walk happens to use.
    static std::vector<std::pair<std::string, const JsonValue *>>
    membersOf(const JsonValue &value) {
        std::vector<std::pair<std::string, const JsonValue *>> members;
        table::forEachEntry(
            fromSlot<Table *>(value.payload()),
            jsonObjectType(),
            [&members](slot_t key, slot_t member) {
                members.emplace_back(
                    fromSlot<String *>(key)->toString(),
                    fromSlot<JsonValue *>(member));
            });
        std::sort(members.begin(), members.end(), [](const auto &left, const auto &right) {
            return left.first < right.first;
        });
        return members;
    }

    std::ostream &os_;
    std::vector<Frame> stack_;
};

} // namespace

void JsonValue::print(std::ostream &os, const Type *type) const {
    (void)type;
    Writer(os).write(*this);
}

void JsonValue::updateRefs(const Object::RefRelocator &relocate, const Type *type) {
    Type *payloadType = JsonValue::payloadType(kind_);
    if (payloadType == nullptr || !payloadType->isGCTraced() || payload_ == NullSlot) {
        return;
    }
    // The payload type follows from the kind, so the reference is traced with a static type
    // like every other one (value.h).
    payload_ = toSlot(relocate(
        fromSlot<Object *>(payload_),
        payloadType,
        RefTraceInfo{
            .owner     = this,
            .ownerType = type,
            .slotType  = payloadType,
            .ownerKind = "JsonValue",
            .slotName  = "payload",
            .slotIndex = RefTraceInfo::npos,
        }));
}

namespace {

const bool kJsonStableTypeRegistered = [] {
    StableOtherTypeHooks hooks;
    hooks.encode = [](const OtherType &type, std::string &payload, std::string &detail) {
        (void)payload;
        if (!isJsonType(&type)) {
            detail = "the type named Json is not the Json type";
            return false;
        }
        return true;
    };
    hooks.decode =
        [](std::string_view &in, const StableTypeContext *, std::string &detail) -> Type * {
        if (!in.empty()) {
            detail = "a Json type description carries bytes after its name";
            return nullptr;
        }
        return JsonType::get();
    };
    registerStableOtherType("Json", std::move(hooks));
    return true;
}();

} // namespace

} // namespace camel::json
