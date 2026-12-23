// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// What this file owns: the lowering of a function or lambda -- its body, the closure captures, and the generator machine a body writing `yield` becomes.

#include "builder.h"
#include <exception>
#include <set>

#include "camel/compile/gct/function_condition.h"
#include "camel/compile/semantic_recorder.h"
#include "camel/core/data/composite/array.h"
#include "camel/core/data/composite/struct.h"
#include "camel/core/data/composite/tuple.h"
#include "camel/core/module/userdef.h"
#include "camel/core/operator_names.h"
#include "camel/core/tags.h"
#include "camel/core/type/bytes.h"
#include "camel/core/type/collection.h"
#include "camel/core/type/composite/stream.h"
#include "camel/core/type/enum.h"
#include "camel/core/type/native.h"
#include "camel/core/type/other.h"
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

#define DEBUG_LEVEL -1

using namespace std;
using namespace camel::core::error;
using namespace camel::core::context;
using namespace camel::core::module;
using namespace camel::core::data;
using namespace camel::core::type;

namespace camel::compile::gct {



namespace {

} // namespace

/*
FuncData(Ref ref) : FuncType funcType, StmtBlock body ;
*/
node_ptr_t Builder::visitFuncData(const AST::node_ptr_t &ast) {
    ENTER("FuncData");
    GUARD(ast->type() == AST::LoadType::Data, "Expected DataLoad type for FuncData");
    const auto &funcData = ast->loadAs<AST::FuncDataLoad>();
    // The type variables a declaration binds are in scope in the rest of its signature and in
    // its body, and nowhere else.
    const bool isDecl = std::exchange(funcDeclPending_, false);
    struct TypeScopeGuard {
        Builder &self;
        scope_ptr_t<Reference, Type *> outer;
        std::vector<std::string> outerVars;
        std::vector<std::string> outerPacks;
        std::shared_ptr<std::unordered_map<std::string, Type *>> outerHead;
        std::unordered_set<std::string> outerWritten;
        bool outerSignatureVisit;
        std::set<std::string> outerExtentNames;
        std::set<std::string> outerFieldNames;
        ~TypeScopeGuard() {
            self.typeScope_          = outer;
            self.declaredTypeVars_   = std::move(outerVars);
            self.declaredPackVars_   = std::move(outerPacks);
            self.headTypeVarTypes_   = std::move(outerHead);
            self.writtenHeadVars_    = std::move(outerWritten);
            self.signatureVisit_     = outerSignatureVisit;
            self.constasExtentNames_  = std::move(outerExtentNames);
            self.staticForFieldNames_ = std::move(outerFieldNames);
        }
    } typeScopeGuard{
        *this,
        typeScope_,
        std::exchange(declaredTypeVars_, {}),
        std::exchange(declaredPackVars_, {}),
        std::move(headTypeVarTypes_),
        std::move(writtenHeadVars_),
        signatureVisit_,
        constasExtentNames_,
        staticForFieldNames_};
    pushScope();
    // The declaration's head names (`func first::<T>(...)`) are the occurrence of each type
    // variable in this signature; visitFuncType puts them into the scope it just pushed.
    headTypeVarTypes_ = std::make_shared<std::unordered_map<std::string, Type *>>();
    writtenHeadVars_.clear();
    // The `constas` names the enclosing declaration recorded stop at this declaration: its own
    // signature records its own, and its body gets those back when it is done
    // (`BodyDimensionScope`).
    const std::set<std::string> enclosingConstas = signatureConstasNames_;
    signatureVisit_ = true;
    declSignature_  = isDecl;
    openSignature_  = true;
    Tree::ParameterDefaults defaults;
    FunctionType *funcType =
        tt::as_ptr<FunctionType>(visitFuncType(ast->atAs<AST::FuncTypeLoad>(0), &defaults));
    // The head parameters the signature never wrote; the body may still use them (`match type
    // T`), so the warning waits until the body is built.
    const std::vector<std::string> unusedHeadVars = std::exchange(pendingUnusedHeadVars_, {});
    const auto reportUnusedHead = [&](const node_ptr_t &body, const node_ptr_t &when) {
        for (const std::string &name : unusedHeadVars) {
            if (usesTypeVar(body, name) || usesTypeVar(when, name)) {
                continue;
            }
            diags_->of(SemanticDiag::TypeVariableUnused)
                .at(ast->atAs<AST::FuncTypeLoad>(0)->load()->tokenRange())
                .commit(
                    name,
                    "the declaration declares it at its head and its signature never writes it");
        }
    };
    signatureVisit_ = false;
    // The parameters of a lambda whose type was left out (design principles 5.9), filled by GIR
    // from the function type the lambda stands in.
    const std::vector<Tree::UnwrittenParam> unwrittenParams =
        std::exchange(pendingUnwrittenParams_, {});
    // A parameter destructured as a tuple (`((a, b)) => ...`) is bound by GIR when it starts the
    // body: the parameter is one value, and the names take its elements.
    std::vector<Tree::TupleParamBinding> tupleParams;
    {
        size_t index = 0;
        for (size_t group = 0; group < 2; ++group) {
            for (const auto &paramPair :
                 *ast->atAs<AST::FuncTypeLoad>(0)->atAs<AST::RepeatedLoad>(group)) {
                const auto &paramLoad = paramPair->loadAs<AST::NamedPairLoad>();
                if (paramLoad->isTupleParam()) {
                    tupleParams.push_back({index, paramLoad->tupleNames()});
                }
                ++index;
            }
        }
    }
    // A parameter of a reserved name would stand in front of the operator of that name.
    for (size_t i = 0; i < funcType->argNamesCount(); ++i) {
        if (!validateIdent(std::string(funcType->argNameAt(i)))) {
            diags_->of(SemanticDiag::ReservedIdentifier)
                .at(ast->atAs<AST::FuncTypeLoad>(0)->load()->tokenRange())
                .commit();
            throw BuildAbortException();
        }
    }
    if (!declaredTypeVars_.empty()) {
        // A head name written in the signature but dropped by type construction (the argument of
        // a type function that does not use its parameter) is written and still cannot be bound.
        std::vector<std::string> surviving;
        collectTypeVarsWithoutPlaceholders(funcType, surviving);
        for (const std::string &name : declaredTypeVars_) {
            if (writtenHeadVars_.contains(name) &&
                std::find(surviving.begin(), surviving.end(), name) == surviving.end()) {
                diags_->of(SemanticDiag::TypeVariableNotBindable)
                    .at(ast->atAs<AST::FuncTypeLoad>(0)->load()->tokenRange())
                    .commit(
                        name,
                        funcData->ref().toString(),
                        "it is written only where type construction drops it, as the argument "
                        "of a type function that does not use it");
                throw BuildAbortException();
            }
        }
        // A variable must survive type construction in an argument or result position.
        std::vector<std::string> bindable;
        for (Type *param : funcType->withTypesSpan()) {
            collectBindableTypeVars(param, bindable);
        }
        for (Type *param : funcType->normTypesSpan()) {
            collectBindableTypeVars(param, bindable);
        }
        if (funcType->hasExitType()) {
            collectBindableTypeVars(funcType->exitType(), bindable);
        }
        for (const std::string &name : declaredTypeVars_) {
            if (std::find(bindable.begin(), bindable.end(), name) == bindable.end() &&
                writtenHeadVars_.contains(name)) {
                diags_->of(SemanticDiag::TypeVariableNotBindable)
                    .at(ast->atAs<AST::FuncTypeLoad>(0)->load()->tokenRange())
                    .commit(
                        name,
                        funcData->ref().toString(),
                        "it occurs only inside a union, or as the argument of a type function "
                        "that does not use it");
                throw BuildAbortException();
            }
        }
    }
    // The applicability condition is built in the scope of the signature: it sees the type
    // parameters declared at the head and the `with` parameters (design principles 4.4). It is
    // not evaluated here -- instantiation is where its type parameters have types -- so it is
    // kept on the FUNC, beside the type, for the graph builder.
    node_ptr_t whenNode = nullptr;
    if (funcData->when() != nullptr) {
        whenNode = visitData(funcData->when());
    }
    // A parameter whose type is a function -- written as one, or a type variable the condition
    // says is one -- holds a function value's resources in the clause (`uses f`). The marker is
    // on the parameter use itself, the one reading the type text, the comparisons and the runtime
    // all follow. `var` on such a parameter has no resource of its own to write.
    if (funcType != nullptr &&
        funcType->resources().mode == camel::core::sem::ResourceSignature::Mode::Concrete) {
        camel::core::sem::ResourceSignature written = funcType->resources();
        const std::set<std::string> required        = requiredFunctionTypeParams(whenNode);
        size_t runtimeIndex                         = 0;
        for (size_t i = 0; i < funcType->withTypesCount() + funcType->normTypesCount(); ++i) {
            const bool isWith = i < funcType->withTypesCount();
            if (isWith ? funcType->withIsConstasAt(i)
                       : funcType->normIsConstasAt(i - funcType->withTypesCount())) {
                continue;
            }
            Type *param   = isWith ? funcType->withTypeAt(i)
                                   : funcType->normTypeAt(i - funcType->withTypesCount());
            bool function = param != nullptr && param->code() == TypeCode::Function;
            if (!function && param != nullptr && param->code() == TypeCode::TypeVar) {
                const auto *variable = static_cast<const TypeVarType *>(param);
                function             = required.contains(variable->name());
            }
            if (function) {
                for (auto &use : written.params) {
                    if (use.index != runtimeIndex) {
                        continue;
                    }
                    use.kind = camel::core::sem::ResourceSignature::ParamKind::Function;
                    if (camel::core::sem::writes(use.mode)) {
                        const std::string name =
                            runtimeIndex < funcType->argNamesCount()
                                ? std::string(funcType->argNameAt(runtimeIndex))
                                : std::format("#{}", runtimeIndex);
                        diags_->of(SemanticDiag::FunctionInUsesWritable)
                            .at(ast->atAs<AST::FuncTypeLoad>(0)->load()->tokenRange())
                            .commit(name);
                        throw BuildAbortException();
                    }
                }
            }
            ++runtimeIndex;
        }
        funcType = funcType->withResources(written);
    }
    node_ptr_t typeNode = tree_->makeType(funcType);
    // A declaration without a body declares an operator of a C++ module (design principles 6.4):
    // it has a signature and nothing to build, so the FUNC carries its type alone and is marked
    // as a declaration. The graph builder turns it into an operator group instead of a graph
    // (step 1) -- unless its condition is the pass applicability, in which case it
    // declares a pass and the pipeline reads it (design principles 9.3).
    const bool nativeDeclaration = ast->size() < 2;
    // A pack among the `with` parameters is allowed on a declaration with a body as on one without.
    // The pack rule is the one the ordinary parameters follow
    // (design principles 4.4, 5.6). Its binding of the call's `with` arguments, and what the body
    // may do with it, are built where the body is; here the signature keeps it as the `void` slot
    // `addWithRest` writes, which a call never passes a value for.
    // A `.cml` found beside a `.cmo` of the same name is that C++ module's *declaration*
    // module, in which the C++ operators are declared; it may also hold Camel definitions.
    // One module is the pair: declarations and Camel definitions in the `.cml`, the
    // native kernels they name in the `.cmo` (design principles 10.4).
    if (nativeDeclaration) {
        if (!funcType->hasExitType()) {
            diags_->of(SemanticDiag::NativeDeclarationIncomplete)
                .at(ast->atAs<AST::FuncTypeLoad>(0)->load()->tokenRange())
                .commit(funcData->ref().toString());
            throw BuildAbortException();
        }
        node_ptr_t funcNode = tree_->makeFunc(funcData->ref().toString());
        funcNode->setNativeDeclaration();
        tree_->setHeadTypeParams(
            funcNode,
            ast->atAs<AST::FuncTypeLoad>(0)->loadAs<AST::FuncTypeLoad>()->typeParamNames());
        if (whenNode != nullptr) {
            tree_->setWhen(funcNode, {whenNode, funcData->whenText(), whenNode->origin()});
        }
        reportUnusedHead(nullptr, whenNode);
        if (!defaults.empty()) {
            tree_->setParameterDefaults(funcNode, defaults);
        }
        *funcNode << typeNode;
        setOriginFromAst(
            context_,
            typeNode,
            ast,
            camel::source::OriginKind::GctNode,
            "gct.func.type");
        setOriginFromAst(context_, funcNode, ast, camel::source::OriginKind::GctNode, "gct.func");
        registerGctSemantic(
            context_,
            funcNode,
            ast,
            {
                semanticPart(
                    camel::source::SemanticRole::FuncName,
                    findSemanticOrigin(
                        astSemantic(context_, ast),
                        camel::source::SemanticRole::FuncName),
                    -1,
                    funcData->ref().toString()),
                semanticPart(
                    camel::source::SemanticRole::ReturnType,
                    nodeOrigin(typeNode),
                    -1,
                    "type"),
            },
            {nodeOrigin(typeNode)});
        LEAVE("FuncData");
        return funcNode;
    }
    // The dimension names the signature's parameter types bound are in scope in the body: a type
    // the body writes (`let out: f32[n] = ...`) names the extent those parameters bound, exactly
    // as the return type does (design principles 5.4). They are this signature's names and
    // nothing else: a name bound in another declaration is not visible here, and a nested
    // declaration or a nested function type pushes a scope of its own, so these are not visible
    // inside it either.
    const std::shared_ptr<std::set<std::string>> enclosingNames = dimNames_;
    // A `constas` parameter of this signature is a value the body names: a type the body writes
    // that applies a type function to it (`Bag<T, const n>`) is read the way the return type is,
    // with the name standing for the value a call gives.
    const std::set<std::string> bodyConstas = signatureConstasNames_;
    struct BodyDimensionScope {
        Builder &self;
        std::shared_ptr<std::set<std::string>> outerNames;
        std::shared_ptr<std::set<std::string>> outerPacks;
        std::set<std::string> outerConstas;
        bool outerBindAllowed;
        ~BodyDimensionScope() {
            self.dimNames_              = std::move(outerNames);
            self.dimPacks_              = std::move(outerPacks);
            self.signatureConstasNames_ = std::move(outerConstas);
            self.dimBindAllowed_        = outerBindAllowed;
        }
    } bodyDimensionScope{
        *this,
        std::exchange(dimNames_, std::make_shared<std::set<std::string>>()),
        std::exchange(dimPacks_, std::make_shared<std::set<std::string>>()),
        enclosingConstas,
        std::exchange(dimBindAllowed_, false)};
    // The body names this signature's `constas` parameters the way the return type does; the
    // enclosing declaration's names come back when the body is done (`BodyDimensionScope`).
    signatureConstasNames_ = bodyConstas;
    for (const bool declared : {false, true}) {
        const std::span<Type *const> params =
            declared ? funcType->withTypesSpan() : funcType->normTypesSpan();
        for (Type *param : params) {
            if (param == nullptr) {
                continue;
            }
            // The names the parameter type writes are the ones it bound: a shape naming a
            // dimension, and the name of a pack (`f32[n, ..rest]`). A name the enclosing
            // signature already had is not this one's: a lambda nested in a body names it from
            // the outside, and its own body does not inherit it.
            std::vector<ExtentForm> forms;
            if (param->extentForms(forms)) {
                for (const ExtentForm &form : forms) {
                    for (const std::string &name : form.usedNames()) {
                        if (enclosingNames == nullptr || !enclosingNames->contains(name)) {
                            dimNames_->insert(name);
                        }
                    }
                }
            }
            if (!param->packName().empty()) {
                dimPacks_->insert(std::string(param->packName()));
            }
        }
    }
    // A dimension name lives only in types: it may not be the name of a runtime parameter of the
    // same signature (design principles 5.4; types.cn.md 5.2). The names bound above are the
    // signature's own; the parameters of the declaration are its runtime names. `constas` is a
    // compile-time value, not a runtime variable, so it is not one of these.
    if (dimNames_ != nullptr && !dimNames_->empty()) {
        for (size_t group = 0; group < 2; ++group) {
            for (const auto &paramPair :
                 *ast->atAs<AST::FuncTypeLoad>(0)->atAs<AST::RepeatedLoad>(group)) {
                const auto &paramLoad = paramPair->loadAs<AST::NamedPairLoad>();
                if (paramLoad->isConstas()) {
                    continue;
                }
                const std::string name = paramLoad->getRef().ident();
                const auto report      = [&](const std::string &runtimeName) {
                    if (!dimNames_->contains(runtimeName)) {
                        return;
                    }
                    diags_->of(SemanticDiag::DimensionNameIsVariable)
                        .at(paramPair->load()->tokenRange())
                        .commit(runtimeName);
                    throw BuildAbortException();
                };
                report(name);
                for (const std::string &tupleName : paramLoad->tupleNames()) {
                    report(tupleName);
                }
            }
        }
    }
    // The body of a function or lambda is a body of its own: its value is the function's
    // result, and its exits are the function's, wherever the function is written.
    const ValueUseScope valueUseScope(*this);
    valueUse_                      = {};
    const AST::node_ptr_t &bodyAst = ast->atAs<AST::StmtBlockLoad>(1);
    // The result this body's `return`s hand their values to (visitValueExpecting): a block-headed
    // value written in a `return` takes the declared result as its own type (design
    // `graph-editing` 2, 15.1). Saved and restored around the body so a function written inside
    // this one does not inherit it.
    returnTypes_.push_back(funcType->exitType());
    // The nodes the body makes, so that once the function node exists the functions written
    // directly in it can be told whose body they are written in
    // (`Tree::setEnclosingFunctionOfBody`): the body is built before its function node.
    const Tree::NodeId bodyBegin = static_cast<Tree::NodeId>(tree_->nodeCount());
    node_ptr_t stmtsNode = visitStmtBlock(bodyAst);
    returnTypes_.pop_back();
    reportUnusedHead(stmtsNode, whenNode);
    node_ptr_t funcNode = tree_->makeFunc(funcData->ref().toString());
    tree_->setHeadTypeParams(
        funcNode,
        ast->atAs<AST::FuncTypeLoad>(0)->loadAs<AST::FuncTypeLoad>()->typeParamNames());
    *funcNode << typeNode << stmtsNode;
    if (whenNode != nullptr) {
        tree_->setWhen(funcNode, {whenNode, funcData->whenText(), whenNode->origin()});
    }
    if (!defaults.empty()) {
        tree_->setParameterDefaults(funcNode, defaults);
    }
    if (!unwrittenParams.empty()) {
        tree_->setUnwrittenParams(funcNode, unwrittenParams);
    }
    if (!tupleParams.empty()) {
        tree_->setTupleParams(funcNode, tupleParams);
    }
    setOriginFromAst(context_, typeNode, ast, camel::source::OriginKind::GctNode, "gct.func.type");
    setOriginFromAst(context_, funcNode, ast, camel::source::OriginKind::GctNode, "gct.func");
    tree_->setEnclosingFunctionOfBody(bodyBegin, funcNode);
    registerGctSemantic(
        context_,
        funcNode,
        ast,
        {
            semanticPart(
                camel::source::SemanticRole::FuncName,
                findSemanticOrigin(
                    astSemantic(context_, ast),
                    camel::source::SemanticRole::FuncName),
                -1,
                funcData->ref().toString()),
            semanticPart(camel::source::SemanticRole::ReturnType, nodeOrigin(typeNode), -1, "type"),
            semanticPart(
                camel::source::SemanticRole::ValueProducer,
                nodeOrigin(stmtsNode),
                -1,
                "body"),
        },
        {nodeOrigin(typeNode), nodeOrigin(stmtsNode)});
    LEAVE("FuncData");
    return funcNode;
}

namespace {

/// The reference `node` makes to the name `name`, or null where it makes none, reported on the
/// name itself: the error stands on the name and not on the statement around it.
AST::node_ptr_t nameUseIn(const AST::node_ptr_t &node, const std::string &name) {
    if (node == nullptr) {
        return nullptr;
    }
    if (node->type() == AST::LoadType::Stmt) {
        const auto &load = node->loadAs<AST::StmtLoad>();
        if (load->stmtType() == AST::StmtType::Func) {
            return nullptr;
        }
        if (load->stmtType() == AST::StmtType::Data) {
            bool declares = false;
            for (const Reference &ref : node->loadAs<AST::DataDeclLoad>()->refs()) {
                if (ref.toString() == name) {
                    declares = true;
                }
            }
            if (declares) {
                for (size_t i = 1; i < node->size(); ++i) {
                    if (AST::node_ptr_t use = nameUseIn(node->at(i), name); use != nullptr) {
                        return use;
                    }
                }
                return nullptr;
            }
        }
    }
    if (node->type() == AST::LoadType::Data) {
        const auto &load = node->loadAs<AST::DataLoad>();
        if (load->dataType() == AST::DataType::Ref &&
            node->loadAs<AST::RefDataLoad>()->ref().toString() == name) {
            return node;
        }
        if (load->dataType() == AST::DataType::Func) {
            return nullptr;
        }
    }
    for (size_t i = 0; i < node->size(); ++i) {
        if (AST::node_ptr_t use = nameUseIn(node->at(i), name); use != nullptr) {
            return use;
        }
    }
    return nullptr;
}

} // namespace

} // namespace camel::compile::gct
