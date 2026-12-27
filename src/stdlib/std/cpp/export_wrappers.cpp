// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "export_wrappers.h"

#include "camel/core/context/context.h"
#include "camel/core/module/userdef.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/members.h"
#include "camel/core/type/typevar.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/program.h"

#include <algorithm>
#include <format>
#include <map>
#include <set>

namespace camel::passes::cpp {

using camel::core::type::ArrayType;
using camel::core::type::FunctionType;
using camel::core::type::StructType;
using camel::core::type::TupleType;
using camel::core::type::Type;
using camel::core::type::TypeCode;

namespace {

bool isVoidType(const Type *type) { return type == nullptr || type->code() == TypeCode::Void; }

const TupleType *asTuple(const Type *type) {
    return type != nullptr && type->code() == TypeCode::Tuple ? static_cast<const TupleType *>(type)
                                                              : nullptr;
}

bool isScalar(TypeCode code) {
    switch (code) {
    case TypeCode::Int8:
    case TypeCode::Int16:
    case TypeCode::Int32:
    case TypeCode::Int64:
    case TypeCode::UInt8:
    case TypeCode::UInt16:
    case TypeCode::UInt32:
    case TypeCode::UInt64:
    case TypeCode::Float32:
    case TypeCode::Float64:
    case TypeCode::Bool:
    case TypeCode::Complex64:
    case TypeCode::Complex128:
        return true;
    default:
        return false;
    }
}

/// A type of an exported function's signature that has no outward form: what it is and why the
/// wrapper cannot spell it.
struct Unsupported {
    std::string message;
};

/// The outward signature of the module's exported functions: the standard C++ types a host has
/// (integers and floats, std::complex, bool, std::string, std::vector, std::optional,
/// std::tuple, generated structs of those and std::function), and the conversions between those
/// and the internal values of the generated functions.
class Outward {
  public:
    Outward(ProgramParts &parts, NameScope &names) : parts_(parts), names_(names) {}

    /// The outward C++ type of a value of `type`.
    std::string type(const Type *t) {
        if (t == nullptr) {
            throw Unsupported{"the type 'void' has no outward form"};
        }
        if (path_.contains(t)) {
            throw Unsupported{std::format(
                "the type '{}' holds a value of itself, which an outward copy of it would walk "
                "forever",
                t->toString())};
        }
        PathGuard guard(path_, t);
        const TypeCode code = t->code();
        if (isScalar(code)) {
            return internal(t);
        }
        if (code == TypeCode::String) {
            return "std::string";
        }
        if (code == TypeCode::Array) {
            const auto *array = static_cast<const ArrayType *>(t);
            if (array->rank() != 1 || array->anyRank()) {
                throw Unsupported{std::format(
                    "the type '{}' is an array whose shape is not one known extent, and the "
                    "outward form of an array is std::vector, which is a rank-one sequence",
                    t->toString())};
            }
            return std::format("std::vector<{}>", type(array->elemType()));
        }
        if (code == TypeCode::Struct) {
            return structType(t);
        }
        if (code == TypeCode::Function) {
            const auto *fn = static_cast<const FunctionType *>(t);
            if (fn->withTypesCount() > 0) {
                throw Unsupported{std::format(
                    "the function type '{}' has `with` parameters, which a C++ callback cannot "
                    "take",
                    t->toString())};
            }
            std::string args;
            for (Type *p : fn->normTypesSpan()) {
                args += std::format("{}{}", args.empty() ? "" : ", ", type(p));
            }
            for (Type *p : fn->withTypesSpan()) {
                args += std::format("{}{}", args.empty() ? "" : ", ", type(p));
            }
            const Type *exit   = fn->loweredExitType();
            std::string result = "void";
            if (!isVoidType(exit)) {
                if (const auto *tuple = asTuple(exit); tuple != nullptr && tuple->isFallible()) {
                    throw Unsupported{std::format(
                        "the type '{}' gives an error value 'T!', which std::function cannot "
                        "carry: its result is one value",
                        t->toString())};
                }
                result = type(exit);
            }
            return std::format("std::function<{}({})>", result, args);
        }
        if (const auto *tuple = asTuple(t); tuple != nullptr) {
            if (tuple->isCell()) {
                throw Unsupported{std::format(
                    "the type '{}' is a variable's cell, which is not a value a caller holds",
                    t->toString())};
            }
            if (tuple->isNullable()) {
                if (isVoidType(tuple->payloadType())) {
                    throw Unsupported{
                        std::format("the type '{}' is an optional of no value", t->toString())};
                }
                return std::format("std::optional<{}>", type(tuple->payloadType()));
            }
            if (tuple->isFallible()) {
                throw Unsupported{std::format(
                    "the type '{}' carries an error value 'T!', and only the result of the "
                    "exported function may be one",
                    t->toString())};
            }
            std::string out = "std::tuple<";
            for (size_t i = 0; i < tuple->size(); ++i) {
                out += (i == 0 ? "" : ", ") + type(tuple->typeAt(i));
            }
            return out + ">";
        }
        throw Unsupported{std::format(
            "the type '{}' has no standard C++ form (std::cpp::module_file writes a wrapper for "
            "integers and floats, bool, string, one-dimensional arrays, optional values, tuples, "
            "structs of those and function types)",
            t->toString())};
    }

    /// An internal value of `type` made from the outward expression `e`.
    std::string fromHost(const Type *t, const std::string &e) {
        const TypeCode code = t->code();
        if (isScalar(code)) {
            return e;
        }
        if (code == TypeCode::String) {
            return std::format("rt::Str({})", e);
        }
        if (code == TypeCode::Array) {
            const Type *elem = static_cast<const ArrayType *>(t)->elemType();
            // The outward expression is a call of the host's: it is read once, into a local, before
            // the array's size and its items are read from it (a call with side effects repeats if
            // its expression is written twice).
            const std::string value = nextValue();
            return std::format(
                "([&] {{ const auto &{} = ({}); {} out; out.reserve({}.size()); for (const auto "
                "&item : {}) {{ out.push({}); }} return out; }}())",
                value,
                e,
                internal(t),
                value,
                value,
                fromHost(elem, "item"));
        }
        if (code == TypeCode::Function) {
            const auto *fn   = static_cast<const FunctionType *>(t);
            const Type *exit = fn->loweredExitType();
            std::string params, args;
            size_t i       = 0;
            const auto add = [&](const Type *p) {
                params += std::format(", {} a{}", internal(p), i);
                args += std::format(", {}", toHost(p, std::format("a{}", i)));
                ++i;
            };
            for (Type *p : fn->normTypesSpan()) {
                add(p);
            }
            for (Type *p : fn->withTypesSpan()) {
                add(p);
            }
            const std::string result = isVoidType(exit) ? "void" : internal(exit);
            const std::string call   = std::format("host({})", args.empty() ? "" : args.substr(2));
            std::string body;
            if (isVoidType(exit)) {
                body = std::format("{}; return rt::tailValue();", call);
            } else {
                body = std::format("return rt::tailValue<{}>({});", result, fromHost(exit, call));
            }
            return std::format(
                "{}({}, [host = ({})](rt::Depth{}) -> rt::TailBox<{}> {{ {} }}, false)",
                internal(t),
                cppStringLiteral(t->toString()),
                e,
                params,
                result,
                body);
        }
        if (const auto *tuple = asTuple(t); tuple != nullptr) {
            if (tuple->isNullable()) {
                const std::string value = nextValue();
                return std::format(
                    "([&] {{ const auto &{} = ({}); return {} ? {}({}) : {}{{}}; }}())",
                    value,
                    e,
                    value,
                    internal(t),
                    fromHost(tuple->payloadType(), std::format("(*{})", value)),
                    internal(t));
            }
            const std::string value = nextValue();
            std::string fields;
            for (size_t i = 0; i < tuple->size(); ++i) {
                fields += std::format(
                    "{}{}",
                    i == 0 ? "" : ", ",
                    fromHost(tuple->typeAt(i), std::format("std::get<{}>({})", i, value)));
            }
            return std::format(
                "([&] {{ const auto &{} = ({}); return {}{{{}}}; }}())",
                value,
                e,
                internal(t),
                fields);
        }
        if (code == TypeCode::Struct) {
            const auto *record      = static_cast<const StructType *>(t);
            const std::string value = nextValue();
            std::string fields;
            for (size_t i = 0; i < record->size(); ++i) {
                fields += std::format(
                    "{}{}",
                    i == 0 ? "" : ", ",
                    fromHost(
                        record->typeAt(i),
                        std::format("{}.{}", value, parts_.values.fieldName(t, i))));
            }
            return std::format(
                "([&] {{ const auto &{} = ({}); return {}{{{}}}; }}())",
                value,
                e,
                internal(t),
                fields);
        }
        throw Unsupported{std::format("the type '{}' has no outward form", t->toString())};
    }

    /// An outward value of `type` made from the internal expression `e`.
    std::string toHost(const Type *t, const std::string &e) {
        const TypeCode code = t->code();
        if (isScalar(code)) {
            return e;
        }
        if (code == TypeCode::String) {
            return std::format("({}).str()", e);
        }
        if (code == TypeCode::Array) {
            const Type *elem = static_cast<const ArrayType *>(t)->elemType();
            // The internal expression is a call of a Camel function (a callback's call, or the
            // function value's): it is read once, into a local.
            const std::string value = nextValue();
            return std::format(
                "([&] {{ const auto &{} = ({}); std::vector<{}> out; out.reserve({}.size()); for "
                "(const auto &item : {}) {{ out.push_back({}); }} return out; }}())",
                value,
                e,
                type(elem),
                value,
                value,
                toHost(elem, "item"));
        }
        if (code == TypeCode::Function) {
            const auto *fn   = static_cast<const FunctionType *>(t);
            const Type *exit = fn->loweredExitType();
            std::string argTypes, params, args;
            size_t i       = 0;
            const auto add = [&](const Type *p) {
                argTypes += std::format("{}{}", argTypes.empty() ? "" : ", ", type(p));
                params += std::format(", {} a{}", type(p), i);
                args += std::format(", {}", fromHost(p, std::format("a{}", i)));
                ++i;
            };
            for (Type *p : fn->normTypesSpan()) {
                add(p);
            }
            for (Type *p : fn->withTypesSpan()) {
                add(p);
            }
            const std::string result = isVoidType(exit) ? "void" : type(exit);
            // The lambda captures the function value as `fn`; the call goes through the capture.
            const std::string call = std::format("fn(0{})", args);
            const std::string body = isVoidType(exit)
                                         ? std::format("{};", call)
                                         : std::format("return {};", toHost(exit, call));
            return std::format(
                "std::function<{}({})>([fn = ({})]({}) -> {} {{ {} }})",
                result,
                argTypes,
                e,
                params.empty() ? "" : params.substr(2),
                result,
                body);
        }
        if (const auto *tuple = asTuple(t); tuple != nullptr) {
            if (tuple->isNullable()) {
                const std::string payload = type(tuple->payloadType());
                const std::string value   = nextValue();
                return std::format(
                    "([&] {{ const auto &{} = ({}); return {}.hasValue() ? "
                    "std::optional<{}>({}) : std::optional<{}>{{}}; }}())",
                    value,
                    e,
                    value,
                    payload,
                    toHost(tuple->payloadType(), std::format("{}.value()", value)),
                    payload);
            }
            const std::string value = nextValue();
            std::string out         = "std::tuple<";
            for (size_t i = 0; i < tuple->size(); ++i) {
                out += (i == 0 ? "" : ", ") + type(tuple->typeAt(i));
            }
            out += ">{";
            for (size_t i = 0; i < tuple->size(); ++i) {
                out += std::format(
                    "{}{}",
                    i == 0 ? "" : ", ",
                    toHost(
                        tuple->typeAt(i),
                        std::format("{}.{}", value, parts_.values.fieldName(t, i))));
            }
            out += "}";
            return std::format("([&] {{ const auto &{} = ({}); return {}; }}())", value, e, out);
        }
        if (code == TypeCode::Struct) {
            const auto *record      = static_cast<const StructType *>(t);
            const std::string value = nextValue();
            std::string out         = structType(t) + "{";
            for (size_t i = 0; i < record->size(); ++i) {
                out += std::format(
                    "{}{}",
                    i == 0 ? "" : ", ",
                    toHost(
                        record->typeAt(i),
                        std::format("{}.{}", value, parts_.values.fieldName(t, i))));
            }
            out += "}";
            return std::format("([&] {{ const auto &{} = ({}); return {}; }}())", value, e, out);
        }
        throw Unsupported{std::format("the type '{}' has no outward form", t->toString())};
    }

    /// The declarations of the outward structs, each after the ones it uses.
    const std::string &declarations() const { return declarations_; }

  private:
    struct PathGuard {
        std::set<const Type *> &path;
        const Type *type;
        PathGuard(std::set<const Type *> &p, const Type *t) : path(p), type(t) { path.insert(t); }
        ~PathGuard() { path.erase(type); }
    };

    /// A local name for a bound expression: each binding gets one of its own, so a conversion
    /// written inside another binding's expression never names the local being declared.
    std::string nextValue() { return std::format("value{}", ++bindings_); }

    /// The C++ type the generated functions give a value of `type`. A struct, tuple or enum the
    /// module declares is written with the module's namespace: the wrapper is inside
    /// `program::host`, where an outward struct of the same name would hide the module's own.
    std::string internal(const Type *t) {
        if (t == nullptr) {
            throw Unsupported{"the type 'void' has no C++ form in a generated function"};
        }
        auto cpp = parts_.values.type(t, "::program::");
        if (!cpp) {
            throw Unsupported{std::format(
                "the type '{}' has no C++ form in a generated function",
                t->toString())};
        }
        return *cpp;
    }

    /// The outward struct of a Camel struct type: one struct per internal representation (the
    /// generated file already shares one struct among the types of one layout), with its fields
    /// as standard C++ types.
    std::string structType(const Type *t) {
        auto repr = parts_.values.representation(t);
        if (!repr) {
            throw Unsupported{std::format(
                "the struct type '{}' has no C++ form in a generated function",
                t->toString())};
        }
        if (auto found = hostStructs_.find(*repr); found != hostStructs_.end()) {
            return found->second;
        }
        const auto *record     = static_cast<const StructType *>(t);
        const std::string name = names_.unique(cppIdentifier(*repr));
        hostStructs_.emplace(*repr, name);
        std::string fields;
        for (size_t i = 0; i < record->size(); ++i) {
            fields +=
                std::format("    {} {};\n", type(record->typeAt(i)), parts_.values.fieldName(t, i));
        }
        declarations_ += std::format(
            "/// The outward form of `{}`: its fields are standard C++ types.\n"
            "struct {} {{\n{}    bool operator==(const {} &) const = default;\n}};\n\n",
            t->toString(),
            name,
            fields,
            name);
        return name;
    }

    ProgramParts &parts_;
    NameScope &names_;
    std::set<const Type *> path_;
    std::map<std::string, std::string> hostStructs_;
    std::string declarations_;
    size_t bindings_ = 0;
};

/// The signature a wrapper of `entry` gives a C++ caller: the type its declaration writes, or,
/// for a decorated export, the function type its decorators answered with -- a decorated
/// function is what its decorators return, and its calls resolve by that type. A decorated
/// export's graph is the zero-arg factory that made the answer (`ModuleExport::decoratedAnswer`,
/// `ProgramExports::exportedDecoratedAnswer`), so the answer's type is the graph's exit type.
/// The wrapper's parameters, its conversions and its call all read this one signature.
const FunctionType *outwardSignature(const ModuleExport &entry) {
    if (!entry.decoratedAnswer) {
        return entry.type;
    }
    const FunctionType *factory = entry.graph != nullptr ? entry.graph->funcType() : nullptr;
    const Type *answer          = factory != nullptr ? factory->exitType() : nullptr;
    if (answer == nullptr || answer->code() != TypeCode::Function) {
        throw Unsupported{std::format(
            "the graph recorded for the decorated export is not a factory that answers with a "
            "function (its result type is '{}')",
            answer != nullptr ? answer->toString() : std::string("<none>"))};
    }
    return static_cast<const FunctionType *>(answer);
}

/// One exported function, as the wrapper that calls it.
std::string wrapperOf(
    const ModuleExport &entry, ProgramParts &parts, Outward &outward,
    const std::string &wrapperName, const std::string &errorReportName) {
    const auto *fn    = outwardSignature(entry);
    const auto callee = parts.functionNames.find(entry.graph);
    if (callee == parts.functionNames.end()) {
        throw Unsupported{std::format(
            "the graph of its declaration is not a function of the generated module "
            "(name '{}', graph '{}')",
            entry.name,
            entry.graph != nullptr ? entry.graph->name() : std::string("<none>"))};
    }
    std::string params, args;
    for (size_t i = 0; i < fn->normTypesCount(); ++i) {
        const Type *p           = fn->normTypeAt(i);
        const std::string pname = std::format("p{}", i);
        params += std::format("{}{} {}", i == 0 ? "" : ", ", outward.type(p), pname);
        args += ", " + outward.fromHost(p, pname);
    }
    // The result: `T!` becomes the payload and a failed value throws; a fault of the Camel code
    // throws the same exception. A `void` result returns nothing.
    const Type *exit    = fn->loweredExitType();
    const Type *payload = exit;
    bool fallible       = false;
    if (const auto *tuple = asTuple(exit); tuple != nullptr && tuple->isFallible()) {
        fallible = true;
        payload  = tuple->payloadType();
    }
    // The generated function is in the module's namespace, which is the one the wrappers are
    // nested in: the name is written with it, so that the wrapper's own name (the export's)
    // does not hide it.
    //
    // A decorated export's graph is not the function the name is: it is the zero-arg factory
    // the decorators answered with, and calling the factory gives that function value (a call
    // of a decorated name in the module is the same call of the factory and then of the value).
    // So the wrapper calls the factory, and the call it makes is of the value, with the
    // caller's arguments. The factory runs once per wrapper call.
    std::string prelude;
    std::string call;
    if (entry.decoratedAnswer) {
        prelude = std::format(
            "        const auto decorated = rt::tailRun(::program::{}(0));\n",
            callee->second);
        call = std::format("decorated(0{})", args);
    } else {
        call = std::format("rt::tailRun(::program::{}(0{}))", callee->second, args);
    }
    std::string resultType = "void";
    std::string body;
    if (fallible) {
        body = prelude + std::format(
                             "        const auto value = {};\n"
                             "        if (value.failed()) {{\n"
                             "            const rt::Error &error = value.error();\n"
                             "            throw FaultError{{\n"
                             "                error.kind.str(),\n"
                             "                error.message.str(),\n"
                             "                error.location.str(),\n"
                             "                {}(error)}};\n"
                             "        }}\n",
                             call,
                             errorReportName);
        if (!isVoidType(payload)) {
            resultType = outward.type(payload);
            body += std::format("        return {};\n", outward.toHost(payload, "value.value()"));
        }
    } else if (isVoidType(exit)) {
        body = prelude + std::format("        {};\n", call);
    } else {
        resultType = outward.type(exit);
        body       = prelude + std::format(
                                   "        const auto value = {};\n        return {};\n",
                                   call,
                                   outward.toHost(exit, "value"));
    }
    return std::format(
        "/// The exported function `{}`, declared `{}`, as a C++ caller calls it.\n"
        "{} {}({}) {{\n"
        "    try {{\n"
        "{}"
        "    }} catch (const rt::Fault &fault) {{\n"
        "        throw FaultError{{\n"
        "            fault.kind(), fault.message(), fault.location(), fault.report(true)}};\n"
        "    }}\n"
        "}}\n\n",
        entry.name,
        fn->toString(),
        resultType,
        wrapperName,
        params,
        body);
}

} // namespace

std::vector<ModuleExport> moduleExports(
    const camel::core::context::context_ptr_t &context, const camel::runtime::Program &program,
    std::vector<GCGraph *> &roots, ProgramParts &parts, NameScope &globals) {
    std::vector<ModuleExport> exports;
    const auto main =
        std::dynamic_pointer_cast<camel::core::module::UserDefinedModule>(context->mainModule());
    if (!main) {
        return exports;
    }
    // The entry module's table of the load: the top-level functions it declares and the
    // instances of its templates, by the key the module's names resolve through. A plain export
    // is one plain entry of it, under the name its declaration has. A resource-generic export's
    // host instance has an entry of its own (one per resource set, named by the template), so
    // that table does not say which one the export stands for: the export table records the
    // graph under the export's name when it makes the instance (`exportGraph`), and that record
    // is the export's graph here. A decorated export's graph is neither: the decorators'
    // answer is the zero-arg factory the export table records under the name, with the fact
    // that it is such an answer (`exportedDecoratedAnswer`), while the plain entry of the name
    // is the graph of the declaration the decorators were applied to.
    const camel::runtime::EnvTable *table =
        program.envTables() != nullptr ? program.envTables()->table(context->moduleIdentity(*main))
                                       : nullptr;
    for (const auto &declared : main->exportedFunctions()) {
        if (declared.type == nullptr ||
            camel::core::type::containsTypeVar(const_cast<FunctionType *>(declared.type))) {
            // A function with type parameters: its instances are the ones the export site lists,
            // each with a wrapper of its own; the template has no runtime function.
            continue;
        }
        const Reference ref(declared.name);
        GCGraph *graph = nullptr;
        size_t graphs  = 0;
        if (const auto recorded = context->programExports().exportedGraph(*main, ref);
            recorded.has_value()) {
            graph  = program.graph(*recorded);
            graphs = graph != nullptr ? 1 : 0;
        }
        if (graph == nullptr && table != nullptr) {
            std::vector<GCGraph *> plain;
            const std::string qualified = main->qualifiedName(ref);
            for (const camel::runtime::EnvEntry &entry : table->entries()) {
                if (entry.key.kind == camel::runtime::EnvEntryKind::Plain &&
                    entry.key.qualifiedName == qualified && entry.graph != nullptr) {
                    plain.push_back(entry.graph);
                }
            }
            graphs = plain.size();
            if (graphs == 1) {
                graph = plain.front();
            }
        }
        if (graph == nullptr) {
            throw Refusal{
                nullptr,
                camel::runtime::kInvalidNodeRef,
                std::format(
                    "the exported function '{}' has {} graphs in this program; "
                    "std::cpp::module_file writes one wrapper per exported function, so a name "
                    "with several overloads or instances is not wrapped yet",
                    declared.name,
                    graphs),
                true};
        }
        if (std::find(roots.begin(), roots.end(), graph) == roots.end()) {
            roots.push_back(graph);
        }
        if (!parts.functionNames.contains(graph)) {
            parts.functionNames[graph] = globals.unique(cppIdentifier(declared.name));
        }
        exports.push_back(
            ModuleExport{
                declared.name,
                declared.type,
                graph,
                context->programExports().exportedDecoratedAnswer(*main, ref)});
    }
    return exports;
}

std::string exportWrappers(
    const std::vector<ModuleExport> &exports, ProgramParts &parts,
    const std::string &hostNamespace) {
    if (exports.empty()) {
        return {};
    }
    NameScope names;
    for (const char *reserved : {"std", "rt", "FaultError"}) {
        names.reserve(reserved);
    }
    Outward outward(parts, names);
    const std::string errorReport = names.unique("errorReport");
    std::string functions;
    for (const ModuleExport &entry : exports) {
        const std::string wrapper = names.unique(cppIdentifier(entry.name));
        try {
            // The outward signature first: it is what the wrapper says, and what the caller of
            // the module reads. Then the conversions, which can only fail where it did.
            const auto *fn = outwardSignature(entry);
            if (fn->withTypesCount() > 0) {
                throw Unsupported{std::format(
                    "it takes {} `with` parameter(s), which a C++ caller cannot supply",
                    fn->withTypesCount())};
            }
            for (size_t i = 0; i < fn->normTypesCount(); ++i) {
                if (fn->normIsVarAt(i)) {
                    throw Unsupported{"a parameter is `var`, a cell the caller does not own"};
                }
                outward.type(fn->normTypeAt(i));
            }
            const Type *exit = fn->loweredExitType();
            if (const auto *tuple = asTuple(exit); tuple != nullptr && tuple->isFallible()) {
                if (!isVoidType(tuple->payloadType())) {
                    outward.type(tuple->payloadType());
                }
            } else if (!isVoidType(exit)) {
                outward.type(exit);
            }
            functions += wrapperOf(entry, parts, outward, wrapper, errorReport);
        } catch (const Unsupported &unsupported) {
            throw Refusal{
                entry.graph,
                camel::runtime::kInvalidNodeRef,
                std::format(
                    "the exported function '{}' has no C++ wrapper: {}",
                    entry.name,
                    unsupported.message),
                true};
        }
    }
    std::string out;
    out += "// ---- Outward wrappers for a C++ caller ----\n\n";
    out += std::format("namespace {} {{\n\n", hostNamespace);
    out += "/// An unhandled error value `T!` or a fault of the module, as a C++ caller sees it: "
           "one\n";
    out +=
        "/// exception for both, carrying the diagnostic's kind name, its message and its source\n";
    out += "/// location, as the Python host's FaultError does. `what()` is its one-line report.\n";
    out += "struct FaultError : std::exception {\n";
    out += "    std::string name;\n";
    out += "    std::string message;\n";
    out += "    std::string location; // \"file.cml:line:column\", empty when the error has none\n";
    out += "    std::string report;\n";
    out +=
        "    FaultError(std::string kind, std::string text, std::string where, std::string line)\n";
    out += "        : name(kind), message(text), location(where), report(line) {}\n";
    out += "    const char *what() const noexcept override { return report.c_str(); }\n";
    out += "};\n\n";
    out += "/// The one-line report of an error value: `file.cml:line:column: error[Kind]: "
           "message`,\n";
    out += "/// as the Python host writes it.\n";
    out += std::format(
        "inline std::string {}(const rt::Error &error) {{\n"
        "    std::string text = \"error[\" + error.kind.str() + \"]: \" + error.message.str();\n"
        "    const std::string where = error.location.str();\n"
        "    return where.empty() ? text : where + \": \" + text;\n"
        "}}\n\n",
        errorReport);
    if (!outward.declarations().empty()) {
        out += "// ---- The outward forms of the module's struct types ----\n\n";
        out += outward.declarations();
    }
    out += "// ---- The exported functions of the module ----\n\n";
    out += functions;
    out += std::format("}} // namespace {}\n", hostNamespace);
    return out;
}

} // namespace camel::passes::cpp
