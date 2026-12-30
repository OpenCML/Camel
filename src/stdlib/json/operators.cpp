// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include <nlohmann/json.hpp>

#include <format>
#include <optional>
#include <string>
#include <vector>

#include "camel/core/context/context_fwd.h"
#include "camel/core/error/runtime.h"
#include "camel/core/mm.h"
#include "camel/core/operator.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/base.h"
#include "camel/core/rtdata/collection.h"
#include "camel/core/rtdata/string.h"
#include "camel/core/rtdata/struct.h"
#include "camel/core/rtdata/tagged.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/type/base.h"
#include "camel/core/type/collection.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/composite/tuple.h"
#include "operators.h"
#include "value.h"

namespace mm = camel::core::mm;
using namespace camel::core::error;
using namespace camel::core::context;
using namespace camel::core::type;
using namespace camel::core::rtdata;
using camel::json::isJsonType;
using camel::json::JsonType;
using camel::json::JsonValue;

namespace {

using json = nlohmann::json;

// How deeply a JSON text may nest. nlohmann's parser, its serializer and this module's
// fromJson/toJson all walk a document with native recursion, so a text deeper than the native
// stack allows would crash the process instead of failing (docs/design-principles.cn.md 8.7:
// a limit that a program can reach must be diagnosed). The limit is checked on the text before
// parsing, so a document deeper than this is the error value JsonTooDeep, never a crash (design
// principles 14.5: a document that is too deep is distinguished from text that is not JSON).
// The value is fixed and named here only (a limit is not
// an environment-variable switch; it will become an optional parameter of `decode`, design
// principles 14.5). It leaves room for the recursive walk on every scheduler's stack.
// test/cases/modules/std/json/depth_limit.cml pins it: a document of 10001 levels is the error
// and one of 10000 decodes, so raising this constant fails that case.
constexpr size_t kJsonMaxDepth = 10000;

// Whether `text` nests arrays/objects deeper than `limit`, ignoring brackets inside strings.
// When it does, `line` and `column` (1-based) are the position of the bracket that goes too
// deep: the diagnostic points at the text, as a parse error does.
bool jsonTooDeep(std::string_view text, size_t limit, size_t &line, size_t &column) {
    size_t depth         = 0;
    size_t currentLine   = 1;
    size_t currentColumn = 1;
    bool inString        = false;
    bool escaped         = false;
    for (const char c : text) {
        if (inString) {
            if (escaped) {
                escaped = false;
            } else if (c == '\\') {
                escaped = true;
            } else if (c == '"') {
                inString = false;
            }
        } else if (c == '"') {
            inString = true;
        } else if (c == '[' || c == '{') {
            if (++depth > limit) {
                line   = currentLine;
                column = currentColumn;
                return true;
            }
        } else if ((c == ']' || c == '}') && depth > 0) {
            --depth;
        }
        if (c == '\n') {
            ++currentLine;
            currentColumn = 1;
        } else if ((static_cast<unsigned char>(c) & 0xC0) != 0x80) {
            // Columns count characters, not bytes (design principles 14.5: strings are UTF-8).
            ++currentColumn;
        }
    }
    return false;
}

std::string jsonTooDeepMessage(size_t limit, size_t line, size_t column) {
    return std::format(
        "the JSON document nests deeper than the limit of {} levels (at line {}, column {}); "
        "decoding a deeper document would exhaust the native stack: decode a shallower document",
        limit,
        line,
        column);
}

// 递归：将 Camel 值转为 JSON。失败时返回 nullopt 并报告诊断。
static std::optional<json> camelToJson(Type *t, slot_t s, Context &ctx) {
    if (!t) {
        throwRuntimeFault(
            RuntimeDiag::OperandTypeUnsupported, "json::encode", "<unknown>", "a value with a JSON form");
    }
    if (isJsonType(t)) {
        // The Json operand of `encode`. A Json that holds no document -- the zero slot a binding
        // of a `match` arm has when the tag selects another case (see `__json_kind__`) -- has
        // nothing to write, so the call is refused the way an operand the operator cannot take
        // is, naming what it was given and what it takes. The sentence goes in the detail as
        // well: a fold reports what it caught through `what()`, and the reader there has only
        // that text.
        const JsonValue *value = fromSlot<JsonValue *>(s);
        if (value == nullptr) {
            const std::vector<std::string> args{
                "json::encode",
                "Json holding no document (the slot of a `Json!` that failed)",
                "a value with a JSON form; a Json among them must hold a document"};
            throw RuntimeFault(
                RuntimeDiag::OperandTypeUnsupported,
                args,
                runtimeDiagMessage(RuntimeDiag::OperandTypeUnsupported, args));
        }
        return value->toJson();
    }
    switch (t->code()) {
    case TypeCode::Int32:
        return json(static_cast<int64_t>(fromSlot<Int32>(s)));
    case TypeCode::Int64:
        return json(fromSlot<Int64>(s));
    case TypeCode::Float32:
        return json(fromSlot<Float32>(s));
    case TypeCode::Float64:
        return json(fromSlot<Float64>(s));
    case TypeCode::Bool:
        return json(fromSlot<Bool>(s));
    case TypeCode::Void:
        return json(nullptr);
    case TypeCode::String: {
        String *str = fromSlot<String *>(s);
        return json(str ? str->toString() : "");
    }
    case TypeCode::Array: {
        Array *arr = fromSlot<Array *>(s);
        if (!arr)
            return json::array();
        arr->requireHostElements("json:encode");
        const ArrayType *arrayType = static_cast<const ArrayType *>(t);
        Type *elemType             = arrayType->elemType();
        json jarr = json::array();
        for (size_t i = 0; i < arr->size(); ++i) {
            auto elem = camelToJson(elemType, arr->getSlot(i), ctx);
            if (!elem)
                return std::nullopt;
            jarr.push_back(std::move(*elem));
        }
        return jarr;
    }
    case TypeCode::Tuple: {
        Tuple *tuple = fromSlot<Tuple *>(s);
        if (!tuple)
            return json::array();
        const TupleType *tupleType = static_cast<const TupleType *>(t);
        json jarr                  = json::array();
        for (size_t i = 0; i < tupleType->size(); ++i) {
            Type *elemType = tupleType->typeAt(i);
            auto elem = camelToJson(elemType, tuple->data()[i], ctx);
            if (!elem)
                return std::nullopt;
            jarr.push_back(std::move(*elem));
        }
        return jarr;
    }
    case TypeCode::Struct: {
        Struct *st = fromSlot<Struct *>(s);
        if (!st)
            return json::object();
        const StructType *structType = static_cast<const StructType *>(t);
        json jobj;
        for (size_t i = 0; i < structType->size(); ++i) {
            Type *fieldType = structType->typeAt(i);
            auto val = camelToJson(fieldType, st->data()[i], ctx);
            if (!val)
                return std::nullopt;
            jobj[std::string(structType->fieldName(i))] = std::move(*val);
        }
        return jobj;
    }
    default:
        break;
    }
    // A set is an array; a map with string keys is an object (other key types have no JSON
    // form). Both come out in key order.
    if (const CollectionType *coll = asCollectionType(t)) {
        const Table *table = fromSlot<Table *>(s);
        const bool object  = coll->isMap() && coll->keyType()->code() == TypeCode::String;
        if (!coll->isMap() || object) {
            json out    = object ? json::object() : json::array();
            bool failed = false;
            if (table != nullptr) {
                table::forEachEntry(table, coll, [&](slot_t key, slot_t value) {
                    if (failed) {
                        return;
                    }
                    auto encoded = object ? camelToJson(coll->valueType(), value, ctx)
                                          : camelToJson(coll->keyType(), key, ctx);
                    if (!encoded) {
                        failed = true;
                    } else if (object) {
                        out[fromSlot<String *>(key)->toString()] = std::move(*encoded);
                    } else {
                        out.push_back(std::move(*encoded));
                    }
                });
            }
            if (failed)
                return std::nullopt;
            return out;
        }
    }
    throwRuntimeFault(
        RuntimeDiag::OperandTypeUnsupported, "json::encode", t->toString(), "a value with a JSON form");
}

const char *jsonKindName(const json &j) {
    if (j.is_null())
        return "null";
    if (j.is_boolean())
        return "a boolean";
    if (j.is_number_integer())
        return "an integer";
    if (j.is_number())
        return "a number";
    if (j.is_string())
        return "a string";
    if (j.is_array())
        return "an array";
    return "an object";
}

/**
 * Decoding to a given type (DESIGN-QUESTION(json-typed-decode)). The JSON value `j`, found at
 * `path` of the document, as a value of `type`; false with `error` set when it does not have
 * the shape the type asks for. Nothing is converted: an integer is not a float's JSON form
 * unless it is written as a number without a fraction (JSON has one number type, so `1` is
 * accepted for a float), and a number is never a string.
 *
 *   bool, int, i32, float, string   the JSON scalar of that kind
 *   T[]                             an array of T
 *   Set<T>                          an array of T (duplicates are dropped)
 *   Map<string, T>                  an object whose values are T
 *   (A, B, ...)                     an array of exactly that length
 *   { f: A, g: B }                  an object with exactly those members
 *   T?                              null, or a T
 */
bool jsonToTyped(const json &j, Type *type, const std::string &path, slot_t &out, std::string &error) {
    const auto mismatch = [&](const std::string &wanted) {
        error = "at " + path + ": expected " + wanted + ", found " + jsonKindName(j);
        return false;
    };
    // A member typed Json takes whatever is there: the part of the shape left open.
    if (isJsonType(type)) {
        out = toSlot(JsonValue::fromJson(j));
        return true;
    }
    switch (type->code()) {
    case TypeCode::Bool:
        if (!j.is_boolean())
            return mismatch("a boolean");
        out = toSlot<Bool>(j.get<bool>());
        return true;
    case TypeCode::Int64:
        if (!j.is_number_integer() || (j.is_number_unsigned() && j.get<uint64_t>() > INT64_MAX))
            return mismatch("an integer");
        out = toSlot<Int64>(j.get<Int64>());
        return true;
    case TypeCode::Int32: {
        if (!j.is_number_integer() || j.is_number_unsigned() && j.get<uint64_t>() > INT32_MAX)
            return mismatch("a 32-bit integer");
        const Int64 value = j.get<Int64>();
        if (value < INT32_MIN || value > INT32_MAX)
            return mismatch("a 32-bit integer");
        out = toSlot<Int32>(static_cast<Int32>(value));
        return true;
    }
    case TypeCode::Float64:
        if (!j.is_number())
            return mismatch("a number");
        out = toSlot<Float64>(j.get<Float64>());
        return true;
    case TypeCode::Float32:
        if (!j.is_number())
            return mismatch("a number");
        out = toSlot<Float32>(j.get<Float32>());
        return true;
    case TypeCode::String:
        if (!j.is_string())
            return mismatch("a string");
        out = toSlot(
            String::fromAt(
                std::source_location::current(),
                j.get<std::string>(),
                camel::rt::detail::valueAllocator()));
        return true;
    case TypeCode::Array: {
        if (!j.is_array())
            return mismatch("an array");
        auto *arrayType = static_cast<ArrayType *>(type);
        Array *arr      = Array::createAt(
            std::source_location::current(),
            camel::rt::detail::valueAllocator(),
            j.size());
        for (size_t i = 0; i < j.size(); ++i) {
            slot_t elem = NullSlot;
            if (!jsonToTyped(j[i], arrayType->elemType(), path + "[" + std::to_string(i) + "]", elem, error))
                return false;
            arr->set<slot_t>(i, elem, arrayType);
        }
        out = toSlot(arr);
        return true;
    }
    case TypeCode::Tuple: {
        auto *tupleType = static_cast<TupleType *>(type);
        if (tupleType->isNullable()) {
            if (j.is_null()) {
                out = NullSlot;
                return true;
            }
            slot_t payload = NullSlot;
            if (!jsonToTyped(j, tupleType->payloadType(), path, payload, error))
                return false;
            out = makeSomeAt(std::source_location::current(), payload, tupleType);
            return true;
        }
        if (tupleType->isTagged() || tupleType->isCell())
            break;
        if (!j.is_array() || j.size() != tupleType->size())
            return mismatch("an array of " + std::to_string(tupleType->size()) + " element(s)");
        Tuple *tuple = Tuple::createAt(
            std::source_location::current(),
            tupleType->size(),
            camel::rt::detail::valueAllocator());
        for (size_t i = 0; i < tupleType->size(); ++i) {
            slot_t elem = NullSlot;
            if (!jsonToTyped(j[i], tupleType->typeAt(i), path + "[" + std::to_string(i) + "]", elem, error))
                return false;
            tuple->set<slot_t>(i, elem, tupleType);
        }
        out = toSlot(tuple);
        return true;
    }
    case TypeCode::Struct: {
        auto *structType = static_cast<StructType *>(type);
        if (!j.is_object())
            return mismatch("an object");
        Struct *st = Struct::createAt(
            std::source_location::current(),
            structType->size(),
            camel::rt::detail::valueAllocator());
        for (size_t i = 0; i < structType->size(); ++i) {
            const std::string name(structType->fieldName(i));
            const auto member = j.find(name);
            if (member == j.end()) {
                error = "at " + path + ": the member '" + name + "' is missing";
                return false;
            }
            slot_t field = NullSlot;
            if (!jsonToTyped(*member, structType->typeAt(i), path + "." + name, field, error))
                return false;
            st->set<slot_t>(i, field, structType);
        }
        if (j.size() != structType->size()) {
            for (auto &[name, value] : j.items()) {
                if (!structType->findField(name).has_value()) {
                    error = "at " + path + ": the member '" + name + "' is not a field of " +
                            structType->toString();
                    return false;
                }
            }
        }
        out = toSlot(st);
        return true;
    }
    default:
        break;
    }
    if (const CollectionType *coll = asCollectionType(type)) {
        // Entries are gathered in an array of the type `as` takes, then converted the way
        // `as` converts: one sort, the later of two equal keys kept.
        ArrayType *sourceType = coll->sourceArrayType();
        if (!coll->isMap()) {
            if (!j.is_array())
                return mismatch("an array");
            slot_t elements = NullSlot;
            if (!jsonToTyped(j, sourceType, path, elements, error))
                return false;
            out = toSlot(table::fromArray(fromSlot<Array *>(elements), coll));
            return true;
        }
        if (coll->keyType()->code() == TypeCode::String) {
            if (!j.is_object())
                return mismatch("an object");
            const auto *mapType  = static_cast<const MapType *>(coll);
            TupleType *itemType  = mapType->itemType();
            Array *entries       = Array::createAt(
                std::source_location::current(),
                camel::rt::detail::valueAllocator(),
                j.size());
            size_t index         = 0;
            for (auto &[name, value] : j.items()) {
                slot_t decoded = NullSlot;
                if (!jsonToTyped(value, mapType->valueType(), path + "." + name, decoded, error))
                    return false;
                Tuple *entry = Tuple::createAt(
                    std::source_location::current(),
                    2,
                    camel::rt::detail::valueAllocator());
                entry->set<Object *>(
                    0,
                    String::fromAt(
                        std::source_location::current(),
                        name,
                        camel::rt::detail::valueAllocator()),
                    itemType);
                entry->set<slot_t>(1, decoded, itemType);
                entries->set<Object *>(index++, entry, sourceType);
            }
            out = toSlot(table::fromArray(entries, coll));
            return true;
        }
    }
    error = "at " + path + ": a value of type '" + type->toString() + "' has no JSON form";
    return false;
}

} // namespace

// encode(value) and encode<indent: n>(value): a null or absent indent is one line.
slot_t __json_encode__(ArgsView &with, ArgsView &norm, Context &ctx) {
    Type *t  = norm.type(0);
    slot_t s = norm.slot(0);
    auto opt = camelToJson(t, s, ctx);
    if (!opt)
        return NullSlot;
    int indent = -1;
    if (with.size() >= 1) {
        slot_t slot = with.slot(0);
        bool given  = true;
        if (asNullable(with.type(0)) != nullptr) {
            given = !isNullWord(slot);
            slot  = nullablePayload(slot);
        } else if (with.type(0)->code() != TypeCode::Int64) {
            given = false; // the type of `null`
        }
        if (given) {
            const Int64 n = fromSlot<Int64>(slot);
            if (n < 0) {
                throwRuntimeFault(
                    RuntimeDiag::InvalidArgument,
                    "json.encode",
                    std::format("the indent is {}; it must not be negative", n));
            }
            indent = static_cast<int>(n);
        }
    }
    std::string out = indent >= 0 ? opt->dump(indent, ' ') : opt->dump();
    return toSlot(
        String::fromAt(std::source_location::current(), out, camel::rt::detail::valueAllocator()));
}

// decode(text): a `Json!`. Text that is not JSON is an error value `JsonParseError`, and a
// document nested deeper than the limit is `JsonTooDeep`, not a fault (design principles 14.5):
// decoding is an operation declared to fail, like parse_int.
slot_t __json_decode__(ArgsView &, ArgsView &norm, Context &) {
    static const TupleType *result = TupleType::fallible(JsonType::get());
    String *str                    = norm.get<String *>(0);
    const std::string_view text    = str ? str->view() : std::string_view();
    size_t line = 0, column = 0;
    if (const size_t limit = kJsonMaxDepth; jsonTooDeep(text, limit, line, column)) {
        return makeErrorAt(
            std::source_location::current(),
            "JsonTooDeep",
            jsonTooDeepMessage(limit, line, column),
            "<json::decode>");
    }
    try {
        return makeOkAt(
            std::source_location::current(),
            toSlot(JsonValue::fromJson(json::parse(text.begin(), text.end()))),
            result);
    } catch (const json::exception &e) {
        // nlohmann's text is "[json.exception.parse_error.101] parse error at line 1, column
        // 2: ...": the bracketed id is the library's, the rest says where and what.
        std::string what = e.what();
        if (auto close = what.find("] "); what.starts_with("[") && close != std::string::npos) {
            what = what.substr(close + 2);
        }
        // The start of the text, on one line, so that the message shows what was decoded.
        std::string head(text);
        const bool cut = head.size() > 40;
        head           = head.substr(0, 40);
        for (char &c : head) {
            if (c == '\n' || c == '\r' || c == '\t') {
                c = ' ';
            }
        }
        // The line and column are positions in the decoded text, not in the program.
        return makeErrorAt(
            std::source_location::current(),
            "JsonParseError",
            std::format(
                "the text is not valid JSON ({}); the text begins: '{}{}'",
                what,
                head,
                cut ? "..." : ""),
            "<json::decode>");
    }
}

// decode_as::<T>(source): the type T is the one the call names, or the one the position it stands
// in determines (`let cfg: Config! = text->decode_as`); the call's own result type carries it
// here. The result is a `T!`: text that is not JSON, JSON that does not have the shape of `T`, and
// a document deeper than the limit (JsonTooDeep) are error values, not faults.
slot_t __json_decode_as__(ArgsView &with, ArgsView &norm, Context &ctx) {
    static const char *kWhere = "<json::decode_as>";
    const TupleType *result   = asFallible(norm.resultType());
    Type *target              = result->payloadType();
    json document;
    if (isJsonType(norm.type(0))) {
        // A Json decoded before: its document, read again with a type. A Json that holds no
        // document -- the zero slot a binding of a `match` arm has when the tag selects another
        // case (see `__json_kind__`) -- has nothing to read. A program can write that value, so
        // what refuses it is a fault of the program and not the compiler's: `InvalidArgument`
        // names the operator and the argument it cannot take (design principles 3.6, the same
        // item `tensor:dim` states). The sentence goes in the detail as well: a fold reports what
        // it caught through `what()`.
        const JsonValue *value = fromSlot<JsonValue *>(norm.slot(0));
        if (value == nullptr) {
            const std::vector<std::string> args{
                "json::decode_as",
                "a Json holding no document (the slot of a `Json!` that failed)"};
            throw RuntimeFault(
                RuntimeDiag::InvalidArgument,
                args,
                runtimeDiagMessage(RuntimeDiag::InvalidArgument, args));
        }
        document = value->toJson();
    } else {
        String *str = norm.get<String *>(0);
        const std::string_view text = str ? str->view() : std::string_view();
        size_t line = 0, column = 0;
        if (const size_t limit = kJsonMaxDepth; jsonTooDeep(text, limit, line, column)) {
            return makeErrorAt(
                std::source_location::current(),
                "JsonTooDeep",
                jsonTooDeepMessage(limit, line, column),
                kWhere);
        }
        try {
            document = json::parse(text);
        } catch (const json::exception &e) {
            std::string what = e.what();
            if (auto close = what.find("] ");
                what.starts_with("[") && close != std::string::npos) {
                what = what.substr(close + 2);
            }
            return makeErrorAt(std::source_location::current(), "JsonParseError", what, kWhere);
        }
    }
    slot_t value = NullSlot;
    std::string error;
    if (!jsonToTyped(document, target, "$", value, error)) {
        return makeErrorAt(std::source_location::current(), "JsonTypeError", error, kWhere);
    }
    return makeOkAt(std::source_location::current(), value, result);
}

// ---- looking into a Json (value.h) ----

namespace {

/// The argument of an accessor, with the layers its static type declares taken off. An
/// accessor takes a `Json`, a `Json?`, a `Json!`, or the `Json?!` of a document that failed or
/// held a value; of a `Json!` it passes the error of the document on unchanged (design
/// principles 14.5). The error is the outer layer, so it is checked before the null.
struct JsonAccessorArg {
    /// The Json being looked into; nullptr when the argument is null or has failed.
    const JsonValue *value = nullptr;
    /// The Error structure of the failed argument, passed on unchanged; NullSlot when the argument
    /// did not fail. The result is `Json?!`, whose error is one Error structure, not the failed
    /// `Json!` value itself.
    slot_t failed = NullSlot;
    /// Whether the argument has the fallible layer: the result then carries the same one.
    bool fallible = false;
};

JsonAccessorArg jsonAccessorArg(ArgsView &norm, size_t i) {
    JsonAccessorArg arg;
    slot_t slot       = norm.slot(i);
    TupleType *tagged = asTagged(norm.type(i));
    if (tagged == nullptr) {
        arg.value = fromSlot<JsonValue *>(slot);
        return arg;
    }
    if (tagged->isNullable()) {
        if (isNullWord(slot)) {
            return arg; // a null `Json?`
        }
        slot = nullablePayload(slot);
        arg.value = fromSlot<JsonValue *>(slot);
        return arg;
    }
    // `Json!`, or the fallible outer layer of `Json?!`.
    arg.fallible = true;
    if (isErrorValue(slot)) {
        arg.failed = fallibleError(slot);
        return arg;
    }
    slot             = falliblePayload(slot);
    TupleType *inner = asTagged(tagged->payloadType());
    if (inner != nullptr && inner->isNullable()) {
        if (isNullWord(slot)) {
            return arg; // the inner `Json?` is absent
        }
        slot = nullablePayload(slot);
    }
    arg.value = fromSlot<JsonValue *>(slot);
    return arg;
}

/// The result of an accessor: `value` as the value of the result type, null when there is
/// none, or the error of the document passed on unchanged. `result` is the type of the value
/// a success carries (`Json`, `int`, ...); the result itself is a `R?`, or a `R?!` when the
/// argument had the fallible layer.
slot_t jsonAccessorResult(const JsonAccessorArg &arg, Type *result, slot_t value) {
    const auto site = std::source_location::current();
    if (arg.failed != NullSlot) {
        return makeFailedAt(site, arg.failed);
    }
    if (arg.fallible) {
        const TupleType *outer = TupleType::fallible(TupleType::nullable(result));
        if (value == NullSlot) {
            return makeOkAt(site, NullSlot, outer);
        }
        return makeOkAt(site, makeSomeAt(site, value, TupleType::nullable(result)), outer);
    }
    if (value == NullSlot) {
        return NullSlot;
    }
    return makeSomeAt(site, value, TupleType::nullable(result));
}

/// The payload of the Json argument when it is of `kind`, null otherwise.
slot_t payloadIf(ArgsView &norm, JsonValue::Kind kind, Type *payloadType) {
    const JsonAccessorArg arg = jsonAccessorArg(norm, 0);
    const bool present        = arg.value != nullptr && arg.value->kind() == kind;
    return jsonAccessorResult(arg, payloadType, present ? arg.value->payload() : NullSlot);
}

} // namespace

// The name of the document's own kind. Every other accessor answers a part of the document and
// gives the null when there is none (`payloadIf`); `kind` answers the document's shape, so a Json
// that holds no document has no answer to give: the zero slot a binding of a `match` arm has when
// the tag selects another case is a `Json` the program does not hold, and reading it through the
// empty slot is a null read rather than a kind. It is a fault of the call, the way an operand the
// operator cannot take is (design principles 3.6), and it names what it was given and what it
// takes -- the fold evaluates a constant expression where it is written, so the fault reaches the
// user as the warning of a constant expression that can only fault, at the call, instead of
// taking the process down.
slot_t __json_kind__(ArgsView &, ArgsView &norm, Context &) {
    const JsonValue *value = fromSlot<JsonValue *>(norm.slot(0));
    if (value == nullptr) {
        // The sentence goes in the detail as well as in the format arguments: a run-time report
        // renders the arguments itself, while a fold that evaluates this call reads `what()` into
        // the warning of a constant expression that can only fault, and the reader there has only
        // that text to learn what the call was given and what it takes.
        const std::vector<std::string> args{
            "json::kind",
            "a Json holding no document (the slot of a `Json!` that failed)"};
        throw RuntimeFault(
            RuntimeDiag::InvalidArgument,
            args,
            runtimeDiagMessage(RuntimeDiag::InvalidArgument, args));
    }
    return toSlot(
        String::fromAt(
            std::source_location::current(),
            JsonValue::kindName(value->kind()),
            camel::rt::detail::valueAllocator()));
}

slot_t __json_as_bool__(ArgsView &, ArgsView &norm, Context &) {
    return payloadIf(norm, JsonValue::Kind::Bool, Type::Bool());
}

slot_t __json_as_int__(ArgsView &, ArgsView &norm, Context &) {
    return payloadIf(norm, JsonValue::Kind::Int, Type::Int64());
}

// JSON has one number type: an integer is also a float (as decode_as reads it), a fraction is
// never an int.
slot_t __json_as_float__(ArgsView &, ArgsView &norm, Context &) {
    const JsonAccessorArg arg = jsonAccessorArg(norm, 0);
    if (arg.value == nullptr) {
        return jsonAccessorResult(arg, Type::Float64(), NullSlot);
    }
    if (arg.value->kind() == JsonValue::Kind::Int) {
        const auto number = static_cast<Float64>(fromSlot<Int64>(arg.value->payload()));
        return jsonAccessorResult(arg, Type::Float64(), toSlot<Float64>(number));
    }
    const bool present = arg.value->kind() == JsonValue::Kind::Float;
    return jsonAccessorResult(arg, Type::Float64(), present ? arg.value->payload() : NullSlot);
}

slot_t __json_as_string__(ArgsView &, ArgsView &norm, Context &) {
    return payloadIf(norm, JsonValue::Kind::String, Type::String());
}

slot_t __json_as_array__(ArgsView &, ArgsView &norm, Context &) {
    return payloadIf(norm, JsonValue::Kind::Array, camel::json::jsonArrayType());
}

slot_t __json_as_object__(ArgsView &, ArgsView &norm, Context &) {
    return payloadIf(norm, JsonValue::Kind::Object, camel::json::jsonObjectType());
}

// get<key>(j) and get<index>(j): the member or element, or null.
slot_t __json_get__(ArgsView &with, ArgsView &norm, Context &) {
    const JsonAccessorArg arg = jsonAccessorArg(norm, 0);
    Type *result              = camel::json::JsonType::get();
    if (arg.value == nullptr) {
        return jsonAccessorResult(arg, result, NullSlot);
    }
    if (with.type(0)->code() == TypeCode::Int64) {
        const Int64 index = fromSlot<Int64>(with.slot(0));
        if (arg.value->kind() != JsonValue::Kind::Array) {
            return jsonAccessorResult(arg, result, NullSlot);
        }
        const Array *elements = fromSlot<Array *>(arg.value->payload());
        if (index < 0 || static_cast<size_t>(index) >= elements->size()) {
            return jsonAccessorResult(arg, result, NullSlot);
        }
        return jsonAccessorResult(arg, result, elements->getSlot(index));
    }
    if (arg.value->kind() != JsonValue::Kind::Object) {
        return jsonAccessorResult(arg, result, NullSlot);
    }
    slot_t member = NullSlot;
    if (!table::lookup(
            fromSlot<Table *>(arg.value->payload()),
            with.slot(0),
            Type::String(),
            member)) {
        return jsonAccessorResult(arg, result, NullSlot);
    }
    return jsonAccessorResult(arg, result, member);
}

std::unordered_map<std::string, operator_t> getJsonOpsMap() {
    return {
        {"encode", __json_encode__},
        {"decode", __json_decode__},
        {"decode_as", __json_decode_as__},
        {"kind", __json_kind__},
        {"as_bool", __json_as_bool__},
        {"as_int", __json_as_int__},
        {"as_float", __json_as_float__},
        {"as_string", __json_as_string__},
        {"as_array", __json_as_array__},
        {"as_object", __json_as_object__},
        {"get", __json_get__},
    };
}
