// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "open_resource_fill.h"

#include "camel/core/context/context.h"
#include "camel/core/resource_semantics.h"
#include "camel/core/type/base.h"
#include "camel/core/type/collection.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/stream.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/enum.h"
#include "camel/core/type/members.h"
#include "camel/core/type/other.h"
#include "camel/core/type/ref.h"
#include "camel/core/type/typevar.h"
#include "camel/execute/pass/registration.h"
#include "camel/runtime/definitions.h"

#include <format>
#include <optional>
#include <ostream>
#include <string>
#include <utility>
#include <vector>

namespace {

namespace ty  = camel::core::type;
namespace rt  = camel::runtime;
namespace sem = camel::core::sem;

using ty::ArrayType;
using ty::EnumDecl;
using ty::EnumType;
using ty::EnumVariant;
using ty::FunctionType;
using ty::FunctionTypeFactory;
using ty::MapType;
using ty::OtherType;
using ty::RefType;
using ty::SetType;
using ty::StreamType;
using ty::StructDecl;
using ty::StructType;
using ty::StructTypeFactory;
using ty::TupleType;
using ty::Type;
using ty::TypeCode;
using ty::TypeVarType;
using ty::VariantShape;

// ---------------------------------------------------------------------------------------------
// The clauses the table and the host reading use

/// The clause a function or stream type writes when it writes none: resource-generic. Release
/// evaluation 6.6: such a position is filled by the caller's actual value or, at the host
/// boundary, by the global signature.
sem::ResourceSignature genericClause() { return sem::ResourceSignature{}; }

/// A concrete clause that names no resource: `pure`.
sem::ResourceSignature pureClause() {
    sem::ResourceSignature clause;
    clause.mode = sem::ResourceSignature::Mode::Concrete;
    return clause;
}

/// A concrete clause that writes a handle (what a `var` cell is): `uses [handle]`.
sem::ResourceSignature handleClause() {
    sem::ResourceSignature clause;
    clause.mode = sem::ResourceSignature::Mode::Concrete;
    clause.anyOf = {{sem::ResourceClass::Handle, sem::AccessMode::ReadModifyWrite}};
    return clause;
}

/// The host's global signature: the callback the host passes carries no declaration, so it
/// reaches every class of resource the host can hand over (the shape
/// `ensureGlobalResourceTemplateInstance` builds in builder_generics.cpp).
sem::ResourceSignature hostGlobal() {
    sem::ResourceSignature clause;
    clause.mode  = sem::ResourceSignature::Mode::Concrete;
    clause.anyOf = {
        {sem::ResourceClass::Object, sem::AccessMode::ReadModifyWrite},
        {sem::ResourceClass::Foreign, sem::AccessMode::ReadModifyWrite},
        {sem::ResourceClass::Ambient, sem::AccessMode::ReadModifyWrite},
        {sem::ResourceClass::Handle, sem::AccessMode::ReadModifyWrite}};
    clause.external = true;
    return clause;
}

// ---------------------------------------------------------------------------------------------
// `test::open_resource_fill_table`

/// A leaf of the position walk: a function or stream type's clause at the end of `path`.
struct Leaf {
    std::string path;
    std::string clause;
};

/// How a clause reads, so a leaf before and after a fill can be compared: the position is open
/// when its clause is resource-generic (release evaluation 6.6), and a fill changes it when the
/// reading differs.
std::string clauseText(const sem::ResourceSignature &clause) {
    if (clause.mode == sem::ResourceSignature::Mode::Generic) {
        return "open";
    }
    return clause.pure() ? "pure" : "uses";
}

std::string pathText(const std::string &path) { return path.empty() ? "$" : path; }

std::string childPath(const std::string &path, size_t index) {
    return path.empty() ? std::to_string(index) : path + "." + std::to_string(index);
}

/// The leaf clauses of `type` in the order of `forEachTypeMember`: the type itself is `$`, each
/// member position is the index it stands at appended to the path of the type that holds it. The
/// walk does not enter a reference's content or a cell's content: a cell can be rewritten after
/// the first write, so what its content says is not trusted, and none of the three readers of a
/// resource position enters either. This is the table's own reading of what the positions are;
/// the pass compares it with what the readers answer.
void collectLeaves(const Type *type, const std::string &path, std::vector<Leaf> &out) {
    if (type == nullptr) {
        return;
    }
    if (type->code() == TypeCode::Function) {
        out.push_back(
            {path, clauseText(static_cast<const FunctionType *>(type)->resources())});
    } else if (type->code() == TypeCode::Stream) {
        out.push_back({path, clauseText(static_cast<const StreamType *>(type)->resources())});
    }
    // A reference's content and a cell's content are not resource positions: the box can be
    // rewritten after the first write, so the walk stops here and treats them as leaves.
    if (RefType::is(type)) {
        return;
    }
    if (type->code() == TypeCode::Tuple && static_cast<const TupleType *>(type)->isCell()) {
        return;
    }
    size_t index = 0;
    ty::forEachTypeMember(type, [&](const Type *member) {
        collectLeaves(member, childPath(path, index), out);
        ++index;
    });
}

std::vector<Leaf> leavesOf(const Type *type) {
    std::vector<Leaf> leaves;
    collectLeaves(type, std::string(), leaves);
    return leaves;
}

std::string pathSet(const std::vector<std::string> &paths) {
    if (paths.empty()) {
        return "-";
    }
    std::string text;
    for (size_t i = 0; i < paths.size(); ++i) {
        if (i > 0) {
            text += ",";
        }
        text += paths[i];
    }
    return text;
}

std::vector<std::string> openPaths(const std::vector<Leaf> &leaves) {
    std::vector<std::string> paths;
    for (const Leaf &leaf : leaves) {
        if (leaf.clause == "open") {
            paths.push_back(pathText(leaf.path));
        }
    }
    return paths;
}

/// The paths whose clause reading differs between `before` and `after`. `aligned` is false when
/// the two walks do not end at the same paths, which no fill may do to a row.
std::vector<std::string> changedPaths(
    const std::vector<Leaf> &before, const std::vector<Leaf> &after, bool &aligned) {
    aligned = before.size() == after.size();
    std::vector<std::string> changed;
    for (size_t i = 0; aligned && i < before.size(); ++i) {
        if (before[i].path != after[i].path) {
            aligned = false;
            break;
        }
        if (before[i].clause != after[i].clause) {
            changed.push_back(pathText(before[i].path));
        }
    }
    return changed;
}

/// `type` with every open clause filled by the host's global signature -- a reference's content
/// and a cell's content included, the opposite of the fill under test. This is the actual value
/// the table hands the two fills: it carries a concrete clause at every open position, and inside
/// a reference or a cell a clause no reader may enter, so a reader that did enter would change it
/// where the table expects no change.
Type *concretized(Type *type) {
    if (type == nullptr) {
        return nullptr;
    }
    if (type->code() == TypeCode::Function) {
        auto *function     = static_cast<FunctionType *>(type);
        FunctionType *result = function;
        if (function->resources().mode == sem::ResourceSignature::Mode::Generic) {
            result = result->withResources(hostGlobal());
        }
        for (size_t i = 0; i < function->withTypesCount(); ++i) {
            Type *member = concretized(function->withTypeAt(i));
            if (member != function->withTypeAt(i)) {
                result = result->withWithTypeAt(i, member);
            }
        }
        for (size_t i = 0; i < function->normTypesCount(); ++i) {
            Type *member = concretized(function->normTypeAt(i));
            if (member != function->normTypeAt(i)) {
                result = result->withNormTypeAt(i, member);
            }
        }
        if (function->hasExitType()) {
            Type *exit = concretized(function->exitType());
            if (exit != function->exitType()) {
                result = result->withExitType(exit);
            }
        }
        return result;
    }
    if (type->code() == TypeCode::Stream) {
        auto *stream = static_cast<StreamType *>(type);
        const sem::ResourceSignature clause =
            stream->resources().mode == sem::ResourceSignature::Mode::Generic ? hostGlobal()
                                                                              : stream->resources();
        return StreamType::create(
            concretized(stream->elemType()),
            clause,
            stream->hasTerminal() ? concretized(stream->terminalType()) : nullptr);
    }
    if (type->code() == TypeCode::Array) {
        auto *array = static_cast<ArrayType *>(type);
        return array->withElementType(concretized(array->elemType()));
    }
    if (type->code() == TypeCode::Tuple) {
        auto *tuple = static_cast<TupleType *>(type);
        if (tuple->isCell()) {
            return TupleType::cell(concretized(tuple->typeAt(0)));
        }
        if (tuple->isNullable()) {
            return TupleType::nullable(concretized(tuple->payloadType()));
        }
        if (tuple->isFallible()) {
            return TupleType::fallible(concretized(tuple->payloadType()));
        }
        std::vector<Type *> members;
        members.reserve(tuple->size());
        for (size_t i = 0; i < tuple->size(); ++i) {
            members.push_back(concretized(tuple->typeAt(i)));
        }
        return TupleType::create(members);
    }
    if (type->code() == TypeCode::Struct) {
        auto *structure = static_cast<StructType *>(type);
        bool fieldsChanged = false;
        std::vector<Type *> fields;
        fields.reserve(structure->size());
        for (size_t i = 0; i < structure->size(); ++i) {
            Type *field = concretized(structure->typeAt(i));
            fields.push_back(field);
            fieldsChanged = fieldsChanged || field != structure->typeAt(i);
        }
        bool argsChanged = false;
        std::vector<Type *> args;
        for (Type *arg : structure->typeArgs()) {
            Type *filled = concretized(arg);
            args.push_back(filled);
            argsChanged = argsChanged || filled != arg;
        }
        StructType *result = structure;
        if (argsChanged) {
            result = StructType::get(structure->decl(), args);
        }
        if (fieldsChanged) {
            result = result->withFieldTypes(fields);
        }
        return result;
    }
    if (RefType::is(type)) {
        const auto *ref = RefType::as(type);
        Type *content   = concretized(ref->contentType());
        return content != ref->contentType() ? static_cast<Type *>(RefType::of(content)) : type;
    }
    if (type->code() == EnumType::typeCode()) {
        auto *enumeration = static_cast<EnumType *>(type);
        bool argsChanged  = false;
        std::vector<Type *> args;
        args.reserve(enumeration->paramCount());
        for (size_t i = 0; i < enumeration->paramCount(); ++i) {
            Type *arg    = enumeration->paramsSpan()[i];
            Type *filled = concretized(arg);
            args.push_back(filled);
            argsChanged = argsChanged || filled != arg;
        }
        const bool complete = enumeration->complete() && !enumeration->pending();
        bool fieldsChanged  = false;
        std::vector<std::vector<Type *>> variants;
        if (complete) {
            for (size_t tag = 0; tag < enumeration->variantCount(); ++tag) {
                std::vector<Type *> fields;
                for (Type *field : enumeration->variant(tag).fieldTypes) {
                    Type *filled = concretized(field);
                    fields.push_back(filled);
                    fieldsChanged = fieldsChanged || filled != field;
                }
                variants.push_back(std::move(fields));
            }
        }
        EnumType *result = argsChanged ? EnumType::get(enumeration->decl(), args) : enumeration;
        if (complete && fieldsChanged) {
            result = result->withVariantFieldTypes(variants);
        }
        return result;
    }
    if (hasFlag(static_cast<uint32_t>(type->code()), ty::TypeFlag::OtherType)) {
        const auto *other = static_cast<const OtherType *>(type);
        bool changed      = false;
        std::vector<Type *> params;
        params.reserve(other->paramCount());
        for (size_t i = 0; i < other->paramCount(); ++i) {
            Type *param  = other->paramsSpan()[i];
            Type *filled = concretized(param);
            params.push_back(filled);
            changed = changed || filled != param;
        }
        if (changed) {
            return static_cast<OtherType *>(const_cast<OtherType *>(other))->cloneWithParams(params);
        }
    }
    return type;
}

struct Row {
    const char *name;
    Type *pattern;
    Type *actual;
};

/// One callback taking an `int` and answering an `int`.
FunctionType *callbackOf(const sem::ResourceSignature &clause) {
    FunctionTypeFactory factory;
    factory.addNormArg("x", Type::Int(), false);
    factory.setExitType(Type::Int());
    factory.setResources(clause);
    return factory.build();
}

StructType *namedStructOfCallback(Type *callback) {
    StructDecl *decl = StructDecl::create("OpenResourceFillNamed", {});
    decl->define({{"f", callback}, {"n", Type::Int()}});
    return StructType::get(decl, {});
}

/// A generic named struct `Box<T> = { v: T }` instantiated at `callback`: the open callback stands
/// in a type argument and in the field the argument substitutes.
StructType *genericStructOfCallback(Type *callback) {
    StructDecl *decl     = StructDecl::create("OpenResourceFillBox", {"T"});
    Type *parameter      = TypeVarType::create("T", false);
    decl->define({{"v", parameter}});
    std::vector<Type *> args = {callback};
    return StructType::get(decl, args);
}

EnumType *enumOfCallback(Type *callback) {
    EnumDecl *decl = EnumDecl::create("OpenResourceFillChoice", {});
    EnumVariant pair;
    pair.name = "Pair";
    pair.shape = VariantShape::Tuple;
    pair.fieldTypes = {callback};
    pair.fieldOrigins.assign(1, 0);
    decl->define({pair});
    return EnumType::get(decl, {});
}

/// The table: a row per kind of resource position (and per kind that is not one). The rows are
/// built here and nowhere read from the compiler, so what the three readers answer is checked
/// against a walk this table makes on its own.
std::vector<Row> buildRows() {
    FunctionType *open = callbackOf(genericClause());
    FunctionType *pure = callbackOf(pureClause());
    FunctionType *uses = callbackOf(handleClause());

    FunctionType *nested = [&]() {
        FunctionTypeFactory factory;
        factory.addNormArg("x", open, false);
        factory.setExitType(open);
        factory.setResources(genericClause());
        return factory.build();
    }();
    FunctionType *withOpen = [&]() {
        FunctionTypeFactory factory;
        factory.addWithArg("c", open, false);
        factory.addNormArg("x", Type::Int(), false);
        factory.setExitType(Type::Int());
        factory.setResources(pureClause());
        return factory.build();
    }();
    FunctionType *exitRef = [&]() {
        FunctionTypeFactory factory;
        factory.addNormArg("x", Type::Int(), false);
        factory.setExitType(RefType::of(open));
        factory.setResources(pureClause());
        return factory.build();
    }();

    StructType *structOpen = [&]() {
        StructTypeFactory factory;
        factory.add("f", open);
        factory.add("n", Type::Int());
        return factory.build();
    }();
    StructType *structRef = [&]() {
        StructTypeFactory factory;
        factory.add("f", open);
        factory.add("h", RefType::of(open));
        return factory.build();
    }();

    std::vector<Row> rows;
    const auto add = [&](const char *name, Type *pattern) {
        rows.push_back(Row{name, pattern, concretized(pattern)});
    };
    add("callback_open", open);
    add("callback_pure", pure);
    add("callback_uses", uses);
    add("tuple_open", TupleType::create({open, uses, Type::Int()}));
    add("tuple_all_open", TupleType::create({open, open}));
    add("array_open", ArrayType::create(open));
    add("optional_open", TupleType::nullable(open));
    add("fallible_open", TupleType::fallible(open));
    add("callback_nested_open", nested);
    add("callback_with_open", withOpen);
    add("callback_exit_ref_open", exitRef);
    add("struct_open", structOpen);
    add("struct_named_open", namedStructOfCallback(open));
    add("struct_ref_open", structRef);
    add("enum_open", enumOfCallback(open));
    add("map_open", MapType::get(Type::Int(), open));
    add("set_open", SetType::get(open));
    add("generic_struct_open", genericStructOfCallback(open));
    add("stream_open", StreamType::create(open, genericClause(), nullptr));
    add("stream_pure_elem_open", StreamType::create(open, pureClause(), nullptr));
    // The next three have an open clause only inside a reference or a cell: none of the three
    // readers enters either, so all three answer no position, and the actual carries a concrete
    // clause there a reader entering would report.
    add("ref_open", RefType::of(open));
    add("cell_open", TupleType::cell(open));
    add("array_ref_open", ArrayType::create(RefType::of(open)));
    // A reference and a cell beside an open callback: the callback is a position, the two boxes
    // are not; the actual fills the boxes' contents too.
    add(
        "tuple_ref_open",
        TupleType::create({
            RefType::of(open),
            open,
            TupleType::cell(open),
            uses,
        }));
    return rows;
}

// ---------------------------------------------------------------------------------------------
// `test::open_resource_host`

/// The library this pass reads: a module written in Camel beside the case (test::content_identity
/// reads `identity_definitions` the same way). Its two exports are the two shapes an open
/// callback takes inside a parameter: a tuple of callbacks, and a callback whose exit is a
/// callback.
constexpr const char *kLibrary = "open_resource_host";

/// Calls the host path on one export and prints what the instance's first parameter says: whether
/// the predicate answers a position of it open, and how many open clauses the table's own walk
/// finds in it. A host has no declaration for the callback it passes, so the boundary fills every
/// open position of the parameter with the global signature (release evaluation 6.6) and the
/// instance the caller takes must have none left. A refused export prints why instead.
void readExport(camel::core::context::Context &context, const char *function, std::ostream &os) {
    std::string problem;
    const std::optional<rt::DefinitionStore::LibraryFunction> found =
        context.definitions().libraryFunction(kLibrary, function, problem);
    if (!found) {
        os << "OPEN_RESOURCE_HOST " << function << " refused: " << problem << "\n";
        return;
    }
    const FunctionType *type = found->graph != nullptr ? found->graph->funcType() : nullptr;
    if (type == nullptr || type->withTypesCount() + type->normTypesCount() == 0) {
        os << "OPEN_RESOURCE_HOST " << function << " graph="
           << (found->graph != nullptr ? found->graph->name() : "?") << " no_parameter\n";
        return;
    }
    // The parameter the host hands the callback to: the first one of the export.
    const bool withFirst = type->withTypesCount() > 0;
    const Type *parameter = withFirst ? type->withTypeAt(0) : type->normTypeAt(0);
    const bool open        = ty::isOpenResource(parameter);
    const size_t openCount = openPaths(leavesOf(parameter)).size();
    os << "OPEN_RESOURCE_HOST " << function << " graph=" << found->graph->name()
       << " is_open=" << (open ? 1 : 0) << " open_clauses=" << openCount << "\n";
    os << "OPEN_RESOURCE_HOST " << function << " param=" << parameter->toString() << "\n";
}

} // namespace

const Function *OpenResourceHostTestPass::apply(
    const camel::runtime::Program *program, std::ostream &os) {
    readExport(*context_, "apply_both", os);
    readExport(*context_, "nested_exit", os);
    return passResultFunction(program);
}

const Function *OpenResourceFillTableTestPass::apply(
    const camel::runtime::Program *program, std::ostream &os) {
    const std::vector<Row> rows = buildRows();
    size_t agreeing             = 0;
    for (const Row &row : rows) {
        const std::vector<Leaf> patternLeaves = leavesOf(row.pattern);
        const std::vector<std::string> open   = openPaths(patternLeaves);
        Type *fromActual                       = ty::fillOpenResources(row.pattern, row.actual);
        Type *fromGlobal                       = ty::fillOpenResourcesWith(row.pattern, hostGlobal());
        bool alignedActual                     = false;
        bool alignedGlobal                     = false;
        const std::vector<std::string> actualChanged =
            changedPaths(patternLeaves, leavesOf(fromActual), alignedActual);
        const std::vector<std::string> globalChanged =
            changedPaths(patternLeaves, leavesOf(fromGlobal), alignedGlobal);
        const bool predicate = ty::isOpenResource(row.pattern);
        const bool same      = alignedActual && alignedGlobal && open == actualChanged &&
                               open == globalChanged && predicate == !open.empty() &&
                               (fromActual != row.pattern) == !open.empty() &&
                               (fromGlobal != row.pattern) == !open.empty();
        agreeing += same ? 1 : 0;
        os << "OPEN_RESOURCE_FILL row=" << row.name << " open=" << pathSet(open)
           << " actual=" << pathSet(actualChanged) << " global=" << pathSet(globalChanged)
           << " is_open=" << (predicate ? 1 : 0) << " same=" << (same ? 1 : 0) << "\n";
    }
    os << "OPEN_RESOURCE_FILL rows=" << rows.size() << " agree="
       << (agreeing == rows.size() ? 1 : 0) << "\n";
    return passResultFunction(program);
}

namespace {

using camel::execute::makePass;
using camel::execute::PassKernel;

} // namespace

// The kernels this file implements, registered by the table the module's load entry walks.
CAMEL_PASS_KERNEL(openResourceHostKernel, kOpenResourceHostTestPass, camel::execute::makePass<OpenResourceHostTestPass>());
CAMEL_PASS_KERNEL(openResourceFillTableKernel, kOpenResourceFillTableTestPass, camel::execute::makePass<OpenResourceFillTableTestPass>());
