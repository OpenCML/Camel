// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>

#include "camel/common/scope.h"
#include "camel/compile/expression_depth.h"
#include "camel/compile/gct.h"
#include "camel/compile/rule_match_table.h"
#include "camel/core/context/context_fwd.h"
#include "camel/core/error/abort.h"
#include "camel/core/error/diagnostics.h"
#include "camel/core/module/module.h"
#include "camel/core/resource_semantics.h"
#include "camel/core/type/composite/stream.h"
#include "camel/core/type/enum.h"
#include "camel/core/type/typecall.h"
#include "camel/parse/ast.h"
#include "name_resolver.h"

namespace camel::compile::gct {

using FunctionType   = camel::core::type::FunctionType;
using StreamType     = camel::core::type::StreamType;
using void_ptr_t     = void *;
using TypeValueParam = camel::core::type::TypeValueParam;
// The resource model a function type publishes (docs/design/evaluation/resources.cn.md 4).
namespace sem = camel::core::sem;

class Builder {
  public:
    Builder(
        const camel::core::context::context_ptr_t &context,
        const camel::core::module::module_ptr_t &module);
    virtual ~Builder() = default;

    /// The tree of the module whose AST is `node`. Null when the module could not be lowered
    /// at all; errors that leave a tree behind are in `diags`.
    std::unique_ptr<Tree> build(AST::node_ptr_t node, camel::core::error::diagnostics_ptr_t diags) {
        idIndex_         = 0;
        expressionDepth_ = 0;
        pendingNames_.clear();
        sliceBuild_ = false;
        diags_      = diags;
        tree_       = std::make_unique<Tree>();
        initInnerTypes();
        try {
            tree_->setRoot(visitModule(node));
            buildRuleMatchTypes(node);
        } catch (camel::core::error::Diagnostic &d) {
            diags_->add(std::move(d));
            tree_.reset();
        }
        return std::move(tree_);
    }

    /// The tree of a module whose declarations a cache read rebuilt without a source parse: one
    /// module AST per declaration row (`slices`, in the order their rows stand in the source),
    /// lowered into one tree. Each slice is the module of its own AST -- no imports, no export
    /// list -- and `exports` is the module's exported names in source order, put on the root as
    /// the export list. The tags and resources of all slices are registered before any other
    /// declaration, the types next, and the rest in slice order; the root holds the declarations
    /// in slice order. Null when the module could not be lowered at all; errors that leave a
    /// tree behind are in `diags`.
    std::unique_ptr<Tree> buildSlices(
        const std::vector<AST::node_ptr_t> &slices, const std::vector<std::string> &exports,
        camel::core::error::diagnostics_ptr_t diags);
    /// The same slices lowered into the tree of a module that already has one: the declarations a
    /// cache read left to the unit's text are added to the tree the unit was declared with, and
    /// the root they make replaces the one the unit's earlier (empty or partial) declaration
    /// left. The nodes are made by `tree` itself -- the unit's own tree owns them -- and the tree
    /// is left as it was when the lowering fails. True when a root was set.
    bool buildSlicesInto(
        Tree &tree, const std::vector<AST::node_ptr_t> &slices,
        const std::vector<std::string> &exports, camel::core::error::diagnostics_ptr_t diags);
    /// The names the module exports, when the AST being built is the declaration a cache read
    /// rebuilt from the declaration rows: the export list is a statement of the source text, which
    /// such a build does not parse, and the rows name what the module exports. `visitModule` reads
    /// its own export list as always and adds these to it; the list is consumed by the next build.
    void presetExports(std::vector<std::string> names) { presetExports_ = std::move(names); }

  private:
    /// The lowering `buildSlices` and `buildSlicesInto` share: into `into` when it is not null
    /// (the caller keeps the tree, and it is released back to the caller in every outcome),
    /// otherwise into a fresh tree handed back through `built`.
    bool buildSlicesCore(
        const std::vector<AST::node_ptr_t> &slices, const std::vector<std::string> &exports,
        camel::core::error::diagnostics_ptr_t diags, Tree *into, std::unique_ptr<Tree> &built);
    // The tree being built: every node of the module is made by it.
    std::unique_ptr<Tree> tree_;
    size_t idIndex_ = 0;
    // The name a decorator's target is bound to while the decorator is applied. It never comes
    // from source: a type name the language can write has no `$`.
    size_t decoratorTargetIndex_ = 0;
    scope_ptr_t<Reference, Type *> typeScope_;
    // Type names whose declaration (or whose import) failed: a use of one is a consequence of
    // that error and is not reported as an unresolved type of its own. When an import of a
    // whole module failed, which names it would have brought is unknown, and no unresolved
    // type is reported at all.
    std::unordered_set<std::string> poisonedTypes_;
    bool wholeImportFailed_ = false;
    // Namespaces (design principles 14.2). The namespace path of the top-level declaration
    // being lowered (`A::B` for `A::B::f`): a type name written in it is looked up there, then
    // in the enclosing namespaces, then at the top level. The `using namespace` in force, one
    // frame per block (the module's, a namespace block's, a block of a function body). The
    // namespaces the module declares (prefixes of its qualified names).
    std::vector<std::string> namespacePath_;
    std::vector<std::vector<Reference>> usingFrames_;
    // The exported names a declaration read from the cache brings, when its AST is not the source
    // text's (presetExports); empty for a build over the source.
    std::vector<std::string> presetExports_;
    /// Whether the block being lowered is written inside an `atomic` block: a second `atomic`
    /// there is refused (docs/design/evaluation/concurrency.cn.md 4).
    bool insideAtomic_ = false;
    /// Whether the module being lowered is one built from declaration-row slices (buildSlices):
    /// the core tags' parameter types are resolved once, after all of its type declarations,
    /// rather than after the types of each slice.
    bool sliceBuild_ = false;
    std::unordered_set<std::string> ownNamespaces_;
    // The type a name written in a type position stands for, by the one rule of precedence:
    // the module's types (from the innermost namespace out; the module's own name may qualify
    // them), then imported by name, then through a `using namespace`, then built in. Reports
    // and throws when there is none, or when two `using` give different types (AmbiguousName).
    Type *lookupType(const Reference &ref, const AST::node_ptr_t &ast);
    /// The rows `lookupType` reads, in `name_resolver.cpp`: the one place a type name is resolved
    /// and recorded. `lookupType` is the entry the rest of the type builder calls.
    Type *lookupTypeByRows(const Reference &ref, const AST::node_ptr_t &ast);
    /// `ref`, written at `ast`, names the type `remote` of the module `source`, which is
    /// not declared yet. When that declaration is in progress further up, the types form a
    /// cycle across modules: reported with the cycle (ModuleTypeCycle; design principles 14.1).
    /// When it is on a cycle reported already, the failure follows from that report and is not
    /// reported again. Either way BuildAbortException; otherwise nothing happens.
    void rejectTypeCycle(
        const std::shared_ptr<camel::core::module::Module> &source, const Reference &remote,
        const Reference &ref, const AST::node_ptr_t &ast);
    // Whether `ref` names a namespace a `using namespace` can open: one of the module (also
    // relative to the namespace being lowered) or one bound by an import.
    bool usableNamespace(const Reference &ref) const;
    // The names the module exports (visitModule), and the modules its imports bound, with the
    // import that bound each (compileImportedModules).
    std::unordered_set<std::string> exportedRefs_;
    // The DECL node of the type declaration whose right-hand side is being lowered: the tags
    // written on the fields of the struct it writes belong to that declaration (visitTypeDecl,
    // visitStructType). Null outside a type declaration.
    node_ptr_t fieldTagOwner_ = nullptr;
    std::vector<std::pair<AST::node_ptr_t, camel::core::module::module_ptr_t>> importedModules_;
    // The modules whose exports a headed block's body reads by bare name (graph-editing design
    // 15.1: a handle type comes from the block's head and from nowhere else). One entry per block
    // being built, so the names are readable inside that body and not outside it.
    std::vector<camel::core::module::module_ptr_t> blockHeadModules_;
    // Compiles the imported modules written in Camel as far as their declarations; one in
    // error is reported at its import (ImportedModuleHasErrors).
    void compileImportedModules();

    camel::core::context::context_ptr_t context_;
    camel::core::module::module_ptr_t module_;
    camel::core::error::diagnostics_ptr_t diags_;
    /// True while a tag parameter's type is resolved for its declaration rather than for a type
    /// expression the program wrote: the ordinary resolver's diagnostics and semantic records are
    /// not the declaration's to report (the tag's readers report an unusable parameter).
    bool resolvingTagParamType_ = false;
    /// How many Data expressions are being read on the way to the one at hand: the count
    /// `visitData` refuses at `camel::compile::kMaxExpressionNestingDepth`.
    size_t expressionDepth_ = 0;

    void initInnerTypes();

    std::pair<node_ptr_t, data_ptr_t>
    makeRefData(const node_ptr_t &expr, std::optional<size_t> slot = std::nullopt);
    // The elements of a literal that are plain names and have not been hoisted: they are read
    // where the literal is built, which is after every element hoisted before it. When a computed
    // element is hoisted after them, they are hoisted first (`pendingNames_`), so the uses of one
    // variable in a literal happen from left to right, like the arguments of a call. Keyed by the
    // block the literal hoists into, which the entry keeps alive; `slot` is the element's place
    // in the literal's data, which the hoisted name is recorded with.
    struct PendingName {
        std::shared_ptr<camel::core::data::RefData> data;
        node_ptr_t expr;
        size_t slot = 0;
    };
    std::vector<std::pair<node_ptr_t, std::vector<PendingName>>> pendingNames_;
    // Materializes the plain-name elements recorded on `execNode` before it. True when it made a
    // binding, so the caller's literal belongs after them.
    bool flushPendingNames(const node_ptr_t &execNode);
    std::pair<data_ptr_t, bool> extractData(
        const node_ptr_t &node, node_ptr_t &execNode, std::optional<size_t> slot = std::nullopt);
    std::pair<data_ptr_t, bool> extractData(
        const node_ptr_t &node, node_ptr_t &execNode, bool &dangling,
        std::optional<size_t> slot = std::nullopt);
    // The literal's operand scope: `literal` is the last child of `execNode`, after the elements
    // hoisted into it. The construction tree keeps the literal beside the scope, so the type
    // checker reads which literals a scope holds instead of looking for one among the children.
    node_ptr_t attachLiteralOperands(const node_ptr_t &execNode, const node_ptr_t &literal);

    // Type variables and type functions (design principles 7.6; camel/core/type/typevar.h).
    // A generic declaration declares its type parameters at its head (`func first::<T>(...)`);
    // the builder puts them in scope before it visits a parameter type, so one of them wins over
    // a type of the same name (design principles 7.5), and records them in declaredTypeVars_ so
    // the signature can be checked. A type function may only appear as the base of `Name<...>`
    // (typeFunctionBase_).
    node_ptr_t makeExec(bool synced = false, bool operands = false);

    bool funcDeclPending_ = false;
    bool declSignature_   = false;
    // The function type visited next is the signature of a function being defined (a
    // FuncData): it is built open (camel/core/type/composite/func.h), so that the graph
    // builder can set the result type the body decides when none is written. Every other
    // function type is interned.
    bool openSignature_    = false;
    bool typeFunctionBase_ = false;
    // The type visited next is a type argument of an application: a type function name there is
    // the function itself, the higher-order type the design allows (`MapLeaves<RowsOf, Params>`,
    // design principles 7.6).
    bool typeFunctionArgument_ = false;
    // How many type expressions being lowered are bodies whose evaluation waits for an application
    // (a type function's body, a `match type` case's result): a `static error` reached inside one
    // is kept as the type it is and reported where the application that selects it is written
    // (reference/types.cn.md 8.3).
    size_t staticErrorDeferral_ = 0;
    /// Keeps `staticErrorDeferral_` raised for as long as it lives.
    struct StaticErrorDeferralScope {
        explicit StaticErrorDeferralScope(Builder &builder) : builder_(builder) {
            ++builder_.staticErrorDeferral_;
        }
        ~StaticErrorDeferralScope() { --builder_.staticErrorDeferral_; }
        StaticErrorDeferralScope(const StaticErrorDeferralScope &)            = delete;
        StaticErrorDeferralScope &operator=(const StaticErrorDeferralScope &) = delete;

      private:
        Builder &builder_;
    };
    std::vector<std::string> declaredTypeVars_;
    // The head parameters of the declaration being visited that were written with `..`: they are
    // packs, not one type each (`func zip::<..A>`, design principles 7.6). A pack has no
    // occurrence of its own in the signature: it is written only in a `..` expansion, and GCT
    // works the name of that expansion out from the one pack variable its body names.
    std::vector<std::string> declaredPackVars_;

    // The head names written somewhere in the signature being visited. A name declared at the
    // head but written nowhere is 'unused'; one written only where type construction drops it
    // (the argument of a type function that does not use it) is 'not bindable'.
    std::unordered_set<std::string> writtenHeadVars_;
    bool signatureVisit_ = false;

    // The type variables the declaration being visited declares at its head, and the occurrence
    // in scope for each (inserted into the signature's type scope). A use of one in the signature
    // is a binding occurrence: any argument position of that type can fill it, and the first one
    // that does fixes it (camel/core/type/typevar.h, bindTypeVars). The map is per declaration so
    // that a name of an enclosing declaration stays a plain use.
    std::shared_ptr<std::unordered_map<std::string, Type *>> headTypeVarTypes_;

    // The lambda parameters whose type was left out, collected while the signature of the
    // function being defined is visited and given to its FUNC node (Tree::setUnwrittenParams).
    // Only the signature of a FuncData (openSignature_) may leave one out; the flag is taken
    // by visitFuncData right after the signature.
    std::vector<Tree::UnwrittenParam> pendingUnwrittenParams_;
    // A literal being built as an element of another array literal. Its bracket length is the
    // level's, not a type of its own: an unannotated nested literal is `T[][]`, whose rows can
    // differ, so only the literal that is not an element of another one states its length
    // (design principles 7.4: `[[1.0, 2.0], [3.0, 4.0]]` is `f32[][]`).
    bool arrayLiteralElement_ = false;
    // Head type parameters the signature never wrote, held until the body is built: a body that
    // uses the name (`match type T`) makes it a used parameter, not an unused one.
    std::vector<std::string> pendingUnusedHeadVars_;

    // The declared result of each function or lambda whose body is being built, innermost last:
    // the type a `return` in that body hands its value to (currentReturnType). Empty for a
    // function whose result the declaration did not write.
    std::vector<Type *> returnTypes_;

    // Named dimensions of type extents (design principles 7.4): a name denotes an extent, not a
    // type. A name is bound the first time it is written in the parameter types of the function
    // declaration being visited; later occurrences in the same signature use it, and the return
    // type and the body may use the names the parameters bound. `dimNames_` holds the names the
    // signature binds (empty outside a signature, and in the body of a nested declaration);
    // `boundDims_` holds the names already visited, so a second plain name binds as a reference,
    // not a new dimension. `dimUses_` counts the occurrences in the parameter types so a name
    // used only once can be suggested as `?`. `dimBindAllowed_` is true only while the parameter
    // types are visited, so a name in a return type or in a body that no parameter bound, or one
    // inside a nested function type, is reported as unbound.
    std::shared_ptr<std::set<std::string>> dimNames_;
    std::shared_ptr<std::set<std::string>> boundDims_;
    std::shared_ptr<std::set<std::string>> dimPacks_;
    std::shared_ptr<std::map<std::string, size_t>> dimUses_;
    bool dimBindAllowed_ = false;
    // The `constas` parameters of the signature being visited, beside the dimension names they
    // are recorded with: a value written as one of their names in the signature's own result type
    // is a value only the call knows, so a type function applied to it waits for the call
    // (visitSpecType, `TypeValue::ofParam`). Only a bool parameter is read this way, because a
    // number can stand as an extent where the type writes it. Empty outside a signature.
    std::set<std::string> signatureConstasNames_;
    // The value parameters of the declaration whose signature is being visited (the ordinary and
    // `with` parameters alike). A type function that reads a compile-time value (`Match<rules>`)
    // names one of them in the signature; a name outside this set is a local variable or a rule,
    // never a value the call will bind. Nested function types keep the enclosing declaration's
    // names, because a callback's parameter type may name a value of the function it is passed to.
    std::set<std::string> signatureValueParamNames_;
    // The compile-time names a type written here may use as an extent besides the dimension names
    // `dimNames_` holds: the `constas` parameters of the declarations around the type and the
    // round key of a `static for` that walks a tuple or a constant sequence (types.cn.md 5.2: a
    // dimension expression names the dimension names, the `constas` parameters and the integer
    // round key of a `static for`). They are values, not dimension names: a declaration's own
    // runtime parameter shadows an enclosing name (erased for its signature and body), the names
    // are never suggested as `?` uses, and the reservation rule of `dimNames_` does not read them.
    // A name in the set stays a name in the extent, and an instance's value is substituted for it.
    std::set<std::string> constasExtentNames_;
    // The names a `fields` walk over a struct or an enum binds to the field (or variant) name: such
    // a round key is a name, not a number, so a dimension expression inside the body may not write
    // it (types.cn.md 5.2). Scoped like `constasExtentNames_`; a runtime parameter of the same name
    // in a nested declaration shadows it.
    std::set<std::string> staticForFieldNames_;

    // Where the value of what is being lowered goes, as far as the warning
    // ExitInUnusedBranch needs it. A `return` in a branch arm ends the arm and
    // gives the value of the `if` / `match` (an arm is a graph of its own); when nothing
    // takes that value the statement has no effect at all, and the program most likely
    // meant to leave the function.
    struct ValueUse {
        // The `if` / `match` about to be lowered that is a statement whose value nothing
        // takes (not the last statement of its block, or the last one of a block whose own
        // value nothing takes).
        const AST::Node *unusedCtrl = nullptr;
        // The expression of the expression statement about to be lowered (an `if` without
        // `else` is allowed there only).
        const AST::Node *stmtExpr = nullptr;
        // Set for the block about to be lowered: nothing takes its value.
        bool blockUnused = false;
        // The unused `if` / `match` whose arm is being lowered: exits written here are its.
        AST::node_ptr_t unusedArmOf = nullptr;
    };
    ValueUse valueUse_;
    // Restores valueUse_ when a construct with bodies of its own is left, also by an error.
    struct ValueUseScope {
        Builder &self;
        ValueUse saved;
        explicit ValueUseScope(Builder &b) : self(b), saved(b.valueUse_) {}
        ~ValueUseScope() { self.valueUse_ = saved; }
    };
    std::set<std::pair<size_t, size_t>> reportedExits_;
    // The next block lowered is an arm of `ctrl`, whose value is unused or not.
    void enterArmOf(const AST::node_ptr_t &ctrl, bool valueUnused);
    void reportExitInUnusedArm(const AST::node_ptr_t &exit);

    void pushScope() { typeScope_ = std::make_shared<Scope<Reference, Type *>>(typeScope_); }
    void popScope() { typeScope_ = typeScope_->outer(); } // TODO: Shall we free the scope?

    // ast/base.h
    node_ptr_t visitModule(const AST::node_ptr_t &ast);
    void_ptr_t visitImport(const AST::node_ptr_t &ast);
    node_ptr_t visitExport(const AST::node_ptr_t &ast);

    // ast/stmt.h
    node_ptr_t visitStmt(const AST::node_ptr_t &ast);
    node_ptr_t visitDataDecl(const AST::node_ptr_t &ast);
    node_ptr_t visitFuncDecl(const AST::node_ptr_t &ast);
    /// A `tag` declaration (design principles 9.2): the tag is registered here, before the types
    /// are declared, and lowers to no node.
    void visitTagDecl(const AST::node_ptr_t &ast);
    /// Resolves the parameter types of one tag declaration once, with the ordinary type resolver,
    /// and stores the results on the module that declares the tag. Runs when the declaration is
    /// lowered, after the module's types and imports exist; an unresolved type is recorded as
    /// Unresolved, not reported at the declaration.
    void resolveTagParamTypes(const AST::node_ptr_t &ast);
    /// Resolves the parameter types of the core tags once, while this build is building the
    /// prelude, and stores them on the context. A context without a prelude stores none.
    void resolveCoreTagParamTypes();
    /// One parameter type of a tag: resolved silently by the ordinary type resolver in the scope
    /// of the tag's type parameters. Never reports at the declaration.
    camel::core::tag::ParamType resolveTagParamType(
        const AST::node_ptr_t &typeNode, const std::vector<std::string> &typeParams,
        const std::vector<std::string> &functionTypeParams);
    /// A `resource` declaration (docs/design/evaluation/resources.cn.md 1): the resource is
    /// registered in the module before any declaration is lowered, and lowers to no node.
    node_ptr_t visitResourceDecl(const AST::node_ptr_t &ast);
    /// The declaration each registered resource was written at, for the diagnostics of
    /// checkResourceGroups.
    std::map<std::string, AST::node_ptr_t> resourceDecls_;
    /// Checks the members of every group the module declares: a member that is neither a
    /// parameter nor a resource (UnknownResource) and a group that contains itself
    /// (ResourceGroupCycle) are reported here, before a clause expands one.
    void checkResourceGroups();
    /// One resource a clause names, expanded: the key it is stored under, and whether it is
    /// external (design principles 3.3: state something outside the program also reads and
    /// writes, so a clause that names it writes it).
    struct AmbientEntry {
        std::string key;
        bool external = false;
        /// What the resource's declaration says about it (design principles 3.3, the resource
        /// effect system): the words a `resource` declaration wrote, empty for a resource no
        /// declaration names. A clause naming this resource keeps the record, so the signature it
        /// publishes and the C++ entry that registers the resource are compared as one record
        /// (builder_modules.cpp#resourceIdentities).
        sem::ResourceModifiers modifiers;
    };
    /// The resources a function type's `uses`/`pure` clause publishes
    /// (docs/design/evaluation/resources.cn.md 4), in the numbering of `built`: parameters by class
    /// (a handle type a Handle, a `var` a Variable, any other an Object), ambient resources (a
    /// group expanded), or nothing for `pure`. Generic when the type writes no clause.
    /// `declaration` marks the signature of a function declaration: its clause names the
    /// declaration's parameters, while a function type is a type and may name a type parameter in
    /// scope
    /// (`uses F`, docs/reference/evaluation.cn.md 6.6).
    sem::ResourceSignature resourceSignatureOf(
        const AST::node_ptr_t &funcTypeAst, const FunctionType *built, bool declaration = false);
    /// The resources a stream type's `uses`/`pure` clause publishes (`T.. uses fs`): ambient
    /// resources, expanded groups, or nothing for `pure`. Generic when the type writes no clause.
    sem::ResourceSignature
    streamResourceSignatureOf(const AST::node_ptr_t &streamTypeAst, const StreamType *built);
    /// The ambient resources a name stands for, as written: a standard resource, one the module
    /// declares, one it imports, or a group of them (expanded). False when the name is none of
    /// those; `where` locates the diagnostic (UnknownResource, ResourceGroupCycle).
    bool resolveAmbientResource(
        const camel::core::module::module_ptr_t &in, const Reference &name,
        std::vector<AmbientEntry> &out, std::vector<std::string> &active, std::string *failed,
        const AST::node_ptr_t &where);
    /// The tag uses written before `ast`, lowered: the `RepeatedLoad("TagUse")` child of a
    /// function, type or block declaration, plus the `RepeatedLoad("InheritedTagUse")` child
    /// tags inherited from enclosing namespace blocks carry.
    std::vector<GCT::TagUse> tagUsesOf(const AST::node_ptr_t &ast);
    /// One tag use node lowered: its name, arguments and origin.
    GCT::TagUse tagUseOf(const AST::node_ptr_t &useAst);
    /// Attaches the tag uses of `ast` (if it has any) to the node they are written on.
    void attachTagUses(const GCT::node_ptr_t &gct, const AST::node_ptr_t &ast);
    /// Registers the namespace-tag scopes of the module from the root's
    /// `RepeatedLoad("NamespaceTagUse")` child.
    void attachNamespaceTagScopes(const AST::node_ptr_t &ast);
    /// `func operator <symbol>(...)` (design principles 6.3): reports, and aborts, an operator
    /// that cannot be overloaded (OperatorNotOverloadable) and a declaration that does not fit
    /// its operator: the number of parameters, a with-parameter or a var parameter
    /// (OperatorOverloadInvalid). `funcData` is the declaration's FuncData, `decl` the whole.
    void checkOperatorDeclaration(
        const std::string &symbol, const AST::node_ptr_t &funcData, const AST::node_ptr_t &decl);
    node_ptr_t visitTypeDecl(const AST::node_ptr_t &ast);
    /// The parameters of a type declaration, as type variables in the scope pushed around its
    /// right-hand side, in parameter order. Reports a parameter that is repeated or that
    /// denotes a type already. A parameter that takes a value (`constas`, see `valueParams` at
    /// its position) binds no type: its name is a name the right-hand side reads as an extent.
    std::vector<camel::core::type::Type *> bindTypeParameters(
        const AST::TypeDeclLoad *decl, const AST::node_ptr_t &ast, const std::string &name,
        const std::vector<bool> *valueParams = nullptr);
    /// The value parameters of a type declaration, in the order it writes them: the type each one
    /// declares and the default it may write (design principles 6.4, 7.6). Their names are extents
    /// the right-hand side reads, so they are put where a dimension name goes; one that writes no
    /// type, repeats a name, or leaves a later parameter without a default is reported here.
    /// They are then kept on the type function the declaration creates.
    std::vector<camel::core::type::TypeValueParam> bindTypeValueParameters(
        const AST::node_ptr_t &ast, const AST::TypeDeclLoad *decl,
        const std::vector<bool> &valueParams);
    /// The answer a guard of a `match type` case states, read from the declaration's own source
    /// with the values a use gives: `when wide` is the bool a use gives for `wide`, `when n > 2`
    /// compares the number it gives, `when !wide && n == 2` folds both. Nothing else is decided
    /// here -- a predicate that calls a function reads no value this build can fold, so the guard
    /// is left to the build that runs Camel (`typeCaseGuardEvaluator`).
    std::optional<bool> foldGuard(
        const AST::node_ptr_t &guard,
        const std::map<std::string, camel::core::type::TypeValue> &values) const;
    /// The source of each guard a `match type` in this module lowered, by the guard the type layer
    /// holds. `TypeCaseGuard::condition` is the lowered condition, which the build that runs Camel
    /// reads; a guard this build can decide itself folds from the source, and the source is here
    /// because the type layer keeps no AST (typevar.h, `TypeCaseGuard`).
    std::map<const camel::core::type::TypeCaseGuard *, AST::node_ptr_t> guardAsts_;
    /// `type Name<params> = enum { ... }`: the declaration is created and its name is in scope
    /// before the variants are read, so that a field can hold the enum being declared.
    camel::core::type::Type *declareEnumType(
        const AST::node_ptr_t &ast, const AST::TypeDeclLoad *decl,
        const std::vector<AST::node_ptr_t> &decorators);
    /// `type Name<params> = { field: T, ... }`: a named struct type (design principles 7.2).
    /// Its identity is this declaration (and, for a generic one, the type arguments); its
    /// fields are in the order written here, and every instance keeps that order. A field may
    /// hold the type being declared behind an array (`type Node = { children: Node[] }`): the
    /// name is in scope while the fields are read, as an initially incomplete instance that is
    /// completed before the declaration returns. A struct cannot hold itself by value, and
    /// recursion through a map or a set is not represented yet.
    camel::core::type::Type *declareStructType(
        const AST::node_ptr_t &ast, const AST::TypeDeclLoad *decl,
        const std::vector<AST::node_ptr_t> &decorators);
    /// The type a decorated declaration denotes: each decorator is applied bottom-up to the
    /// declared type, with the declared type as the type function's last type argument. The
    /// generic forms pass the type function's own body, with its type parameters replaced by
    /// type variables, so the decoration applies to each instance; a struct or enum passes the
    /// named type it declares. A decorator written `@D<a>` applies `D<a, T0>`.
    camel::core::type::Type *applyTypeDecorators(
        camel::core::type::Type *type, const std::vector<AST::node_ptr_t> &decorators);
    /// The variants of the declaration, with the field types of `instance` (the written ones
    /// for the declaration's own instance).
    std::vector<camel::core::type::EnumVariant>
    buildEnumVariants(const AST::node_ptr_t &ast, const camel::core::type::EnumType *instance);
    node_ptr_t visitUsingNamespaceDecl(const AST::node_ptr_t &ast);
    node_ptr_t visitExprStmt(const AST::node_ptr_t &ast);
    node_ptr_t visitExitStmt(const AST::node_ptr_t &ast);
    /// A block; one written with decorators is lowered by visitDecoratedBlock unless
    /// `decorators` is false (it lowers the block itself).
    node_ptr_t visitStmtBlock(const AST::node_ptr_t &ast, bool decorators = true);
    /// `@d { ... }` (docs/reference/tags.cn.md 1): LINK(0)[FUNC (decorated block)[TYPE, EXEC,
    /// ANNO...]], the block as a function of no parameters called where it is written. The
    /// EXEC is the block lowered as without decorators (its scope, its exits, its value).
    node_ptr_t visitDecoratedBlock(const AST::node_ptr_t &ast);
    /// The list written after `atomic`, lowered: a name that a `resource` declaration gives (or a
    /// group of them) is a resource by key, any other entry an expression whose value names the
    /// handle to lock.
    std::vector<GCT::AtomicLock> atomicLocksOf(const AST::node_ptr_t &ast);
    /// `view d = f { ... }` and `edit d from f { ... }`: LINK(0)[FUNC[TYPE, EXEC]], the block over
    /// the function applied where it is written. The AST has already put the head's binding in
    /// front of the body's statements, so both kinds are one lowering; the block's value is the
    /// last statement's, and the binding is the value the head names.
    node_ptr_t visitBlockHeaded(const AST::node_ptr_t &ast, Type *expected = nullptr);
    /// `try { ... }`: LINK(0)[FUNC[TYPE, EXEC]], the block applied where it is written, with its
    /// own graph as the fault boundary (design principles 3.6). The body's graph
    /// is marked as a `try` block's, so what the boundary does at its exit is read from the graph
    /// (its exit behaviour), and the value is the block's with `!` appended.
    node_ptr_t visitTryExpr(const AST::node_ptr_t &ast);
    /// The value at a position that expects `expected`: a block-headed expression takes the type
    /// the position gives it (`docs/design/graph-editing/edit.cn.md` 1: the block's value is `G!`,
    /// the expected type, and `f`'s type only when the position gives none), and every other
    /// expression is lowered as it stands. The positions that know a type hand it in here: a
    /// declaration's annotation (through visitDataInto), a `return` (the function's declared
    /// result), and an argument (the parameter it fills).
    node_ptr_t visitValueExpecting(const AST::node_ptr_t &ast, Type *expected);
    /// The declared result of the function or lambda whose body is being built; nullptr outside
    /// one and for a function whose result no declaration wrote.
    Type *currentReturnType() const { return returnTypes_.empty() ? nullptr : returnTypes_.back(); }

    // ast/data.h
    node_ptr_t visitData(const AST::node_ptr_t &ast);
    node_ptr_t visitUnaryExpr(const AST::node_ptr_t &ast);
    node_ptr_t visitBinaryExpr(const AST::node_ptr_t &ast);
    /// `a && b` / `a || b`: the branch they stand for (design principles 6.2).
    node_ptr_t visitLogicalExpr(const AST::node_ptr_t &ast);
    node_ptr_t visitReservedExpr(const AST::node_ptr_t &ast);
    node_ptr_t visitIfExpr(const AST::node_ptr_t &ast);
    node_ptr_t visitLoopExpr(const AST::node_ptr_t &ast);
    /// `each`: the same COMPREHENSION node a bracket comprehension is, with the form `Each`. The
    /// lowering of the form is the graph builder's.
    node_ptr_t visitEachExpr(const AST::node_ptr_t &ast);
    /// The condition or the body of a repetition: an EXEC of its own holding `expr`, so that it is
    /// a region of the graph and the round's element is its port.
    node_ptr_t visitRepetitionRegion(const AST::node_ptr_t &expr, const char *what);
    node_ptr_t visitMatchExpr(const AST::node_ptr_t &ast);
    node_ptr_t visitMatchType(const AST::node_ptr_t &ast);
    node_ptr_t visitStaticFor(const AST::node_ptr_t &ast);
    node_ptr_t visitStaticLoop(const AST::node_ptr_t &ast);
    /// How many things the head of a `static for` / `static loop` names, against how many the
    /// walked element gives: `fields T` gives the triple (name, type, tags) and every other
    /// element gives one thing (`indices ts` the position, a written sequence the element). A head
    /// may name fewer of them, never more; a head that names more is
    /// `SemanticDiag::StaticHeadNameCount`, read here because this is where the walked shape -- and
    /// so the number of parts -- is known. `shape` is what the head wrote after `in` and `named`
    /// the number of names it wrote, both for the message.
    void checkStaticHeadNames(const AST::node_ptr_t &ast, const std::string &shape, size_t named);
    node_ptr_t visitStaticAccess(const AST::node_ptr_t &ast);
    /// `static error "…"`: the message literal is child 0; the graph builder stops at it.
    node_ptr_t visitStaticError(const AST::node_ptr_t &ast);
    /// `E::[key]`: a variant named by a compile-time key; child 0 is the key.
    node_ptr_t visitEnumVariantValue(const AST::node_ptr_t &ast);
    node_ptr_t visitLiteral(const AST::node_ptr_t &ast);
    node_ptr_t visitArrayData(const AST::node_ptr_t &ast);
    /// `[e for x in xs if c]`: `xs->filter<(x) => c>->map<(x) => e>` (design principles
    /// 6.2), built as those two calls are. The type of `x` is the element type of `xs`,
    /// which only the GIR builder knows: each of the two functions is written with a type
    /// variable for it and is instantiated where `map` / `filter` receive it.
    node_ptr_t visitComprehension(const AST::node_ptr_t &ast);
    /// `ast` lowered where a value of type `type` is expected: an array literal whose
    /// elements are to be put into `T?` / `T!` is built with the conversions in place, an
    /// array or struct literal takes the element (field) type its position gives it (design
    /// principles 7.1), and anything else is visitData(ast). `entered` is set when the value
    /// built is the value of the declared type itself (nothing is left to declaredValue).
    node_ptr_t visitDataInto(const AST::node_ptr_t &ast, Type *type, bool &entered);
    /// The array literal `ast` built with every element in `elemType`, the element type its
    /// position gives it (`let xs: float[] = [1, 2.0]`, design principles 7.1). A literal
    /// element becomes the element type exactly; an element that is not a literal keeps its
    /// type (the GIR builder reports it if it does not fit).
    node_ptr_t visitArrayInto(const AST::node_ptr_t &ast, Type *arrayType, bool &entered);
    /// A nested array literal at a position that states a rank of its own (`let b: f32[2, 2] =
    /// [[1.0, 2.0], [3.0, 4.0]]`): the brackets the literal writes are the dimensions of one
    /// array, so the value is a rank-N constant of that shape instead of an array of its rows
    /// (design principles 7.1, 7.4). A literal whose written shape is not the shape the position
    /// states — a flat `[1.0, 2.0, 3.0, 4.0]` is an `f32[4]`, not an `f32[2, 2]` — is reported
    /// and refused here: nothing is reshaped to fit.
    node_ptr_t visitRankedArrayInto(const AST::node_ptr_t &ast, Type *arrayType, bool &entered);
    /// The struct literal `ast` built with every field in the type its position gives it
    /// (`let p: P = { a: 1, b: 2.0 }`). Only when the literal writes exactly the fields of
    /// `structType`: any other shape is left to the ordinary build, which reports it.
    node_ptr_t visitStructInto(const AST::node_ptr_t &ast, Type *structType, bool &entered);
    /// The tuple literal `ast` built with every element in the type its position gives it
    /// (`let t: (f32, f32) = (1.0, 2.0)`). Only when the literal writes as many elements as the
    /// tuple type: any other shape is left to the ordinary build, which reports it.
    node_ptr_t visitTupleInto(const AST::node_ptr_t &ast, Type *tupleType, bool &entered);
    /// `node` as a constant of `type` when it is a literal the tree kept the exact value of
    /// (an integer literal becomes the float type exactly, a value out of range or one that
    /// would be truncated is reported at `at`); the same node when it is not a literal, or
    /// when the type is not one a literal can be given this way. Null-safe.
    node_ptr_t literalNodeInType(const node_ptr_t &node, Type *type, const AST::node_ptr_t &at);
    /// Whether a text element of the literal `data` stands where the type of its position
    /// expects something else, or a non-text element stands where a text is expected (design
    /// principles 7.1). Recurses through nested composites. The GCT leaves such a literal to the
    /// annotation or cast node, whose GIR type check reports the mismatch at the same position.
    bool containsTextMismatch(const data_ptr_t &data, Type *type);
    /// The initializer `value` of a declaration written with the type `type` (`let x: T = e`,
    /// lowered from `ast`). A literal is converted to the type here; any other expression is
    /// put under an annotation CAST, which the GIR builder resolves once the type of the value
    /// is known: it puts the value into a declared `T?` / `T!`, says which function a
    /// declared function type means, and otherwise checks that the value has the declared
    /// type (a value of that very type passes; nothing is converted).
    node_ptr_t declaredValue(const node_ptr_t &value, Type *type, const AST::node_ptr_t &ast);
    node_ptr_t visitStructData(const AST::node_ptr_t &ast);
    node_ptr_t visitTupleData(const AST::node_ptr_t &ast);
    /// `..e` (design principles 7.5): an SPRD holding the operand of the rest argument.
    node_ptr_t visitSpreadArg(const AST::node_ptr_t &ast);
    /// `{ static for... }` / `(static for...)`. an SCOMP holding the generator.
    /// The rounds are packed into a shape of the same fields in the graph builder.
    node_ptr_t visitStaticComprehension(const AST::node_ptr_t &ast, bool isStruct);
    /// `T { static for ... }`: an SCOMP holding the generator and the type node naming `T`.
    node_ptr_t visitShapeComprehension(const AST::node_ptr_t &ast);
    node_ptr_t visitFuncData(const AST::node_ptr_t &ast);
    node_ptr_t visitRefData(const AST::node_ptr_t &ast);

    // ast/type.h
    Type *visitType(const AST::node_ptr_t &ast);
    Type *visitStreamType(const AST::node_ptr_t &ast);
    Type *visitNullableType(const AST::node_ptr_t &ast);
    Type *visitTypeExpr(const AST::node_ptr_t &ast);
    /// `typeof e` as the type layer holds it: a type variable named for the expression, which the
    /// tree keeps (`Tree::makeTypeOfPlaceholder`). Nothing of the expression reaches the type.
    Type *typeOfPlaceholder(const node_ptr_t &expression);
    Type *visitArrayType(const AST::node_ptr_t &ast);
    Type *visitStructType(const AST::node_ptr_t &ast);
    Type *visitTupleType(const AST::node_ptr_t &ast);
    Type *visitFuncType(const AST::node_ptr_t &ast, Tree::ParameterDefaults *defaultsOut = nullptr);
    Type *visitRefType(const AST::node_ptr_t &ast);
    Type *visitSpecType(const AST::node_ptr_t &ast);
    /// A type function that reads its compile-time value argument (`Match<[rules]>`), whether the
    /// argument is a value parameter of the enclosing declaration or a literal rule set.
    Type *visitValueTypeFunctionType(const AST::node_ptr_t &ast, const std::string &name);
    /// The record or enum a rule set stands for, built once per canonical rule set and kept for
    /// the GIR to resolve a deferred declaration to the same type. `shapes` are the resolved
    /// declarations of the set in source order; the type is keyed by the rules they name, which
    /// include the module that declares each rule, so two modules' rules of one name are two.
    Type *matchTypeForRuleSet(
        const std::vector<const camel::compile::RuleMatchShape *> &shapes, const std::string &text,
        const AST::node_ptr_t &ast);
    /// Builds the `Match<rule>` record of every rule this module declares, so a single-rule set a
    /// call hands to a function whose signature names `Match<rules>` has its type without the
    /// program writing the type out. A module that cannot read `Node` and `Graph` has no such
    /// record made here; the module that names the match type builds it for itself.
    void buildRuleMatchTypes(const AST::node_ptr_t &ast);
    Type *visitMatchTypeType(const AST::node_ptr_t &ast);
    Type *visitStaticErrorType(const AST::node_ptr_t &ast);
    /// Whether a `match type` case pattern writes the rest of a pack (`case (W, ...Rest)`), which
    /// is how a case takes the subject pack apart (design principles 7.6): a tuple type whose last
    /// member is `...Name`.
    bool isPackPattern(const AST::node_ptr_t &typeAst) const;
    /// The names such a pattern introduces -- the members it writes out and the rest -- appended to
    /// `bound`, the names the case has already written: a name a type here already answers is that
    /// type and not a new binding.
    void packPatternNamesOf(const AST::node_ptr_t &typeAst, std::vector<std::string> &bound);
    /// The dims group of an array-type case pattern that writes a dims pack and no extent before it
    /// (`case E[...Dims]`, `case E[...]`), or nullptr when the pattern does not have that shape.
    /// Such a pattern takes an array type apart: the element binds the name it writes, and the
    /// pack is the dimensions after it (design principles 7.4, where `...s` is a dimension pack).
    static const AST::DimGroup *arrayPatternDimsOf(const AST::node_ptr_t &typeAst);
    /// Whether the name a case pattern writes is a new name the case binds: one it has not written
    /// yet, and one no type here already answers (a name a type here already answers is a
    /// reference, the rule a dimension name written once too often follows, design principles 7.4).
    bool patternNameIsNew(const std::string &name, const std::vector<std::string> &bound) const;
    /// The extents of one `[...]` as linear forms (design principles 7.4). An unknown extent
    /// (`?`, or the empty `[]`) is `ExtentForm::unknown()`; nullptr with a diagnostic reported.
    std::shared_ptr<const std::vector<camel::core::type::ExtentForm>>
    visitExtents(const AST::DimGroup &group, const AST::node_ptr_t &ast);
    /// One extent as a linear form: a constant, a name, `+`/`-`, and `*` by a constant. Any
    /// other expression is unknown.
    camel::core::type::ExtentForm visitExtent(const AST::node_ptr_t &ast);
    /// `[...] as Map<K, V>`: an error when two constant keys of the literal are equal.
    void rejectDuplicateLiteralKeys(
        const data_ptr_t &data, Type *targetType, const AST::node_ptr_t &ast);
};

} // namespace camel::compile::gct
