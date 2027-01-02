// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// What this file owns: the lowering of type expressions -- visitType and every case below it, the
// extent arithmetic, and the namespace-aware lookup that resolves a written type name.

#include "builder.h"
#include <exception>

#include "camel/compile/semantic_recorder.h"
#include "camel/core/context/context.h"
#include "camel/core/data/composite/array.h"
#include "camel/core/data/composite/struct.h"
#include "camel/core/data/composite/tuple.h"
#include "camel/core/data/primary.h"
#include "camel/core/module/userdef.h"
#include "camel/core/operator_names.h"
#include "camel/core/tags.h"
#include "camel/core/type/bytes.h"
#include "camel/core/type/collection.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/stream.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/enum.h"
#include "camel/core/type/native.h"
#include "camel/core/type/other.h"
#include "camel/core/type/ref.h"
#include "camel/core/type/text.h"
#include "camel/core/type/typecall.h"
#include "camel/core/type/typevar.h"
#include "camel/parse/ast/type.h"
#include "camel/utils/escape.h"
#include "camel/utils/number_text.h"
#include "camel/utils/scope.h"
#include "camel/utils/token.h"
#include "camel/utils/type.h"
#include <stdexcept>

#include "builder_internal.h"
#include "const_value.h"

#include "camel/compile/gct/value_type_functions.h"
#include "camel/compile/rule_match_table.h"
#include "camel/core/error/diagnostics/messages/semantic.h"

#define DEBUG_LEVEL -1

using namespace std;
using namespace camel::core::error;
using namespace camel::core::context;
using namespace camel::core::module;
using namespace camel::core::data;
using namespace camel::core::type;

namespace camel::compile::gct {

namespace {

/// Whether a type holds a reference anywhere inside it. The same static content rule the
/// declaration reads (builder.cpp); this copy answers the explicit anonymous form `T&`, so
/// `Counter&` is refused where it is written.
bool typeHoldsReference(Type *type, int depth = 0) {
    if (type == nullptr || depth > 16) {
        return false;
    }
    if (RefType::is(type)) {
        return true;
    }
    switch (type->code()) {
    case TypeCode::Tuple: {
        const auto *tuple = static_cast<const TupleType *>(type);
        for (size_t i = 0; i < tuple->size(); ++i) {
            if (typeHoldsReference(tuple->typeAt(i), depth + 1)) {
                return true;
            }
        }
        return false;
    }
    case TypeCode::Struct: {
        const auto *record = static_cast<const StructType *>(type);
        for (size_t i = 0; i < record->size(); ++i) {
            if (typeHoldsReference(record->typeAt(i), depth + 1)) {
                return true;
            }
        }
        return false;
    }
    case TypeCode::Array: {
        const auto *array = static_cast<const ArrayType *>(type);
        return typeHoldsReference(array->elemType(), depth + 1);
    }
    case TypeCode::Stream: {
        const auto *stream = static_cast<const StreamType *>(type);
        return typeHoldsReference(stream->elemType(), depth + 1);
    }
    case TypeCode::Function: {
        const auto *function = static_cast<const FunctionType *>(type);
        for (size_t i = 0; i < function->withTypesCount() + function->normTypesCount(); ++i) {
            Type *parameter = i < function->withTypesCount()
                                  ? function->withTypeAt(i)
                                  : function->normTypeAt(i - function->withTypesCount());
            if (typeHoldsReference(parameter, depth + 1)) {
                return true;
            }
        }
        return function->hasExitType() && typeHoldsReference(function->exitType(), depth + 1);
    }
    default:
        break;
    }
    if (const auto *enumType = asEnumType(type); enumType != nullptr) {
        for (size_t tag = 0; tag < enumType->variantCount(); ++tag) {
            for (Type *field : enumType->variant(tag).fieldTypes) {
                if (typeHoldsReference(field, depth + 1)) {
                    return true;
                }
            }
        }
        return false;
    }
    if (isOtherType(type->code())) {
        const auto *other = static_cast<const OtherType *>(type);
        for (Type *argument : other->paramsSpan()) {
            if (typeHoldsReference(argument, depth + 1)) {
                return true;
            }
        }
    }
    return false;
}

} // namespace

/*
Type(TypeType type) :=
    StreamType | NullableType | TypeExpr | ArrayType | StructType | TupleType
    | FuncType | SpecType | RefType | EnumType | PackType ;
An `InferType` node never reaches this dispatch: it is the marker of a type left out of a
lambda's parameter list, and the signature builders read it where it stands (design
principles 7.9).
*/
Type *Builder::visitType(const AST::node_ptr_t &ast) {
    ENTER("Type");
    // Ensure the AST node is of the expected type (Type)
    GUARD(ast->type() == AST::LoadType::Type, "Expected TypeLoad type for visitType");

    // Extract the type load from the AST node
    const auto &type = ast->loadAs<AST::TypeLoad>();
    Type *res;
    // Whether this type is the base of `Name<...>`, the one place a type function may stand,
    // and whether it is an argument of an application, where a type function stands as itself.
    const bool asTypeFunctionBase = std::exchange(typeFunctionBase_, false);
    const bool asTypeFunctionArgument = std::exchange(typeFunctionArgument_, false);

    // Handle different type categories based on the TypeType enumeration
    switch (type->typeType()) {
    case AST::TypeType::Null:
        res = visitNullableType(ast);
        break;
    case AST::TypeType::Stream:
        res = visitStreamType(ast);
        break;
    case AST::TypeType::Expr:
        res = visitTypeExpr(ast);
        break;
    case AST::TypeType::Array:
        res = visitArrayType(ast);
        break;
    case AST::TypeType::ArrayDim:
        // A shape is an argument of a type, never a type of its own.
        diags_->of(SemanticDiag::InvalidTypeArgument)
            .at(ast->load()->tokenRange())
            .commit("a shape", "a shape is written after the element type, as in 'f32[3]'");
        throw BuildAbortException();
    case AST::TypeType::Struct:
        res = visitStructType(ast);
        break;
    case AST::TypeType::Tuple:
        res = visitTupleType(ast);
        break;
    case AST::TypeType::Func:
        res = visitFuncType(ast);
        break;
    case AST::TypeType::Spec:
        res = visitSpecType(ast);
        break;
    case AST::TypeType::Match:
        res = visitMatchTypeType(ast);
        break;
    case AST::TypeType::StaticError:
        res = visitStaticErrorType(ast);
        break;
    case AST::TypeType::Ref:
        res = visitRefType(ast);
        break;
    case AST::TypeType::Enum:
        // An enum is declared, not written where a value of it is expected: its variants are
        // names of the module (`type Shape = enum {...}`), and a use is that name.
        diags_->of(SemanticDiag::EnumWrittenWhereATypeIsExpected)
            .at(ast->load()->tokenRange())
            .commit();
        throw BuildAbortException();
    default:
        throw std::runtime_error("Unknown type type");
    }

    // `Map` and `Set` are always written with their arguments.
    if (const CollectionType *coll = res ? asCollectionTypeOrPrototype(res) : nullptr;
        coll != nullptr && !coll->complete() && !asTypeFunctionBase) {
        diags_->of(SemanticDiag::InvalidTypeArgument)
            .at(ast->load()->tokenRange())
            .commit(
                coll->toString(),
                coll->isMap() ? "it is written Map<K, V>, with a key type and a value type"
                              : "it is written Set<T>, with an element type");
        throw BuildAbortException();
    }

    if (res != nullptr && res->code() == TypeCode::TypeFunc && !asTypeFunctionBase &&
        !asTypeFunctionArgument) {
        const auto *typeFunc = static_cast<TypeFunctionType *>(res);
        // A generic function type is a value-level type (design principles 7.5): it stands where a
        // value's type stands, not where a type function application is expected.
        if (!typeFunc->functionValue()) {
            diags_->of(SemanticDiag::TypeFunctionArguments)
                .at(ast->load()->tokenRange())
                .commit(
                    typeFunc->toString(),
                    std::format(
                        "it takes {} type argument(s) and is used without any",
                        typeFunc->params().size()));
            throw BuildAbortException();
        }
    }

    if (staticErrorDeferral_ == 0) {
        if (const StaticErrorType *failure = findStaticErrorType(res); failure != nullptr) {
            // A type expression that evaluated to a `static error` is reported where the program
            // asked for it, with the type functions whose evaluation reached it
            // (reference/types.cn.md 8.3). In a type function's body or a `match type` case it is
            // the type it is, and the application that reaches it reports it (`visitSpecType`).
            auto builder = diags_->of(SemanticDiag::StaticError);
            builder.at(ast->load()->tokenRange());
            for (const std::string &function : failure->functions()) {
                builder.note("in " + function);
            }
            builder.commit(failure->message());
            throw BuildAbortException();
        }
    }

    if (!resolvingTagParamType_) {
        if (auto *recorder = static_cast<camel::compile::SemanticRecorder *>(
                context_ ? context_->semanticRecorder() : nullptr)) {
            recorder->typeExpression(ast->load()->origin(), res);
        }
    }
    LEAVE("Type");
    return res;
}

/*
StreamType : Type type ;
*/
Type *Builder::visitStreamType(const AST::node_ptr_t &ast) {
    ENTER("StreamType");
    GUARD(ast->type() == AST::LoadType::Type, "Expected TypeLoad type for StreamType");
    Type *elemType                         = visitType(ast->atAs<AST::TypeLoad>(0));
    StreamType *plain                      = StreamType::create(elemType);
    const sem::ResourceSignature resources = streamResourceSignatureOf(ast, plain);
    LEAVE("StreamType");
    return StreamType::create(elemType, resources);
}

/*
NullableType : Type type ;
*/
Type *Builder::visitNullableType(const AST::node_ptr_t &ast) {
    ENTER("NullableType");
    GUARD(ast->type() == AST::LoadType::Type, "Expected TypeLoad type for NullableType");
    Type *payload       = visitType(ast->atAs<AST::TypeLoad>(0));
    const bool fallible = ast->loadAs<AST::NullableTypeLoad>()->fallible();
    // The same mark twice (`T??`, `T!!`) adds nothing a program could tell apart; `T?!` and
    // `T!?` are allowed (design principles 3.7).
    if (TupleType *inner = asTagged(payload); inner && inner->isFallible() == fallible) {
        diags_->of(SemanticDiag::TaggedTypeNesting)
            .at(ast->load()->tokenRange())
            .commit(payload->toString() + (fallible ? "!" : "?"), inner->payloadType()->toString());
        throw BuildAbortException();
    }
    Type *type = fallible ? TupleType::fallible(payload) : TupleType::nullable(payload);
    LEAVE("NullableType");
    return type;
}

Type *Builder::typeOfPlaceholder(const node_ptr_t &expression) {
    // The expression is the front end's. The type layer is handed a type variable named for it, so
    // nothing in a type can be asked for a node of a build: the tree holds the expression and the
    // graph builder asks it (Tree::typeOfOperandOf) where the type is used.
    GUARD(expression != nullptr, "typeof holds the expression it was written with.");
    return TypeVarType::create(tree_->makeTypeOfPlaceholder(expression), false);
}

/*
TypeExpr(TypeOp op) := Type lhs, Type rhs ;
enum TypeOp {
    TypeOf
}
The reserved type operators (`&`, `\`, `+`, `-`, `^`) and the older spelling of specialization were
read as `TypeOp` codes and refused here; they are not in the language, so the parser refuses them
first and `typeof` is the only operation a `TypeExpr` carries.
*/
Type *Builder::visitTypeExpr(const AST::node_ptr_t &ast) {
    ENTER("TypeExpr");
    // Ensure the AST node is of the expected type (Type)
    GUARD(ast->type() == AST::LoadType::Type, "Expected TypeLoad type for TypeExpr");

    Type *res;
    const auto &typeExpr = ast->loadAs<AST::TypeExprLoad>();
    AST::TypeOp op       = typeExpr->op();

    switch (op) {
    case AST::TypeOp::TypeOf: {
        // `typeof e`: the type of the value `e` will have. The expression stays the front end's:
        // the type layer is handed a type variable named for it, and the graph builder infers `e`
        // where this type is used and replaces the variable by the inferred type. The node is not
        // attached to a parent: the tree keeps it, and it is visited per instance.
        GUARD(ast->size() == 1, "typeof has its expression as its only child.");
        res = typeOfPlaceholder(visitData(ast->at(0)));
    } break;
    case AST::TypeOp::Pack: {
        // `..E`: a type expression written once for each member of a pack (design principles 7.6).
        // The pack is not written where the expansion stands. It is either one of the head
        // parameters of the enclosing declaration that was written with `..`, or a pack the body
        // computes (`..ParamsOf<F>`, a pack written out); what the body may not do is name two
        // different head packs, since then nothing says which one it ranges over. Anything else
        // that leaves the expansion without members is reported where a call would bind it.
        GUARD(ast->size() == 1, "A pack expansion has its type as its only child.");
        Type *body = visitType(ast->at(0));
        if (body == nullptr) {
            res = Type::Void();
            break;
        }
        std::vector<std::string> named;
        collectTypeVarsWithoutPlaceholders(body, named);
        std::vector<std::string> packs;
        for (const std::string &name : named) {
            if (std::find(declaredPackVars_.begin(), declaredPackVars_.end(), name) !=
                declaredPackVars_.end()) {
                packs.push_back(name);
            }
        }
        if (packs.size() > 1) {
            std::string declared;
            for (const std::string &name : declaredPackVars_) {
                declared += (declared.empty() ? "" : ", ") + std::string("...") + name;
            }
            std::string wrote;
            for (const std::string &name : named) {
                wrote += (wrote.empty() ? "" : ", ") + name;
            }
            diags_->of(SemanticDiag::PackExpansionNeedsOnePack)
                .at(ast->load()->tokenRange())
                .commit(
                    "..." + body->toString(),
                    "its head declares " + declared + ", and the body names " + wrote);
            throw BuildAbortException();
        }
        res = TypeCallType::makeExpand(body);
    } break;
    }

    LEAVE("TypeExpr");
    return res;
}

/*
ArrayType() : Type type, extent* ;
One `[...]` is one dimension, also when it is empty: `T[][]` is an array of arrays, and `T[3]`
is one dimension of three. The pack makes the rank open after the extents written before it.
*/
Type *Builder::visitArrayType(const AST::node_ptr_t &ast) {
    ENTER("ArrayType");
    GUARD(ast->type() == AST::LoadType::Type, "Expected TypeLoad type for ArrayType");
    const auto &arrayTypeLoad = ast->loadAs<AST::ArrayTypeLoad>();
    Type *type                = visitType(ast->atAs<AST::TypeLoad>(0));
    for (const AST::DimGroup &group : arrayTypeLoad->dims()) {
        const bool pack = group.pack != AST::DimPack::None;
        if (pack && (group.packRepeated || group.packItem + 1 != group.itemCount)) {
            // A pack is the trailing dimensions the type does not name; it can only be last,
            // and only once (design principles 7.4).
            diags_->of(SemanticDiag::DimensionAfterAnyRank).at(ast->load()->tokenRange()).commit();
            throw BuildAbortException();
        }
        // A container's element count is fixed when the container is built, while a stream's
        // elements arrive as the place that consumes it reads them, so `T..[3]` has no meaning
        // (design principles 5.1).
        // The dimension is read against the stream here, so the element of the array the
        // dimension would make is refused before the array is built.
        if (type != nullptr && type->code() == TypeCode::Stream) {
            diags_->of(SemanticDiag::StreamInContainer)
                .at(ast->load()->tokenRange())
                .commit(type->toString(), "an array");
            throw BuildAbortException();
        }
        const auto extents = visitExtents(group, ast);
        if (!extents) {
            throw BuildAbortException();
        }
        try {
            if (!pack) {
                type = ArrayType::create(type, *extents);
            } else if (group.pack == AST::DimPack::Anonymous) {
                type = ArrayType::openRank(type, *extents);
            } else {
                type = ArrayType::create(type, *extents, group.packName);
            }
        } catch (const std::invalid_argument &) {
            // A negative extent is not a dimension; `?` is the unknown extent.
            diags_->of(SemanticDiag::InvalidExtentExpression)
                .at(ast->load()->tokenRange())
                .commit();
            throw BuildAbortException();
        }
    }
    LEAVE("ArrayType");
    return type;
}

/*
StructType() : NamedType* types ;
*/
Type *Builder::visitStructType(const AST::node_ptr_t &ast) {
    ENTER("StructType");
    // Ensure the AST node is of the expected type (Type)
    GUARD(ast->type() == AST::LoadType::Type, "Expected TypeLoad type for StructType");

    StructTypeFactory factory;
    // The fields of the struct a type declaration writes are its own: a tag written on one of
    // them belongs to that declaration (visitTypeDecl). A struct written anywhere else has no
    // declaration to hold its field tags, which is reported rather than dropped.
    const node_ptr_t owner = std::exchange(fieldTagOwner_, nullptr);
    size_t index           = 0;
    for (const auto &child : *ast->atAs<AST::RepeatedLoad>(0)) {
        const auto &namedType = child->loadAs<AST::NamedTypeLoad>();
        const string &name    = namedType->getRef().ident();
        if (owner != nullptr) {
            tree_->addFieldTagUses(owner, index, tagUsesOf(child));
        } else {
            for (const auto &use : tagUsesOf(child)) {
                diags_->of(SemanticDiag::TagOnUnnamedField)
                    .atOrigin(use.origin)
                    .commit(namedType->getRef().toString());
            }
        }
        ++index;
        Type *type = visitType(child->atAs<AST::TypeLoad>(0));

        if (!factory.add(name, type)) {
            diags_->of(SemanticDiag::DuplicateDictKey).at(namedType->tokenRange()).commit(name);
            throw BuildAbortException();
        }
    }
    LEAVE("StructType");
    return factory.build();
}
/*
TupleType() : Type* types ;
*/
Type *Builder::visitTupleType(const AST::node_ptr_t &ast) {
    ENTER("TupleType");
    // Ensure the AST node is of the expected type (Type)
    GUARD(ast->type() == AST::LoadType::Type, "Expected TypeLoad type for TupleType");

    // Create a vector to store the types of the tuple elements
    vector<Type *> types;

    for (const auto &child : *ast->atAs<AST::RepeatedLoad>(0)) {
        Type *type = visitType(child);
        types.push_back(type);
    }
    // Create a TupleType object using the collected types
    Type *tupleType = expandTypePacks(TupleType::create(types));
    LEAVE("TupleType");
    return tupleType;
}

/*
FuncType(Modifier[] modifiers, string uri)
    : NamedPair* withParams, NamedPair* normParams, Type? ExitType ;
A `with` parameter may write a default (`with <rounds: int = 8>`). The default is not part of
the function type: it is lowered here, in the scope of the signature, and handed to the caller
(visitFuncData keeps it on the FUNC node) so that GIR evaluates it once, where the declaration
is, and fills the value into each call that leaves the parameter out (design principles 6.4).
*/
Type *Builder::visitFuncType(const AST::node_ptr_t &ast, Tree::ParameterDefaults *defaultsOut) {
    ENTER("FuncType");
    // Ensure the AST node is of the expected type (Type)
    GUARD(ast->type() == AST::LoadType::Type, "Expected TypeLoad type for FuncType");

    // Extract the function type load from the AST node
    auto const &typeLoad = ast->loadAs<AST::FuncTypeLoad>();

    // A declaration declares its type variables at its head (design principles 7.5): the names in
    // `::<T, ...>` are the type variables of the signature and of the body, and a use of one in
    // a type is an occurrence an argument can bind. A plain name that no head declares is an
    // ordinary type name; if no type answers it, it is an unknown type (UnresolvedTypeReference).
    const bool signature = std::exchange(declSignature_, false);
    const bool open      = std::exchange(openSignature_, false);
    // Named dimensions (design principles 7.4). A declaration gets a scope of its own, and only
    // its parameter types bind into it; the return type may use the names the parameters bound.
    // A function type nested in another signature sees those names but binds none of its own.
    struct DimGuard {
        Builder &self;
        std::shared_ptr<std::set<std::string>> names;
        std::shared_ptr<std::set<std::string>> bound;
        std::shared_ptr<std::set<std::string>> packs;
        std::shared_ptr<std::map<std::string, size_t>> uses;
        // The `constas` parameters of the signature this visit is the signature of stay recorded
        // beside the dimension names: a value argument written as one of them is a value the
        // signature does not have until a call binds it, so a type function applied to it waits
        // for the call instead of being computed here (visitSpecType). The body of the declaration
        // names them too, so the record is kept past the signature (`Builder::visitFuncBody`).
        bool bind;
        explicit DimGuard(Builder &builder)
            : self(builder), names(builder.dimNames_), bound(builder.boundDims_),
              packs(builder.dimPacks_), uses(builder.dimUses_), bind(builder.dimBindAllowed_) {}
        ~DimGuard() {
            self.dimNames_       = names;
            self.boundDims_      = bound;
            self.dimPacks_       = packs;
            self.dimUses_        = uses;
            self.dimBindAllowed_ = bind;
        }
    } dimGuard(*this);
    // The compile-time names an extent may write (the `constas` parameters around this type) are
    // read by where the type is written: the names a dimension expression writes are the dimension
    // names and the `constas` parameters in scope (types.cn.md 5.2), and an inner block or lambda
    // reads the names around it (statements.cn.md 42). A declaration's or lambda's own runtime
    // parameter shadows an enclosing name of the same name for the rest of its signature and body,
    // and the shadowing stays after the signature for the body (`open` is true for a lambda as for
    // a declaration). A function type nested in a signature is no declaration: its parameter names
    // shadow the names only for its own parameter list.
    struct ExtentNamesGuard {
        Builder &self;
        std::set<std::string> outer;
        std::set<std::string> outerFields;
        bool restore;
        ExtentNamesGuard(Builder &builder, bool restoreOuter)
            : self(builder), outer(builder.constasExtentNames_),
              outerFields(builder.staticForFieldNames_), restore(restoreOuter) {}
        ~ExtentNamesGuard() {
            if (restore) {
                self.constasExtentNames_  = std::move(outer);
                self.staticForFieldNames_ = std::move(outerFields);
            }
        }
    } extentNamesGuard(*this, !open);
    for (size_t group = 0; group < 2; ++group) {
        for (const auto &paramPair : *ast->atAs<AST::RepeatedLoad>(group)) {
            if (paramPair == nullptr || paramPair->size() == 0) {
                continue;
            }
            const auto paramLoad = paramPair->loadAs<AST::NamedPairLoad>();
            if (paramLoad == nullptr || paramLoad->isConstas()) {
                continue;
            }
            const std::string name = paramLoad->getRef().ident();
            if (!name.empty() && name != "_") {
                constasExtentNames_.erase(name);
                staticForFieldNames_.erase(name);
            }
            for (const std::string &tupleName : paramLoad->tupleNames()) {
                constasExtentNames_.erase(tupleName);
                staticForFieldNames_.erase(tupleName);
            }
        }
    }
    if (signature) {
        dimNames_  = std::make_shared<std::set<std::string>>();
        boundDims_ = std::make_shared<std::set<std::string>>();
        dimPacks_  = std::make_shared<std::set<std::string>>();
        dimUses_   = std::make_shared<std::map<std::string, size_t>>();
        // The names recorded belong to the declaration this signature is the signature of.
        signatureConstasNames_.clear();
        signatureValueParamNames_.clear();
        // Every value parameter of the declaration, ordinary and `with`, can be the value a
        // type function in the signature reads (`Match<rules>`). Nested function types in the
        // signature keep these names: a callback's parameter type may name a value of the
        // function it is handed to.
        for (size_t group = 0; group < 2; ++group) {
            const auto &params = *ast->atAs<AST::RepeatedLoad>(group);
            for (const auto &paramPair : params) {
                if (paramPair == nullptr || paramPair->size() == 0) {
                    continue;
                }
                if (const auto paramLoad = paramPair->loadAs<AST::NamedPairLoad>();
                    paramLoad != nullptr) {
                    signatureValueParamNames_.insert(paramLoad->getRef().ident());
                }
            }
        }
    }
    dimBindAllowed_ = false;
    // A generic function type declares its type variables at its own head (`<F>(f: F) => F!`,
    // design principles 7.5). They are in scope for its parameter and return types, and they go
    // out of scope with the type: unlike a declaration's head they are not the names of a body
    // that follows.
    const bool genericFunctionType = !signature && !open && !typeLoad->typeParams().empty();
    struct GenericTypeScope {
        Builder &self;
        scope_ptr_t<Reference, Type *> outer;
        explicit GenericTypeScope(Builder &builder) : self(builder), outer(builder.typeScope_) {}
        ~GenericTypeScope() { self.typeScope_ = outer; }
    };
    std::unique_ptr<GenericTypeScope> genericTypeScope;
    if (genericFunctionType) {
        genericTypeScope = std::make_unique<GenericTypeScope>(*this);
        pushScope();
        std::set<std::string> localNames;
        for (const AST::TypeParam &param : typeLoad->typeParams()) {
            const std::string &name = param.name();
            if (!localNames.insert(name).second) {
                diags_->of(SemanticDiag::TypeVariableRedeclared)
                    .at(ast->load()->tokenRange())
                    .commit(name);
                throw BuildAbortException();
            }
            Type *occurrence = TypeVarType::create(name, false);
            typeScope_->insert(Reference(name), occurrence);
        }
    }
    if (signature) {
        // The head names are in scope from here on: a parameter type, a return type, a function
        // type nested in either, and the body all resolve them before any type of the module. A
        // name declared here therefore wins over a type of the same name, which is the point of
        // declaring it (design principles 7.5).
        for (const AST::TypeParam &param : typeLoad->typeParams()) {
            const std::string &name = param.name();
            if (std::find(declaredTypeVars_.begin(), declaredTypeVars_.end(), name) !=
                declaredTypeVars_.end()) {
                diags_->of(SemanticDiag::TypeVariableRedeclared)
                    .at(ast->load()->tokenRange())
                    .commit(name);
                throw BuildAbortException();
            }
            Type *occurrence = TypeVarType::create(name, false);
            typeScope_->insert(Reference(name), occurrence);
            declaredTypeVars_.push_back(name);
            if (headTypeVarTypes_) {
                (*headTypeVarTypes_)[name] = occurrence;
            }
            if (param.pack()) {
                // A pack (`..A`) is written only in an expansion, so it is recorded where an
                // expansion can find the name its body names (the `TypeOp::Pack` case).
                declaredPackVars_.push_back(name);
            }
        }
    }
    if (signature) {
        // A `constas n: int` parameter is a value the signature uses, not a dimension the
        // types bind; its name is known to the types from the start. It is counted as used
        // twice so the one-use suggestion below belongs to dimension names only.
        for (const size_t list : {size_t{0}, size_t{1}}) {
            for (const auto &paramPair : *ast->atAs<AST::RepeatedLoad>(list)) {
                const auto &paramLoad = paramPair->loadAs<AST::NamedPairLoad>();
                if (paramLoad->isConstas()) {
                    const std::string &name = paramLoad->getRef().ident();
                    dimNames_->insert(name);
                    signatureConstasNames_.insert(name);
                    // A `constas` parameter is a compile-time value the signature and its body may
                    // name in an extent (types.cn.md 5.2); the names of the declarations around
                    // stay too, since the type is written inside them.
                    constasExtentNames_.insert(name);
                    (*dimUses_)[name] = 2;
                }
            }
        }
    }

    FunctionTypeFactory factory;

    std::unordered_set<string> paramNames;

    // The parameters of a lambda that leave their type out (design principles 7.9). The
    // signature stands `void` in their place; the index (with parameters first) and the origin
    // of the pair go to the FUNC node, and GIR, which alone knows the function type the lambda
    // stands in, fills the type or reports the parameter.
    std::vector<Tree::UnwrittenParam> unwrittenParams;
    size_t paramIndex      = 0;
    const auto paramTypeOf = [&](const AST::node_ptr_t &paramPair, const string &name) -> Type * {
        const size_t index              = paramIndex++;
        const AST::node_ptr_t &typeNode = paramPair->at(0);
        const bool omitted = typeNode->type() == AST::LoadType::Type &&
                             typeNode->loadAs<AST::TypeLoad>()->typeType() == AST::TypeType::Infer;
        if (!omitted) {
            return visitType(typeNode);
        }
        if (!open) {
            // A function type and a declaration write every parameter's type; the parser only
            // leaves one out in a lambda's parameter list.
            diags_->of(SemanticDiag::LambdaParameterWithoutType)
                .atOrigin(typeNode->load()->origin())
                .commit(name, "a function type and a declaration write every parameter's type");
            throw BuildAbortException();
        }
        unwrittenParams.push_back({index, typeNode->load()->origin()});
        return Type::Void();
    };

    // A function type's parameter written `..P` where `P` is a type variable, or `..E` for a type
    // expression `E`, is a pack of parameters: one parameter for each member of the pack once it
    // is known (design principles 7.6). A name that is no type variable keeps its meaning of
    // "any parameter list". A declaration's own rest parameter is not one (it is typed
    // `..xs: ..A`, below).
    const auto packOf = [&](const AST::node_ptr_t &paramPair, const string &name) -> Type * {
        if (open || signature) {
            return nullptr;
        }
        if (paramPair->size() > 0) {
            Type *written = visitType(paramPair->at(0));
            return TypeCallType::isExpand(written) ? written : TypeCallType::makeExpand(written);
        }
        if (const auto bound = typeScope_->get(Reference(name)); bound.has_value()) {
            return (*bound)->code() == TypeCode::TypeVar ? TypeCallType::makeExpand(*bound)
                                                         : nullptr;
        }
        if (signatureVisit_ && !typeScope_->has(Reference(name), false)) {
            // A name the declaration's head does not declare, written after `..` in a parameter
            // list of its signature, is a pack bound at its first occurrence by the function the
            // argument turns out to be, as a dimension name is bound by the first shape that
            // writes it (design principles 7.4, 7.6).
            Type *variable = TypeVarType::create(name, false);
            typeScope_->insert(Reference(name), variable);
            declaredTypeVars_.push_back(name);
            if (headTypeVarTypes_) {
                (*headTypeVarTypes_)[name] = variable;
            }
            return TypeCallType::makeExpand(variable);
        }
        return nullptr;
    };

    // Process "with" parameters (context parameters)
    // Their types use the type variables the head declares (design principles 7.5), like the
    // ordinary parameters below.
    Tree::ParameterDefaults defaults;
    // The last `with` parameter that wrote a default: a later parameter without one is refused,
    // since a call that leaves the earlier ones out can then only give the others by name.
    std::string lastDefaultName;
    const auto &withParams = *ast->atAs<AST::RepeatedLoad>(0);
    for (size_t wi = 0; wi < withParams.size(); ++wi) {
        const auto &paramPair     = withParams[wi];
        const auto &paramLoad     = paramPair->loadAs<AST::NamedPairLoad>();
        const bool isVar          = paramLoad->isVar();
        const Reference &paramRef = paramLoad->getRef();
        const string &name        = paramRef.ident();
        if (paramLoad->isRest()) {
            if (Type *pack = packOf(paramPair, name)) {
                defaults.with.push_back({nullptr, camel::source::kInvalidOriginId});
                factory.addWithArg(name + "_" + std::to_string(wi), pack, false);
                continue;
            }
            // A pack among the `with` parameters (`with <..args>`): last, like the rest parameter
            // of the ordinary ones, and typed or not. A pack that writes a type (`with <..args:
            // T>`) takes `with` arguments of that type, on the rule an ordinary parameter follows
            // one type further out (design principles 6.4, 7.6); `with <..args>` takes any type.
            // What the body may do with the pack is built where the body is.
            if (wi + 1 != withParams.size()) {
                diags_->of(SemanticDiag::RestParameterNotLast)
                    .at(paramLoad->tokenRange())
                    .commit(name);
                throw BuildAbortException();
            }
            if (!paramNames.insert(name).second) {
                diags_->of(SemanticDiag::DuplicateParameter)
                    .at(paramLoad->tokenRange())
                    .commit(name);
                throw BuildAbortException();
            }
            defaults.with.push_back({nullptr, camel::source::kInvalidOriginId});
            factory.addWithRest(
                name,
                paramPair->size() > 0 ? visitType(paramPair->at(0)) : nullptr);
            // The pack takes one slot in the numbering of the parameters the function wrote, which
            // is the numbering the unwritten parameters of a lambda are recorded against (`with`
            // parameters first): a parameter written after it (an ordinary rest parameter, say) is
            // one place further on than its position in the source suggests.
            ++paramIndex;
            continue;
        }
        Type *type = nullptr;
        if (paramLoad->isConstas()) {
            // A `constas` parameter of the `with` list is a value a call gives in angle brackets
            // (design principles 7.4); it writes its type and may default.
            if (!signature) {
                throw std::runtime_error("A constas parameter outside a function declaration.");
                throw BuildAbortException();
            }
            if (paramPair->size() == 0) {
                diags_->of(SemanticDiag::ConstasTypeRequired)
                    .at(paramLoad->tokenRange())
                    .commit(name);
                throw BuildAbortException();
            }
            type = visitType(paramPair->at(0));
        } else {
            dimBindAllowed_ = signature;
            type            = paramTypeOf(paramPair, name);
            dimBindAllowed_ = false;
        }

        // The default of a `with` parameter (design principles 6.4). The
        // expression is lowered here, in the scope of the signature; GIR evaluates it where the
        // declaration is, once, when it builds the graph (visitFuncNode / visitDeclNode).
        node_ptr_t defaultExpr = nullptr;
        const auto &dataNode =
            paramPair->size() > 1 ? paramPair->optAtAs<AST::DataLoad>(1) : nullptr;
        if (dataNode) {
            defaultExpr     = visitData(dataNode);
            lastDefaultName = name;
        } else if (!lastDefaultName.empty()) {
            diags_->of(SemanticDiag::WithParameterAfterDefault)
                .at(paramLoad->tokenRange())
                .commit(name, lastDefaultName);
            throw BuildAbortException();
        }
        defaults.with.push_back(
            {defaultExpr, dataNode ? dataNode->load()->origin() : camel::source::kInvalidOriginId});

        if (!paramNames.insert(name).second) {
            diags_->of(SemanticDiag::DuplicateParameter).at(paramLoad->tokenRange()).commit(name);
            throw BuildAbortException();
        }
        if (paramLoad->isConstas()) {
            factory.addWithConstasArg(name, type);
        } else {
            // The query of a fact marks its `with` parameters `const`: the compiler must compute
            // the argument, since it is part of which fact this is.
            factory.addWithArg(name, type, isVar, paramLoad->isConst());
        }
    }

    // Process normal parameters
    const auto &normParams = *ast->atAs<AST::RepeatedLoad>(1);
    // The last ordinary parameter that wrote a default. The rule is the same as for `with`
    // parameters (design principles 6.4): a later one must write a default too, so that a call
    // that leaves an earlier one out can still be read as giving the others by name.
    std::string lastNormDefaultName;
    for (size_t pi = 0; pi < normParams.size(); ++pi) {
        const auto &paramPair     = normParams[pi];
        const auto &paramLoad     = paramPair->loadAs<AST::NamedPairLoad>();
        const Reference &paramRef = paramLoad->getRef();
        const string &name        = paramRef.ident();
        // Every ordinary parameter takes a place in the defaults list, so that an index into it
        // is a parameter's index: `constas` values and the rest parameter included.
        defaults.norm.push_back({});
        if (paramLoad->isConstas()) {
            // Only a function declaration offers `constas` in its parameter list (the parser
            // admits it nowhere else). A declaration may have any number of them, in any
            // position, and their values are not read by a type necessarily: the body may use
            // them (design principles 7.4).
            if (!signature) {
                // The parser admits `constas` only in a declaration's own parameter list
                // (`parseParentParams(true, true)`, the single call site in parser.cpp), so this
                // is a compiler bug rather than anything a program can write.
                throw std::runtime_error("A constas parameter outside a function declaration.");
                throw BuildAbortException();
            }
            if (paramPair->size() == 0) {
                diags_->of(SemanticDiag::ConstasTypeRequired)
                    .at(paramLoad->tokenRange())
                    .commit(name);
                throw BuildAbortException();
            }
            Type *const type = visitType(paramPair->at(0));
            // The default of a `constas` parameter (design principles 6.4): the same rule as
            // the parameters of the `with` list, whose compile-time values are the same kind of
            // parameter (design principles 7.4). The expression is lowered here, in the scope of
            // the signature; GIR evaluates it where the declaration is, once, and fills the
            // value into each call that leaves the parameter out.
            node_ptr_t defaultExpr = nullptr;
            const auto &dataNode =
                paramPair->size() > 1 ? paramPair->optAtAs<AST::DataLoad>(1) : nullptr;
            if (dataNode) {
                defaultExpr         = visitData(dataNode);
                lastNormDefaultName = name;
            } else if (!lastNormDefaultName.empty()) {
                diags_->of(SemanticDiag::ParamAfterDefault)
                    .at(paramLoad->tokenRange())
                    .commit(name, lastNormDefaultName);
                throw BuildAbortException();
            }
            defaults.norm.back() = {
                defaultExpr,
                dataNode ? dataNode->load()->origin() : camel::source::kInvalidOriginId};
            if (!paramNames.insert(name).second) {
                diags_->of(SemanticDiag::DuplicateParameter)
                    .at(paramLoad->tokenRange())
                    .commit(name);
                throw BuildAbortException();
            }
            factory.addConstasArg(name, type);
            continue;
        }
        if (paramLoad->isRest()) {
            if (Type *pack = packOf(paramPair, name)) {
                factory.addNormArg(name + "_" + std::to_string(pi), pack, false);
                continue;
            }
            // A rest parameter is untyped and last (design principles 7.5); it stands in the
            // signature as a `void` parameter that no call passes a value for.
            if (open && !signature) {
                // A lambda's rest parameter (`(..xs) => body`) stands for the parameters of the
                // function type the lambda is in. That type is not known at this stage -- it builds
                // a signature, and the expected type is GIR's -- so the slot is recorded the way an
                // omitted parameter type is, with one difference: it absorbs every parameter from
                // here on rather than taking one type (`rest`). GIR expands it where the expected
                // type is in hand. The flag comes from the written parameter (`isRest()`), never
                // from the arity.
                factory.addNormArg(name, Type::Void(), false);
                unwrittenParams.push_back({paramIndex++, paramLoad->origin(), true});
                continue;
            }
            if (pi + 1 != normParams.size()) {
                diags_->of(SemanticDiag::RestParameterNotLast)
                    .at(paramLoad->tokenRange())
                    .commit(name);
                throw BuildAbortException();
            }
            // A rest parameter is untyped, or typed with the pack variable its declaration
            // declares (`..xs: ..A`, with `::<..A>` at the head): the call binds the variable to
            // the types of the arguments the rest parameter takes.
            Type *packVariable = nullptr;
            if (paramPair->size() > 0) {
                Type *written = visitType(paramPair->at(0));
                if (TypeCallType::isExpand(written) &&
                    static_cast<TypeCallType *>(written)->paramsSpan()[0]->code() ==
                        TypeCode::TypeVar) {
                    packVariable = static_cast<TypeCallType *>(written)->paramsSpan()[0];
                } else {
                    diags_->of(SemanticDiag::RestParameterTypeNotSupported)
                        .at(paramLoad->tokenRange())
                        .commit(name);
                    throw BuildAbortException();
                }
            }
            if (!paramNames.insert(name).second) {
                diags_->of(SemanticDiag::DuplicateParameter)
                    .at(paramLoad->tokenRange())
                    .commit(name);
                throw BuildAbortException();
            }
            factory.addRestArg(name, packVariable);
            continue;
        }
        const bool isVar = paramLoad->isVar();
        Type *type       = nullptr;
        {
            dimBindAllowed_ = signature;
            type            = paramTypeOf(paramPair, name);
            dimBindAllowed_ = false;
        }
        // The default of an ordinary parameter (design principles 6.4):
        // the same rule as for a `with` parameter. The expression is lowered here, in the
        // scope of the signature; GIR evaluates it where the declaration is, once, when it
        // builds the graph, and fills the value into each call that leaves the parameter out.
        node_ptr_t defaultExpr = nullptr;
        const auto &dataNode   = paramPair->optAtAs<AST::DataLoad>(1);
        if (dataNode) {
            defaultExpr         = visitData(dataNode);
            lastNormDefaultName = name;
        } else if (!lastNormDefaultName.empty()) {
            diags_->of(SemanticDiag::ParamAfterDefault)
                .at(paramLoad->tokenRange())
                .commit(name, lastNormDefaultName);
            throw BuildAbortException();
        }
        defaults.norm.back() = {
            defaultExpr,
            dataNode ? dataNode->load()->origin() : camel::source::kInvalidOriginId};

        if (!paramNames.insert(name).second) {
            diags_->of(SemanticDiag::DuplicateParameter).at(paramLoad->tokenRange()).commit(name);
            throw BuildAbortException();
        }
        factory.addNormArg(name, type, isVar);
    }

    // The return type may use the head's type variables like any other type.
    const auto &exitTypeNode = ast->optAtAs<AST::TypeLoad>(2);
    if (exitTypeNode) {
        dimBindAllowed_ = false;
        factory.setExitType(visitType(exitTypeNode));
    }

    LEAVE("FuncType");
    if (!unwrittenParams.empty()) {
        pendingUnwrittenParams_ = std::move(unwrittenParams);
    }
    FunctionType *built = open ? static_cast<FunctionType *>(factory.buildOpen()) : factory.build();
    if (!open && !signature) {
        // A pack of parameters that is known already (`(..ParamsOf<F>) => R` for a written-out
        // `F`) is its members.
        built = static_cast<FunctionType *>(expandTypePacks(built));
    }
    // A type parameter declared at the head and written nowhere in the signature is a name the
    // declaration never uses: no argument could give it a type, and the function could never be
    // instantiated (design principles 7.5).
    if (signature) {
        std::vector<std::string> used;
        collectTypeVarsWithoutPlaceholders(built, used);
        // A `rule`'s head is written once and its sides are three declarations of the compiler's
        // making, so "the signature" of a rule side is not where the rule's parameters are written:
        // `mul_tensor_t::<T, X, W>` names `T` only on its right side (`(ct: T[..])`), which is the
        // author's line and cannot be written any other way. What the rule writes is carried here
        // from the rule's own text (`src/parse/src/ast/builder.cpp`, `visitRuleDecl`), so the check
        // reads the whole declaration and not the one side it happens to be building.
        const auto &acrossTheRule = ast->loadAs<AST::FuncTypeLoad>()->typeParamsWrittenElsewhere();
        pendingUnusedHeadVars_.clear();
        for (const std::string &name : declaredTypeVars_) {
            if (std::find(used.begin(), used.end(), name) == used.end() &&
                !writtenHeadVars_.contains(name) &&
                std::find(acrossTheRule.begin(), acrossTheRule.end(), name) ==
                    acrossTheRule.end()) {
                pendingUnusedHeadVars_.push_back(name);
            }
        }
    }
    // A dimension name written once constrains nothing: another parameter (or the return type)
    // would have to write it to make it a relation (design principles 7.4).
    if (signature && dimUses_) {
        for (const auto &[name, uses] : *dimUses_) {
            if (uses == 1) {
                diags_->of(SemanticDiag::DimensionNameUsedOnce)
                    .at(ast->load()->tokenRange())
                    .commit(name);
            }
        }
    }
    // The clause the type writes (docs/design/evaluation/resources.cn.md 4): what a call through a
    // value of this type touches. A type without one stays Generic, which promises nothing, so
    // nothing is set and a call through it is read conservatively.
    const sem::ResourceSignature resources = resourceSignatureOf(ast, built, signature);
    // A clause that writes the capability and nothing else is Generic (`f! spelling`): it promises
    // nothing about resources, but it is still a clause the type has to carry, or a caller and the
    // check of the body would read a signature that says nothing at all (design principles 10.4).
    if (resources.mode == sem::ResourceSignature::Mode::Concrete || resources.spelling) {
        if (built->asOpen() != nullptr) {
            // An open signature is not interned and is resolved by each call site; it is this
            // object the resolver copies from (step 2: instantiateFunctionType copies the
            // resources), so the clause is set on it in place.
            built->asOpen()->setResources(resources);
        } else {
            built = built->withResources(resources);
        }
    }
    if (defaultsOut != nullptr) {
        *defaultsOut = std::move(defaults);
    }
    if (genericFunctionType) {
        // The type expression is the function type over its type variables, wrapped as the
        // generic function type it is (design principles 7.5). The wrapper is structural: two
        // writings of the same function type, up to renaming the variables, are one type.
        std::vector<std::string> names;
        names.reserve(typeLoad->typeParams().size());
        for (const AST::TypeParam &param : typeLoad->typeParams()) {
            names.push_back(param.name());
        }
        return TypeFunctionType::create(
            std::string(),
            std::move(names),
            built,
            {},
            false,
            true,
            typeLoad->whenText());
    }
    return built;
}

// DESIGN-QUESTION(map-duplicate-keys): in an array literal written under `as Map<...>`, two
// equal constant keys are an error. Entries that are not constants (they refer to a name) are
// not looked at; at run time the later entry of two equal keys wins. A set takes duplicates.
void Builder::rejectDuplicateLiteralKeys(
    const data_ptr_t &data, Type *targetType, const AST::node_ptr_t &ast) {
    const CollectionType *coll = asCollectionTypeOrPrototype(targetType);
    const auto array           = std::dynamic_pointer_cast<ArrayData>(data);
    if (coll == nullptr || !coll->isMap() || !array) {
        return;
    }
    const auto holes = array->holes();
    // Candidates by their text, so that a long literal is not compared pair by pair.
    std::unordered_map<std::string, std::vector<data_ptr_t>> seen;
    for (size_t i = 0; i < array->raw().size(); ++i) {
        if (std::find(holes.begin(), holes.end(), i) != holes.end()) {
            continue;
        }
        const auto entry = std::dynamic_pointer_cast<TupleData>(array->raw()[i]);
        if (!entry || !entry->resolved() || entry->raw().size() != 2 || !entry->raw()[0]) {
            continue;
        }
        const data_ptr_t &key             = entry->raw()[0];
        std::vector<data_ptr_t> &sameText = seen[key->toString()];
        for (const data_ptr_t &earlier : sameText) {
            if (earlier->equals(key)) {
                diags_->of(SemanticDiag::DuplicateCollectionKey)
                    .at(ast->load()->tokenRange())
                    .commit(key->toString(), targetType->toString());
                throw BuildAbortException();
            }
        }
        sameText.push_back(key);
    }
}

namespace {

/// The plain name a member of a pattern writes inside `...`, or empty: `...Rest` writes one, and
/// `...ParamsOf<F>` writes a type expression, which a pattern's member can be but a name it cannot
/// bind.
std::string packRestNameOf(const AST::node_ptr_t &member) {
    if (member == nullptr || member->type() != AST::LoadType::Type) {
        return {};
    }
    if (member->loadAs<AST::TypeLoad>()->typeType() != AST::TypeType::Expr) {
        return {};
    }
    const auto written = member->loadAs<AST::TypeExprLoad>();
    if (written->op() != AST::TypeOp::Pack || member->size() == 0) {
        return {};
    }
    const AST::node_ptr_t &inner = member->at(0);
    if (inner == nullptr || inner->type() != AST::LoadType::Type ||
        inner->loadAs<AST::TypeLoad>()->typeType() != AST::TypeType::Ref) {
        return {};
    }
    const auto ref = inner->loadAs<AST::RefTypeLoad>();
    return ref->ref().paths().empty() ? ref->ref().ident() : std::string();
}

/// The plain name a member of a pattern writes as it stands, or empty: `(W, ...Rest)` names its
/// first member `W`, and `(f32[2], ...Rest)` names none.
std::string writtenNameOf(const AST::node_ptr_t &member) {
    if (member == nullptr || member->type() != AST::LoadType::Type ||
        member->loadAs<AST::TypeLoad>()->typeType() != AST::TypeType::Ref) {
        return {};
    }
    const auto ref = member->loadAs<AST::RefTypeLoad>();
    return ref->ref().paths().empty() ? ref->ref().ident() : std::string();
}

} // namespace

bool Builder::isPackPattern(const AST::node_ptr_t &typeAst) const {
    if (typeAst == nullptr || typeAst->type() != AST::LoadType::Type ||
        typeAst->loadAs<AST::TypeLoad>()->typeType() != AST::TypeType::Tuple) {
        return false;
    }
    if (typeAst->size() == 0) {
        return false;
    }
    const auto &members = *typeAst->atAs<AST::RepeatedLoad>(0);
    return members.size() > 0 && !packRestNameOf(members.at(members.size() - 1)).empty();
}

void Builder::packPatternNamesOf(const AST::node_ptr_t &typeAst, std::vector<std::string> &bound) {
    if (!isPackPattern(typeAst)) {
        return;
    }
    // The names the case has written so far, and the types the scopes and the imports answer,
    // decide which of the pattern's names are new (design principles 7.4 binds a dimension name the
    // same way: a name a type here already answers is a reference).
    const auto &members = *typeAst->atAs<AST::RepeatedLoad>(0);
    // The members the pattern writes out bind first, then the rest binds what is left of the pack.
    for (size_t i = 0; i + 1 < members.size(); ++i) {
        const std::string member = writtenNameOf(members.at(i));
        if (!member.empty() && patternNameIsNew(member, bound)) {
            bound.push_back(member);
        }
    }
    const std::string rest = packRestNameOf(members.at(members.size() - 1));
    if (!rest.empty() && patternNameIsNew(rest, bound)) {
        bound.push_back(rest);
    }
}

const AST::DimGroup *Builder::arrayPatternDimsOf(const AST::node_ptr_t &typeAst) {
    if (typeAst == nullptr || typeAst->type() != AST::LoadType::Type ||
        typeAst->loadAs<AST::TypeLoad>()->typeType() != AST::TypeType::Array) {
        return nullptr;
    }
    const auto &groups = typeAst->loadAs<AST::ArrayTypeLoad>()->dims();
    if (groups.size() != 1) {
        return nullptr;
    }
    const AST::DimGroup &group = groups.front();
    // A pack is the trailing dimensions; a case pattern that states extents before it states a
    // shape, which is what an identity case selects.
    if (group.pack == AST::DimPack::None || !group.extents.empty() || group.packRepeated ||
        group.packItem + 1 != group.itemCount) {
        return nullptr;
    }
    return &group;
}

bool Builder::patternNameIsNew(
    const std::string &name, const std::vector<std::string> &bound) const {
    if (std::find(bound.begin(), bound.end(), name) != bound.end()) {
        return false;
    }
    if (typeScope_->get(Reference(name)).has_value()) {
        return false;
    }
    return module_ == nullptr || !module_->getImportedType(Reference(name)).has_value();
}

/*
StaticErrorType : 'static' 'error' (STRING | MULTI_STR)
The failure a type function's body gives the application that selects it (reference/types.cn.md
8.3): the type carries the library's own text, and the applications that reach it are added to
its chain where the body is applied (`visitSpecType`, `TypeCallType::evaluate`).
*/
Type *Builder::visitStaticErrorType(const AST::node_ptr_t &ast) {
    ENTER("StaticErrorType");
    GUARD(ast->type() == AST::LoadType::Type, "Expected TypeLoad type for StaticErrorType");
    std::string message;
    if (ast->size() > 0) {
        // The literal goes through the same reading a value's literal does, so escapes are decoded
        // and a malformed one is reported the same way.
        const node_ptr_t literal = visitLiteral(ast->at(0));
        if (literal != nullptr && literal->type() == NodeKind::DATA) {
            if (const auto text = std::dynamic_pointer_cast<StringData>(literal->data())) {
                message = text->data();
            }
        }
    }
    Type *result = StaticErrorType::create(message);
    LEAVE("StaticErrorType");
    return result;
}

/*
MatchTypeType : Type subject, RepeatedLoad TypeCase ;
A `match type` in a type position (design principles 7.6): a type of its own while the subject
still has a type variable, the type of the case that selects the subject once it has not.
*/
Type *Builder::visitMatchTypeType(const AST::node_ptr_t &ast) {
    ENTER("MatchTypeType");
    Type *subject = visitType(ast->atAs<AST::TypeLoad>(0));
    std::vector<MatchTypeArm> arms;
    bool catchAll = false;
    for (const auto &armAst : *ast->atAs<AST::RepeatedLoad>(1)) {
        if (catchAll) {
            // `_` selects every type, so a case after it selects nothing.
            diags_->of(SemanticDiag::StaticMatchUnreachableCase)
                .at(armAst->load()->tokenRange())
                .commit("this case");
            throw BuildAbortException();
        }
        MatchTypeArm arm;
        const auto caseLoad = armAst->loadAs<AST::TypeCaseLoad>();
        // A case that writes the rest of a pack (`case (W, ...Rest)`) takes the subject pack apart,
        // and the names it writes stand for the members it reached (design principles 7.6: a type
        // pack takes apart the way a value pack does). A case that writes an array whose dims pack
        // it names (`case E[...Dims]`) or leaves anonymous (`case E[...]`) takes an array type
        // apart the same way: `E` is the element type and `Dims` the dimensions after it. They are
        // bound in this case alone -- in the patterns and in the type the case gives -- and a name
        // a type here already answers is that type, as a dimension name written once too often is a
        // reference and not a new name (5.4).
        const auto &patterns = caseLoad->patterns();
        // A guarded `_` selects the types its predicate holds for, not every type, so a case
        // written after it can still be selected and is not reported as unreachable.
        const bool guarded = AST::typeCaseGuardOf(armAst) != nullptr;
        std::vector<std::string> written;
        std::vector<bool> takesArrayApart(patterns.size(), false);
        for (size_t i = 0; i < patterns.size(); ++i) {
            packPatternNamesOf(patterns[i].type, written);
            // The element name is decided here, before the scope holds it: a name that is already
            // a type here would make the case an identity pattern, which selects one type.
            const AST::DimGroup *dims = arrayPatternDimsOf(patterns[i].type);
            const std::string element =
                dims != nullptr ? writtenNameOf(patterns[i].type->at(0)) : std::string();
            if (dims != nullptr && !element.empty() && patternNameIsNew(element, written)) {
                written.push_back(element);
                takesArrayApart[i] = true;
            }
        }
        // The dimensions a case binds are the case's own: the pattern binds the pack and the type
        // the case gives may put it back (`E[?, ...Dims]`) or ask how many there are (`int[Dims]`),
        // and nothing outside the case sees either.
        struct CaseDimsScope {
            Builder &self;
            std::shared_ptr<std::set<std::string>> packs;
            bool bind;
            bool entered = false;
            ~CaseDimsScope() {
                if (entered) {
                    self.dimPacks_       = std::move(packs);
                    self.dimBindAllowed_ = bind;
                }
            }
        } caseDimsScope{*this, dimPacks_, dimBindAllowed_};
        struct PatternScope {
            Builder &self;
            scope_ptr_t<Reference, Type *> outer;
            bool entered = false;
            ~PatternScope() {
                if (entered) {
                    self.typeScope_ = std::move(outer);
                }
            }
        } patternScope{*this, typeScope_};
        if (!written.empty()) {
            pushScope();
            patternScope.entered = true;
            for (const std::string &name : written) {
                typeScope_->insert(Reference(name), TypeVarType::create(name, false));
            }
        }
        for (size_t i = 0; i < patterns.size(); ++i) {
            const AST::TypeCasePattern &pattern = patterns[i];
            const GCT::TypeCaseKind kind        = static_cast<GCT::TypeCaseKind>(pattern.kind);
            if (kind == GCT::TypeCaseKind::Tag) {
                // The case keeps the tag's name as it is written. Reading what the name stands for
                // needs the imports of the module, which this tree does not resolve; the graph
                // builder does it once the module tree is built (gir/builder_static.cpp).
                arm.tags.push_back(pattern.tag);
                continue;
            }
            if (kind == GCT::TypeCaseKind::Identity) {
                if (isPackPattern(pattern.type)) {
                    arm.packPatterns.push_back(visitType(pattern.type));
                } else if (takesArrayApart[i]) {
                    // The pack name is this case's to bind; the dims it stands for are read from
                    // the subject when the case selects it (`takeArrayApart`).
                    caseDimsScope.entered = true;
                    dimPacks_          = dimPacks_ != nullptr
                                             ? std::make_shared<std::set<std::string>>(*dimPacks_)
                                             : std::make_shared<std::set<std::string>>();
                    const bool binding = std::exchange(dimBindAllowed_, true);
                    arm.arrayPatterns.push_back(visitType(pattern.type));
                    dimBindAllowed_ = binding;
                } else if (Type *identity = visitType(pattern.type)) {
                    arm.identities.push_back(identity);
                }
                continue;
            }
            arm.shapes |= typeCaseBit(kind);
            if (!guarded && kind == GCT::TypeCaseKind::Wildcard) {
                catchAll = true;
            }
        }
        {
            // The result is the type the case gives once it is selected: a `static error` in it
            // waits for the subject that selects the case, as a type function's body waits for
            // the application that reaches it.
            const StaticErrorDeferralScope deferring(*this);
            arm.result = visitType(armAst->atAs<AST::TypeLoad>(0));
        }
        if (const AST::node_ptr_t guardAst = AST::typeCaseGuardOf(armAst)) {
            // The guard stays in Camel: it is built as the data expression it is, with the type
            // arguments of the enclosing declaration in scope, and nothing of it is decided here.
            // The build that can run a function asks it for an answer (typevar.h
            // `typeCaseGuardEvaluator`), once per function and set of type arguments.
            auto guard       = std::make_shared<camel::core::type::TypeCaseGuard>();
            guard->condition = visitData(guardAst);
            guard->context   = module_.get();
            // The condition as the declaration wrote it, not the code a node generates: a type
            // that keeps the case prints the guard back (`MatchTypeType::toString`), and the
            // reference the compiler publishes compares that text with the source.
            guard->text = armAst->loadAs<AST::TypeCaseLoad>()->guardText();
            // What the type layer identifies the guard by: this module and that text
            // (`typeCaseGuardKey`). The two handles above are the build's, not the case's.
            guard->module = module_ != nullptr ? module_->name() : std::string();
            arm.guard     = std::move(guard);
            // The source of the guard, so that a use whose value parameters are known can decide it
            // here (`foldGuard`): the type layer keeps the lowered condition and no source.
            guardAsts_.emplace(arm.guard.get(), guardAst);
        }
        arms.push_back(std::move(arm));
    }
    LEAVE("MatchTypeType");
    // The cases of a match whose last case is an unguarded `_` cover every subject, so the subject
    // chooses nothing and the cases' one result type is the result. A `_` with a guard is not this
    // case: catchAll is set only for an unguarded wildcard (the arm loop above).
    if (catchAll && !arms.empty() && arms.front().result != nullptr) {
        Type *only = arms.front().result;
        bool same  = true;
        for (const auto &arm : arms) {
            if (arm.result != only) {
                same = false;
                break;
            }
        }
        if (same) {
            return only;
        }
    }
    return MatchTypeType::create(subject, arms);
}

std::optional<bool> Builder::foldGuard(
    const AST::node_ptr_t &guard, const std::map<std::string, TypeValue> &values) const {
    if (guard == nullptr) {
        return std::nullopt;
    }
    // A name the guard reads is a value parameter: the use gives it, so the fold has it. Any other
    // name (a function, a constant of the module) is not a value this build holds, and the guard
    // stays for the build that runs Camel to answer.
    const ValueNameFold foldName =
        [&values](const AST::node_ptr_t &node) -> std::optional<TypeValue> {
        if (node == nullptr || node->type() != AST::LoadType::Data) {
            return std::nullopt;
        }
        const auto ref = node->loadAs<AST::RefDataLoad>();
        if (ref == nullptr || !ref->ref().plain()) {
            return std::nullopt;
        }
        const auto found = values.find(ref->ref().ident());
        if (found == values.end()) {
            return std::nullopt;
        }
        return found->second;
    };
    const std::optional<TypeValue> folded = foldTypeValue(guard, foldName);
    if (!folded || !folded->isBool()) {
        // A guard states a condition, so a value that is not a bool decides nothing: a number read
        // where a condition belongs is reported by the build that answers the guard.
        return std::nullopt;
    }
    return folded->truth;
}

/*
SpecType : Type base, RepeatedLoad typeOrData ;
*/
namespace {

const camel::compile::RuleMatchLookup
ruleShapeOf(const camel::core::module::Module *module, const std::string &name) {
    return module != nullptr ? camel::compile::ruleShapeInScope(*module, name)
                             : camel::compile::RuleMatchLookup{};
}

} // namespace

Type *Builder::matchTypeForRuleSet(
    const std::vector<const camel::compile::RuleMatchShape *> &shapes, const std::string &text,
    const AST::node_ptr_t &ast) {
    ensureValueTypeFunctionsRegistered();
    std::vector<std::string> elements;
    elements.reserve(shapes.size());
    for (const camel::compile::RuleMatchShape *shape : shapes) {
        elements.push_back(ruleSetNameOf(*shape));
    }
    // A `Match` record holds this context's `Node` and `Graph` types: it is looked up in the table
    // this builder's context owns, by the rule set alone.
    const camel::core::type::TypeValue value = ruleSetValue(elements, shapes.size() == 1, text);
    if (Type *existing = findMatchType(value, context_.get()); existing != nullptr) {
        return existing;
    }

    Type *nodeType         = nullptr;
    Type *graphType        = nullptr;
    Type *regionType       = nullptr;
    const auto handleTypes = [&]() {
        if (nodeType == nullptr) {
            nodeType  = lookupType(Reference("Node"), ast);
            graphType = lookupType(Reference("Graph"), ast);
        }
    };
    // The `Region` handle is asked for only where a body field reads it: a rule without a body
    // formal does not make its module import the region handle.
    const auto handleRegionType = [&]() -> Type * {
        if (regionType == nullptr) {
            regionType = lookupType(Reference("Region"), ast);
        }
        return regionType;
    };
    const auto recordOf = [&](const camel::compile::RuleMatchShape &shape) -> Type * {
        handleTypes();
        camel::core::type::StructTypeFactory factory;
        for (std::size_t index = 0; index < shape.fields.size(); ++index) {
            const camel::compile::RuleMatchFieldShape &field = shape.fields[index];
            Type *fieldType = nullptr;
            if (field.kind == camel::parse::ast::RuleFieldKind::Pack) {
                // A pack field holds the handles the run's members matched, one per member
                // (`Node[]`, graph.cn.md 3.1); a zero-member run is the empty array.
                fieldType = ArrayType::create(nodeType);
            } else if (field.kind == camel::parse::ast::RuleFieldKind::Body) {
                // A body variable is a handle of the region its code is: the field is a `Region`
                // whatever the entries and value of the code are, generic or not (graph.cn.md
                // 3.6, graph-editing design 2.2).
                fieldType = handleRegionType();
            } else if (shape.generic) {
                fieldType =
                    field.kind == camel::parse::ast::RuleFieldKind::Function ? graphType : nodeType;
            } else if (field.kind == camel::parse::ast::RuleFieldKind::Value) {
                fieldType = nodeType;
            } else if (field.resolved != nullptr) {
                // A shape the unit's record carries states the field's type as the record read
                // it: the type is the declaring module's, and the record is its declaration.
                fieldType = field.resolved;
            } else if (field.type != nullptr) {
                fieldType = visitType(field.type);
                // The type the record's field is built from is kept with the shape, so the unit's
                // record can state it without reading the type again.
                if (fieldType != nullptr && context_ != nullptr) {
                    if (RuleMatchShape *owned = ruleMatchTableOf(*context_).findMutable(
                            shape.module,
                            ruleMatchKey(shape));
                        owned != nullptr && index < owned->fields.size()) {
                        owned->fields[index].resolved = fieldType;
                    }
                }
            }
            if (fieldType == nullptr) {
                fieldType = nodeType;
            }
            factory.add(field.name, fieldType);
        }
        // Where the match stands and which binding it is, kept for `at:` and `apply`; the names
        // cannot be written by a program, so the fields are the engine's own and not part of the
        // record a metric reads.
        factory.add("$root", nodeType);
        factory.add("$graph", graphType);
        factory.add("$binding", Type::Int());
        factory.add("result", nodeType);
        return factory.build();
    };

    Type *result = nullptr;
    if (shapes.size() == 1) {
        result = recordOf(*shapes.front());
    } else {
        std::string enumName = "Match<";
        for (size_t i = 0; i < shapes.size(); ++i) {
            enumName += (i == 0 ? "" : ", ") + shapes[i]->name;
        }
        enumName += ">";
        auto *declaration = camel::core::type::EnumDecl::create(enumName, {}, module_.get());
        std::vector<camel::core::type::EnumVariant> variants;
        variants.reserve(shapes.size());
        for (const auto *shape : shapes) {
            camel::core::type::EnumVariant variant;
            variant.name  = shape->name;
            variant.shape = camel::core::type::VariantShape::Tuple;
            variant.fieldTypes.push_back(recordOf(*shape));
            variants.push_back(std::move(variant));
        }
        declaration->define(std::move(variants));
        result = camel::core::type::EnumType::get(declaration, std::span<Type *const>());
    }
    rememberMatchType(value, result, context_.get());
    return result;
}

void Builder::buildRuleMatchTypes(const AST::node_ptr_t &ast) {
    const std::string moduleKey =
        context_ != nullptr ? context_->moduleIdentity(*module_) : module_->name();
    const std::vector<const camel::compile::RuleMatchShape *> shapes =
        context_ != nullptr ? ruleMatchTableOf(*context_).ofModule(moduleKey)
                            : std::vector<const camel::compile::RuleMatchShape *>();
    if (shapes.empty()) {
        // A Match record's own fields are the graph module's `Node` and `Graph`; a module that
        // does not read both has no record to build. A module that does read them and names a
        // rule not declared here gets it from the module that declared the rule.
        return;
    }
    if (!module_->importedSource(Reference("Node")) ||
        !module_->importedSource(Reference("Graph"))) {
        return;
    }
    // A `Match` record whose rule declares a body formal holds a `Region` handle (graph.cn.md
    // 3.6). A module that does not import the region handle cannot name that record: the record
    // is not built here, and a mention of `Match<...>` in the module is answered where it stands
    // -- an unresolved `Region` type -- instead of a build that stops with no diagnostic.
    const auto hasBodyField = [](const camel::compile::RuleMatchShape *shape) {
        return std::any_of(
            shape->fields.begin(),
            shape->fields.end(),
            [](const camel::compile::RuleMatchFieldShape &field) {
                return field.kind == camel::parse::ast::RuleFieldKind::Body;
            });
    };
    if (std::any_of(shapes.begin(), shapes.end(), hasBodyField) &&
        !module_->importedSource(Reference("Region"))) {
        return;
    }
    for (const camel::compile::RuleMatchShape *shape : shapes) {
        const std::vector<std::string> names =
            shape->qualified.empty() ? std::vector<std::string>{shape->name}
                                     : std::vector<std::string>{shape->qualified, shape->name};
        for (const std::string &name : names) {
            // A rule answers to its qualified name and, while no other rule of the module shares
            // it, to its own name: the name a `Match<name>` reads here is the one that answers
            // with this rule's declaration.
            if (context_ == nullptr || ruleMatchTableOf(*context_).find(moduleKey, name) != shape) {
                continue;
            }
            matchTypeForRuleSet({shape}, name, ast);
        }
    }
}

Type *Builder::visitValueTypeFunctionType(const AST::node_ptr_t &ast, const std::string &name) {
    ensureValueTypeFunctionsRegistered();
    const auto &args = ast->atAs<AST::RepeatedLoad>(1);
    const auto fail  = [&](const std::string &why) -> Type  *{
        diags_->of(SemanticDiag::InvalidTypeArgument)
            .at(ast->load()->tokenRange())
            .commit(name, why);
        throw BuildAbortException();
    };
    if (args->size() != 1) {
        return fail(
            std::format(
                "it takes one rule set; a rule set is a literal rule name or a literal array of "
                "rule "
                "names (`{}<rule>`, `{}<[rule,...]>`)",
                name,
                name));
    }
    const auto &first = args->at(0);
    std::vector<std::string> ruleNames;
    bool single        = false;
    bool valueRef      = false;
    bool literal       = false;
    const auto addName = [&](const std::string &written) -> bool {
        if (written.empty()) {
            return false;
        }
        ruleNames.push_back(written);
        return true;
    };
    if (first->type() == AST::LoadType::Type) {
        const auto &type = first->loadAs<AST::TypeLoad>();
        if (type->typeType() == AST::TypeType::Ref) {
            const std::string written = first->loadAs<AST::RefTypeLoad>()->ref().toString();
            if (signatureVisit_ && signatureValueParamNames_.contains(written)) {
                const TypeValue parameterValue = TypeValue::ofParam(written);
                return TypeCallType::create(
                    "Match",
                    {},
                    std::span<const TypeValue>(&parameterValue, 1));
            }
            single  = true;
            literal = addName(written);
        } else if (type->typeType() == AST::TypeType::Array) {
            // `[unfold, unfold2]` is an ArrayType with one dimension whose extents are the
            // rule references.
            const auto &dims = first->loadAs<AST::ArrayTypeLoad>()->dims();
            if (dims.size() == 1 && dims[0].pack == AST::DimPack::None &&
                !dims[0].extents.empty()) {
                literal = true;
                for (const auto &extent : dims[0].extents) {
                    if (extent == nullptr || extent->type() != AST::LoadType::Data ||
                        extent->loadAs<AST::DataLoad>()->dataType() != AST::DataType::Ref) {
                        literal = false;
                        break;
                    }
                    if (!addName(extent->loadAs<AST::RefDataLoad>()->ref().toString())) {
                        literal = false;
                        break;
                    }
                }
            }
        } else if (type->typeType() == AST::TypeType::ArrayDim) {
            // The parser may read `[unfold, ...]` as a shape argument rather than an array type;
            // its extents are the same rule references.
            const AST::DimGroup &group = first->loadAs<AST::ArrayDimLoad>()->dim();
            if (group.pack == AST::DimPack::None && !group.extents.empty()) {
                literal = true;
                for (const auto &extent : group.extents) {
                    if (extent == nullptr || extent->type() != AST::LoadType::Data ||
                        extent->loadAs<AST::DataLoad>()->dataType() != AST::DataType::Ref) {
                        literal = false;
                        break;
                    }
                    if (!addName(extent->loadAs<AST::RefDataLoad>()->ref().toString())) {
                        literal = false;
                        break;
                    }
                }
            }
        }
    } else if (
        first->type() == AST::LoadType::Data &&
        first->loadAs<AST::DataLoad>()->dataType() == AST::DataType::Ref) {
        // A rule name or a declaration's value parameter written as a value reference.
        const std::string written = first->loadAs<AST::RefDataLoad>()->ref().toString();
        if (signatureVisit_ && signatureValueParamNames_.contains(written)) {
            const TypeValue parameterValue = TypeValue::ofParam(written);
            return TypeCallType::create(
                "Match",
                {},
                std::span<const TypeValue>(&parameterValue, 1));
        }
        valueRef = addName(written);
        single   = valueRef;
        literal  = valueRef;
    }
    if (!literal || ruleNames.empty()) {
        return fail(
            "its argument is a rule set written as a literal rule name or a literal array of rule "
            "names (`Match<rule>`, `Match<[rule,...]>`); a rule set held in a variable or "
            "computed is not supported");
    }
    if (valueRef && ruleNames.size() == 1) {
        const camel::compile::RuleMatchLookup borrowed =
            ruleShapeOf(module_.get(), ruleNames.front());
        if (borrowed.shape == nullptr && !borrowed.ambiguous()) {
            // A name written as a value that is neither a rule nor a value parameter of the
            // declaration is a local variable (or another value computed at run time).
            return fail(
                "its argument is a rule set written as a literal rule name or a literal array of "
                "rule names (`Match<rule>`, `Match<[rule,...]>`); a rule set held in a variable or "
                "computed is not supported");
        }
    }
    std::vector<std::string> canonical;
    std::vector<const camel::compile::RuleMatchShape *> shapes;
    canonical.reserve(ruleNames.size());
    shapes.reserve(ruleNames.size());
    for (const std::string &written : ruleNames) {
        const camel::compile::RuleMatchLookup found = ruleShapeOf(module_.get(), written);
        if (found.ambiguous()) {
            std::string candidates;
            for (size_t i = 0; i < found.rules.size(); ++i) {
                candidates += (i == 0 ? "" : ", ") + found.rules[i];
            }
            return fail(
                std::format(
                    "the rule name '{}' names more than one rule ({}); write the qualified name",
                    written,
                    candidates));
        }
        const auto *shape = found.shape;
        if (shape == nullptr) {
            return fail(
                std::format(
                    "no rule named '{}' is read; a rule set held in a variable or computed is not "
                    "supported (a rule set names a rule the program declares or imports)",
                    written));
        }
        canonical.push_back(shape->name);
        shapes.push_back(shape);
    }
    std::string display;
    if (canonical.size() == 1) {
        display = canonical.front();
    } else {
        display = "[";
        for (size_t i = 0; i < canonical.size(); ++i) {
            display += (i == 0 ? "" : ", ") + canonical[i];
        }
        display += "]";
    }
    return matchTypeForRuleSet(shapes, display, ast);
}

Type *Builder::visitSpecType(const AST::node_ptr_t &ast) {
    ENTER("SpecType");
    GUARD(ast->type() == AST::LoadType::Type, "Expected TypeLoad type for SpecType");
    GUARD(ast->size() >= 1, "SpecType must have base type");
    if (ast->size() >= 2 && ast->at(0)->type() == AST::LoadType::Type) {
        const auto &baseType = ast->at(0)->loadAs<AST::TypeLoad>();
        if (baseType->typeType() == AST::TypeType::Ref) {
            const std::string name = ast->at(0)->loadAs<AST::RefTypeLoad>()->ref().toString();
            if (findValueTypeFunction(name) != nullptr) {
                Type *valueType = visitValueTypeFunctionType(ast, name);
                LEAVE("SpecType");
                return valueType;
            }
        }
    }
    typeFunctionBase_ = ast->size() >= 2;
    Type *base        = visitType(ast->atAs<AST::TypeLoad>(0));
    if (ast->size() < 2) {
        LEAVE("SpecType");
        return base;
    }
    // The arguments in source order: types, and constants written `const <data>`. What an
    // argument means is the type's business (`Type::applyArguments`); an argument the type does
    // not accept is an error here, never dropped.
    std::vector<TypeArgument> arguments;
    // What a position takes decides how its argument is read (design principles 7.6): a parameter
    // the declaration wrote `constas` takes a compile-time value, written `const <expression>`, and
    // every other parameter takes a type. The kinds are the declaration's, so an argument is read
    // as what its position says, never guessed from what the argument denotes.
    const auto *typeFunc =
        base->code() == TypeCode::TypeFunc ? static_cast<const TypeFunctionType *>(base) : nullptr;
    const auto declaredValue = [&](size_t position) -> const TypeValueParam * {
        return typeFunc != nullptr ? typeFunc->valueParam(typeFunc->params()[position]) : nullptr;
    };
    // What a position takes is one of two things: a form the extent layer substitutes (a number,
    // or a name the instance resolves), and a value a guard of the body reads (a number or a bool).
    // A bool has no form -- an extent is a length -- so it is kept only as the value a guard reads.
    struct ValueArgument {
        std::optional<ExtentForm> form;
        std::optional<TypeValue> value;
        // The name of a `constas` parameter the application waits for: a use in a signature's
        // own result type (`ShapeOf<F, const has_aux>`) names the value the call binds, so the
        // application is kept whole and the call's value enters it (design principles 7.4).
        bool waitsForParameter = false;
    };
    std::vector<std::optional<ValueArgument>> values;
    std::map<std::string, TypeValue> guardValues;
    const auto &argsNode = ast->atAs<AST::RepeatedLoad>(1);
    for (const auto &child : *argsNode) {
        const size_t position = arguments.size();
        if (typeFunc != nullptr && position < typeFunc->params().size() &&
            typeFunc->isValueParam(position)) {
            if (child->type() == AST::LoadType::Type) {
                // `Buf<f32, n>`: the position takes a value, so the name written there is read as a
                // type -- and a value is not one. The value is written `const n`.
                std::string written = typeFunc->params()[position];
                if (child->loadAs<AST::TypeLoad>()->typeType() == AST::TypeType::Ref) {
                    written = child->loadAs<AST::RefTypeLoad>()->ref().toString();
                }
                diags_->of(SemanticDiag::ValueWhereTypeRequired)
                    .at(child->load()->tokenRange())
                    .commit(
                        written,
                        "the position takes a compile-time value, so write 'const " + written +
                            "'");
                throw BuildAbortException();
            }
            // The parameter's own type says whether a compile-time value exists for it at all
            // (design principles 7.6: the set is closed). A parameter written over a stream, a map
            // or a runtime value has none, so the argument is refused here and the report names
            // what it is -- a number written there would otherwise read as "not a constant".
            {
                const TypeValueParam *declared = declaredValue(position);
                const Type *declaredType       = declared != nullptr ? declared->type : nullptr;
                if (declaredType != nullptr && !isConstValue(declaredType)) {
                    diags_->of(SemanticDiag::ConstasValueNotConstant)
                        .at(child->load()->tokenRange())
                        .note(notConstValueReason(declaredType))
                        .commit(typeFunc->params()[position], declaredType->toString());
                    throw BuildAbortException();
                }
            }
            ValueArgument value;
            if (const std::optional<TypeValue> folded = foldTypeValue(child)) {
                if (folded->isBool()) {
                    // A bool is not a length: only a guard of the body can read it.
                    value.value = folded;
                } else {
                    value.form  = ExtentForm::constant(folded->number);
                    value.value = folded;
                }
            } else if (
                child->type() == AST::LoadType::Data &&
                child->loadAs<AST::DataLoad>()->dataType() == AST::DataType::Ref) {
                // The value may be the name of a declaration around the use binds: `Buf<T, const
                // m>` inside a declaration that takes `m` is `T[m]`, and the instance resolves what
                // the name stands for (design principles 7.4, 7.6). A bool a `constas` parameter of
                // the signature being written takes cannot be resolved that way at all: no extent
                // stands for a bool, and only the call knows the value, so the application waits
                // for it with the name in place of the value (`TypeValue::ofParam`), and the
                // instance the call asks for computes the type (GIR, `substituteTypeValues`). A
                // number is substituted here as an extent, which is what the extent layer is for.
                const Reference &ref           = child->loadAs<AST::RefDataLoad>()->ref();
                const std::string name         = ref.plain() ? ref.ident() : std::string();
                const TypeValueParam *declared = declaredValue(position);
                const bool boolValueParam      = declared != nullptr && declared->type != nullptr &&
                                                 declared->type->code() == TypeCode::Bool;
                if (!name.empty() && boolValueParam && signatureConstasNames_.contains(name)) {
                    value.value             = TypeValue::ofParam(name);
                    value.waitsForParameter = true;
                } else {
                    // A number the type is written under is an extent too: a dimension name, a
                    // pack, or a compile-time name in scope (`constas` parameter) in a body as well
                    // as in a signature. A bool written as a `constas` of another declaration waits
                    // for that declaration's value, not for this one's.
                    const bool bound =
                        !name.empty() && ((dimNames_ != nullptr && dimNames_->contains(name)) ||
                                          (dimPacks_ != nullptr && dimPacks_->contains(name)) ||
                                          (!boolValueParam && constasExtentNames_.contains(name)));
                    if (bound) {
                        value.form = visitExtent(child);
                    }
                }
            }
            if (!value.form && !value.value) {
                const TypeValueParam *declared = declaredValue(position);
                diags_->of(SemanticDiag::ConstasValueNotConstant)
                    .at(child->load()->tokenRange())
                    .commit(
                        typeFunc->params()[position],
                        declared != nullptr && declared->type != nullptr
                            ? declared->type->toString()
                            : std::string());
                throw BuildAbortException();
            }
            arguments.push_back(TypeArgument{.type = nullptr, .data = nullptr});
            values.push_back(value);
            continue;
        }
        values.push_back(std::nullopt);
        if (child->type() == AST::LoadType::Type &&
            child->loadAs<AST::TypeLoad>()->typeType() == AST::TypeType::ArrayDim) {
            // A shape argument: the extents stay compile-time forms over the names the
            // signature binds, not a runtime array constant (plan P3, 4.1).
            const AST::DimGroup &group = child->loadAs<AST::ArrayDimLoad>()->dim();
            if (group.pack != AST::DimPack::None) {
                // `f32[..s]` would make the element type's rank open; only an array
                // type takes a pack, and a shape argument is not a type.
                diags_->of(SemanticDiag::InvalidTypeArgument)
                    .at(child->load()->tokenRange())
                    .commit(base->toString(), "a shape argument has no trailing pack (`...`)");
                throw BuildAbortException();
            }
            std::shared_ptr<const std::vector<camel::core::type::ExtentForm>> extents =
                visitExtents(group, child);
            if (!extents) {
                throw BuildAbortException();
            }
            arguments.push_back(
                TypeArgument{.type = nullptr, .data = nullptr, .extents = std::move(extents)});
            continue;
        }
        if (child->type() == AST::LoadType::Type) {
            typeFunctionArgument_ = true;
            arguments.push_back(TypeArgument{.type = visitType(child), .data = nullptr});
            continue;
        }
        const data_ptr_t data = extractStaticDataFromNode(visitData(child));
        if (!data) {
            diags_->of(SemanticDiag::InvalidTypeArgument)
                .at(child->load()->tokenRange())
                .commit(base->toString(), "a 'const' argument must be a compile-time constant");
            throw BuildAbortException();
        }
        arguments.push_back(TypeArgument{.type = nullptr, .data = data});
    }
    if (base->code() == TypeCode::TypeFunc) {
        // A type declared with parameters: the arguments replace them in its body, in the order
        // written (design principles 7.6). A parameter the use leaves out takes the default the
        // declaration writes; one that writes no default must be given (design principles 6.4).
        const size_t paramCount = typeFunc->params().size();
        if (arguments.size() > paramCount) {
            diags_->of(SemanticDiag::TypeFunctionArguments)
                .at(ast->load()->tokenRange())
                .commit(
                    typeFunc->toString(),
                    std::format(
                        "it takes {} type argument(s) and {} were given",
                        paramCount,
                        arguments.size()));
            throw BuildAbortException();
        }
        type_vec_t types;
        ExtentFormValues valueArguments;
        for (size_t i = 0; i < arguments.size(); ++i) {
            if (typeFunc->isValueParam(i)) {
                const ValueArgument &argument = *values[i];
                if (argument.form) {
                    valueArguments[typeFunc->params()[i]] = *argument.form;
                }
                if (argument.value) {
                    guardValues[typeFunc->params()[i]] = *argument.value;
                }
                continue;
            }
            if (arguments[i].type == nullptr) {
                diags_->of(SemanticDiag::TypeFunctionArguments)
                    .at(ast->load()->tokenRange())
                    .commit(
                        typeFunc->toString(),
                        "its parameters are types, and a constant ('const ...') was given");
                throw BuildAbortException();
            }
            types.push_back(arguments[i].type);
        }
        for (size_t i = arguments.size(); i < paramCount; ++i) {
            const std::string &name = typeFunc->params()[i];
            if (!typeFunc->isValueParam(i)) {
                // A type parameter is written by every use: the declaration writes no default for
                // one, so a use that leaves it out gives fewer arguments than it takes.
                diags_->of(SemanticDiag::TypeFunctionArguments)
                    .at(ast->load()->tokenRange())
                    .commit(
                        typeFunc->toString(),
                        std::format(
                            "it takes {} type argument(s) and {} were given",
                            paramCount,
                            arguments.size()));
                throw BuildAbortException();
            }
            const TypeValueParam *declared = declaredValue(i);
            if (declared == nullptr || !declared->hasDefault) {
                // A value parameter with no default is a value only the use can give.
                diags_->of(SemanticDiag::TypeFunctionNotApplicable)
                    .at(ast->load()->tokenRange())
                    .commit(
                        typeFunc->toString(),
                        "the 'constas' parameter '" + name +
                            "' is given no value and writes no default");
                throw BuildAbortException();
            }
            if (!declared->defaultValue.isBool()) {
                // A number is also what an extent in the body stands for; a bool is not a length.
                valueArguments[name] = ExtentForm::constant(declared->defaultValue.number);
            }
            guardValues[name] = declared->defaultValue;
        }
        Type *applied = nullptr;
        // A value the use does not give, because the signature it is a result type of takes it as
        // a `constas` parameter (`ShapeOf<F, const has_aux>`): the value is the call's, so the
        // application is kept with the parameter's name where the value stands
        // (`TypeValue::ofParam`) and the call computes it (GIR, `substituteTypeValues`). The other
        // values it is given are kept beside it, and a value the declaration defaults is kept as
        // the value it defaults to.
        bool waitsForParameter = false;
        for (const auto &value : values) {
            waitsForParameter = waitsForParameter || (value && value->waitsForParameter);
        }
        if (waitsForParameter) {
            std::vector<TypeValue> held;
            held.reserve(typeFunc->valueParamDefs().size());
            for (size_t i = 0; i < paramCount; ++i) {
                if (!typeFunc->isValueParam(i)) {
                    continue;
                }
                const std::optional<ValueArgument> given =
                    i < values.size() ? values[i] : std::nullopt;
                if (given && given->value) {
                    held.push_back(*given->value);
                    continue;
                }
                const auto fallback = guardValues.find(typeFunc->params()[i]);
                held.push_back(
                    fallback != guardValues.end() ? fallback->second
                                                  : TypeValue::ofParam(typeFunc->params()[i]));
            }
            applied = TypeCallType::makeTypeFunctionCall(
                const_cast<TypeFunctionType *>(typeFunc),
                types,
                held);
        } else if (
            valueArguments.empty() &&
            std::any_of(types.begin(), types.end(), hasTypeOfPlaceholder)) {
            // Applying the declaration now would put an unresolved `typeof` inside an ordinary
            // value type (a named struct, an array, a tuple, ...). Consumers of such a type quite
            // correctly use it before the graph builder's type-expression resolution: a struct
            // literal would check its fields against the placeholder. Keep the declaration and
            // its arguments as a type application instead; `resolveTypeNode` evaluates it after
            // each `typeof` has become the expression's actual type. A type application holds
            // types only, so a use that also gives values computes its type here.
            applied =
                TypeCallType::makeTypeFunctionCall(const_cast<TypeFunctionType *>(typeFunc), types);
        } else {
            // A `match type` case may choose on a value the use gives (`case f32 when wide =>
            // ...`), and the choice is decided here, where the values are known: the guard of a
            // case this module wrote is folded from its source with those values (`foldGuard`), and
            // a guard that reads anything else answers nothing, so the match waits for the build
            // that runs Camel. Choosing here and not later is what keeps the case and the
            // instance's type settled in one place (design principles 7.5).
            struct GuardAnswers {
                TypeCaseGuardEvaluator saved;
                explicit GuardAnswers(TypeCaseGuardEvaluator installed)
                    : saved(std::move(typeCaseGuardEvaluator())) {
                    typeCaseGuardEvaluator() = std::move(installed);
                }
                ~GuardAnswers() { typeCaseGuardEvaluator() = std::move(saved); }
                GuardAnswers(const GuardAnswers &)            = delete;
                GuardAnswers &operator=(const GuardAnswers &) = delete;
            };
            const GuardAnswers answers(
                [this, guardValues](
                    const std::shared_ptr<const TypeCaseGuard> &guard,
                    Type *,
                    const type_bindings_t &) -> std::optional<bool> {
                    if (guard == nullptr) {
                        return std::nullopt;
                    }
                    const auto source = guardAsts_.find(guard.get());
                    if (source == guardAsts_.end()) {
                        return std::nullopt;
                    }
                    return foldGuard(source->second, guardValues);
                });
            applied = typeFunc->apply(types, valueArguments, context_.get());
            if (applied == nullptr) {
                // A declaration without a body that a module answers with value parameters
                // (`Jvp<F, m>`) is answered only where that module is loaded. The evaluator
                // registry is the one source of that fact, and the use reports the missing module
                // here rather than a value a body cannot write.
                if (typeFunc->moduleProvided() && typeFunc->takesValueParameters() &&
                    !TypeCallType::hasValueTypeFunction(typeFunc->name())) {
                    diags_->of(SemanticDiag::TypeFunctionNotApplicable)
                        .at(ast->load()->tokenRange())
                        .commit(typeFunc->toString(), "no loaded module answers this type");
                    throw BuildAbortException();
                }
                // The body writes the value where no extent can stand for it (a computed extent
                // that would have to be rewritten, say), so the type cannot be computed.
                diags_->of(SemanticDiag::TypeFunctionNotApplicable)
                    .at(ast->load()->tokenRange())
                    .commit(
                        typeFunc->toString(),
                        "a value it is given cannot stand where its body writes it");
                throw BuildAbortException();
            }
        }
        // An argument that is still a `typeof` is not concrete yet -- to the type layer it is a
        // type variable -- and `typeof e` is a type expression that the
        // graph builder resolves where the type is used, without evaluating `e`. Reporting "not
        // applicable" here would refuse the application before anything had a chance to give the
        // `typeof` its type.
        const bool concrete = std::none_of(types.begin(), types.end(), [](Type *argument) {
            return containsTypeVar(argument);
        });
        if (!concrete && valueArguments.empty() && applied != nullptr &&
            mayYieldStaticError(applied)) {
            // The application may reach a `static error` under type variables (`Leaf<T>` in a
            // generic function's body, whose `match type` has a failing case): keep the application
            // as written until the instance binds them, so the failure is named with the
            // application the instance gives (`Leaf<bool>`) and the chain keeps the applications
            // the program wrote. A concrete application is named and reported here, where its
            // arguments are known (`visitType`).
            applied =
                TypeCallType::makeTypeFunctionCall(const_cast<TypeFunctionType *>(typeFunc), types);
        }
        if (applied != nullptr && applied->code() == StaticErrorType::typeCode()) {
            // The body gave a `static error`: the failure is the type, named with the application
            // the program wrote (`Leaf<bool>`). The chain names the applications whose evaluation
            // reached the failure, innermost first. Whether it is reported here or kept for the
            // application that selects this body is the caller's question (`visitType`). A value
            // the use gives, or a parameter it is still waiting for, is written by the one spelling
            // of an application the type layer has (`writtenApplicationText`).
            std::vector<TypeValue> written;
            for (size_t i = 0; i < paramCount; ++i) {
                if (!typeFunc->isValueParam(i)) {
                    continue;
                }
                const std::optional<ValueArgument> &given =
                    i < values.size() ? values[i] : std::nullopt;
                if (given && given->value) {
                    written.push_back(*given->value);
                } else if (given && given->form) {
                    written.push_back(TypeValue::ofParam(given->form->toString()));
                } else if (
                    const auto held = guardValues.find(typeFunc->params()[i]);
                    held != guardValues.end()) {
                    written.push_back(held->second);
                } else {
                    written.push_back(TypeValue::ofParam(typeFunc->params()[i]));
                }
            }
            applied = annotateStaticErrorApplication(
                applied,
                writtenApplicationText(typeFunc->name(), types, written));
        }
        // A pack is what `ParamsOf<F>` computes, and the `..` around it is read by the type that
        // holds it: it is reported where it is used bare, not here.
        // A `match type` whose case a guard decides is not a refusal either: the predicate is a
        // Camel function, and this phase runs none (it has no build behind it), so the match waits
        // and the graph builder settles it once the instance's type arguments are bound
        // (typevar.h `typeCaseGuardEvaluator`).
        if (!waitsForParameter && concrete && containsTypeCall(applied) &&
            !TypeCallType::isPack(applied) && !containsGuardedTypeMatch(applied) &&
            findStaticErrorType(applied) == nullptr) {
            // The arguments are concrete and the type function does not accept them.
            std::string what = applied->toString();
            std::string why  = "it is not defined for the type it is given";
            describeUnevaluatedTypeCall(applied, what, why);
            diags_->of(SemanticDiag::TypeFunctionNotApplicable)
                .at(ast->load()->tokenRange())
                .commit(what, why);
            throw BuildAbortException();
        }
        LEAVE("SpecType");
        return applied;
    }
    if (arguments.empty()) {
        LEAVE("SpecType");
        return base;
    }
    if (const CollectionType *coll = asCollectionTypeOrPrototype(base);
        coll != nullptr && !arguments.empty() && arguments.front().type != nullptr) {
        Type *keyType = arguments.front().type;
        // A stream is read where it is consumed, so it cannot be the key of a map or the
        // element of a set: this refusal answers first, before the key rules read the type for
        // anything else (design principles 5.1).
        if (keyType->code() == TypeCode::Stream) {
            diags_->of(SemanticDiag::StreamInContainer)
                .at(ast->load()->tokenRange())
                .commit(keyType->toString(), coll->isMap() ? "a map" : "a set");
            throw BuildAbortException();
        }
        // The key of a map, the element of a set (DESIGN-QUESTION(map-key-types)).
        camel::source::origin_id_t fieldOrigin = camel::source::kInvalidOriginId;
        std::string fieldLabel;
        if (std::string problem = collectionKeyProblem(keyType, &fieldOrigin, &fieldLabel);
            !problem.empty()) {
            auto diag =
                diags_->of(SemanticDiag::CollectionKeyNotAllowed).at(ast->load()->tokenRange());
            if (fieldOrigin != camel::source::kInvalidOriginId) {
                // The enum is a key for what its fields are: say where the field that is not
                // one is declared.
                diag.relatedOrigin(fieldOrigin, fieldLabel + " is declared here");
            }
            diag.commit(keyType->toString(), coll->toString(), problem);
            throw BuildAbortException();
        }
    }
    std::string error;
    // What the arguments denote is the type's answer (`Type::applyArguments`): the core array
    // type, a module type and a type that takes no arguments are all asked the same way, so a
    // type the core gains does not need a second path here.
    const Type *res = base->applyArguments(arguments, error);
    if (res == nullptr) {
        diags_->of(SemanticDiag::InvalidTypeArgument)
            .at(ast->load()->tokenRange())
            .commit(base->toString(), error.empty() ? std::string("no reason given") : error);
        throw BuildAbortException();
    }
    // A stream is read where it is consumed, so the value of a map cannot be one either
    // (design principles 5.1). The element of a set and the key of a map are refused by the key
    // rules already ('values of this type have no order'); this is the value of a map, which no
    // key rule looks at.
    if (const CollectionType *coll = asCollectionTypeOrPrototype(res); coll != nullptr) {
        if (Type *value = coll->valueType();
            value != nullptr && value->code() == TypeCode::Stream) {
            diags_->of(SemanticDiag::StreamInContainer)
                .at(ast->load()->tokenRange())
                .commit(value->toString(), "a map");
            throw BuildAbortException();
        }
    }
    LEAVE("SpecType");
    return const_cast<Type *>(res);
}

namespace {

using camel::core::type::ExtentForm;

/// `form * factor`: a constant multiple keeps the extent linear.
ExtentForm scaleExtent(const ExtentForm &form, int64_t factor) {
    if (form.isUnknown()) {
        return form;
    }
    std::vector<std::pair<std::string, int64_t>> terms;
    for (const auto &[name, coefficient] : form.terms()) {
        terms.emplace_back(name, coefficient * factor);
    }
    return ExtentForm::linear(form.constant() * factor, std::move(terms));
}

/// `a + sign * b`.
ExtentForm addExtents(const ExtentForm &a, const ExtentForm &b, int64_t sign) {
    if (a.isUnknown() || b.isUnknown()) {
        return ExtentForm::unknown();
    }
    std::vector<std::pair<std::string, int64_t>> terms = a.terms();
    for (const auto &[name, coefficient] : b.terms()) {
        terms.emplace_back(name, coefficient * sign);
    }
    return ExtentForm::linear(a.constant() + sign * b.constant(), std::move(terms));
}

/// The expression an extent stands for, so a non-linear operation can be built from linear ones.
std::shared_ptr<const camel::core::type::ExtentExpr> exprOfExtent(const ExtentForm &form) {
    using camel::core::type::ExtentExpr;
    if (form.isComputed()) {
        return form.expression();
    }
    std::shared_ptr<const ExtentExpr> sum;
    for (const auto &[name, coefficient] : form.terms()) {
        std::shared_ptr<const ExtentExpr> term = ExtentExpr::makeName(name);
        if (coefficient != 1) {
            term = ExtentExpr::make(
                ExtentExpr::Op::Mul,
                ExtentExpr::makeConstant(coefficient),
                std::move(term));
        }
        sum = sum ? ExtentExpr::make(ExtentExpr::Op::Add, std::move(sum), std::move(term))
                  : std::move(term);
    }
    if (!sum) {
        return ExtentExpr::makeConstant(form.constant());
    }
    if (form.constant() != 0) {
        sum = ExtentExpr::make(
            ExtentExpr::Op::Add,
            std::move(sum),
            ExtentExpr::makeConstant(form.constant()));
    }
    return sum;
}

/// `lhs op rhs` where the result is no linear form: an expression, folded when both sides are
/// constants.
ExtentForm
computedExtent(camel::core::type::ExtentExpr::Op op, const ExtentForm &lhs, const ExtentForm &rhs) {
    using camel::core::type::ExtentExpr;
    if (lhs.isUnknown() || rhs.isUnknown()) {
        return ExtentForm::unknown();
    }
    auto expr = ExtentExpr::make(op, exprOfExtent(lhs), exprOfExtent(rhs));
    if (lhs.isConstant() && rhs.isConstant()) {
        if (const auto value = expr->evaluate({})) {
            return ExtentForm::constant(*value);
        }
        return ExtentForm::unknown();
    }
    return ExtentForm::computed(std::move(expr));
}

} // namespace

std::shared_ptr<const std::vector<camel::core::type::ExtentForm>>
Builder::visitExtents(const AST::DimGroup &group, const AST::node_ptr_t &ast) {
    using camel::core::type::ExtentForm;
    if (group.pack == AST::DimPack::Named) {
        // A pack name lives in its own namespace: it may be reused, but it may not name a
        // dimension too (design principles 7.4).
        if (dimBindAllowed_) {
            if (dimNames_ != nullptr && dimNames_->contains(group.packName)) {
                diags_->of(SemanticDiag::DimensionNameAlreadyBound)
                    .at(ast->load()->tokenRange())
                    .commit(group.packName);
                return nullptr;
            }
            if (dimPacks_ != nullptr) {
                dimPacks_->insert(group.packName);
            }
        } else if (dimPacks_ == nullptr || !dimPacks_->contains(group.packName)) {
            diags_->of(SemanticDiag::DimensionNameNotBound)
                .at(ast->load()->tokenRange())
                .commit("..." + group.packName);
            return nullptr;
        }
    }
    auto extents = std::make_shared<std::vector<ExtentForm>>();
    extents->reserve(group.extents.size());
    for (const auto &item : group.extents) {
        if (!item) {
            extents->push_back(ExtentForm::unknown());
            continue;
        }
        extents->push_back(visitExtent(item));
    }
    if (group.extents.empty() && group.pack == AST::DimPack::None) {
        // `[]` is one unknown dimension (`T[]` = `T[?]`); only the pack makes an empty list
        // mean an open rank.
        extents->push_back(ExtentForm::unknown());
    }
    return extents;
}

camel::core::type::ExtentForm Builder::visitExtent(const AST::node_ptr_t &ast) {
    using camel::core::type::ExtentForm;
    const auto report = [&]() -> ExtentForm {
        diags_->of(SemanticDiag::InvalidExtentExpression).at(ast->load()->tokenRange()).commit();
        throw BuildAbortException();
    };
    if (ast->type() != AST::LoadType::Data) {
        return report();
    }
    const auto &load = ast->loadAs<AST::DataLoad>();
    switch (load->dataType()) {
    case AST::DataType::Literal: {
        const Literal &literal = ast->loadAs<AST::LiteralLoad>()->value();
        if (literal.type() != LiteralType::Integer) {
            return report();
        }
        const IntegerLiteral parsed = parseIntegerLiteral(literal.data());
        if (parsed.status != IntegerLiteralStatus::Ok) {
            return report();
        }
        return ExtentForm::constant(parsed.value);
    }
    case AST::DataType::ConstAs:
        // `constas` is not written in a shape; the token is a syntax error there.
        return report();
    case AST::DataType::Ref: {
        const Reference &ref = ast->loadAs<AST::RefDataLoad>()->ref();
        if (!ref.plain()) {
            diags_->of(SemanticDiag::DimensionNameNotBound)
                .at(ast->load()->tokenRange())
                .commit(ref.toString());
            throw BuildAbortException();
        }
        const std::string name = ref.ident();
        if (dimNames_ != nullptr && dimNames_->contains(name)) {
            // A use in the return type counts: the name relates the parameter that binds it to
            // the result (`f32[n] -> f32[n + 1]`).
            if (dimUses_ != nullptr) {
                ++(*dimUses_)[name];
            }
            return ExtentForm::linear({{name, 1}});
        }
        if (dimPacks_ != nullptr && dimPacks_->contains(name)) {
            // A dimension pack written where an extent stands is how many dimensions it stands for
            // -- the count `indices` walks in the value layer, spelled with the name the type
            // already gave the pack: `int[rest]` is the array of the rank `rest` reaches, and a
            // `match type` case that binds `Dims` writes `int[Dims]` (design principles 7.4).
            return ExtentForm::linear({{name, 1}});
        }
        if (constasExtentNames_.contains(name)) {
            // A `constas` parameter the type is written under is a compile-time value: a name an
            // extent may write where it is in scope (types.cn.md 5.2: the names a dimension
            // expression writes are the dimension names, the `constas` parameters and the
            // `static for` round key; the scope is where the type is written). It stays a name in
            // the extent -- an instance substitutes its value -- and it is not a dimension name:
            // it is not counted as a one-use dimension and it does not reserve a runtime name. An
            // existing dimension name or pack of the same name was answered above.
            return ExtentForm::linear({{name, 1}});
        }
        if (staticForFieldNames_.contains(name)) {
            // A `static for` over a struct or an enum walks fields (or variants): the name the
            // round binds is the field's name, not a number (types.cn.md 5.2: the round key is an
            // integer only when the walk is over a tuple or a constant sequence, and field names
            // of a struct are an error when written into a dimension).
            diags_->of(SemanticDiag::StaticFieldNameInDimension)
                .at(ast->load()->tokenRange())
                .commit(name);
            throw BuildAbortException();
        }
        if (dimBindAllowed_ && dimNames_ != nullptr) {
            // The first plain name in a parameter type binds the dimension; the ones after it
            // in the same signature write the same extent (design principles 7.4).
            dimNames_->insert(name);
            if (boundDims_ != nullptr) {
                boundDims_->insert(name);
            }
            if (dimUses_ != nullptr) {
                ++(*dimUses_)[name];
            }
            return ExtentForm::linear({{name, 1}});
        }
        diags_->of(SemanticDiag::DimensionNameNotBound)
            .at(ast->load()->tokenRange())
            .commit(ref.toString());
        throw BuildAbortException();
    }
    case AST::DataType::ReservedExpr: {
        // A call of a function in an extent: `f32[conv_out(n, k, s, p)]`. The function is run at
        // build time when every name its arguments use is bound at a call (the pure functions
        // the build-time evaluation folds); until then the extent is unknown.
        if (ast->loadAs<AST::ReservedExprLoad>()->op() != AST::ReservedDataOp::Call) {
            return report();
        }
        std::vector<std::string> names;
        for (const auto &argument : *ast->atAs<AST::RepeatedLoad>(1)) {
            const ExtentForm form = visitExtent(argument);
            if (form.isUnknown()) {
                return ExtentForm::unknown();
            }
            for (const std::string &name : form.usedNames()) {
                if (std::find(names.begin(), names.end(), name) == names.end()) {
                    names.push_back(name);
                }
            }
        }
        node_ptr_t call = visitData(ast);
        return ExtentForm::computed(
            camel::core::type::ExtentExpr::makeCall(
                std::shared_ptr<const void>(call, [](const void *) {}),
                std::move(names),
                ast->load()->geneCode()));
    }
    case AST::DataType::UnaryExpr: {
        const auto &unary = ast->loadAs<AST::UnaryExprLoad>();
        if (unary->op() != AST::UnaryDataOp::Neg) {
            return ExtentForm::unknown();
        }
        const ExtentForm inner = visitExtent(ast->at(0));
        if (inner.isComputed()) {
            return ExtentForm::computed(
                camel::core::type::ExtentExpr::make(
                    camel::core::type::ExtentExpr::Op::Neg,
                    inner.expression()));
        }
        return scaleExtent(inner, -1);
    }
    case AST::DataType::BinaryExpr: {
        const auto &binary   = ast->loadAs<AST::BinaryExprLoad>();
        const ExtentForm lhs = visitExtent(ast->at(0));
        const ExtentForm rhs = visitExtent(ast->at(1));
        using Op             = camel::core::type::ExtentExpr::Op;
        switch (binary->op()) {
        case AST::BinaryDataOp::Add:
            return lhs.isComputed() || rhs.isComputed() ? computedExtent(Op::Add, lhs, rhs)
                                                        : addExtents(lhs, rhs, 1);
        case AST::BinaryDataOp::Sub:
            return lhs.isComputed() || rhs.isComputed() ? computedExtent(Op::Sub, lhs, rhs)
                                                        : addExtents(lhs, rhs, -1);
        case AST::BinaryDataOp::Mul:
            // A constant multiple keeps the extent linear; the product of two named dimensions is
            // an expression, evaluated once its names are bound (design principles 7.4).
            if (!lhs.isComputed() && !rhs.isComputed()) {
                if (lhs.isConstant() && !rhs.isUnknown()) {
                    return scaleExtent(rhs, lhs.constant());
                }
                if (rhs.isConstant() && !lhs.isUnknown()) {
                    return scaleExtent(lhs, rhs.constant());
                }
            }
            return computedExtent(Op::Mul, lhs, rhs);
        case AST::BinaryDataOp::Div:
            return computedExtent(Op::Div, lhs, rhs);
        case AST::BinaryDataOp::Mod:
            return computedExtent(Op::Mod, lhs, rhs);
        default:
            return ExtentForm::unknown();
        }
    }
    default:
        return report();
    }
}

/*
RefType(Ref ref) ;
*/
Type *Builder::visitRefType(const AST::node_ptr_t &ast) {
    ENTER("RefType");
    // Ensure the AST node is of the expected type (Type)
    GUARD(ast->load()->type() == AST::LoadType::Type, "Expected TypeLoad type for RefType");

    // Extract the reference type load from the AST node
    auto const &typeLoad = ast->loadAs<AST::RefTypeLoad>();
    if (typeLoad->anonymous()) {
        // Anonymous `T&`: compared structurally; its content may hold no reference.
        if (ast->size() == 0) {
            diags_->of(SemanticDiag::InvalidTypeArgument)
                .at(ast->load()->tokenRange())
                .commit("&", "a reference type needs a content type: write T&");
            throw BuildAbortException();
        }
        Type *content = visitType(ast->at(0));
        if (typeHoldsReference(content)) {
            diags_->of(SemanticDiag::RefContentHoldsRef)
                .at(ast->load()->tokenRange())
                .commit(content->toString(), "it holds a reference");
            throw BuildAbortException();
        }
        LEAVE("RefType");
        return RefType::of(content);
    }
    const Reference &ref = typeLoad->ref();

    if (signatureVisit_ && !declaredTypeVars_.empty() &&
        std::find(declaredTypeVars_.begin(), declaredTypeVars_.end(), ref.ident()) !=
            declaredTypeVars_.end()) {
        writtenHeadVars_.insert(ref.ident());
    }
    Type *type = lookupType(ref, ast);
    LEAVE("RefType");
    return type;
}

bool Builder::usableNamespace(const Reference &ref) const {
    std::string written = ref.toString();
    for (size_t depth = namespacePath_.size() + 1; depth-- > 0;) {
        std::string candidate;
        for (size_t i = 0; i < depth; ++i) {
            candidate += namespacePath_[i] + "::";
        }
        if (ownNamespaces_.contains(candidate + written)) {
            return true;
        }
    }
    return module_->hasImportedPrefix(ref);
}

void Builder::rejectTypeCycle(
    const std::shared_ptr<camel::core::module::Module> &source, const Reference &remote,
    const Reference &ref, const AST::node_ptr_t &ast) {
    const auto key = std::make_pair(
        static_cast<const camel::core::module::Module *>(source.get()),
        remote.toString());
    if (context_->onReportedTypeCycle(key.first, key.second)) {
        throw BuildAbortException(); // reported where the cycle closed
    }
    const auto &inProgress = context_->typeDeclarationsInProgress();
    const auto start       = std::ranges::find(inProgress, key);
    if (start == inProgress.end()) {
        return; // not on a cycle: the name is reported as not resolved
    }
    // From the declaration that is needed again to the one that needs it, then that one again:
    // `a::A -> b::B -> a::A`.
    const auto shown = [](const std::pair<const camel::core::module::Module *, std::string> &d) {
        return d.first->name() + "::" + d.second;
    };
    std::string chain;
    for (auto it = start; it != inProgress.end(); ++it) {
        chain += shown(*it) + " -> ";
        context_->markTypeCycle(it->first, it->second);
    }
    chain += shown(key);
    diags_->of(SemanticDiag::ModuleTypeCycle)
        .at(ast->load()->tokenRange())
        .commit(ref.toString(), chain);
    throw BuildAbortException();
}

Type *Builder::lookupType(const Reference &ref, const AST::node_ptr_t &ast) {
    return lookupTypeByRows(ref, ast);
}

} // namespace camel::compile::gct