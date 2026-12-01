// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The graph builder of a program (design principles 10.1): one builder serves every module, and
 * this declares it. The types it is written in are `builder_types.h`.
 */

#pragma once

#include "builder_types.h"
#include "lowering_mode.h"
#include "name_layers.h"

#include <string_view>

namespace camel::compile::gir {

/// The graph builder of a program (design principles 10.1, "模块"; the graph model,
/// docs/design/graph-model/README.cn.md 3.9). One builder serves every module of the program:
/// the functions of all modules are graphs of their own, and the values of the top level of
/// every module are nodes of ONE root graph, `__root__`, whose exit is the call of the entry
/// module's `main`. A function reaches a value of the top level of any module through a
/// capture port bound to that value's node (captureInto), never by looking up its name where
/// the function is called, so that a function keeps its meaning wherever it is used.
class Builder {
  public:
    /// A builder for a program of its own: it owns the program's export table (ProgramExports).
    explicit Builder(
        const camel::core::context::context_ptr_t &context,
        LoweringMode lowering = LoweringMode::Legacy)
        : context_(camel::core::context::Context::handleOf(context)), exports_(&ownExports_),
          lowering_(lowering) {}

    /// A builder that declares its modules into `exports`: the program the table belongs to
    /// (the context's own program, whose table other readers use too).
    Builder(
        const camel::core::context::context_ptr_t &context,
        camel::core::module::ProgramExports &exports, LoweringMode lowering = LoweringMode::Legacy)
        : context_(camel::core::context::Context::handleOf(context)), exports_(&exports),
          lowering_(lowering) {}

    /// The builder of the program compiled on `context`, created on first use.
    static Builder &of(const camel::core::context::context_ptr_t &context);

    /// The entities the modules of this program export. One table per program: declaring a
    /// module again for another program (a pass compiled as a program of its own) writes that
    /// program's table, not this one (task).
    camel::core::module::ProgramExports &exports() { return *exports_; }
    const camel::core::module::ProgramExports &exports() const { return *exports_; }

    // Loading is three steps (the graph model, 3.9.4): declare every module, build, link.

    /// Step one for the module `module`, whose construction tree is `tree`: makes the graphs
    /// of its functions (without bodies), registers its generic functions, its top-level
    /// values and its types, and fills its export table. Nothing of another module is looked
    /// at, so modules may import each other. Diagnostics go to `diags`. The tree must outlive
    /// the program's graphs: function bodies and generic instances are lowered from it.
    void declareModule(
        const camel::core::module::module_ptr_t &module, GCT::Tree &tree,
        camel::core::error::diagnostics_ptr_t diags);

    /// Steps two and three for the program whose entry is Context::mainModule (every module
    /// it imports, directly or not, declared): builds the function bodies and the top-level
    /// values of every module, in the order of the imports, each one when it is first needed
    /// (so the top level of a module does not depend on the order it is written in); then
    /// links (captures, the call of the entry module's `main`, the summaries of effects and
    /// the warnings that need them). False when a module is in error.
    bool buildProgram();

    /// Steps two and three for a library: the module `module` (declared with declareModule on
    /// this builder) and what it imports, built as buildProgram builds a program, without the
    /// call of an entry function. The definition libraries of operators are built so, by a
    /// builder of their own (UserDefinedModule::compileAsLibrary). False when a module is in
    /// error.
    bool buildLibrary(const camel::core::module::module_ptr_t &module);

    /// Steps two and three for a library used as a program of its own whose entry is the
    /// function `entryFunction`: the same build as buildProgram, with the call of that function
    /// as the exit of the root graph instead of the call of `main`. The root graph holds the
    /// top-level values of the module, so they are computed before the call, exactly as a
    /// program computes them before `main` (design principles 10.1); the function's captures
    /// are its value's closure, bound by that call. A pass written in Camel is run so
    /// (UserDefinedModule::compileAsProgram). False when the function has no graph or a module
    /// is in error.
    bool buildLibraryEntry(
        const camel::core::module::module_ptr_t &module, const std::string &entryFunction,
        FunctionType *expected = nullptr);

    compile_graph_ptr_t rootGraph() const { return rootGraph_; }

    /// Records what the program is made of: the root graph's subgraphs as this build left them,
    /// by identity. Called at the end of a build that calls an entry (`buildProgram`,
    /// `buildLibraryEntry`), which is the last moment the program's composition is the build's.
    ///
    /// A module declared into this builder *after* that build is another program's: a pass the
    /// pipeline loaded (`UserDefinedModule::compileAsProgram` declares the module into a builder
    /// of its own, but the operator definitions its tool needs are built here), the definition
    /// library of an operator, an instance of a generic rule built where the rule is applied.
    /// Each of those makes graphs on this root graph, and the program whose builder this is must
    /// not take them: one builder serves one program (design principles 10.1), and a program's
    /// composition is what its build linked.
    void freezeProgram();

    /// Puts the root graph back to what `freezeProgram` recorded, erasing the subgraphs added
    /// since. Answers false when no build of this builder froze a program. The one reader that
    /// runs after a program build -- the encoding of the entry program
    /// (`SourceModuleFrontEnd::encodeProgram`) -- asks for it, so that the program it encodes is
    /// the one the compiler built.
    bool pruneToTheProgram();

    /// Why a generic entry function has no instance for the type it was asked for.
    const std::string &libraryEntryProblem() const { return libraryEntryProblem_; }

    /// The instance of one registered generic rule at `types`: its two sides and its condition,
    /// built here, in the builder the rule's templates belong to (where it was declared). Answers
    /// false with `why` when no instance can be made, and reports nothing on the way: a failed
    /// instantiation is quiet (the rule on
    /// `generic-rule-instantiation-set-and-predicate`), and only `why_not` repeats `why`.
    ///
    /// Public because the context's table of generic rules calls it where a rule is applied
    /// (rule_templates.cpp): the library was built long before, and an instance belongs to the
    /// builder that declared the rule.
    bool instantiateRuleTemplates(
        const GenericRuleEntry &entry, const std::vector<Type *> &types,
        const RuleWithArguments &with, compile_graph_ptr_t &lhs, compile_graph_ptr_t &rhs,
        compile_graph_ptr_t &when, std::string &why);

    /// What the condition of a generic rule says about one type tuple, at compile time (`check`
    /// enumerates the instances of a generic rule over the registered types that its condition
    /// admits). The condition's type-level part alone is asked -- the type arguments of its
    /// predicate calls are bound to the tuple -- so nothing is instantiated and nothing is
    /// sampled: a conjunction answers as soon as one side settles it, and a condition that reads
    /// the values it matches is `ValueDependent`. Public for the same reason
    /// `instantiateRuleTemplates` is (rule_templates.cpp calls it where a rule is checked).
    RuleConditionAt ruleConditionVerdict(
        const GenericRuleEntry &entry, const std::vector<Type *> &types, std::string &why);

    /// Runs `body` with the state of `module`'s unit in force: the same state a top-level
    /// declaration of that module is built in (its diagnostics, its construction tree, its module
    /// and its scopes, `UnitContext`). An instance of a generic rule of that module is built this
    /// way, long after the module was built, because a body build resolves names as the module
    /// does. Answers false when this builder declared no such module; the state is restored
    /// whatever `body` does, exception or not.
    bool
    inModule(const camel::core::module::module_ptr_t &module, const std::function<void()> &body);

  private:
    // ---- The modules of the program ----
    // What the builder keeps of one module: its tree, its diagnostics and the scopes of its
    // top level (the names it declares; its functions are graphs whose scopes are entered
    // from these). A function body of the module is built with these in force, whichever
    // module asks for it.
    struct PendingIgnoredWrite;
    struct ModuleUnit;
    // A top-level declaration of a module that is built when first needed (step two): a value
    // declaration (`let`/`var`, one or several names) or a function.
    enum class BuildState { Declared, Building, Built, Failed };
    struct TopLevelDeclaration {
        GCT::node_ptr_t gct = {};
        ModuleUnit *unit    = nullptr;
        BuildState state    = BuildState::Declared;
        // The names a value declaration binds; the function's name for a function.
        std::vector<std::string> names;
        bool isVar = false;
        // The graph of a function (made when the module was declared).
        compile_graph_ptr_t graph;
    };
    struct ModuleUnit {
        camel::core::module::module_ptr_t module;
        GCT::Tree *tree = nullptr;
        camel::core::error::diagnostics_ptr_t diags;
        node_scope_ptr_t nodeScope;
        graph_scope_ptr_t graphScope;
        decorated_scope_ptr_t decoratedScope;
        template_scope_ptr_t templateScope;
        // The types the module declares, for its exports.
        std::unordered_map<Reference, Type *> typeDecls;
        // Whether the module is the entry of the program.
        bool entry = false;
        // Its top-level declarations to build, in the order they are written, and the value
        // declaration of each name of its top level.
        std::vector<std::unique_ptr<TopLevelDeclaration>> declarations;
        std::unordered_map<std::string, TopLevelDeclaration *> values;
        // The values it exports (their entities point here), and its export list.
        std::vector<std::unique_ptr<ExportedValue>> exportedValues;
        GCT::node_ptr_t exportList = nullptr;
        // Whether step two found it in error.
        bool failed = false;
        // The body-less declarations of the module (step 1): per name, the
        // operator URI each rule declares and the rule itself. They are exported as one
        // operator group once every declaration of the module has been read.
        struct NativeOperators {
            std::string name;
            // Where the first declaration of the name is written, for a diagnostic about the
            // name itself (a declaration that collides with an entity the C++ module exports).
            camel::source::origin_id_t origin = camel::source::kInvalidOriginId;
            std::vector<std::pair<std::string, camel::core::type::resolver_ptr_t>> rules;
        };
        std::vector<NativeOperators> nativeOperators;
        // The position of each name's group in `nativeOperators`, so a declaration finds the
        // group of its name without reading every group.
        std::unordered_map<std::string, size_t> nativeOperatorIndex;
        // The groups those declarations make, by name: the ones the module exports and the
        // private ones, which only its own bodies call. A module's
        // private operator is not an entity of the module.
        std::unordered_map<std::string, oper_group_ptr_t> nativeOperatorGroups;
        // The names of the body-less declarations of the module that declare a pass, not an
        // operator (design principles 9.3): `when is_function::<F>()` is the pass's
        // applicability. The pipeline reads the declaration from the module's `.cml` file and
        // resolves the kernel by module and name; no graph, no operator group and no export is
        // built for it.
        std::set<std::string> passDeclarations;
        // The declaration each of those names was written as: the export list decides whether the
        // name becomes an entity of the module, and a decision about a declaration is read off the
        // declaration (its type, its `when` clause, what it says it touches), not off the module
        // node the export list is walking.
        std::map<std::string, GCT::node_ptr_t> passDeclarationNodes;
        // The pass names whose declaration was read as an operator of the module. The export list
        // is walked twice (declarations, then bodies), and the declaration is read once.
        std::set<std::string> passOperatorDeclarations;
        // The names whose declaration is the built-in operator's own, not the module's entity: the
        // rules of a prelude `#op` join the built-in group of the same name, and a rule a loaded
        // module already answers belongs to that module. The module exports no entity of its own
        // under such a name -- unless it also declares the name with a body, since the two
        // declarations of one name are one overload set (design principles 6.4) and the functions
        // of the name are still the module's to export. This is not `passDeclarations`: a name
        // here is not a pass, and a pass is never exported whatever else its name declares.
        std::set<std::string> operatorOnlyNames;
        // What the link step reports per module, collected while its bodies are built.
        std::vector<compile_graph_ptr_t> builtBodies;
        std::vector<PendingIgnoredWrite> pendingIgnoredWrites;
        // The names the module's source declares anywhere: a function or a type declared, and the
        // NREF that binds a name in any body (`let`, `var`, a parameter). Read once, on the first
        // name the declaration-site check cannot resolve (resolveGenericTemplateNames); the module
        // is one scope, so a name a later declaration gives is not a misspelling.
        std::unordered_set<std::string> sourceNames;
        bool sourceNamesRead = false;
    };
    std::unordered_map<const camel::core::module::Module *, std::unique_ptr<ModuleUnit>> units_;
    // The module being built.
    ModuleUnit *unit_ = nullptr;
    // The module whose top level put each node on the root graph, by node id: a warning about
    // an unused value at the top level of a module is about its own nodes only.
    std::vector<const ModuleUnit *> rootNodeOwners_;
    // The modules in the order they were declared.
    std::vector<ModuleUnit *> unitOrder_;
    // The full name of `name` of `unit`: `module::path::name`, without the module for the
    // entry module (design principles 10.2: the module is left out where it is not needed).
    static std::string qualifiedName(const ModuleUnit &unit, const std::string &name);
    // The top-level functions of every module by their graphs.
    std::unordered_map<DraftGraphBuilder *, TopLevelDeclaration *> topLevelFunctions_;
    // A body-less declaration that runs the semantics of an `#impl` function (design
    // principles 10.4): the operator's URI, and the group a direct call of the function
    // resolves in (one rule, the kernel's).
    struct ImplKernel {
        std::string name;
        std::string uri;
        oper_group_ptr_t group;
        // The type arguments of the instance, when the kernel's variable is stated by them alone
        // (`T[..]` only in the result): a direct call resolves the kernel with them.
        camel::core::type::type_vec_t types;
    };
    // The semantic bodies of the `#impl` functions of every module, by their graphs (design
    // principles 10.4): a direct call of the function is a call of the kernel instead; the
    // graph is kept for what asks to look inside (autodiff, fusion, export, a rule).
    std::unordered_map<DraftGraphBuilder *, ImplKernel> implKernels_;
    // The name the function of an `#impl` kernel is declared under, by the URI of the kernel
    // operator (`str:split` -> `split`): a message about a call that resolves in the kernel says
    // the declaration's name, because the kernel is private to the module that writes it (design
    // principles 10.4).
    std::unordered_map<std::string, std::string> implDeclaredNames_;
    // The kernel a generic `#impl` function declares, by its template (rule impl-kernel-site;
    // design principles 10.4, one operator, per-type executors). A generic function's
    // instances have signatures of their own, so which rule of the kernel's declaration is the
    // executor is decided when the instance is built (adoptImplKernel); an instance whose types
    // no rule accepts keeps the body, which is the semantics.
    struct ImplTemplateKernel {
        std::string name;
        std::string uri;
        // The kernel's declaration as a whole: the rules an instance may adopt.
        oper_group_ptr_t group;
    };
    std::unordered_map<const GenericTemplate *, ImplTemplateKernel> implTemplateKernels_;
    // The applicability condition a rule of a body-less declaration was written with (design
    // principles 4.4: `when` says where a rule applies), by the rule's resolver. Its one reader
    // is the `#impl` machinery: for the kernel of an `#impl` function the condition is what says
    // which instances of that function the rule is the executor of, so an instance outside it
    // has no executor and runs the function's body (design principles 10.4). A rule without a
    // condition applies wherever its signature does.
    struct NativeRuleCondition {
        GCT::Tree::WhenClause clause;
        // The module that declares the rule: its condition's predicate is looked up there,
        // wherever the instance that selects the rule is built (evaluateWhenCondition).
        const ModuleUnit *unit = nullptr;
    };
    std::unordered_map<const camel::core::type::FuncTypeResolver *, NativeRuleCondition>
        nativeRuleConditions_;
    // The rules of the built-in operator groups the prelude's declarations claim, by group name and
    // then by URI: a group is read from the built-in module once, however many of its rules the
    // prelude declares.
    std::unordered_map<
        std::string,
        std::unordered_map<std::string, std::vector<camel::core::type::resolver_ptr_t>>>
        builtinRulesByName_;
    // What a declaration's condition answered for one set of type arguments, while declarations
    // are compared with the others of their name (declareNativeOperator): a condition is asked
    // once per type, however many declarations of its name it is held against. Keyed by the
    // condition node, the module it is read in and the bindings; only answers are kept, so a
    // condition that throws is asked again.
    std::map<
        std::tuple<const void *, const ModuleUnit *, camel::core::type::type_bindings_t>,
        WhenResult>
        declaredWhenAnswers_;
    // generic instance of one, a lambda at the top level): the root graph lists as its own
    // functions only the entry module's, so that what the program does not use of the
    // modules it imports is not part of it.
    std::unordered_map<DraftGraphBuilder *, const ModuleUnit *> rootSubGraphOwners_;
    // What is being built on demand, outermost first: a top-level value or function. A value
    // asked for while it is in here depends on itself (ModuleValueCycle).
    std::vector<TopLevelDeclaration *> buildStack_;
    // Where the name being resolved is written: a diagnostic about what resolving it found
    // (a cycle, a late capture) is reported there.
    camel::source::origin_id_t refOrigin_ = camel::source::kInvalidOriginId;
    // ---- Names (names.cpp; design principles 10.2) ----
    // The namespace path of the top-level declaration being built (`A::B` for `A::B::f`; for
    // a generic instance, its template's): a name written in it is looked up there first.
    std::vector<std::string> namespacePath_;
    // The `using namespace` in force, one frame per block (the module's, the namespace blocks
    // of the declaration, the blocks of the body down to the current one).
    std::vector<const std::vector<Reference> *> usingFrames_;
    // What a name a `using namespace` brings stands for: a name of the module itself, or an
    // entity of an imported module; `shown` is the qualified name for diagnostics.
    struct UsingMatch {
        std::string ownName;
        std::optional<camel::core::module::entity> entity;
        std::string shown;
    };
    static bool isOperatorName(const std::string &name);
    static bool sameParameterTypes(FunctionType *a, FunctionType *b);
    // The unit of the module whose names are being resolved (module_).
    ModuleUnit *currentModuleUnit() const;
    // Whether `name` is declared in a scope below the module's top level (layer 1).
    bool declaredLocally(const std::string &name) const;
    // Whether `name` (with its namespaces) is declared at the top level of `unit`.
    bool declaredAtTopLevel(const ModuleUnit &unit, const std::string &name) const;
    // The name to look up in the scopes for `written` (layers 1 and 2): `written` itself when
    // it is local or not the module's; else the module's name it stands for, from the
    // innermost namespace out, the module's own name stripped from it (N1, N7).
    std::string moduleLevelName(const std::string &written) const;
    // Layer 4: what the `using namespace` in force bring under the name `written`; null when
    // none does. Reports AmbiguousName at `at` when two bring things that cannot be told apart.
    std::optional<UsingMatch> throughUsing(const std::string &written, const GCT::node_ptr_t &at);
    // Enters the frame of `using namespace` of `node` (a block, a top-level declaration) for as
    // long as it lives.
    struct UsingScope {
        Builder &self;
        bool pushed = false;
        UsingScope(Builder &b, const std::vector<Reference> *usings) : self(b) {
            if (usings != nullptr) {
                self.usingFrames_.push_back(usings);
                pushed = true;
            }
        }
        ~UsingScope() {
            if (pushed) {
                self.usingFrames_.pop_back();
            }
        }
        UsingScope(const UsingScope &)            = delete;
        UsingScope &operator=(const UsingScope &) = delete;
    };
    // Switches the builder to the top level of a module for as long as it lives, and back.
    class UnitContext;
    friend class UnitContext;
    // Steps two and three from `entry` (buildProgram, buildLibrary): every module it imports,
    // directly or not, then it; the call of `main` only when `callEntry`.
    bool buildFrom(ModuleUnit &entry, bool callEntry);
    // Step two for one module: its top-level declarations in the order they are written.
    void buildModuleBody(ModuleUnit &unit);
    // Builds the top-level value declaration `declaration` unless it is built: in its own
    // module's top level, wherever the builder is. A value already being built depends on
    // itself: ModuleValueCycle.
    void buildTopLevelValue(TopLevelDeclaration &declaration);
    // Builds the body of the top-level function `graph` unless it is built or being built (a
    // recursive call). An error in it is reported and leaves the caller's build going.
    void ensureFunctionBuilt(const compile_graph_ptr_t &graph);
    // When `name` names a top-level value of the current module not built yet: builds it and
    // returns true (nodeAt then finds it).
    bool buildTopLevelValueNamed(const std::string &name);
    // The node of a value another module exports, built if it is not.
    node_handle_t exportedValueNode(ExportedValue &value);
    // Reports ModuleValueCycle: `declaration` is asked for while it is being built.
    [[noreturn]] void reportValueCycle(const TopLevelDeclaration &declaration);
    // The namespaces a top-level declaration is built in: those of its name, or for an
    // operator overload those of the block it is written in (GCT::Tree::namespaceOf).
    std::vector<std::string> namespacesOf(const TopLevelDeclaration &declaration) const;
    // The name a top-level declaration is shown by in a diagnostic of the current module.
    std::string shownName(const TopLevelDeclaration &declaration) const;
    // Fills the export table of the current module from its export list `expt`: at step one
    // everything but the functions with decorators, which exist once their bodies are built
    // (`decorated`).
    void exportDeclarations(const GCT::node_ptr_t &expt, bool decorated);
    // A body-less declaration of the current module (design principles 6.4, step
    // 1): checked against the operator table and the loaded executors, then kept as a rule of
    // the operator group of its name. A body-less declaration with the pass applicability is a pass
    // (`isPassDeclaration`), and an operator as well when the module implements one for it
    // (`declarationHasOperator`).
    void declareNativeOperator(const GCT::node_ptr_t &gct);
    // Whether a body-less declaration declares a pass (design principles 9.3): its applicability
    // condition is `is_function::<T>()`, the same condition the pipeline reads from the module's
    // `.cml` file. A pass is a function the pipeline applies to the program; nothing of it is
    // compiled or exported as a function.
    bool isPassDeclaration(const GCT::node_ptr_t &gct);
    /// Whether the operator this body-less declaration names is the module's, implemented for it.
    bool declarationHasOperator(const GCT::node_ptr_t &gct);
    // Exports the operator groups of the body-less declarations of the current module, one group
    // per declared name, after its declarations were read. A name the module's export list
    // `exportList` does not have stays private to the module.
    void exportNativeOperators(const GCT::node_ptr_t &exportList);
    // The entity `ref` names in the module whose code is being built: one of its body-less
    // declarations (exported or private) or a name the C++ module it declares brings, before
    // what an import brings under the same name (design principles 10.1, 10.2).
    std::optional<camel::core::module::entity> ownNativeEntity(const Reference &ref);
    // The operator URI a body-less declaration names, from its `#op('...')` tag when it has one.
    std::optional<std::string> nativeOperatorUri(const GCT::node_ptr_t &gct);
    // Notes the nodes of the root graph added since `firstNode` as nodes of the current module.
    void claimRootNodes(size_t firstNode);
    // Makes the root graph the first time a module is declared.
    void ensureRootGraph();
    // The exit of the root graph: the call of the entry function — `main` for a program, the
    // function named by `libraryEntryFunction_` for a library built as a program of its own
    // (EntryModuleMissingMain when a program has none). It takes the parameters that function
    // takes, and the root graph's type is that function's when the build is a library's
    // (buildLibraryEntry), so that the program's root has the signature of its entry.
    void buildEntryCall();
    // The value of the top level of a module that a node of the root graph is: the module that
    // declares it and its name there (with the namespaces it is declared in). A capture of
    // such a node is a capture of that value; diagnostics name it so.
    struct TopLevelValue {
        const camel::core::module::Module *module = nullptr;
        std::string name;
    };
    std::unordered_map<node_handle_t, TopLevelValue> topLevelValues_;

    // The tree of the module being built. Nodes the builder writes itself (a compound
    // assignment spelled out, the tag operators of `??`) are made by it.
    GCT::Tree *tree_ = nullptr;
    compile_graph_ptr_t rootGraph_;
    compile_graph_ptr_t currGraph_;
    // The program's composition as its build left it (`freezeProgram`), by identity, and whether a
    // build recorded one at all.
    std::vector<compile_graph_ptr_t> programGraphs_;
    bool programFrozen_ = false;
    // The function the root graph calls, when the build is a library used as a program of its
    // own (buildLibraryEntry); empty for a program, whose entry is `main`.
    std::string libraryEntryFunction_;
    // The type of the entry function when it is generic (a pass `(f: F) => F!`): the instance
    // that is a function of this type is the one the root graph calls (instantiateGenericAs).
    FunctionType *libraryEntryExpected_ = nullptr;
    // Why the generic entry has no instance of the expected type, when it has none.
    std::string libraryEntryProblem_;

    node_scope_ptr_t nodeScope_;
    graph_scope_ptr_t graphScope_;
    decorated_scope_ptr_t decoratedScope_;

    camel::core::context::context_ptr_t context_;
    camel::core::module::module_ptr_t module_;
    camel::core::error::diagnostics_ptr_t diags_;
    /// The speculative scope in force, if any: the only thing it changes is what a *body build*
    /// reports (`BodyDiagnostics`) and how a body that does not compile is answered
    /// (`instantiateGeneric` returns nullptr instead of aborting). Every other diagnostic goes to
    /// `diags_` wherever it is made, scope or no scope.
    class SpeculativeInstantiation;
    SpeculativeInstantiation *speculative_ = nullptr;
    /// The program's export table (see the constructors): `exports_` points at `ownExports_`
    /// for a builder of a program of its own, or at the context's table for the context's
    /// program. Never at a module's table: that is the module's own (native) declarations.
    camel::core::module::ProgramExports ownExports_;
    camel::core::module::ProgramExports *exports_;
    /// The modules the headed blocks whose bodies are being built read (design 15.1), innermost
    /// last: a name layer of those bodies only, pushed for a body and popped after it, so a name
    /// outside the body is not read from it (see `name_layers.h`, row `BlockHead`).
    std::vector<camel::core::module::module_ptr_t> blockHeadModules_;
    /// The same modules while a body is only being read for names and not built
    /// (`walkStaticBodyNames`): the declaration-site check of a generic template reads a body no
    /// instance has built, and a name of the head's module is in scope there as it is in the body
    /// the build would make, so that check reads the same layer the build does (design 15.1).
    std::vector<camel::core::module::module_ptr_t> staticBodyHeadModules_;
    /// Pushes one such module for the build of a body and pops it however the build ends: a body
    /// that does not compile is answered rather than fatal in a speculative instantiation, and the
    /// layer must not outlive the body either way.
    class BlockHeadModuleScope {
      public:
        BlockHeadModuleScope(
            std::vector<camel::core::module::module_ptr_t> &stack,
            camel::core::module::module_ptr_t module)
            : stack_(stack), pushed_(module != nullptr) {
            if (pushed_) {
                stack_.push_back(std::move(module));
            }
        }
        ~BlockHeadModuleScope() {
            if (pushed_) {
                stack_.pop_back();
            }
        }
        BlockHeadModuleScope(const BlockHeadModuleScope &)            = delete;
        BlockHeadModuleScope &operator=(const BlockHeadModuleScope &) = delete;

      private:
        std::vector<camel::core::module::module_ptr_t> &stack_;
        bool pushed_;
    };

    /// Whether the statement being built is one of a sync chain, and whether it varied (the two
    /// decide how a statement is chained, design principles 5.2). Initialized here and not left to
    /// the first writer: `UnitContext` saves them and its destructor puts them back
    /// (`program.cpp#UnitContext`), and the save is the *first* read of them in a program whose
    /// first context is built before any statement exists. UBSan reports that read as a load of a
    /// value that is not a `bool` (CI's sanitizer leg, the constructor's save of both members), and
    /// a save of garbage hands garbage back when the context ends: on a target whose freed heap is
    /// not zeroed, every later statement then believes it is in a sync chain. A boolean is a
    /// `bool` from its first read, not from its first write.
    bool synced_ = false;
    bool varied_ = false;
    // The numeric permissions in force where the builder is (design principles 7.5): those of
    // the nearest GCT EXEC, which already include every enclosing block and function
    // (GCT::Node::numericPermissions). Every OPER node made while they are in force gets them
    // (stampPermissions); a function's graph starts from those of its own body, whatever was
    // in force where it is built from.
    camel::core::sem::PermissionMask numericPermissions_ = 0;
    void stampPermissions(node_handle_t operNode) const;
    /// Sets numericPermissions_ for a scope and puts the previous value back at its end.
    struct NumericPermissionScope {
        camel::core::sem::PermissionMask &current;
        camel::core::sem::PermissionMask outer;
        NumericPermissionScope(
            camel::core::sem::PermissionMask &c, camel::core::sem::PermissionMask permissions)
            : current(c), outer(c) {
            current = permissions;
        }
        ~NumericPermissionScope() { current = outer; }
    };
    // The node attributes in force where the builder is (camel/core/node_attrs.h): those
    // decorators granted, as the program is built, to the functions
    // and decorated blocks the builder is in, lexically: a function built from elsewhere (a
    // top-level function referred to before its turn, an instance of a generic function)
    // starts from what was in force where it is written. Stamped with the permissions
    // (stampPermissions).
    camel::core::attr::AttrSetId currentAttrs_ = camel::core::attr::kNoAttrs;
    /// The EXEC that is the body of the function being built: its tags are the body region's
    /// (region 0), not a block region of their own.
    const GCT::Node *functionBody_ = nullptr;
    /// The EXEC whose statements are being built: the body itself, or a block written inside it.
    /// A `return` gives the value of the block it is written in (design principles 7.3), and only
    /// the body's own `return` writes the value the function hands on.
    const GCT::Node *currentBlock_ = nullptr;
    /// Sets currentAttrs_ for a scope and puts the previous value back at its end.
    struct AttrScope {
        camel::core::attr::AttrSetId &current;
        camel::core::attr::AttrSetId outer;
        AttrScope(camel::core::attr::AttrSetId &c, camel::core::attr::AttrSetId attrs)
            : current(c), outer(c) {
            current = attrs;
        }
        ~AttrScope() { current = outer; }
    };
    /// What the decorators of the function `func` (a FUNC with ANNO children) grant as the
    /// program is built, and how many of them do: the innermost ones (written last) that
    /// name an operator declared to grant an attribute, with constant with-arguments
    /// (OperatorTable::grantOf), up to the first that does not. The others are applied when
    /// the decorated function is made, as before.
    std::pair<camel::core::attr::AttrSetId, size_t> staticGrantsOf(const GCT::node_ptr_t &func);
    /// The attributes one decorator grants as the program is built; nullopt when it is not
    /// such a decorator (see staticGrantsOf). Remembered per ANNO node.
    std::optional<camel::core::attr::AttrSetId> staticGrantOf(const GCT::node_ptr_t &anno);
    std::unordered_map<const GCT::Node *, std::optional<camel::core::attr::AttrSetId>>
        staticGrants_;
    /// The decorators of `func` that are applied to its function value (the ones
    /// staticGrantsOf does not take), outermost first.
    std::vector<GCT::node_ptr_t> appliedDecoratorsOf(const GCT::node_ptr_t &func);
    /// A call of a decorated block (`@d { ... }`: a LINK of a FUNC with decoratedBlock()).
    node_handle_t visitDecoratedBlock(const GCT::node_ptr_t &link, bool unused);
    // The bodies whose value is dropped: a decorated block whose value nothing takes is a
    // function whose value is dropped, as a plain block drops the value of its last statement.
    // The node is a node of the tree being built, read while that tree is still being visited;
    // the set is emptied when a module's body begins, so a node of a finished module cannot be
    // mistaken for one of this module's at the same address.
    std::unordered_set<const GCT::Node *> droppedBodies_;
    // The bodies whose value the position they stand in drops: a function written at a parameter
    // that hands back nothing (`with <f: (item: int) => void>`) ends with a value nothing takes,
    // whether the body is sync or not -- the parameter's type says so, and it is the same rule a
    // body declared `: void` follows (design principles 11.3). The set is emptied when a module's
    // body begins, for the reason `droppedBodies_` is.
    std::unordered_set<const GCT::Node *> droppedByPosition_;
    /// Their graphs, by `GraphId`: a graph is dropped after it is built and its address is reused,
    /// its id is not (camel/runtime/graph_id.h).
    std::unordered_set<uint32_t> droppedGraphs_;
    // The graphs of decorated blocks: written as blocks, they are not functions a program
    // declares, and get no ignored-write check of their own.
    std::unordered_set<const DraftGraphBuilder *> blockGraphs_;
    // Inside a `var` declaration: the names it binds are variables.
    bool declaresVariable_ = false;

    // ---- Reporting several errors without their consequences ----
    // A statement that fails is skipped and the next one is checked (visitExecNode). What the
    // failed statement would have declared is then missing, and every use of it would be
    // reported as an unresolved reference: one mistake, many errors. So the names a failed
    // declaration would have bound are remembered here, by the scope of the declaration, and
    // a reference to one of them fails without a report of its own: the statement using it
    // is skipped (and what *it* declares is poisoned in turn).
    std::map<node_scope_ptr_t, std::unordered_set<std::string>> poisonedNames_;
    bool isPoisonedName(const std::string &name) const;

    // ---- Facts for tools (camel/compile/semantic_recorder.h) ----
    // Null unless the context has a recorder; every report is guarded by it. The origin of
    // the declaration that bound each name, by the scope it was bound in, so that a reference
    // can report which declaration it resolved to. Filled only while recording.
    camel::compile::SemanticRecorder *recorder_ = nullptr;
    std::unordered_map<
        const node_scope_t *, std::unordered_map<std::string, camel::source::origin_id_t>>
        declOrigins_;
    // Reports that `decl` bound `name` (to `node`) in the current scope.
    void
    recordDeclaration(const std::string &name, node_handle_t node, const GCT::node_ptr_t &decl);
    // The declaration a reference to `name` from the current scope resolved to.
    camel::source::origin_id_t declarationOf(const std::string &name) const;
    // Reports the type of the value `res` that visiting `gct` produced.
    void recordResult(const GCT::node_ptr_t &gct, const std::any &res);
    // visit() without the report.
    std::any dispatch(const GCT::node_ptr_t &gct);
    // Functions whose body is in error. One declared without a return type then never gets
    // one, and a call of it would be reported as a call of an incomplete function.
    std::unordered_set<const void *> failedBodies_;

    // An argument of a call: its value node and the expression it was written as. An argument
    // may be written by name (`f(1, by: 2)`, `f<rounds: 8>`, design principles 4.4); the name
    // is resolved against the callee when the call is bound (bindArguments).
    struct Argument {
        node_handle_t node;
        GCT::node_ptr_t expr = nullptr;
        std::optional<std::string> name;
        /// A position a call leaves out between arguments it names (`<out: p, target: 'cpu'>`
        /// with a defaulted parameter between them): it has no node, and the declaration the
        /// call turns out to mean gives it its default (completeWithFor).
        bool left = false;
        /// The value of a variable argument, read where the argument is written: an argument
        /// after it may write the variable (`f(c, g(c))`), and the read is a use of the variable
        /// that comes before that write (design principles 3.3). Unused when the parameter takes
        /// the variable itself, and the read nobody uses is dropped with the graph's other dead
        /// reads.
        node_handle_t early = nullptr;
    };

    using node_modifier_map_t = std::unordered_map<draft_node_ref_t, draft_node_ref_t>;

    // ---- Captures (the graph model, 3.7: a capture port is bound to what it captures) ----
    // A graph (function, lambda, loop part, ...) that uses a value of an enclosing graph
    // holds it in a capture port. The port is bound to the node it stands for, its origin:
    // a node of the enclosing graph the value is computed in, or, for a value of the top
    // level of a module, its node on the root graph. Wherever the graph is called or made a
    // function value, the caller supplies the value of that same origin, as the caller sees
    // it (captureInto): the origin itself when it is in the caller's graph, the caller's own
    // capture port of it otherwise. A name is never looked up again where a function is
    // used: before, `k` was resolved where a function capturing `k` was called, and a local
    // `k` of the caller, or another module's `k`, silently took the place of the right one.
    struct CapturedValue {
        node_handle_t origin;
        node_handle_t port;
        // The name the graph uses it by, for dumps and diagnostics.
        std::string name;
    };
    // The capture ports of each graph, in the order they were made: the order of the closure
    // ports, or, once the graph is called directly, of the with-ports after its declared ones.
    std::unordered_map<DraftGraphBuilder *, std::vector<CapturedValue>> capturedValues_;
    // The origin of each capture port, and the name each origin was first captured by (a
    // variable is named by it in diagnostics).
    std::unordered_map<node_handle_t, node_handle_t> captureOriginOf_;
    // The cells a closure captured by value (design principles 3.5, 197). Their unit is the one
    // thing a body has left to drop once every read of the cell took the value
    // (dropCarriedVariableUnits): no other user names the cell, so nothing is left for it to be.
    std::unordered_set<node_handle_t> valueCapturedCells_;
    // Where each `var` was first captured by a closure of the program, in source offset, and the
    // closure that did it, by the name the closure is shown with. Design principles 3.5 (198) makes
    // the name unassignable from the making of the closure to its last use; the report of a write
    // that lands in that stretch names the closure whose value the write does not reach, so the
    // place and the name are kept together. A capture whose offset is unknown is not kept here: a
    // report needs both ends of the stretch to say what it is about.
    struct CapturedVar {
        size_t capturedAt = 0;
        // The source offset of the closure's last use, or `kNoSourceOffset` where the scan could
        // not answer it. Nothing is reported over a stretch whose end is unknown: a report that
        // guessed the end would refuse a program the design allows (3.5, 198 -- the rule runs from
        // the making of the closure to its last use, and not one byte further).
        size_t lastUse = 0;
        // The one end the design names without an offset: a closure the program put into another
        // value -- a tuple, a struct, an array, a `Ref`, a return -- runs to the rest of the scope
        // (design principles 3.5, 198, third case). Every write that stands after the making is
        // then inside the stretch.
        bool stretchToEnd = false;
        std::string closure;
    };
    std::unordered_map<node_handle_t, CapturedVar> capturedVarOf_;
    // The last use of a closure the program binds to a name, by the FUNC node the closure is
    // written as, with the name it is bound to. A closure written at a call's argument position is
    // used by that call (3.5, 198) and is not a binding, so it is not here; one the program puts
    // into another value is used to the end of the scope, which no offset here stands for, and is
    // carried as `stretchToEnd` instead.
    struct ClosureUse {
        size_t lastUse    = 0;
        bool stretchToEnd = false;
        // The name the program binds the closure to (`let g = () => ...` gives `g`), which is how a
        // report shows it: the graph's own name of an anonymous function is one the compiler made.
        std::string boundName;
    };
    std::unordered_map<const GCT::Node *, ClosureUse> closureUseOf_;
    // The construction node of each graph (the FUNC node it was written as), so that a capture can
    // ask the scan above what the closure's last use is.
    std::unordered_map<DraftGraphBuilder *, const GCT::Node *> graphGctOf_;
    /// Fills `closureUseOf_` out of every module's construction tree: for each closure the program
    /// binds to a name, the offset of the last place the block that binds it names it.
    void scanClosureLastUses();
    // Whether the graph's name is one the compiler made for a body of its own (the generator
    // machine's step function, `__gen_step__`): the rule of design principles 3.5 is about a
    // closure the PROGRAM writes, and the compiler's own closures are not asked about (the case
    // `ok_generator_body_is_not_a_program_closure` keeps that mark visible).
    static bool compilerMadeClosure(const std::string &graphName);
    // Whether this graph is a block the program decorated rather than a closure it wrote: a
    // decorated block is the block as a function of no parameters, passed to its decorators and
    // called where it is written (language reference 7.6), so the write inside it is the block's
    // own write and not a write to a value the closure took. Which of the two a decorator makes it
    // is a question the design does not answer, and this rule does not answer it either: it leaves
    // the shape unreported.
    bool decoratedBlockGraph(const compile_graph_ptr_t &graph) const;
    // Whether a capture of each cell is a capture of its value, decided once per cell
    // (captureByValue): a port's type is the cell's or the value's, and every capture of the same
    // cell has to agree -- the direct call's with-port, the closure the body of the same function
    // becomes, and the graph that forwards one to the other are three places that ask, and two
    // answers for one cell is a graph that passes a value where the callee reads a cell.
    std::unordered_map<node_handle_t, bool> captureByValueOf_;
    std::unordered_map<node_handle_t, std::string> originNames_;
    // The cell of each `var` at the top level of a module, and the resource it is (the module and
    // the name, `counter::cnt`): a body that reads or writes the cell through a capture touches
    // that resource (builder_resources.cpp).
    std::unordered_map<node_handle_t, std::string> moduleVariableResources_;
    // The `with` arguments written after the explicit type arguments being applied
    // (`f::<int><n: 2>`): their count and names choose among generic overloads that differ in their
    // `with` parameters, exactly as they choose among the others (visitTypeApplication). A type
    // application that is not the callee of a binding writes none.
    size_t typeApplicationWithWritten_ = 0;
    camel::core::type::Type *writtenArgumentType(const GCT::node_ptr_t &argument);
    std::vector<std::optional<std::string>> typeApplicationWithNames_;
    // The types of those arguments that are known before the call is chosen (a literal's own type,
    // the type of a name read); nullptr for one that takes its type from the parameter it enters.
    std::vector<camel::core::type::Type *> typeApplicationWithTypes_;
    // The last call through a function value written in a sync block: it may write any variable the
    // value captured, so a read written after it is ordered after it (readVariableThrough).
    node_handle_t lastIndirectCall_ = nullptr;
    std::optional<std::string>
    moduleVariableOf(const runtime::GraphTransaction &transaction, draft_node_ref_t port) const;
    // The value the port of a machine's region stands for: a round takes the sequence it iterates
    // and the states it starts from out of its ports, so the port is that value inside the round,
    // exactly as a capture port is what it captured (design principles 3.7, rule C1). The machine
    // records it here, where a capture origin is recorded, so one answer says what value a port is
    // and the linearity check reads one identity for a loop's state slot and the value handed to
    // it.
    //
    // It is a table of its own rather than `captureOriginOf_`, which also says what a WRITE to the
    // port writes (builder_expr.cpp, `recordWrite`): a write to a round's port writes the round's
    // state, not the value the state started from.
    std::unordered_map<node_handle_t, node_handle_t> machinePortOrigin_;
    // Graphs whose function value has been made (a DATA node of the function, or a FILL of it
    // with its captures). The value holds the captures the graph had then, so the graph
    // cannot take one more.
    std::unordered_set<DraftGraphBuilder *> valueUsedGraphs_;
    // The graphs made to forward a call of a function whose captures are values (a function the
    // program also makes a value of, `forwardingGraphOf`): they hold those values, so their own
    // captures of the same variables are values too.
    std::unordered_set<DraftGraphBuilder *> valuePortGraphs_;
    // The captures refused so (CaptureAfterRecursiveCall), each reported once.
    std::set<std::pair<DraftGraphBuilder *, node_handle_t>> lateCaptures_;
    // A direct call of a graph (a FUNC node): its captures are passed as With inputs after
    // the declared `with` arguments, in the order of the callee's capture ports. Each one is an
    // edge of the call from the moment it is made (`addCaptureSite`): the value a call is handed
    // is the call's `with` input, and not a node a table remembers, so the fold and the erasure
    // rewrite it like any other edge and nothing here has to keep a node alive.
    //
    // What the table still says is a question about the call, not about a value: which call is
    // still owed captures, and how many of its `with` inputs are captures. The captures a callee
    // makes after the call was built -- a recursive function that calls itself before it uses a
    // value -- are linked by the link step (`linkCaptureSites`) once the module is built, and the
    // captures made while the call was built are moved behind the call's declared `with` arguments
    // there, which its own arguments write after the callee is visited.
    struct CaptureSite {
        compile_graph_ptr_t caller;
        node_handle_t call;
        compile_graph_ptr_t callee = {};
        // How many of the call's `with` inputs are its captures: the last that many, once the
        // link step has placed them (`placed`).
        size_t linked = 0;
        // How many `with` inputs the call had when the captures were appended, so the link step
        // knows which ones to move behind the declared `with` arguments.
        size_t firstCapture = 0;
        // Whether the link step has placed those captures already.
        bool placed = false;
    };
    std::vector<CaptureSite> captureSites_;
    /// The value of `origin` as `graph` sees it: `origin` when it is a node of `graph`;
    /// otherwise the capture port of `graph` bound to it, made (with the ports of the graphs
    /// between `graph` and the origin's graph) when there is none yet. `name` is the name
    /// the new ports are shown with.
    ///
    /// `capturing` is the graph the capture is made *for*, carried through the walk up so that
    /// the report can name it: the outermost `graph` of this call, which is not `currGraph_`
    /// when the caller captures on a callee's behalf (`linkCaptureSites`), and it is the pair
    /// (capturing, origin's graph) that says which record was made of a value that graph cannot
    /// reach. The walk itself reads only `graph`.
    node_handle_t captureInto(
        const compile_graph_ptr_t &graph, node_handle_t origin, const std::string &name,
        DraftGraphBuilder *capturing = nullptr);
    /// Whether the graph being built is `origin`'s own graph or one of its inner graphs, so that
    /// a capture of `origin` here is a capture this graph can make.
    ///
    /// The question is a condition on the *caller*, not on `captureInto`: a capture is named by
    /// the graph that makes it, so the places that hand a callee's captured variables to a call
    /// ask it first. A function value made in another function carries its captures inside it --
    /// what is handed over is the value, not the cells -- and the cells cannot be named here
    /// (`addArgumentCaptures` asks the same question for a function-typed argument).
    bool enclosesOrigin(node_handle_t origin) const;
    /// Whether a capture `graph` makes of `origin` is a capture of its value rather than of its
    /// cell (design principles 3.5, 197): the value everywhere the rule governs the write. A cell
    /// stays a cell in these shapes only: a `var` parameter (the caller's cell), a module-level
    /// `var` the program is not making a value of the function for, the generator machine's step
    /// function and a decorated block (there the write has to land in the cell). Handing the name
    /// to a call is NOT one of them: a `var` parameter is passed in by value and passed back by
    /// value (3.5, 192), and where the closure stands at that call's argument position its last use
    /// is the call, so 3.5 (198) reports nothing and the program is legal.
    /// Decided once per cell (`captureByValueOf_`): every capture of one cell has to
    /// answer the same.
    bool captureByValue(const compile_graph_ptr_t &graph, node_handle_t origin);
    /// The answer `captureByValue` records for a cell, worked out once: whether a capture of it is
    /// a capture of the value it holds rather than of its cell (design principles 3.5, 197).
    bool decideCaptureByValue(const compile_graph_ptr_t &graph, node_handle_t origin) const;
    /// The name a capture of `origin` is shown with: the qualified name of a top-level value
    /// (with its module when it is not the current module's), `fallback` otherwise.
    std::string captureNameOf(node_handle_t origin, const std::string &fallback) const;
    /// Design principles 3.5 (197, 198): a closure holds the VALUE a name had when it was made,
    /// not a place, so the name may not be written from then until the closure's last use. Three
    /// ways a write is written, and three reports, all made here:
    ///   - the closure's own body writes the name (`throughCall` false, the cell is one of the
    ///     graph's capture ports);
    ///   - the body that declares the name assigns it again (`throughCall` false, the cell is the
    ///     declared one and a closure captured it earlier);
    ///   - the body hands the name to a call whose `var` parameter writes it back (`throughCall`
    ///     true: design principles 3.5, 192 -- the write-back is an assignment written at the
    ///     call).
    /// A name of the top level of a module is left alone: its rule is the module `var`'s, not this
    /// one. Throws BuildAbortException after reporting.
    void requireCapturedNameWritable(
        node_handle_t cell, const std::string &name, bool throughCall,
        camel::source::origin_id_t at);
    /// Whether `node` is a name the closure being built captured from a body around it (design
    /// principles 3.5, 197): the closure holds the value the name had when it was made, so nothing
    /// is written through it -- neither the name itself nor a path that starts at it. The closures
    /// the compiler makes for itself, a decorated block and a name of a module's top level are not
    /// asked about (`requireCapturedNameWritable` says why). The one answer both the capture rule's
    /// report and `isWritableNameRoot` read.
    bool closureCapturedName(node_handle_t node) const;
    /// Whether `value` is what the `var` name `name` stands for now (a value, not a cell):
    /// the one question the capture asks of a name it captures, so that the rule of design
    /// principles 3.5 (198) holds for a name that has no cell to be keyed by.
    bool isSsaValue(node_handle_t value, const std::string &name) const;
    /// Whether `node` is a capture port whose captured name is a `var` of the graph around it
    /// (`captureOriginOf_`). A capture port carries the value the name had where the closure was
    /// made (design principles 3.5, 197), so it is not a variable of the graph that reads it --
    /// and every rule that answers "this name cannot be written" has to keep asking about the
    /// name the port stands for, or it stops being asked at all where the capture is by value.
    bool capturePortOfAVariable(node_handle_t node) const {
        const auto port = captureOriginOf_.find(node);
        return port != captureOriginOf_.end() && isVariable(port->second);
    }
    /// Records that the port `port`, made by a machine for a region of a loop, stands for the
    /// value `origin` the machine was handed (the sequence it iterates, the state it starts
    /// from). Written where a capture origin is written, so one table says what value a port is
    /// (`machinePortOrigin_`).
    void noteMachinePortOrigin(node_handle_t port, node_handle_t origin);
    /// Registers the direct call `call` of `callee` in the current graph: each capture the callee
    /// has now is linked as one of the call's `with` inputs straight away (`captureValueOf`), so
    /// the value a call is handed is an edge of the graph from the start. The site that is kept is
    /// a question about the call -- which capture still has to be linked -- and names no value.
    void addCaptureSite(node_handle_t call, const compile_graph_ptr_t &callee);
    /// The value the call is handed for one capture of the callee, as the current graph sees it: a
    /// capture of a cell is that cell's nearest write (`valueVersionOf`), and a capture of a value
    /// is a read of the variable where the call stands, never the cell (design principles 3.5,
    /// 197).
    node_handle_t captureValueOf(const CapturedValue &captured);
    /// The link step for captures: puts the captures a call was given while it was built behind its
    /// declared `with` arguments (the callee's with-ports in order), then passes every direct call
    /// the captures its callee made after the call was built, until nothing changes.
    void linkCaptureSites();
    // The decorated form of each function declared with decorators, by its own graph.
    std::unordered_map<DraftGraphBuilder *, compile_graph_ptr_t> decoratedOf_;
    // The closure each fault-isolation value wraps (`attempt(f)`), by the graph that value's
    // signature belongs to. The transform's own body is the marked call of that closure, and the
    // closure reaches it through a capture port -- a value the walk cannot follow back to a
    // function -- so the graph's reach is measured from the closure's own body instead
    // (`footprintOf` reads this first; the signature is still the measurement, never a written
    // set).
    std::unordered_map<DraftGraphBuilder *, compile_graph_ptr_t> faultIsolationBodies_;
    // The functions that stand for library operators named as values (operatorValueGraphOf),
    // by operator URI and signature.
    std::unordered_map<std::string, compile_graph_ptr_t> operatorValueGraphs_;
    std::unordered_map<DraftGraphBuilder *, node_modifier_map_t> nodeModifierMaps_;
    // With-arguments bound to a callee by `f<a, b>`, consumed when the callee is invoked. Kept
    // beside the graph rather than as edges: the callee node is a value (a function literal, a
    // closure FILL whose with-inputs are its captures) that the binding must not alter.
    std::unordered_map<node_handle_t, std::vector<Argument>> boundWithArgs_;
    // The callee expression of such a binding, for the binding used as a value
    // (partialApplicationOf builds the call from it).
    std::unordered_map<node_handle_t, GCT::node_ptr_t> boundWithCallee_;
    // The `f<w>` expression that made the binding. Everything the partial application makes is
    // located there: the expression itself, not the statement it is written in (1.6).
    std::unordered_map<node_handle_t, GCT::node_ptr_t> boundWithOrigin_;
    // The candidates of such a binding when the pass being used has several and the position
    // has not chosen one. The ambiguity is reported when the binding is refused for
    // good (rejectUnappliedBinding): visiting a value first must not preempt the position
    // that may still say which function is meant (`apply(scale<2>, 1.5)`).
    std::unordered_map<node_handle_t, std::vector<camel::core::type::FunctionType *>>
        ambiguousBindings_;
    // The default of a parameter (design principles 4.4): the constant a call
    // fills in when it leaves the parameter out, and the expression it was written as (where a
    // diagnostic about it points). Evaluated once, where the declaration is, and the same value
    // goes into every call: a default is never evaluated at a call site, and it is not part of
    // the function's type, so a function value made from the declaration does not carry it.
    // Ordinary parameters and `with` parameters follow the same rule, each aligned with its own
    // parameter list.
    struct ParameterDefaultValue {
        data_ptr_t data;
        GCT::node_ptr_t expr;
    };
    struct DeclarationDefaults {
        std::vector<std::optional<ParameterDefaultValue>> with;
        std::vector<std::optional<ParameterDefaultValue>> norm;
    };
    // Keyed by the declaration's graph (an instance for a generic declaration) or by the
    // template of a generic declaration.
    std::unordered_map<const void *, DeclarationDefaults> defaults_;
    /// A native operator's declaration has no graph of its own: a call reaches it through the
    /// operator group, which carries the URI of each of its entries. The defaults of such a
    /// declaration (a `#op` line with `with <p: int = 8>`) are kept under that URI.
    std::unordered_map<std::string, DeclarationDefaults> nativeDefaults_;
    /// A function value made by explicit type arguments (`f::<int>`) is instantiated where it is
    /// written, so the call cannot reach the declaration's graph: the defaults are kept under
    /// the value here. A value that is then bound to a name carries no defaults, as any function
    /// value does (design principles 4.4).
    std::unordered_map<node_handle_t, DeclarationDefaults> defaultsOfValue_;
    /// The static node that carries a declaration's default into a graph, so that every call in
    /// that graph which leaves the parameter out reads the one node: the value is computed once,
    /// at the declaration, not once per call. Keyed by the graph, then by the default's
    /// expression (one per parameter of a declaration).
    std::unordered_map<const void *, std::unordered_map<const void *, node_handle_t>> defaultNodes_;
    /// What a `Scratch` trial arm records that would otherwise outlive it. A trial arm builds
    /// through the real draft -- the receiver it has to try is a node of that draft -- so the arm's
    /// nodes are deleted with the arm (`visitPipeLink`), and **a record that outlives the arm names
    /// a node the arm deletes**: the next build to ask for that record would read the type of a
    /// node its graph no longer holds. A record made while a trial is open goes into the trial's
    /// own layer, and the layer is dropped whole with the arm -- not entry by entry, because the
    /// arm's records are exactly the layer. Scanning the tables by node id afterwards cannot stand
    /// in for this: a handle a frame holds by reference (`pipe_->receiver`, the `Argument` vector
    /// being filled) is in no table at all, so the record layer is the side this has to be fixed
    /// on.
    struct ScratchLayer {
        /// The default's expression, within the graph the layer belongs to, to the static node that
        /// carries it. The graph is not part of the key: one trial is open on one graph.
        std::unordered_map<const void *, node_handle_t> defaultNodes;
    };
    std::vector<ScratchLayer> scratchLayers_;
    /// The static node that carries the default `expr` into this graph: the trial's record while a
    /// trial is open, the graph's own record otherwise. Null when neither has one.
    node_handle_t recordedDefaultNode(const GCT::node_ptr_t &expr) const;
    /// Records `node` as this graph's carrier of the default `expr`, in the trial's layer while a
    /// trial is open and in the graph's table otherwise.
    void recordDefaultNode(const GCT::node_ptr_t &expr, node_handle_t node);
    /// Evaluates the defaults `decl` writes and keeps them under `owner` (a graph or a generic
    /// template). `parametersInScope` is false when the declaration's own parameters are not
    /// names of the scope (a declaration at a module's top level): a default that reads one is
    /// then reported as not constant, not as an unknown name.
    void evaluateDefaults(
        const GCT::node_ptr_t &decl, FunctionType *funcType, const void *owner,
        bool parametersInScope);
    /// The defaults of a callee, when the callee is one declaration: its graph, or the template
    /// of a generic declaration. Null for a function value, an operator, or an overload set.
    const std::vector<std::optional<ParameterDefaultValue>> *
    defaultsOfCallee(node_handle_t callee, bool isWith) const;
    /// One declaration a name stands for: the names of its parameters -- `with` ones first, then
    /// the ordinary ones -- and the owner its parameter defaults are kept under (a graph, a
    /// generic template, or the URI of a native rule).
    struct CalleeDeclaration {
        const void *owner = nullptr;
        /// A native rule's URI: a default of a body-less declaration is kept under it
        /// (`nativeDefaults_`), the one name the call and the declaration share.
        std::string uri;
        std::vector<std::string> withNames;
        std::vector<std::string> normNames;
        /// Whether the declaration gives every parameter a name: one that does not is one a named
        /// argument cannot reach, and the call is refused rather than bound to a guess.
        bool readable = false;
    };
    /// The declarations a callee stands for and the name they are written under: a generic
    /// function's templates, the graphs of a name with several functions, or the rules of an
    /// operator group. Null for a value and for a name with one Camel declaration (whose call
    /// reads its signature).
    struct CalleeSet {
        std::string label;
        std::vector<CalleeDeclaration> declarations;
    };
    std::optional<CalleeSet> declarationsOfCallee(node_handle_t callee) const;
    /// Whether one of the declarations gives the parameter at `position` of `isWith`'s list a
    /// default. A call whose callee is several declarations fills no default (one declaration
    /// writes it), so it reports the parameter instead.
    bool anyDeclarationDefaults(const CalleeSet &set, size_t position, bool isWith) const;
    /// Binds the arguments written at a call to the callee's parameters: a name to the parameter
    /// it names, an omitted parameter to its default (design principles 4.4). Reports an unknown
    /// name, a parameter given twice, and a parameter left without a value. `isWith` selects the
    /// `with` parameters or the ordinary ones; the rule is one rule.
    ///
    /// The list comes back in the declaration's order and as long as the declaration's parameter
    /// list, which is the one order the call reads by index: `parameterOf(i)` in the deferred
    /// typing, the edges, and the types the call builds from them. `signature` is the callee's
    /// signature where the call knows it (the same one the caller computed): the names are
    /// resolved against it, and its absence is the unknown-callee report. The types are not
    /// filled here: they follow the nodes, in that same order, where the call builds them once
    /// the deferred arguments have their nodes.
    void bindArguments(
        std::vector<Argument> &inputs, node_handle_t callee, const GCT::node_ptr_t &call,
        FunctionType *signature, bool isWith);
    /// The `with` arguments of a call completed for one declaration of a set of overloads: the
    /// ones written, and the default the declaration registers for every parameter the call left
    /// out, at the end or between named ones. False when the declaration takes fewer parameters
    /// than the call writes, or has no default for a position the call leaves out: the declaration
    /// is then not one the call can mean (design principles 4.4: a parameter with a default may be
    /// left out). `types` is rebuilt from the completed arguments. `owner` is the declaration's
    /// graph or template, `uri` the name of a native one.
    bool completeWithFor(
        const void *owner, const std::string &uri, FunctionType *signature,
        std::vector<Argument> &inputs, camel::core::type::type_vec_t &types);
    /// Binds the named arguments of a call whose callee is several declarations, where no single
    /// signature answers for which parameter a name is (design principles 4.4). The parameter at a
    /// position carries the same name in every declaration of the set, so a name the call writes
    /// means one position there and the argument is placed at it; a name no declaration has, a
    /// name different declarations give to different positions, and a name at a position a
    /// declaration names differently are refused, as is a call that leaves a parameter of the set
    /// without a value (a default is written by one declaration, and the call does not say which
    /// one it means).
    void bindNamedArgumentsToDeclarations(
        std::vector<Argument> &inputs, const CalleeSet &set, const GCT::node_ptr_t &call,
        bool isWith);
    // Variables: the nodes bound by `var` (declarations, `var` parameters, the ports that capture
    // them). Such a node does not hold a value but the variable's cell (TupleType::cell), which
    // is what a `var` parameter or a capture receives; a value is read out of it by `:var/get`
    // and stored by the assignment operators. Every other named node is an immutable value
    // (`let`, a parameter without `var`).
    std::unordered_set<node_handle_t> variables_;

    /// A `var` whose declaration is built as a value and not as a cell:
    /// the name is
    /// bound to the value in `nodeScope_`, an assignment rebinds the declaration
    /// (`ssaAssignmentOf`), and no cell is made, so nothing reads or writes one. The environment is
    /// one table -- a declaration is the unit, a region holds its declarations, and the
    /// value each stands for now is that declaration's (`ssa_env.h`); a write, a branch's JOIN and
    /// a loop head's phi all go through it, and no other table of SSA values exists.
    SsaEnv ssa_;
    /// The body of the innermost region being built, innermost last: the function body, an arm's
    /// body, a loop's body. A `var` declared in it may be SSA when the scan of that body says so.
    std::vector<const GCT::Node *> regionBodies_;
    /// What the scan says about one declaration, in the two shapes a declaration of a value has:
    /// `asValue` -- a value when every use stays
    /// in a region that carries one; and `asHandle` -- the answer a `var` whose value is a counted
    /// handle takes, which a use that only reads the name across a closure's body does not rule
    /// out. A handle is a value (design principles 3.3, 3.5): a closure that reads the name
    /// captures the handle itself, and no cell is shared. A write across such a region, a `var`
    /// parameter's write-back and an in-place update of a place keep the cell, in both answers: a
    /// write needs somewhere to land that a captured value cannot give.
    /// Why the scan answered "not a value": the kind of region a use of the name crossed, which is
    /// the class of shape the new lowering names when it refuses a `var` it cannot lower, or the
    /// shape the walk met in the declaration itself -- a write of one of its places, which needs
    /// somewhere to land and a value is not such a place. `None` when nothing ruled it out.
    enum class SsaRefusal : uint8_t {
        None,
        Arm,
        LoopCarried,
        Captured,
        PathWrite,
        ExportedValue,
        VarArgument
    };
    struct SsaAnswer {
        bool asValue  = true;
        bool asHandle = true;
        SsaRefusal refusal = SsaRefusal::None;
    };
    /// The scan of each body: for every `var` declaration in it, the two answers.
    std::map<const GCT::Node *, std::unordered_map<const GCT::Node *, SsaAnswer>> ssaScan_;
    /// Set while the link a compound assignment rebuilds (`a = a op b`) is being written, so that
    /// the write it performs is not reported as a value nobody reads.
    bool inCompoundAssignment_ = false;
    /// The declarations that decide eligibility, once, at the declaration: a `var` is SSA exactly
    /// when every read and every write of its name lies in the region that declared it (no join,
    /// no loop head, no arm), no path of it is written, and the name is never handed to a `var`
    /// parameter, which writes a caller's cell back. Decided by one walk of the body, before any of
    /// it is built, so the decision does not depend on how the body is built.
    std::unordered_map<const GCT::Node *, SsaAnswer> scanBodyForSsa(const GCT::Node *body);
    /// `aHandle` says which answer the caller wants (see `SsaAnswer`): every other caller asks for
    /// the one a declaration of a plain value takes.
    bool ssaDeclarationIsEligible(
        const GCT::node_ptr_t &decl, const std::string &name, bool aHandle = false);
    /// The class of shape that rules the declaration out of being a value, for the new lowering's
    /// refusal: the kind of region a use of the name crossed. `None` when nothing does.
    SsaRefusal ssaDeclarationRefusal(const GCT::node_ptr_t &decl);
    /// What the value a callee name denotes is, as far as this layer can say before the call is
    /// built: a function of the program, whose signature the declaration carries; an operator
    /// group, whose type the arguments choose; or nothing this scan can name.
    ///
    /// A `var` position is a property of a function type, so the answer to "does this call write
    /// this argument back" is read off the value the name stands for -- its signature when it is a
    /// function, its kind when it is a set of overloads -- never off the spelling of the name. The
    /// spelling only says *which* value is meant (`calleeValueOf`), through the same layers
    /// `visitDRefNode` resolves them in.
    enum class CalleeValueKind : uint8_t { Unknown, Operator, Function };
    struct CalleeValue {
        CalleeValueKind kind = CalleeValueKind::Unknown;
        std::vector<const FunctionType *> signatures;
    };
    /// The value the callee node names: this module's own functions, then what its imports bring
    /// (design principles 10.2, layers 2 to 5), and the groups the compiler made for operators it
    /// knows by id. Answered `Unknown` for a name whose value this layer cannot see -- a generic, a
    /// decorated function, an exported value, or a name nothing declares.
    CalleeValue calleeValueOf(const GCT::Node *callee);
    /// Whether an argument at `index` of `call` stands at a `var` parameter, which writes the
    /// argument back: the callee's function type says, and a callee this scan cannot name is
    /// answered as one that may write (a write-back lost to a value is a wrong program, a cell
    /// costs one unit). `definite` says the answer came from a signature this scan read, which is
    /// what the new lowering needs to answer the write-back as a value (`varArgumentCellOf`).
    bool argumentMayWriteBack(
        const GCT::Node *call, size_t index,
        const std::vector<std::unordered_map<std::string, const GCT::Node *>> &scopes,
        bool *definite = nullptr);
    /// Whether the callee of `call` reads the parameter at `index` inside a branch's arm: a read
    /// there is answered by the branch's join, so a write-back the call leaves in a cell has no
    /// place to be read from there, and such a call is refused instead of carried as a value.
    /// Answered `true` for every callee this scan cannot read -- a shape it cannot read keeps the
    /// refusal it had before a write-back was carried as a value at all.
    bool calleeReadsVarParamInArm(const GCT::Node *call, size_t index);
    /// Whether `name` stands for a value built as SSA: such a name is not a constant the compiler
    /// knows, the same way the cell it stands for was not (what it holds may be another value by
    /// the time an unrolled loop or a static key runs).
    bool nameIsSsa(const std::string &name) const;
    /// `x = e` where `x` is SSA (NodeKind::ASSIGN, form Plain or Rebuilt): the write is the new
    /// value, and nothing is stored. Null when the node is not such a write.
    node_handle_t ssaAssignmentOf(const GCT::node_ptr_t &gct);

    /// A `var` handed to a call at a `var` parameter: a `var` parameter is a value passed in and a
    /// value passed back (design principles 3.5: `f(x)` with `var y` is `x = f'(x)`, and the
    /// parameter's final value *is* a return value). So the call is handed a cell made for it,
    /// holding the name's current value, and the value the callee leaves in that cell is the
    /// name's next version -- taken by the next read or write of the name
    /// (`flushVarArgumentWriteBack`). The cell belongs to the call: no read of the name goes
    /// through it and no later call shares it.
    struct VarArgumentWriteBack {
        /// The cell the call was handed for this argument.
        node_handle_t cell = nullptr;
        /// The call that writes it. The read that takes the write-back is
        /// `:var/after(cell, call)`, the same edge a read of a variable after a call through a
        /// function value takes (`variableAfterCall`), so the call runs before that read.
        node_handle_t call = nullptr;
    };
    std::unordered_map<SsaEnv::decl_key_t, VarArgumentWriteBack> varArgumentWriteBack_;
    /// The cells `varArgumentCellOf` made, so the call's own checks can tell one from the cell of a
    /// declaration (`isVarArgumentCell`).
    std::unordered_set<node_handle_t> varArgumentCells_;
    /// Whether `node` is the cell a call was handed for one of its `var` arguments.
    bool isVarArgumentCell(node_handle_t node) const {
        return node != nullptr && varArgumentCells_.count(node) != 0;
    }
    /// The cell this call hands to a `var` parameter in place of the name's value, and the pending
    /// write-back it stands for.
    node_handle_t
    varArgumentCellOf(const SsaEnv::Entry *entry, node_handle_t value, node_handle_t call);
    /// Takes the write-back a call left in its cell, if the name has one pending: the name is
    /// rebound to the value the callee left, and this write reaches the arm's record and the loop
    /// head the way any other write does.
    node_handle_t flushVarArgumentWriteBack(const std::string &name);

    /// A `var` that does not escape becomes SSA: every read takes the value of the write that made
    /// it, and no read node is left reading the cell. A `var` that escapes -- captured by a
    /// closure, handed out as a `var` argument, or a `var` parameter of this graph -- keeps its
    /// cell: the value cannot carry a write back across that boundary, so there has to be a place
    /// the write lands. `variableReadSource_` records, per read node, the writer it reads from
    /// (the cell itself when nothing has written yet) and the cell it belongs to; knownCellUsers_
    /// holds the users of a cell this builder recorded (its reads and its stores), so a cell with
    /// any other user
    /// (:var/take, a call, a capture port) is left as a cell.
    struct VariableRead {
        node_handle_t source = nullptr;
        node_handle_t cell   = nullptr;
    };
    std::unordered_map<node_handle_t, VariableRead> variableReadSource_;
    std::unordered_set<node_handle_t> knownCellUsers_;
    /// Which lowering this builder does (`camel --lowering`): the cell lowering, or the SSA one
    /// that makes no cell at all. Handed in when the builder is made, and never asked of a
    /// process-wide switch afterwards: a second answer anyone can set and anyone can read is the
    /// same fault an environment variable is.
    LoweringMode lowering_ = LoweringMode::Legacy;
    /// The exits a cell was written at, in the order the writes were recorded, for the writes that
    /// are not a call's (recordWrite's `throughCallee` false): a straight-line write of the body.
    /// The fold asks which of them stands before a read, because that is the value the read sees; a
    /// write only a call made is not a statement of this body and is not ordered here.
    std::unordered_map<node_handle_t, std::vector<node_handle_t>> writesOf_;
    std::unordered_set<node_handle_t> escapingVariables_;
    // Variables whose only reason for standing in `escapingVariables_` is that a write handed them
    // to `__assn__` as a `var` argument (requireMutableArgument records that, because the
    // operator's first parameter is two-way). A write is not an escape: the assignment does not
    // exist after the call, so it cannot hold the cell. They stay out of SSA only while something
    // else keeps them a cell -- a closure capturing them, a `var` argument to a user function,
    // or a write written inside a loop, which is carried state (design principles 3.5: a write to
    // an outer `var` in a loop body becomes the loop's carried state, so there is no straight-line
    // write for the fold to stand in). The fold reads this set.
    std::unordered_set<node_handle_t> writeOnlyEscaping_;
    /// ① first cut: a `var` is bound to a version -- the value it now holds -- rather than to a
    /// cell made at its declaration. The binding records the epoch it was made in (contextEpoch_,
    /// raised where an arm's body, a loop's body or a graph begins). A read or a write met in
    /// another epoch has left the context that declared the name: the cell the declaration would
    /// have made is made then (materializeCell) and the name takes the cell path from that use on;
    /// a use in the same epoch reads the version, and a write in the same epoch rebinds it, so
    /// nothing is stored. The name itself resolves through `insertNode`'s scope as it always did;
    /// the binding is keyed by the node that name stands for, so a block's end drops it with the
    /// name and an inner `var` of the same name shadows the outer one the same way.
    struct VersionBinding {
        uint32_t epoch = 0;
        GCT::node_ptr_t decl;
        std::string name;
        /// The region the declaring context inserts into. The cell is made there and not where the
        /// use that asks for it stands: a use inside an arm stands in the arm's region, and a
        /// `:var/new` there is one the body's `:var/get` may not read (the branch-arm invariant).
        uint32_t region = 0;
    };
    std::unordered_map<node_handle_t, VersionBinding> versionBound_;
    /// Raised where a context other than the declaring one begins: an arm's body, a loop's body,
    /// a graph (a closure's body, a function's). Monotone: raised, never lowered.
    uint32_t contextEpoch_ = 1;
    /// The binding `version` stands for, or nullptr when the node is no version a `var` name holds.
    const VersionBinding *versionBindingOf(node_handle_t version) const;
    /// The cell the declaration would have made -- `:var/new` over the version the name stands for
    /// now -- with the name rebound to it. Called where a read or a write of the name is met in
    /// another epoch than the one the binding was made in.
    node_handle_t materializeCell(node_handle_t version);
    /// Binds `name` to `node` in the innermost scope that has the name (a write rebinds it).
    void rebindNode(const std::string &name, node_handle_t node);
    /// The value a branch carries for a `var` its arms wrote: the cell, and the JOIN the branch's
    /// value is. A write inside an arm is the branch's result (design principles 3.5),
    /// so a read written after the branch takes that join and no `:var/get` is made.
    /// It is recorded here rather than inferred from the JOIN's kind: a branch that carries a value
    /// of its own is a join too, and it is no version of any variable. A later straight-line write
    /// of the same variable replaces it (recordWrite).
    std::unordered_map<node_handle_t, node_handle_t> carriedVersions_;
    /// The `var`s a loop body wrote, which the loop carries as states of its own (visitLoopNode;
    /// design principles 3.5: "a write to an outer `var` in a loop body becomes the loop's carried
    /// state"). While the body is built, the name of such a `var` is a port of the body's region,
    /// and a write to it is the round's next value, not a store: `loopStatePorts_` says which cell
    /// a body port stands for, `loopStateWrites_` holds the value the body wrote to the port in
    /// this round (a read after that write takes it, as it takes a straight-line write's value).
    std::unordered_map<node_handle_t, node_handle_t> loopStatePorts_;
    std::unordered_map<node_handle_t, node_handle_t> loopStateWrites_;
    /// The `var`s the loop being built carries as values rather than as cells are the
    /// SSA environment's: the body's region binds the name to a port and `SsaEnv::Entry::port`
    /// holds it, so a write of the name there is the round's next state and nothing about the head
    /// is written on the side. The head's phi is that port: its two sources are the value the name
    /// had where the loop is written and the value the body's last round wrote, and neither is a
    /// cell. A write of such a name is a rebinding (`ssaAssignmentOf`) that is also the round's
    /// next value
    /// (`loopStateWrites_`, the same table the cell path uses), and after the loop the name is
    /// rebound to what the head hands out (`visitLoopNode`).
    /// A write of `name`, where a loop head of this build carries it as a value: the round's next
    /// value is `value`. Does nothing when no loop head carries the name -- a write of a `var` that
    /// is not loop state, of a name a closure captured, or of a name the enclosing loop keeps as a
    /// cell. Called from every place that rebinds the name, so that a write inside an arm of the
    /// body (a join) or inside a loop body of the body (its own head) reaches the head too.
    void noteLoopStateWrite(const std::string &name, node_handle_t value);
    /// `ASSIGN(Plain, DREF <name>, value)` where `<name>` is one of those ports: the value
    /// written is the loop's next state for that `var`, so the statement makes no store and the
    /// call of the assignment operator is not built at all. Null for everything else.
    node_handle_t loopStateAssignmentOf(const GCT::node_ptr_t &gct);
    /// A `var` a loop's body writes: the state the loop carries for it (design principles 3.5).
    struct LoopCarriedState {
        /// The cell the `var` is, when the body's name still is one; null for a value.
        node_handle_t cell = nullptr;
        /// The value the loop starts from: the `var` as it stands where the loop is written.
        node_handle_t start = nullptr;
        std::string name;
        /// The body's port for the state, once the body's region declares it.
        node_handle_t port = nullptr;
        /// The state is a value, not a cell: the body's name is the port, a write rebinds it and is
        /// the round's next value, and the head's phi is the port.
        bool asValue = false;
    };
    /// The two tables a loop keeps for the `var`s its body writes, saved when the loop starts and
    /// put back when it is built: a loop written in a body of its own has its own. A record this
    /// loop wrote on an enclosing head's port is that head's next value, not this loop's -- the
    /// port outlives this loop -- so it goes back with the value the body wrote.
    class LoopStateTables {
      public:
        explicit LoopStateTables(Builder &self)
            : self_(self), outerPorts_(self.loopStatePorts_), outerWrites_(self.loopStateWrites_) {
            for (const auto &entry : self.loopStatePorts_) {
                enclosing_.insert(entry.first);
            }
            for (const node_handle_t port : self.ssa_.portsInScope(self.nodeScope_)) {
                enclosing_.insert(port);
            }
        }
        ~LoopStateTables() {
            for (const auto &entry : self_.loopStateWrites_) {
                if (!enclosing_.contains(entry.first)) {
                    continue;
                }
                outerWrites_[entry.first] = entry.second;
            }
            self_.loopStatePorts_  = std::move(outerPorts_);
            self_.loopStateWrites_ = std::move(outerWrites_);
        }
        LoopStateTables(const LoopStateTables &)            = delete;
        LoopStateTables &operator=(const LoopStateTables &) = delete;

      private:
        Builder &self_;
        decltype(Builder::loopStatePorts_) outerPorts_;
        decltype(Builder::loopStateWrites_) outerWrites_;
        std::unordered_set<node_handle_t> enclosing_;
    };
    // What each direct call hands on beside its return value (callValueTypeOf): the mask of the
    // callee's capture table that says which variables it writes, and, per call, the versions of
    // those this graph holds and the access node of each part made so far. Part 0 is the return
    // value, which only a call that writes something has; `parts[0]` is null for one that does
    // not, and such a call's value stays the node itself.
    std::unordered_map<node_handle_t, uint32_t> callWriteMasks_;
    struct CallValue {
        /// One version the call hands back: the variable it is of, as this graph holds it, and the
        /// position of that version in the call's value (0 for the first one the callee writes). A
        /// written capture whose cell belongs to a graph this one does not enclose has a position
        /// like any other -- the mask numbers the slots -- and no version here: nothing stands in
        /// for it, so a read of that variable finds no version rather than an empty one.
        struct Version {
            node_handle_t variable;
            /// Which of the versions this is: the count of set bits before it in the mask, which is
            /// the order they are handed on in (callValueTypeOf).
            uint32_t position = 0;
        };
        std::vector<Version> versions;
        /// How many versions the call hands back: the numbers set in its mask. Counted from the
        /// mask and not from `versions`, because the mask is the record of the slots and a slot
        /// this graph cannot fill is one of them (GCFuncRef::reserved packs the value from it).
        uint32_t versionCount = 0;
        std::vector<node_handle_t> parts;
        bool hasReturn = true;
    };
    std::unordered_map<node_handle_t, CallValue> callValues_;
    void collapseNonEscapingVariableReads();
    /// The unit of a `var` whose write a branch carried as its own value (carriedVersions_) and
    /// that nothing reads any more: its stores, the `:var/new` cell and the value the cell was made
    /// with. Each node goes only when it has no user left of any kind -- the stores are read by the
    /// JOIN that carried them and by each other through their order edges, the cell by its stores,
    /// and the value the cell was made with by the cell -- so the walk repeats until nothing more
    /// loses its last user. A cell that is still shared (captured, a `var` parameter, handed to
    /// a call, still read) keeps its unit.
    void dropCarriedVariableUnits();
    // What the compiler knows about a node's value beyond static data, for operators whose
    // result type follows constant arguments (StaticArg). `typeFoldedValues_`: the value of an
    // operator result that its argument types fix (its type folder), e.g. the shape
    // of a tensor whose type carries it. `arrayElementStatics_`: for an array written in place
    // with some elements computed (`[n, 3]`), the elements that are constants. The graph is not
    // changed by either: the operator and the FILL stay, std::opt folds them later.
    std::unordered_map<node_handle_t, slot_t> typeFoldedValues_;
    std::unordered_map<node_handle_t, std::vector<std::optional<slot_t>>> arrayElementStatics_;
    std::deque<camel::core::mm::RootHandle> typeFoldedRoots_;
    camel::core::type::StaticArg staticArgOf(node_handle_t node) const;
    // The source text of the expression `expr` when it is short and on one line; empty
    // otherwise. For diagnostics that suggest source text.
    std::string sourceTextOf(const GCT::node_ptr_t &expr) const;
    // `type` as a diagnostic should name it, when it can still hold a `typeof` placeholder. The
    // type layer knows the placeholder as the type variable `typeof#<n>` -- an internal number,
    // which says nothing to whoever wrote the program and, followed by the brackets of an
    // enclosing array, reads as an array of nothing. `written` is the tree the type was written
    // in, so each placeholder is printed as `typeof(<the expression written there>)`; where the
    // tree or the expression cannot be reached the number stays, as `typeof(#<n>)`, and the
    // brackets that remain are an enclosing array's own.
    std::string describeTypeOfPlaceholders(const Type *type, const GCT::Tree *written) const;
    // The position of the whole expression `expr`: its own span and those of everything below
    // it. A folded expression's own origin covers only its last operand, so a value it computes
    // to that does not fit its type is reported at the whole expression (design principles
    // 5.1). `expr->origin()` when no span can be made.
    camel::source::origin_id_t expressionPositionOf(const GCT::node_ptr_t &expr) const;
    // Reports SemanticDiag::LiteralNotRepresentable at `expr` for a literal (or a folded
    // expression of literals) whose value `type` cannot hold, and aborts: the literal as it is
    // written, the exact value when it was folded, the type, and why.
    [[noreturn]] void rejectLiteralValue(
        const camel::compile::literal::Value &value, camel::core::type::Type *type,
        const GCT::node_ptr_t &expr);
    // The same, for a literal whose value is the data `data` (a written literal the GCT
    // converted or kept): reported at `where` and aborted. `written` is the expression the
    // literal was written as, when it is at hand (its source text is quoted); `writtenAt` is
    // the element's own position, for an element of a composite literal whose GCT entry kept
    // it (the text quoted is then the element as written).
    [[noreturn]] void rejectLiteralData(
        const camel::core::data::data_ptr_t &data, camel::core::type::Type *type,
        camel::source::origin_id_t where, const GCT::node_ptr_t &written = nullptr,
        camel::source::origin_id_t writtenAt = camel::source::kInvalidOriginId,
        const std::string &reason            = {});

    // ---- The value of a body (design principles 5.1: a return position) ----
    // The last statement of a body is the value the body hands on, so it is a position with an
    // expected type: the body's declared type when it has one (`func f(): void! { if … }`), else
    // the type the place the body stands at asks for (a branch arm's `if`). A `return` written
    // in an arm of that statement takes the type from there, not from the function's declared
    // return type.
    Type *ownDeclaredExitType() const;
    Type *tailPositionType() const;
    // See the definition: the hint for a call that put with-arguments in the parentheses.
    std::string withArgumentsHint(
        const std::string &name, const std::vector<Argument> &arguments, size_t normCount) const;
    // A use of a variable that no writer has been ordered after yet. A read (`:var/get`) hands
    // the value on, so the operations that take the read's result are the direct users of the
    // value; an operation that uses the variable itself (a call of a function that captured
    // it, a branch whose arm did) is the direct user.
    struct VariableUse {
        node_handle_t node;
        bool isRead = false;
    };
    std::unordered_map<node_handle_t, std::vector<VariableUse>> pendingUses_;

    /// A branch arm: a region of the graph that has the branch (docs/design/graph-store 3.3),
    /// built where it is written. What the arm changes of the order of the variables (the last
    /// writer of each, the operations that used it since) is kept apart while the arm is built,
    /// and the branch takes it over once its JOIN is there (mergeArmVariables).
    struct ArmBuild {
        DraftGraphBuilder *graph = nullptr;
        uint32_t region          = 0;
        /// The arm's own name, given when it begins and never reused: what a map that outlives the
        /// arm keys it by (see BodyKey).
        std::size_t bodyId = 0;
        /// What the region is: a branch's arm, or the condition or the body of a loop. A loop's
        /// round regions are the ones that run again on every round, which is what a stream
        /// written outside the loop is consumed by.
        runtime::GCRegionKind kind = runtime::GCRegionKind::Arm;
        /// Where the region's own construct is written (the `if`, the loop).
        camel::source::origin_id_t origin = camel::source::kInvalidOriginId;
        /// The first node the draft had room for when the arm began.
        draft_node_ref_t firstNode = 0;
        /// What the JOIN takes from the arm: its value, behind a GATE that waits for the
        /// arm's statements when it has any.
        node_handle_t output{};
        /// The value of the arm without that GATE.
        node_handle_t value{};
        /// The type of the value; void for an arm without one.
        camel::core::type::Type *type = nullptr;
        /// A `return` in the arm has given the value.
        bool returned = false;
        /// The variables the arm changed: the last writer and the uses they had when the arm
        /// began (the writer is empty for one without), and at the end of the arm what the
        /// arm made of them.
        struct Touched {
            std::optional<draft_node_ref_t> writerBefore;
            std::vector<VariableUse> usesBefore;
            std::optional<node_handle_t> writerAfter;
            std::vector<VariableUse> usesAfter;
        };
        std::unordered_map<node_handle_t, Touched> touched;
        std::vector<node_handle_t> touchedOrder; // in the order they were first changed
        /// The `var` declarations the arm built as values, and the value each ended with, in the
        /// order they were first written there: what the branch's JOIN carries (one per
        /// join). The record is the arm's, because the arm is the region that wrote them; its type
        /// and the question the JOIN asks of it are the SSA environment's (`SsaEnv::ArmWrites`).
        SsaEnv::ArmWrites writes;
        /// The ports of the region (a loop's condition or body), in order: the element, then the
        /// values of the state.
        std::vector<node_handle_t> ports;
        /// The functions the arm calls: what it writes is what those write (capturedWritesOf),
        /// known once every body is built. A store the arm makes itself is a value of the
        /// program's own, not an effect (design principles 3.1), so it is not part of this set.
        std::vector<DraftGraphBuilder *> callees;
        camel::core::type::Type *exitType() const { return type; }
    };
    using arm_ptr_t = std::shared_ptr<ArmBuild>;
    /// The arms being built, outermost first.
    std::vector<ArmBuild *> armStack_;
    /// Hands out `ArmBuild::bodyId`: an arm's name that outlives the arm (see BodyKey).
    std::size_t nextBodyId_ = 0;
    /// Refuses the second reader of one stream on one execution path (design principles 5.4: a
    /// stream is read once on each path). The check measures the built graphs of the whole program
    /// -- a value handed to a function is read where that call stands -- and records what it finds
    /// below; the report names them per module, with the module's other diagnostics (program.cpp).
    struct StreamViolation {
        /// What is wrong with the read, which is the diagnostic it is reported as.
        enum class Kind { Captured, ConsumedInLoop, ConsumedTwice };
        Kind kind                = Kind::ConsumedTwice;
        DraftGraphBuilder *graph = nullptr;
        /// The capture port a capture stands for, in the graph that captured it: the way to ask,
        /// once the body is built, whether the closure reads what it captured.
        node_handle_t port = nullptr;
        /// Where the read is written.
        camel::source::origin_id_t origin = camel::source::kInvalidOriginId;
        /// The other place the message points at: the loop a round read stands in, or the read
        /// before this one; none for a capture.
        camel::source::origin_id_t related = camel::source::kInvalidOriginId;
        std::string relatedText;
        /// The value's type, as the message names it.
        std::string what;
    };
    std::vector<StreamViolation> streamViolations_;
    /// Measures the built graphs for the stream rule, over the whole program, and records what it
    /// finds. Runs with the other passes that settle a program, so every body is in hand and every
    /// read is a data edge of the graph it was written in.
    void settleStreamLinearity();
    /// Reports the recorded stream violations of the module being reported.
    void reportStreamLinearity();
    /// The `match type` arm being built: its cases are not regions (only one is selected),
    /// but a `return` written in the selected body still gives the value of the match, not of
    /// the function around it.
    struct StaticBodyScope {
        node_handle_t value{};
        bool returned = false;
    };
    StaticBodyScope *activeStaticBody_ = nullptr;
    /// The block a `static for` expands into. Its body is inline code at the `static for`
    /// position, so in a sync block it continues the chain instead of starting a plain block.
    const GCT::Node *syncedBlockOverride_ = nullptr;
    /// How many `match type` bodies are being built, to stop a pathological nesting early.
    size_t staticDepth_ = 0;
    /// The `n` of the `static for` bodies being built, innermost scope last. `n` is a
    /// compile-time string; it is not put in nodeScope_, so a body that only uses it as a key
    /// builds no node for it. For `indices`, the binding also carries the round's index as a
    /// value node: `j` is an ordinary `int`, so reading it as a value yields that node.
    struct StaticValueBinding {
        std::string name;
        std::string value;
        node_handle_t node{};
    };
    std::vector<std::vector<StaticValueBinding>> staticValueScopes_;
    /// The `Data` behind a static data node, when the builder made the node from one. A
    /// compile-time value handed on from node to node (a `constas` value passed to another
    /// `constas`, the `n` of a `static for`) has no `Data` of its own: it is encoded
    /// into a slot when its node was made, and the value is read back from here. A member read of
    /// a value that is already known (`tags.width.w`, over the tags the third name of `fields T`
    /// gives) carries the field's value here too: the read keeps its node, and what it reads is
    /// known at compile time.
    std::unordered_map<node_handle_t, data_ptr_t> constantNodes_;
    void rememberConstant(node_handle_t node, const data_ptr_t &data) {
        if (node != nullptr && data != nullptr) {
            constantNodes_[node] = data;
        }
    }
    /// The constant a static data node (or a COPY of one) was made from, or null. A CAST that
    /// only retypes a constant -- `null` into a `T?` -- is the constant of the type it retypes it
    /// to, and carries it too.
    data_ptr_t constantOfNode(node_handle_t node) const;
    /// The sequence a `static loop` walks when its head writes one out (`for i in <序列>`;
    /// and the rule on which `in` forms count). One rule draws the line:
    /// the expression after `in` is a sequence the compiler works out when it is built only from
    /// compile-time constants -- literals, names bound to constants, the rounds of an enclosing
    /// `static` expansion -- joined by operations that are pure and cannot fail (the predicate
    /// design principles 3.4 names). Then it is evaluated and unrolled where it stands. The
    /// rounds are values (`a..b`, `range(a, b, step)`, an array literal or a constant array), or
    /// the elements of a compile-time tuple (`for x in ts`, where `ts` is the tuple of values the
    /// expansion was given, a rest parameter included): there each round binds the element
    /// `ts.[i]` itself, whose type is the type at that position -- which is exactly what tells a
    /// `static loop` from an ordinary `loop` (the ordinary one binds an element of one type every
    /// round).
    struct StaticSequence {
        /// The type every round's value has, when the rounds are compile-time constants.
        Type *elementType = nullptr;
        /// Each round's value, a compile-time constant. Empty when the rounds are elements of a
        /// tuple value.
        std::vector<data_ptr_t> values;
        /// Each round's element, for a compile-time tuple: the value at that position (`ts.[i]`),
        /// a node of the enclosing graph whose type is that position's type. Empty when the
        /// rounds are compile-time constants.
        std::vector<node_handle_t> elements;
        bool byElements() const { return !elements.empty(); }
        size_t rounds() const { return byElements() ? elements.size() : values.size(); }
    };
    /// The sequence of `for i in <序列>`, or nothing when the compiler cannot work it out. The
    /// operand is read, never built: a run-time expression leaves the number of rounds open, and
    /// the caller reports that (`SemanticDiag::StaticLoopSequenceNotKnown`). The two spellings
    /// the language refuses on their own -- the deleted two-argument `range(a, b)` and a `range`
    /// step of zero -- are reported here instead, where they are written.
    std::optional<StaticSequence> staticLoopSequenceOf(const GCT::node_ptr_t &subject);
    /// The same sequence where every round is an `int` value: what the build-time evaluator
    /// reads (`EvalSequenceResolver`), which has no room for a type or for another element type.
    std::optional<std::vector<int64_t>> staticLoopIntSequenceOf(const GCT::node_ptr_t &subject);
    /// The value of `expression` when the build-time evaluator works it out, else nothing: the
    /// evaluation the folding entry points use, with a refusal answered as "no value" rather than
    /// with a diagnostic, because the caller decides whether the place needs one.
    data_ptr_t constantValueOrNull(const GCT::node_ptr_t &expression);
    std::optional<std::string> staticValueNamed(const std::string &name) const {
        for (auto scope = staticValueScopes_.rbegin(); scope != staticValueScopes_.rend();
             ++scope) {
            for (auto binding = scope->rbegin(); binding != scope->rend(); ++binding) {
                if (binding->name == name) {
                    return binding->value;
                }
            }
        }
        return std::nullopt;
    }
    /// The node of the value bound to `name` by the nearest `indices` round, if that binding
    /// has one. Stops at the same binding as staticValueNamed, so a nearer `n` without a node
    /// hides an outer `j`.
    node_handle_t staticValueNodeNamed(const std::string &name) const {
        for (auto scope = staticValueScopes_.rbegin(); scope != staticValueScopes_.rend();
             ++scope) {
            for (auto binding = scope->rbegin(); binding != scope->rend(); ++binding) {
                if (binding->name == name) {
                    return binding->node;
                }
            }
        }
        return nullptr;
    }
    /// The arm whose code the builder is writing now, if it is in one: not a function or a
    /// lambda written inside it.
    ArmBuild *activeArm() const {
        return !armStack_.empty() && armStack_.back()->graph == currGraph_.get() ? armStack_.back()
                                                                                 : nullptr;
    }
    /// The record of what the innermost arm has written so far, if an arm is being built: a rebind
    /// inside it is that arm's write, and its branch's JOIN is what reads the record.
    SsaEnv::ArmWrites *armWritesHere() {
        ArmBuild *arm = armStack_.empty() ? nullptr : armStack_.back();
        return arm != nullptr ? &arm->writes : nullptr;
    }
    /// Records the state of `variable` for the arm being built before it is changed.
    void noteVariable(node_handle_t variable);
    std::vector<VariableUse> &pendingUsesOf(node_handle_t variable) {
        noteVariable(variable);
        return pendingUses_[variable];
    }

    // Captured variables. A graph (function, lambda, loop part) that names a variable of an
    // enclosing graph, a module-level one included, holds the variable's cell in a capture
    // port. What the graph does with it is not in its type, so the builder keeps a summary per
    // graph and consults it wherever the graph is called directly: the call is then a use of
    // each captured variable, and a write of those the graph writes (design principles 3.5:
    // tracking of modifications is complete).
    struct CaptureSummary {
        // The captured variables (the origins of the capture ports that hold a cell), in
        // capture order.
        std::vector<node_handle_t> variables;
        // Those the body itself stores into or hands to a `var` parameter. What its callees
        // and arms write is derived from `callees` (capturedWritesOf), not recorded here: at
        // a recursive call it is only an upper bound.
        std::set<node_handle_t> written;
        // The graphs the body calls directly or enters as arms.
        std::vector<DraftGraphBuilder *> callees;
    };
    enum class BodyState { Open, Built };
    std::unordered_map<DraftGraphBuilder *, CaptureSummary> captures_;
    std::unordered_map<DraftGraphBuilder *, BodyState> bodyStates_;
    /// Registers a built body with the module that owns it, once: a graph built once is one body,
    /// and a pass that judges every built body (the stream rule) judges it once, counts its readers
    /// once and asks about its loops once.
    void registerBuiltBody(const compile_graph_ptr_t &graph);
    /// Puts the order edges of a finished body on the control regions that hold their ends
    /// (docs/design/effects/edges.cn.md 4.6: an order edge never enters a region): an arm and a
    /// part of a loop run as a whole with the node that owns them, so a node inside a region stands
    /// on the outside for the region's owner -- the `BRCH` or the `LOOP` -- and an order edge
    /// written across the border is written on that node instead. An edge whose two ends are two
    /// arms of one branch says nothing (they never both run) and is dropped, and an edge the data
    /// path already carries is dropped as the sites that write them already decide. Run over the
    /// whole body, because a region's owner is known only once the branch or the loop that owns it
    /// is there.
    void rehomeOrderEdges(const compile_graph_ptr_t &graph);
    // A captured variable as the current graph sees it at a call or branch: the node of the
    // current graph that holds it, and the variable itself (its origin).
    struct CapturedUse {
        node_handle_t variable;
        node_handle_t origin;
        bool written = false;
    };
    // A write of captured variables outside a sync block, reported once every body
    // is built: while a recursive function's body is open its writes are only an upper bound.
    struct PendingIgnoredWrite {
        std::vector<DraftGraphBuilder *> graphs;
        std::vector<node_handle_t> variables;
        camel::source::origin_id_t origin;
        std::string subject;
        std::string verb;
    };
    // (ModuleUnit::pendingIgnoredWrites.)
    // Dropped effects (design principles 3.1): outside a sync block an effectful expression
    // whose result nothing uses is not connected to the graph's exit and does not run. That
    // is legal; the builder warns about it. Graphs whose exit depends on an effect, and the
    // graphs that are branch arms (reported through their branch, not as calls).
    std::unordered_set<DraftGraphBuilder *> effectfulGraphs_;
    // `writesForRegionOf`'s answers for the body it is walking (`layRegionWriteEdges`): the
    // question is structural and the walk only ever goes into a strictly inner region, so one
    // answer per node is enough and the nesting cannot make it exponential. Cleared per body.
    mutable std::unordered_map<runtime::gc_node_ref_t, bool> regionWrites_;
    // The bodies a `sync` block's chain already answered for, and whether it may pass them by
    // (`calleeIsFreelyArranged`): a body is walked once for the whole build, not once per call.
    std::unordered_map<DraftGraphBuilder *, bool> freelyArrangedGraphs_;
    // The bodies the walk of `calleeIsFreelyArranged` is inside right now: a callee that reaches
    // one of them reaches itself, and that is a recursion. A body that is still being written is
    // not walked at all (`bodyStates_`), so the recursive call written inside its own body answers
    // before it ever gets here.
    std::unordered_set<DraftGraphBuilder *> freelyArrangedActive_;
    // The function bodies and arms of a module, in the order they were built, are in
    // ModuleUnit::builtBodies.
    //
    // The resources each body was found to touch (design effects plan, step 5). A declaration's
    // own clause is a promise, not a measurement: it is what the declaration asked its callers to
    // believe, and the body is held to it. This is the measurement. Every body of every module unit
    // has an entry for as long as the measurement runs, starting at the empty set, so that a body
    // whose walk reads a callee -- its own call included -- has something to read; a body the walk
    // cannot place ends at the conservative reading rather than at nothing. The settled value is
    // written onto the signature of the bodies in `inferredSignatures_`, and this map is what the
    // promise check below reads a body's own reach from.
    std::unordered_map<DraftGraphBuilder *, camel::core::sem::ResourceSignature> inferredResources_;
    // The bodies whose signature carries an inferred set rather than a clause: a declaration that
    // wrote `uses`/`pure` keeps the clause (its contract with its callers), and one that wrote no
    // clause carries what its body was measured to reach (design principles 3.3).
    std::unordered_set<DraftGraphBuilder *> inferredSignatures_;
    // The signature a declared function's values are made from, by the graph whose body was
    // declared for it: the one place a conflict between two occurrences of a type variable is
    // resolved back to a declaration, to report it there and to read the settled set from
    // (recordResourceConflict, checkInferredResources).
    std::unordered_map<const camel::core::type::Type *, DraftGraphBuilder *> declaredFuncTypes_;
    // The pairs of types one occurrence of a type variable bound to different resources
    // (resource_conflict.h): recorded where they meet, judged once every body is measured, so that
    // the answer does not depend on which of the two bodies was built first. `unwritten` says the
    // side wrote no resource clause when the two met, which is where the repair is written.
    struct ResourceConflict {
        const camel::core::type::Type *left  = nullptr;
        const camel::core::type::Type *right = nullptr;
        bool leftUnwritten                   = false;
        bool rightUnwritten                  = false;
    };
    std::vector<ResourceConflict> resourceConflicts_;
    // The pairs already reported, by index in `resourceConflicts_`: the check runs once per module
    // unit, and a pair is one diagnostic.
    std::unordered_set<size_t> reportedResourceConflicts_;
    node_handle_t lastSyncedNode_{};
    size_t syntheticRefIndex_ = 0;

    // ---- Generic functions (design principles 5.5) ----
    //
    // A function whose signature declares its type parameters at its head is a subgraph template:
    // no graph is built for its declaration. Each direct call binds the variables from the
    // argument types and asks for the instance of those types, which is built once from the
    // function's GCT with the variables replaced (typeBindings_) wherever the body names a
    // type, and then called like any other function. So the body is typed and its overloads
    // are chosen at instantiation, and only concrete types reach a graph.
    //
    // A `constas` parameter binds a compile-time value the same way (design principles 5.4):
    // the value is given at the call, is part of the instance key, and is read by the body as
    // a static value. It is not a runtime argument, so the instance has no port for it.
    // Bounds on instantiation. A generic function that calls itself with ever larger types
    // (`f(x) = f([x])`) would never stop building instances, so the instances of ONE function
    // being built inside one another are limited; the number is small because such types
    // may double at every step (`f((x, x))`). A chain of different generic functions calling
    // each other is ordinary code and only meets the far larger overall bound.
    static constexpr size_t kMaxOpenInstancesOfOne = 8;
    static constexpr size_t kMaxInstantiationDepth = 128;

    template_scope_ptr_t templateScope_;
    // The type variables of the instance being built and their types; empty outside one.
    camel::core::type::type_bindings_t typeBindings_;
    // The `constas` values of the instance being built; empty outside one.
    camel::core::type::ExtentValues extentBindings_;
    // The `constas` values of the instance being built, by parameter name; empty outside one.
    ConstasValues constasBindings_;
    size_t instantiationDepth_ = 0;
    // Set while the callee of a call is visited: the one place the name of a generic function
    // may stand. The DREF nodes that name one, and the template each names.
    bool genericCalleeAllowed_ = false;
    // Set while the callee of a call is visited, when that callee is a `WITH`: the arguments
    // bound there are arguments of this call, so one whose parameter type is only known after
    // the ordinary arguments are typed can be built at the call instead (design principles 5.9:
    // a lambda's parameter types come from the parameter it is passed to, and `reduce<f, 0>`
    // binds the element type from the array it reduces).
    bool withArgsOfCall_ = false;
    // The type of the position the expression being built stands at: the value the expression
    // produces must be of this type (design principles 5.1). Every syntax position that knows
    // the type passes it down with an ExpectedValueScope or visitInPosition; checkValue applies
    // it to the finished value.
    Type *expectedValueType_ = nullptr;
    struct ExpectedValueScope {
        Type *&current;
        Type *outer;
        ExpectedValueScope(Type *&slot, Type *expected)
            : current(slot), outer(std::exchange(slot, expected)) {}
        ~ExpectedValueScope() { current = outer; }
    };
    std::unordered_map<node_handle_t, camel::core::type::type_vec_t> explicitOperatorTypes_;
    // The DREFs that are an edit block's commit (the graph's construction mark, `setBlockCommit`):
    // their call resolution states both type arguments itself -- the function the draft was opened
    // on (`Draft<F>`'s `F`) and the type the block declares -- so no name is read there.
    std::unordered_set<node_handle_t> blockCommitTargets_;
    std::unordered_map<node_handle_t, generic_ref_t> genericDrefs_;
    // The templates of functions written in place (anonymousTemplateOf): nothing else owns
    // them.
    std::vector<generic_template_ptr_t> anonymousTemplates_;

    // A type read from the GCT, with the type variables and the named extents of the current
    // instance replaced.
    Type *boundType(Type *type) const {
        Type *substituted = camel::core::type::substituteTypeVars(type, typeBindings_);
        substituted       = camel::core::type::substituteExtentValues(substituted, extentBindings_);
        // A `match type` case a guard decides is selected inside `substituteTypeVars`, which asks
        // this build for the predicate's answer (typevar.h `typeCaseGuardEvaluator`). A type with
        // nothing left to bind is not substituted at all, so the last step is taken here: its
        // cases are settled, and no type leaves this builder with a selected-by-a-guard case still
        // undecided. Whether the type holds such a case is the type's own content, so the answer
        // does not depend on what this process built before it -- a program that writes no guard
        // pays the walk and not a flag test (design principles 5.5).
        if (camel::core::type::containsGuardedTypeMatch(substituted)) {
            substituted = camel::core::type::expandTypePacks(substituted);
            substituted = camel::core::type::substituteExtentValues(substituted, extentBindings_);
        }
        return substituted;
    }
    // Whether a declared function type is still generic under the current bindings.
    bool isGenericHere(Type *type) const {
        // A rest function is always a template: its arity is decided at each call, so no
        // graph is built for the declaration itself (design principles 5.5). A declaration
        // with a `constas` parameter is one too: its instance is fixed by the value at the
        // call, which is not a runtime argument (design principles 5.4).
        const bool rest    = type != nullptr &&
                             type->code() == camel::core::type::TypeCode::Function &&
                             static_cast<FunctionType *>(type)->hasRest();
        const bool constas = type != nullptr &&
                             type->code() == camel::core::type::TypeCode::Function &&
                             static_cast<FunctionType *>(type)->hasConstas();
        return rest || constas ||
               (camel::core::type::containsTypeVar(type) &&
                camel::core::type::containsTypeVar(boundType(type)));
    }
    // Whether the declaration `node` is a template: its head may declare type parameters that
    // its signature never writes (a predicate such as `is_plain::<T>()` matched in its body),
    // and those are bound by an explicit `::<...>` at the call all the same.
    bool isGenericHere(Type *type, const GCT::node_ptr_t &node) const {
        // The mark is one a FUNC carries (Node::ruleBinding asserts the kind, and a DECL of the
        // same name is what the module makes of it). A declaration is never a rule's binding
        // function, so the kind is asked first: asking a DECL for a FUNC's mark was an
        // assertion failure in a debug build.
        if (node != nullptr && node->type() == GCT::NodeKind::FUNC && node->ruleBinding()) {
            // The function a rule with `with` parameters is written as is not a template, even when
            // the declaration's head writes type parameters: those belong to the rule's sides, and
            // what the name stands for is the `Rule` calling it with values makes (design
            // principles 5.4, 5.5). A template would leave the name with no `Rule` at all.
            return false;
        }
        if (node != nullptr &&
            camel::compile::gct::Tree::of(node)->headTypeParamsOf(node) != nullptr) {
            return true;
        }
        // A pack among the `with` parameters (`with <..ws>`) decides the `with` arity at each call
        // exactly as a rest parameter decides the ordinary one, so a declaration with a body is a
        // template for the same reason: no graph is built for the declaration itself, and each
        // call expands the body where it is (design principles 5.5, applied to the pack rule of
        // 4.4 and 5.6). Both the declaration's own node and its function node answer here, or the
        // one that did not would be read as an ordinary function of the same name and refused as
        // a redeclaration. A declaration without a body is an operator implemented in C++, whose
        // resolver takes the arguments itself, and is not one. A lambda is not one either: it is a
        // value, and the pack it writes is bound to the `with` list of the position it stands in
        // (completeLambdaSignature), so the signature of a lambda never keeps an unknown arity.
        if (node != nullptr && !node->nativeDeclaration() && !node->name().empty() &&
            type != nullptr && type->code() == camel::core::type::TypeCode::Function &&
            static_cast<FunctionType *>(type)->hasWithRest()) {
            return true;
        }
        return isGenericHere(type);
    }
    // The type parameters of a template in declaration order: the head names first, then the
    // variables its signature writes that the head did not declare.
    std::vector<std::string> typeParameterNames(const generic_template_ptr_t &tmpl) const;
    // Registers the generic functions declared directly in the block `exec`, before anything
    // in the block is built: a call may precede the declaration.
    void registerGenericTemplates(const GCT::node_ptr_t &exec);
    // The instance of `tmpl` that the arguments of `call` ask for: binds the type variables,
    // checks every argument against its parameter, and builds the instance unless it exists.
    /// An error at `at` when `type` holds a Map or a Set whose key type is not allowed, which
    /// replacing a type variable can produce.
    void rejectInvalidCollectionKey(Type *type, const GCT::node_ptr_t &at);
    // An argument that names a generic function waits for the others: once they give the
    // parameter it is passed to a type, it is instantiated for that type and takes part like
    // any other argument (its node and type replace the name in `withInputs` / `normInputs`
    // and the type lists). Everything happens here, at the call; the graph only ever holds
    // the instances.
    compile_graph_ptr_t resolveGenericCall(
        const generic_template_ptr_t &tmpl, std::vector<Argument> &withInputs,
        std::vector<Argument> &normInputs, camel::core::type::type_vec_t &withTypes,
        camel::core::type::type_vec_t &normTypes, const GCT::node_ptr_t &call,
        Type *expectedResult = nullptr);
    /// A generic call the name's own declaration does not take: the call, the name, the arguments
    /// as a report writes them, why the declaration refused them, and the signature it refused
    /// them by. `instantiateForCall` retries with the name's other bodies before it reports this,
    /// and reports it only when none of them accepts the call.
    struct GenericCallRejected {
        GCT::node_ptr_t call;
        std::string name;
        std::string arguments;
        std::string why;
        std::string signature;
    };
    /// The binding itself: the one declaration of the name against the arguments of the call,
    /// throwing `GenericCallRejected` where it does not hold.
    compile_graph_ptr_t instantiateForCallBinding(
        const generic_template_ptr_t &tmpl, std::vector<Argument> &withInputs,
        std::vector<Argument> &normInputs, camel::core::type::type_vec_t &withTypes,
        camel::core::type::type_vec_t &normTypes, const GCT::node_ptr_t &call,
        Type *expectedResult = nullptr);
    /// The instance of one chosen template; `resolveGenericCall` is this for the single template
    /// a name holds, and the call site is this for each candidate of a name with several.
    compile_graph_ptr_t instantiateForCall(
        const generic_template_ptr_t &tmpl, std::vector<Argument> &withInputs,
        std::vector<Argument> &normInputs, camel::core::type::type_vec_t &withTypes,
        camel::core::type::type_vec_t &normTypes, const GCT::node_ptr_t &call,
        Type *expectedResult = nullptr);
    /// Reads the values of the `constas` parameters of `signature` from the arguments of the call
    /// (each written at its parameter's position, in the angle brackets or the parentheses),
    /// removes them from `withInputs` and `normInputs` (and their types, when given), and records
    /// the integer ones as the extent bindings they stand for. `normTypes` may be null (a rest call
    /// has only the argument nodes).
    void takeConstasValues(
        FunctionType *signature, std::vector<Argument> &withInputs,
        camel::core::type::type_vec_t *withTypes, std::vector<Argument> &normInputs,
        camel::core::type::type_vec_t *normTypes, const GCT::node_ptr_t &call,
        ConstasValues &constas, camel::core::type::ExtentValues &extents);
    /// A function written in place whose type still holds a type variable (the element
    /// functions of a list comprehension): a template without a name, registered where it
    /// stands. Its marker node is what the name of a generic function gives.
    node_handle_t anonymousTemplateOf(const GCT::node_ptr_t &func);
    // ---- A generic function where a function is expected (design principles 5.5) ----
    /// The instance of `tmpl` that is a function of type `expected` (whose return type may
    /// still be open), or nullptr with the reason in `why`: the parameter types of `expected`
    /// fix the type variables, and the instance must then have exactly those parameters.
    compile_graph_ptr_t instantiateGenericAs(
        const generic_template_ptr_t &tmpl, FunctionType *expected, const GCT::node_ptr_t &origin,
        std::string &why);
    // ---- A generic rule where a rule is expected (rewrite design 2 (second version) 8.5) ----
    /// `__rule_generic('name', two_way, needs, consts, <the sides>)`, the maker of a rule whose
    /// head declares type parameters: its sides are generic functions, and a generic function has
    /// no value to give. The maker takes their *templates* instead, which are registered under an
    /// id the rule value keeps (camel/compile/gir/rule_templates.h); the call becomes
    /// `__rule_generic('name', two_way, needs, consts, id)` and resolves as the `Rule` it is. Does
    /// nothing when the call is not that shape, and the maker's own resolution reports it.
    void settleGenericRuleMaker(
        std::vector<Argument> &normInputs, camel::core::type::type_vec_t &normTypes,
        const GCT::node_ptr_t &call);
    /// `__rule('name', two_way, needs, consts, <the sides>)`, the maker of a rule whose head
    /// declares
    /// **no** type parameters: its sides are ordinary functions and have values, so the maker keeps
    /// taking them and the rule value is unchanged (id 0, an ordinary rule).
    ///
    /// It is registered in the table of rule templates all the same, with no type parameters and
    /// one instance already made from the two graphs. Before this, only a generic rule reached that
    /// table, so a transform that asks "which of this key's laws answers these operands" could not
    /// see a law written `jvp_float_from_int(x: int)` at all: the index named it and the table did
    /// not hold it (`the rule is named in the index but its templates are not registered`,
    /// `modules/transforms/jvp.cpp`). That is what the design asks for
    /// -- two laws of one key told apart by their parameter types instead of by `when` -- so a law
    /// that names a type has to be reachable.
    ///
    /// Does nothing when the call is not that shape (a side that is not a function value, a rule
    /// that declares `with` values -- those are the generic maker's), and nothing is reported: the
    /// maker's own resolution reports what it cannot do.
    void settleRuleMaker(
        std::vector<Argument> &normInputs, camel::core::type::type_vec_t &normTypes,
        const GCT::node_ptr_t &call);
    /// The maker of a fact whose head declares type parameters (`fact range::<T>(v: T)`): the
    /// functions the fact is made of are the generic ones the front end named, the type arguments
    /// are the ones the query's own instance was resolved with, and they name the fact
    /// (`range<int>`), because two instances at two types are two facts (rewrite design 7.5).
    void settleGenericFactMaker(
        std::vector<Argument> &normInputs, camel::core::type::type_vec_t &normTypes,
        const GCT::node_ptr_t &call);
    /// The instance of one registered generic rule at `types`: declared public (above), since the
    /// context's table of generic rules calls it.
    /// A body build inside a speculative scope: while this lives, what the body reports goes to the
    /// scope's sink. The body of a candidate is the only thing a search may hold back, and this is
    /// the only door into that sink.
    class BodyDiagnostics {
      public:
        explicit BodyDiagnostics(Builder &builder);
        ~BodyDiagnostics();

      private:
        Builder &self_;
        SpeculativeInstantiation *scope_ = nullptr;
        camel::core::error::diagnostics_ptr_t outer_;
    };
    /// The diagnostics of a body that does not compile for the types it was tried with, and the
    /// answer to them. A position that fixes the type variables of a generic name tries the
    /// candidates its name offers one after another, and a candidate whose *body* does not compile
    /// for those types is not the one the position wants: what its body said is about a function
    /// the program does not use, so it is held here instead of reported, and the attempt is
    /// answered with "no instance" (`instantiateGeneric` returns nullptr) rather than with an
    /// abort. The attempt that failed remembers the failure in its template
    /// (`GenericInstance::failed`, :77-78), so a second attempt at the same types makes no
    /// diagnostic and does not build the body again.
    ///
    /// Nothing else is held. The argument form of a call, a `constas` value that is not constant, a
    /// condition that cannot be answered, an incomplete return type and every other verdict of the
    /// program reach the sink in place the moment they are made, whether a scope is open or not: a
    /// search may skip a candidate, never a verdict. What is held is only ever the body of a
    /// candidate that may still turn out not to be the one wanted.
    ///
    /// A caller with no candidate left calls `attach()`, which adds those errors to the sink in
    /// place -- so the refusal that follows carries them, at the positions and with the labels the
    /// body gave them -- and ends the scope; a caller that found its instance lets the scope end,
    /// which drops them. The search that has no fallback does not use this at all: one candidate
    /// and no alternative is not speculative, and its diagnostics are the program's.
    class SpeculativeInstantiation {
      public:
        friend class BodyDiagnostics;
        explicit SpeculativeInstantiation(Builder &builder);
        ~SpeculativeInstantiation();
        /// Adds the errors of the bodies that did not compile to the sink in place, and ends the
        /// scope: from here the builder reports where it always did, so the diagnostic the caller
        /// is about to make is the program's, and it is preceded by what the bodies said.
        void attach();
        /// Ends the scope and reports nothing more: what the bodies said is dropped, for a caller
        /// that knows a candidate nobody chose is not the program's business (a rule's search for
        /// an instance for one type: the reason is remembered and reported only when the user
        /// asks).
        void close();
        /// What the bodies held back said, as one line: the first error's message, or empty when
        /// they said nothing (a search the caller skipped for its own reason, not the body's).
        /// Read before the scope ends, which is when the sink is dropped; a caller that remembers
        /// the attempt as one that did not come about keeps this as its reason, and `why_not` is
        /// where a reader gets it (nothing is reported where the body said it).
        std::string reason() const;
        /// The sink the user reads: the outermost sink this scope replaced. A verdict about the
        /// program itself is reported here even while a scope is open, so that holding what one
        /// attempt at one type tuple said cannot swallow it.
        camel::core::error::Diagnostics *sinkForTheProgram() const;

      private:
        Builder &self_;
        /// The scope this one replaced, so that scopes nest.
        SpeculativeInstantiation *previous_ = nullptr;
        camel::core::error::diagnostics_ptr_t outer_;
        camel::core::error::diagnostics_ptr_t inner_;
        bool settled_ = false;
    };
    /// The function value of the generic function `node` names, instantiated for the type
    /// the position expects; an error (GenericFunctionAsValue) that says which variables
    /// cannot be determined when `expected` is not a function type that fixes them.
    node_handle_t genericValueFor(
        node_handle_t node, camel::core::type::Type *expected, const GCT::node_ptr_t &origin);
    [[noreturn]] void rejectGenericValue(
        const generic_template_ptr_t &tmpl, const GCT::node_ptr_t &origin, const std::string &why);
    /// The generic functions the name of a generic DREF stands for: the single template, or the
    /// group of several overloads of one name.
    std::vector<generic_template_ptr_t> genericOverloadsOf(node_handle_t node) const;
    /// The one of them that a call with these arguments takes, or nullptr when none or several
    /// do. `normInputs` and `normTypes` are read only; the arguments are not changed.
    generic_template_ptr_t chooseGenericOverload(
        const std::vector<generic_template_ptr_t> &candidates,
        const std::vector<Argument> &withInputs, const std::vector<Argument> &normInputs,
        const camel::core::type::type_vec_t &withTypes,
        const camel::core::type::type_vec_t &normTypes, const GCT::node_ptr_t &call);
    /// The overloads of a name: the rules of its operator group and the declarations of it with a
    /// body (defined below, beside the resolution that gathers them).
    struct OperatorOverloads;
    /// An argument of a built-in operator that names a generic function. An operator's type
    /// rule is C++ code that needs the argument types, so it cannot say which function it
    /// expects; the instances the types of the other arguments suggest are tried (their
    /// element types first) and the one the operator accepts is taken. Replaces the name in
    /// `inputs` / `types`; an error when no instance is accepted.
    void settleGenericOperatorArguments(
        const oper_group_ptr_t &ops, const OperatorOverloads *overloads,
        std::vector<Argument> &withInputs, std::vector<Argument> &normInputs,
        camel::core::type::type_vec_t &withTypes, camel::core::type::type_vec_t &normTypes,
        const GCT::node_ptr_t &call);
    //  ---- Build-time tuples. ----
    // A tuple that is known while the graph is built: its type and its element nodes, without a
    // FILL node. A rest parameter's `ts` and a tuple comprehension are the two producers.
    // `indices` reads only the type, `ts.[j]` selects an element, and `..ts` splices the
    // elements; none of those builds a node for the tuple. A runtime use either materializes one
    // FILL (a comprehension is a value expression) or is refused (`ts` is not a value).
    struct StaticTuple {
        Type *type = nullptr; // TupleType of `elements`
        std::vector<node_handle_t> elements;
        /// A comprehension is a value and materializes when one is needed; a rest parameter's
        /// tuple is not a value and its escape is StaticTupleEscapes.
        bool materializable = true;
        /// The name the tuple was written with (`ts`), for the escape diagnostic.
        std::string name;
        /// Where the tuple was written, for the escape diagnostic and the materialized FILL.
        GCT::node_ptr_t origin = {};
    };
    //  ---- Rest parameters (design principles 5.5, step 6) ----
    // A rest function has no runtime arity, so it is never an instance: each direct call
    // expands its body into the caller's graph, with the fixed parameters bound to the argument
    // nodes and the rest parameter bound to the nodes the call's arguments leave over. The
    // expansion is built here, once per call; there is no call node and no tuple fill.
    struct RestBinding {
        std::string name;
        StaticTuple tuple; // the build-time tuple `ts`; not a value
        /// The graph the expansion was built into. Its members are nodes of that graph, so a
        /// function built while this binding is still in force -- a lambda in the expanded body --
        /// cannot name them: `Builder::restBindingNamed` answers nothing there rather than a tuple
        /// whose elements belong to another graph.
        const void *owner = nullptr;
    };
    struct RestBody {
        Type *exitType      = nullptr;
        node_handle_t value = nullptr;
        bool returned       = false;
    };
    /// The rest parameters in force while an expanded body is built (innermost last).
    std::vector<RestBinding> restBindings_;
    /// The expanded body whose `return` is being built, if any.
    RestBody *activeRestBody_ = nullptr;
    /// The rest binding of `name` that no local of the same name shadows.
    const RestBinding *restBindingNamed(const std::string &name) const;
    /// The FILL of a build-time tuple, built only when the tuple is used as a runtime value.
    node_handle_t materializeStaticTuple(const StaticTuple &tuple, const GCT::node_ptr_t &at);
    /// The nodes `..operand` stands for: the elements of a compile-time tuple, or the
    /// elements of the rest parameter it names.
    std::vector<node_handle_t> expandRestArgument(
        const GCT::node_ptr_t &operand, const std::string &written, const GCT::node_ptr_t &call);
    /// Expands `tmpl`, a rest function, at `call`: binds its type variables and fixed
    /// parameters, checks the arguments, and builds its body in the caller's graph.
    node_handle_t inlineRestCall(
        const generic_template_ptr_t &tmpl, std::vector<Argument> &withInputs,
        std::vector<Argument> &normInputs, const GCT::node_ptr_t &call, Type *expectedResult);
    /// The leaves of a tree as one flat tuple: the one tree intrinsic still expanded here, because
    /// the result type is a concatenation of the leaves of every field (see tree.cpp).
    node_handle_t expandTreeCall(
        const oper_group_ptr_t &ops, const std::vector<Argument> &with,
        const std::vector<Argument> &norm, const GCT::node_ptr_t &call);
    compile_graph_ptr_t instantiateGeneric(
        const generic_template_ptr_t &tmpl, const camel::core::type::type_bindings_t &bindings,
        const camel::core::type::ExtentValues &extents, const ConstasValues &constas,
        const GCT::node_ptr_t &call);
    // Enters the scope of `graph`, an existing graph, as enterScope does for one it finds.
    void enterGraphScope(const compile_graph_ptr_t &graph, const std::string &name);
    // Builds the body of the function `gct` into `graph`, whose scope has been entered.
    // ---- Tags (design principles 6.2) -------------------------------------------------------
    // A `#` use written on a function, a type declaration, a field or a block adds facts
    // (camel/core/node_attrs.h): to the declaration it is written on (`on func`, `on type`,
    // `on field`) or to the nodes written below it (`on nodes`: the body of the function, the
    // statements of the block). The uses are on the GCT node (GCT::Tree::tagUsesOf), put there
    // by the GCT builder; they are resolved here, where imports and the module are known.
    struct TagFacts {
        camel::core::attr::AttrSetId declaration = camel::core::attr::kNoAttrs;
        camel::core::attr::AttrSetId nodes       = camel::core::attr::kNoAttrs;
        /// The numeric permissions the permission tags written here grant (design principles
        /// 7.2: a permission is a tag). They go to the node's permission column, never to the
        /// attribute set: one fact, one place.
        camel::core::sem::PermissionMask permissions = 0;
    };
    /// The facts of the tag uses written on `gct`, which is written at `at` (Func, Type or
    /// Nodes). Resolved once per node and remembered. Reports a use that is wrong and throws
    /// BuildAbortException.
    TagFacts tagFactsOf(const GCT::node_ptr_t &gct, camel::core::tag::Position at);
    /// The facts a tag written before `module` (`#gpu module m`, design principles 13.4) gives a
    /// function declared at the top level of that module; empty for anything else. Read through
    /// tagFactsOf, never directly: only there is the inner value made to win.
    TagFacts moduleTagFactsOf(const GCT::node_ptr_t &gct);
    /// The facts of a list of uses (the tags of a block, of a field), each written at `at`.
    TagFacts tagFactsOfList(const std::vector<GCT::TagUse> &uses, camel::core::tag::Position at);
    /// Adds the facts of one use, expanding an alias group to its members.
    void addTagFacts(
        const GCT::TagUse &use, camel::core::tag::Position at, TagFacts &facts,
        std::unordered_set<camel::core::tag::TagId> &seen);
    /// The tag the written name names here: declared by this module, then imported by name or
    /// through a module prefix. nullopt when there is none.
    std::optional<camel::core::tag::TagId> tagNamed(const std::string &written);
    /// The attribute value of the arguments of one use of `decl`; reports an argument that is
    /// not a compile-time value or that the tag cannot carry.
    camel::core::attr::AttrValueId
    tagValueOf(const camel::core::tag::Decl &decl, const GCT::TagUse &use);
    /// The `#impl(f)` use written on `gct`, when it has one: the kernel's name as written and
    /// where the tag is. The tag is a declaration fact (`on func`); a use anywhere else is
    /// reported by tagFactsOf like any other misplaced tag.
    struct ImplTag {
        std::string kernel;
        camel::source::origin_id_t origin = camel::source::kInvalidOriginId;
    };
    std::optional<ImplTag> implTagOf(const GCT::node_ptr_t &gct);
    /// Resolves the `#impl` tags of the module whose declarations were just read (step one):
    /// checks each kernel and records the body graph it stands for, so a direct call of the
    /// function is a call of the kernel (visitDRefNode) while the graph stays the semantic body
    /// (the expansion a consumer uses).
    void resolveImplDeclarations(const GCT::node_ptr_t &root);
    /// Whether the body-less declaration `kernel` is the same function as `function`, for the
    /// non-generic case where one signature answers for all calls (design principles 10.4).
    static bool sameImplSignature(FunctionType *function, FunctionType *kernel);
    /// Adopts the executor of the instance `graph` of the generic `#impl` function `tmpl`: the
    /// rule of the kernel's declaration that accepts `funcType`, if any. Chosen here, at
    /// instantiation, because that is when the instance's types are known (rule
    /// impl-kernel-site). An instance no rule accepts has no executor: it runs the body,
    /// which is the semantics, and gives the same result.
    /// `bindings` are the instance's type arguments: a kernel whose type variable only the result
    /// mentions (`T[..]`) is bound by them.
    void adoptImplKernel(
        const generic_template_ptr_t &tmpl, const compile_graph_ptr_t &graph,
        FunctionType *funcType, const camel::core::type::type_bindings_t &bindings = {});
    /// Whether the rule `rule` of a body-less declaration applies to an instance of these types:
    /// the condition the declaration wrote, answered for the instance's types (design principles
    /// 4.4), with the declaration's own type parameters bound by them. True when the rule has no
    /// condition. A condition that cannot be answered from the types alone is reported as the
    /// defect it is (reportWhenProblem).
    bool declaredRuleApplies(
        const camel::core::type::resolver_ptr_t &rule, const std::string &name,
        const camel::core::type::type_vec_t &withTypes,
        const camel::core::type::type_vec_t &normTypes,
        const camel::core::type::type_vec_t &explicitTypes = {});
    /// What a body-less declaration's `when` says about a call whose arguments have these types
    /// (design principles 4.4). `declaredRuleApplies` answers the same question about an `#impl`
    /// instance, where only "this rule is the executor" and "it is not" exist; selecting among a
    /// call's candidates needs the third answer, because a rule whose condition is false is not
    /// one of the call's overloads at all (the call goes on to the other candidates, and a call
    /// no candidate takes reports the conditions as unmet). A rule with no condition always
    /// applies, and `conditionText`, when asked for, receives the condition as it was written.
    enum class RuleVerdict {
        Applies,        // no condition, or the condition holds for these arguments
        ConditionUnmet, // the signature takes the arguments, the condition does not
        NotThisRule,    // the declaration's own type parameters do not bind to these arguments
    };
    RuleVerdict ruleVerdictForCall(
        const camel::core::type::resolver_ptr_t &rule, const std::string &name,
        const camel::core::type::type_vec_t &withTypes,
        const camel::core::type::type_vec_t &normTypes, std::string *conditionText = nullptr,
        const camel::core::type::type_vec_t &explicitTypes = {});
    /// The rule of the operator group `ops` a call means: a rule whose signature takes the
    /// arguments and whose own `when` holds for them (design principles 4.4). A rule that takes
    /// the arguments while its condition is false is not a candidate; it is recorded in `unmet`
    /// with the condition it wrote, so that a call no rule accepts reports those conditions
    /// (WhenConditionUnmet) rather than settling on one of them. `normStatics` are the
    /// compile-time values of constant arguments, as for `OperatorGroup::resolveForCall`.
    ///
    /// Two candidates that both write `when` and both hold for the arguments are an ambiguity,
    /// not a choice: the order two declarations of one name are written in decides nothing, and the
    /// declaration-time check asks about one type at a time, so the call site is the first place
    /// that can see the pair. Every such candidate is recorded in `ambiguous` as `signature — when
    /// condition`, sorted and without repeats, so that the report is the same whichever order the
    /// declarations are written in; the caller reports it (AmbiguousCall, which names the call and
    /// lists them). A candidate that writes no condition is not part of that list: which overload
    /// without `when` the group answers with today is a separate question, left as it is.
    ///
    /// The returned index is the first candidate in the group's own order — the fixed signatures
    /// first, then the order the rules were written in. It is what a call with fewer than two
    /// candidates that write `when` means; a call with more is reported through `ambiguous` and
    /// the index is not used.
    /// The two lists `resolveGroupedCall` reads besides the argument types, taken for `target`: the
    /// constants among the arguments, and the explicit type arguments the call wrote.
    ///
    /// The with-arguments' constants follow the ordinary ones because an operator's kernel reads
    /// one list (kernelArgumentsOf). Taking the explicit type arguments **empties** the record for
    /// this call node: a call states them once, so the list is consumed here and nowhere else,
    /// which is also why this is asked at the resolution and not before it.
    struct CallResolutionInputs {
        std::vector<camel::core::type::StaticArg> statics;
        camel::core::type::type_vec_t explicitTypes;
    };
    CallResolutionInputs takeCallResolutionInputs(
        node_handle_t target, const std::vector<Argument> &withInputs,
        const std::vector<Argument> &normInputs);
    /// The constants among the arguments, the with-arguments' after the ordinary ones. Reads the
    /// arguments only, so a caller that must not consume anything can ask it too.
    std::vector<camel::core::type::StaticArg> callStaticsFor(
        const std::vector<Argument> &withInputs, const std::vector<Argument> &normInputs) const;
    /// The explicit type arguments of `target`, **taken**: the record is emptied
    /// (`takeCallResolutionInputs`).
    camel::core::type::type_vec_t takeExplicitTypesOf(node_handle_t target);
    /// The explicit type arguments of `target`, **read**: the record is left for the call's own
    /// resolution, which is where they are consumed.
    camel::core::type::type_vec_t explicitTypesOf(node_handle_t target) const;

    std::optional<oper_idx_ptr_t> resolveGroupedCall(
        const oper_group_ptr_t &ops, const camel::core::type::type_vec_t &explicitTypes,
        Type *expectedResult, const camel::core::type::type_vec_t &withTypes,
        const camel::core::type::type_vec_t &normTypes,
        camel::core::type::static_args_t normStatics,
        std::vector<std::pair<std::string, std::string>> &unmet,
        std::vector<std::string> *ambiguous     = nullptr,
        const std::vector<Argument> *withInputs = nullptr);
    /// The `with` types of a call as one declared rule reads them: the ones written, and the type
    /// of the default the rule registers for every parameter the call leaves out. Nothing when the
    /// rule has no default for such a parameter (completeWithFor says the same of the arguments).
    std::optional<camel::core::type::type_vec_t> withTypesCompletedFor(
        const std::string &uri, FunctionType *signature,
        const camel::core::type::type_vec_t &withTypes,
        const std::vector<Argument> *withInputs) const;
    /// The type variable `ops` leaves without a type for these arguments, or an empty string when
    /// none is: an argument that states no element type (`[]`) cannot fix the variable of the
    /// parameter it stands at, so the call has a type argument nobody can infer (design
    /// principles 5.1, 5.2). Asked where a call reaches no candidate at all, to report it as that
    /// rather than as a mismatch of types.
    std::string unstatedBindingForCall(
        const oper_group_ptr_t &ops, const camel::core::type::type_vec_t &explicitTypes,
        const camel::core::type::type_vec_t &normTypes);
    /// The kernel of `graphs` when they are exactly the one `#impl` body: what a call of the
    /// function is, instead of a call of the body (design principles 10.4).
    std::optional<ImplKernel> implKernelOf(const graph_set_ptr_t &graphs) const;
    /// The kernel of the one graph `graph`, when it is an `#impl` body an executor was found
    /// for (a generic function's instance, adoptImplKernel).
    std::optional<ImplKernel> implKernelOfGraph(const compile_graph_ptr_t &graph) const;
    /// The name the function of the `#impl` kernel group `ops` is declared under, or an empty
    /// string when `ops` is not such a group: what a message about a call that resolves in the
    /// kernel says, in place of the kernel's own name (design principles 10.4).
    std::string declaredNameOfKernelGroup(const oper_group_ptr_t &ops) const;
    /// How a message names the callee behind the operator `uri`: the name its function is
    /// declared under when the operator is an `#impl` kernel, the operator's own `<uri>`
    /// otherwise. The one place a message names a callee, so the hint of the call form and the
    /// list of overloads cannot disagree about it.
    std::string calleeNameForMessage(const std::string &uri) const;
    /// Whether the graph being built is an `#impl` body or nested in one (a lambda in the
    /// body). A call written there stays a call of the function's semantic graph, so that the
    /// body the expansion reads is the body without the tag; the kernel is for callers.
    bool insideImplBody() const;
    /// The tags written on the fields of the type declaration `decl` (its GCT node), recorded
    /// in the module with the declaration.
    void recordFieldTags(const GCT::node_ptr_t &decl);
    std::unordered_map<const GCT::Node *, TagFacts> tagFacts_;
    /// The graph a `func`-valued tag argument names (design principles 6.2): a function of this
    /// block or module, a decorated function, or one an import brings. nullopt when the name
    /// does not name exactly one function (overloads, an operator group, a value, a name that is
    /// not declared).
    std::optional<compile_graph_ptr_t> functionGraphNamed(const std::string &written);
    /// Makes the graphs the declaration facts `set` name (a tag with a `func` parameter) rule
    /// references of `graph` (kGraphRefRule): the tag's fact is a graph reference, and the graph
    /// must be part of the program so that the tag's reader finds it in the frozen graph
    /// (the frozen graph's `ruleGraphs`) without looking the name up again.
    void attachRuleGraphs(const compile_graph_ptr_t &graph, camel::core::attr::AttrSetId set);
    /// The graphs named by `func`-valued tag arguments, by GraphId: attachRuleGraphs needs the
    /// graph, and the attribute value only keeps the id.
    std::unordered_map<uint32_t, compile_graph_ptr_t> tagFunctionGraphs_;

    /// `written` is the signature as the source wrote it, before a lambda's unwritten parameters
    /// were filled and its rest parameter expanded; it is where a rest parameter's own name and
    /// position are read from, since `funcType` holds the expanded parameters (`xs_0`, `xs_1`, ...)
    /// and no longer the one name the body writes. Null where the caller has none (a generic
    /// instance's own body), which only means no rest parameter can be expanded there.
    void buildFuncBody(
        const GCT::node_ptr_t &gct, const compile_graph_ptr_t &graph, FunctionType *funcType,
        const std::string &name, const TagFacts &bodyTags, const FunctionType *written = nullptr);

    /// The body of a function whose `yield` this translation builds: the machine a generator is
    /// (the state one pull hands to the next, the arms, the stream value), written in
    /// `builder_generator.cpp`. `ownYieldBodyOf` answers with the body when the body writes a
    /// `yield` of its own -- not one of a function or a lambda written inside it, whose body is a
    /// graph of its own -- and with null when it writes none, which is every body today: the
    /// construction tree's own machine (`gct::Builder::visitGeneratorBody`) claims every `yield`
    /// before a body reaches this file.
    GCT::node_ptr_t ownYieldBodyOf(const GCT::node_ptr_t &funcGct) const;
    void buildGeneratorBody(
        const GCT::node_ptr_t &gct, const compile_graph_ptr_t &graph, FunctionType *funcType);

    /// Evaluates a declaration's `when` condition at one instantiation. `signature` is the
    /// declaration's signature with the instance's types bound, so the `with` parameter names
    /// are known; `bindings` substitutes the declaration's type variables in the condition's
    /// type arguments. `withValues` holds the call's `with` arguments that are compile-time
    /// constants, by parameter name. The condition is a bool expression over the compiler's
    /// type queries (`is_numeric`, `is_integer`, `is_float`, `is_ordered`, `is_function`,
    /// `is_string`, `is_bool`), `!`, `&&`, `||` and parentheses.
    /// A condition belongs to the declaration that writes it, and is answered in that module
    /// even when another one selects the declaration: `declaring` is the generic template, and
    /// `contextUnit` the module of a function that is not generic. Names are resolved there,
    /// as a call in the declaration's body would be.
    WhenResult evaluateWhenCondition(
        const GCT::node_ptr_t &condition, FunctionType *signature,
        const camel::core::type::type_bindings_t &bindings,
        const std::unordered_map<std::string, data_ptr_t> &withValues,
        const generic_template_ptr_t &declaring = nullptr, const ModuleUnit *contextUnit = nullptr);
    /// The guard of a `match type` case (`case p when c => ...`), read in the module that writes
    /// it. A guard has no signature of its own -- it is not a declaration, it is an expression of
    /// a case -- so it is read with nothing but the type arguments of the instance and the names
    /// the case's pattern bound. This is also what `typeCaseGuardEvaluator` calls: the type layer
    /// asks for the answer while it selects a case, and this reads the Camel predicate that
    /// answers it (design principles 5.5).
    WhenResult evaluateCaseGuard(
        const camel::core::type::TypeCaseGuard &guard,
        const camel::core::type::type_bindings_t &bindings);
    /// The guard a case writes, read where it is written: `moduleContext` is the module's own
    /// pointer (the compiler's, held opaquely in the guard) or null for a case of a value-level
    /// `match type`, whose guard is read where the match is. What the predicate may ask about is
    /// `bindings`: the type arguments of the instance and the names the case's pattern bound.
    WhenResult evaluateGuardNode(
        const GCT::Node *condition, const void *moduleContext,
        const camel::core::type::type_bindings_t &bindings);
    /// The answer of a case's guard for the type layer: true, false, or nothing when the predicate
    /// could not be settled. Installed for as long as this build compiles (GuardScope).
    std::optional<bool> caseGuardAnswer(
        const std::shared_ptr<const camel::core::type::TypeCaseGuard> &guard,
        camel::core::type::Type *subject, const camel::core::type::type_bindings_t &bindings) const;
    /// Makes this builder the one the type layer asks for case guards, and puts the previous one
    /// back when it goes out of scope. Nested builds (a predicate's instance inside the selection
    /// that asks for it) each answer for themselves.
    class GuardScope {
      public:
        explicit GuardScope(Builder &self)
            : previous_(camel::core::type::typeCaseGuardEvaluator()) {
            // The type layer selects a `match type` case deep inside `substituteTypeVars`, with no
            // builder in hand; this makes `self` the one it asks, and the case's own guard says
            // which module reads it (evaluateCaseGuard).
            camel::core::type::typeCaseGuardEvaluator() =
                [&self](
                    const std::shared_ptr<const camel::core::type::TypeCaseGuard> &guard,
                    camel::core::type::Type *subject,
                    const camel::core::type::type_bindings_t &bindings) {
                    return self.caseGuardAnswer(guard, subject, bindings);
                };
        }
        ~GuardScope() { camel::core::type::typeCaseGuardEvaluator() = previous_; }
        GuardScope(const GuardScope &)            = delete;
        GuardScope &operator=(const GuardScope &) = delete;

      private:
        camel::core::type::TypeCaseGuardEvaluator previous_;
    };
    /// How many Camel predicates this build ran, how many of those came from the cache, and how
    /// many distinct (function, type arguments) pairs were asked. Cached by that pair, because a
    /// predicate is a pure function of the types it is given: `ShapeOf<string>` asks
    /// `is_numeric::<string>` once, however many cases and however many types reach that question.
    size_t predicateRuns() const { return predicateRuns_; }
    size_t predicateCacheHits() const { return predicateCacheHits_; }
    size_t predicatePairs() const { return predicateCache_.size(); }
    /// The same three, for the questions a `match type` case guard asked: the case whose pattern
    /// selected a subject and whose predicate had to be read. A guard's question is the one a
    /// reading of this step is about, and it is answered once per (function, type arguments) pair.
    size_t guardQuestions() const { return guardAsks_; }
    size_t guardRuns() const { return guardRuns_; }
    size_t guardCacheHits() const { return guardHits_; }
    size_t guardPairs() const { return guardPairs_.size(); }
    /// The one line a reading of the counts reads: how many predicates ran for a guard, how many
    /// guard questions were answered from the cache, and how many distinct (function, type
    /// arguments) pairs those questions were about.
    void logPredicateCounts();
    /// Switches the builder to the module a condition is written in for as long as it lives:
    /// the search for a predicate is the declaration's, wherever the selection happens.
    class ConditionContext;
    /// The template a condition's call names where the declaration is written: the module's
    /// own generic functions first, then those its imports bring by name or through a module
    /// prefix, then the prelude. `problem` is set when the name exists but cannot be called at
    /// compile time (imported and not a generic function, or two imports that both bring it).
    /// nullopt with `problem` still NotEvaluable when the name is not found by those layers.
    std::optional<generic_ref_t>
    whenPredicateNamed(const std::string &written, const GCT::node_ptr_t &at, WhenResult &problem);
    // ---- evaluateWhenCondition, in the steps it is made of ----
    /// What a condition is read against: the declaration's signature, the bindings of its type
    /// variables and the `with` values the call gave.
    struct WhenFrame {
        FunctionType *signature;
        const camel::core::type::type_bindings_t &bindings;
        const std::unordered_map<std::string, data_ptr_t> &withValues;
    };
    WhenResult whenOf(const WhenFrame &frame, const GCT::node_ptr_t &node);
    /// `&&`, `||` and a conditional expression.
    WhenResult whenOfBranch(const WhenFrame &frame, const GCT::node_ptr_t &node);
    /// `..pred::<A>()`: the condition holds for every member of the pack `A` is bound to (and of
    /// the other packs the frame binds, which must have the same length).
    WhenResult whenOfEvery(const WhenFrame &frame, const GCT::node_ptr_t &node);
    WhenResult whenOfCall(const WhenFrame &frame, const GCT::node_ptr_t &node);
    /// `p::<T>(...)`: a predicate of the library, resolved where the declaration is written.
    WhenResult whenOfPredicateCall(const WhenFrame &frame, const GCT::node_ptr_t &node);
    /// The answer of one chosen predicate: its instance's graph, or its body read over constants.
    WhenResult whenOfPredicateInstance(
        const generic_template_ptr_t &tmpl, const camel::core::type::type_bindings_t &callBindings,
        const std::vector<data_ptr_t> &valueArguments, const GCT::node_ptr_t &callee,
        const std::string &written);
    /// `!`, `&&`, `||` and an ordinary function of constants.
    WhenResult whenOfOperatorCall(const WhenFrame &frame, const GCT::node_ptr_t &node);
    /// A `with` parameter used as a bool.
    WhenResult whenOfParameter(const WhenFrame &frame, const GCT::node_ptr_t &node);
    /// The declaration of an overloaded predicate a call means, by its type arguments and the
    /// values it passes. `fitting` is how many declarations fit: none or several give nullptr.
    generic_template_ptr_t pickPredicateOverload(
        const generic_ref_t &named, const std::vector<camel::core::type::Type *> &typeArguments,
        const std::vector<data_ptr_t> &valueArguments, size_t &fitting);
    /// Whether two selective imports bring a predicate of the name, in which case `problem`
    /// says so and neither is chosen.
    bool whenPredicateAmbiguous(const std::string &written, WhenResult &problem);
    /// The module that declares a predicate called `written` when this module does not import
    /// it, for the "not imported" report; empty when no loaded module declares it.
    std::string whenPredicateElsewhere(const std::string &written) const;
    /// The module of a top-level function or of an instance of one, by its graph.
    const ModuleUnit *unitOfFunction(const compile_graph_ptr_t &graph) const;
    /// Reports why a condition is not applicable at `origin`, for the declaration named `name`.
    /// Never returns: every outcome except Holds is a diagnostic.
    [[noreturn]] void reportWhenProblem(
        const WhenResult &result, const std::string &name, const GCT::node_ptr_t &origin);
    /// The predicate a case guard is waiting for, when one could not be settled: reported in
    /// place of "no case selects the type", which would be a wrong reason (the type may well be
    /// one the case's pattern reaches).
    mutable std::optional<WhenResult> pendingCaseGuardProblem_;
    /// The predicates already answered, by the function and the type arguments it was given, and
    /// the two counts the reading takes (predicateRuns, predicateCacheHits).
    mutable std::unordered_map<std::string, bool> predicateCache_;
    mutable size_t predicateRuns_      = 0;
    mutable size_t predicateCacheHits_ = 0;
    /// The same counts for the questions a `match type` case guard asks, and only those: the whole
    /// library's declarations are checked while a program is built, so the totals are a reading of
    /// the build rather than of the guards. A question is answered once however many cases ask it,
    /// and the reading says so in its own terms (`logPredicateCounts`).
    mutable size_t guardAsks_ = 0;
    mutable size_t guardRuns_ = 0;
    mutable size_t guardHits_ = 0;
    mutable std::unordered_map<std::string, bool> guardPairs_;
    /// How deep the condition of a `when`, or the predicate of a case, is being read: the
    /// outermost call is the one the guard asked, and the conditions a predicate's own body
    /// reaches on the way are the build's, not the guard's.
    mutable int predicateCallDepth_ = 0;
    mutable int guardAskDepth_      = 0;
    /// The graphs whose declaration has a `when` condition, with its source text.
    std::unordered_map<const DraftGraphBuilder *, GCT::Tree::WhenClause> whenClauses_;

    // ---- A call of a pure function with constant arguments is that constant ----
    // The same evaluator a `when` condition uses reads the call's body; a call in a place that
    // needs a compile-time constant is a diagnostic when it does not reduce to one.

    /// Why a call in a constant position did not become one. `NotAProgramCall` is not a
    /// refusal: the call is not one this evaluation knows (a function value, an operator, a
    /// name with several candidates), so the ordinary build decides and its diagnostics apply.
    enum class FoldRefusal {
        None,
        NotAProgramCall,
        ArgumentNotConstant,
        HasEffects,
        TooDeep,
        ResultNotConstantKind,
        NotEvaluable,
    };
    struct FoldedCall {
        FoldRefusal refusal = FoldRefusal::NotAProgramCall;
        data_ptr_t data;
        /// The call as written (`first_field`), for a diagnostic.
        std::string call;
        std::string reason;
    };
    /// How many nested calls a build-time evaluation follows before it says the call is not a
    /// constant here (`FoldCallTooDeep`). A recursion that reaches its base case in fewer steps
    /// folds; one that does not is reported where a constant is required.
    static constexpr size_t kMaxFoldedCallDepth = 64;
    /// Evaluates `call` as a constant when it is a call of a pure function whose arguments are
    /// constants.
    FoldedCall foldConstantCall(const GCT::node_ptr_t &call);
    /// The evaluation of one call: resolves the callee, checks its purity, and runs its body
    /// through the evaluator `when` conditions use. `arguments` are the ordinary arguments,
    /// already evaluated; `evalArgument` evaluates a `with` argument expression. `buildFirst`
    /// builds the callee's body (and the generic instance) before reading it, so a body that
    /// does not build keeps its own diagnostics instead of disappearing into a folded value.
    FoldedCall evaluateCallAtBuildTime(
        const GCT::node_ptr_t &call, GCT::node_ptr_t callee,
        const std::vector<data_ptr_t> &arguments,
        const std::function<data_ptr_t(const GCT::node_ptr_t &)> &evalArgument,
        const camel::core::type::type_bindings_t &vars, size_t depth, bool buildFirst);
    // ---- evaluateCallAtBuildTime, in the steps it is made of ----
    /// The callee of a call, once its `with` applications are taken off.
    struct FoldRequest {
        GCT::node_ptr_t callee = {};
        bool typeApplied       = false;
        std::string name;
        const std::vector<data_ptr_t> *arguments = nullptr;
        std::vector<data_ptr_t> withArguments;
        const camel::core::type::type_bindings_t *vars = nullptr;
        size_t depth                                   = 0;
        bool buildFirst                                = false;
    };
    /// What a call names, ready to be read: the body, the signature with the types bound, and
    /// where the declaration's own `when` is answered.
    struct FoldTarget {
        GCT::node_ptr_t func    = {};
        FunctionType *signature = nullptr;
        camel::core::type::type_bindings_t bindings;
        generic_template_ptr_t declaring;
        const ModuleUnit *declaringUnit = nullptr;
    };
    /// Records why a call was not folded and answers false, for the step that returns it.
    static bool refuseFold(FoldedCall &result, FoldRefusal refusal, std::string reason);
    bool foldNameCallee(
        GCT::node_ptr_t callee,
        const std::function<data_ptr_t(const GCT::node_ptr_t &)> &evalArgument,
        FoldRequest &request, FoldedCall &result);
    bool foldBuiltinOperator(const FoldRequest &request, FoldedCall &result);
    std::optional<FoldTarget> bindFoldTemplate(
        const generic_template_ptr_t &tmpl, const FoldRequest &request, bool checkTypes,
        std::string &why);
    bool foldTargetOfGeneric(
        const generic_ref_t &named, const FoldRequest &request, FoldTarget &target,
        FoldedCall &result);
    bool
    buildFoldInstance(const FoldTarget &target, const FoldRequest &request, FoldedCall &result);
    bool foldTargetOfFunction(const FoldRequest &request, FoldTarget &target, FoldedCall &result);
    bool foldCheckPurity(const FunctionType &signature, FoldedCall &result);
    bool foldCheckCondition(
        const FoldTarget &target, const std::unordered_map<std::string, data_ptr_t> &withValues,
        FoldedCall &result);
    bool foldCheckResultType(const FoldTarget &target, FoldedCall &result);
    void foldRunBody(const FoldTarget &target, const FoldRequest &request, FoldedCall &result);
    /// The functions whose body reported errors when it was built for a fold: not folded again.
    std::unordered_set<const DraftGraphBuilder *> brokenBodies_;
    /// evaluateCallAtBuildTime for a call inside a body being evaluated: a refusal becomes an
    /// exception carrying the matching problem.
    data_ptr_t evaluateCallInsideBody(
        const GCT::node_ptr_t &call, const GCT::node_ptr_t &callee,
        const std::vector<data_ptr_t> &arguments,
        const std::function<data_ptr_t(const GCT::node_ptr_t &)> &evalArgument,
        const camel::core::type::type_bindings_t &vars, size_t depth);
    /// The value of an expression the compiler can compute at build time. Throws when it cannot
    /// (the evaluator's failure type is internal to builder_when.cpp).
    data_ptr_t compileTimeExpression(const GCT::node_ptr_t &expression);
    /// The value of a call written in an extent (`conv_out(n, k, s, p)`) with the names it reads
    /// bound to `values`: the call is run at build time like any folded call. Nothing when the
    /// build-time evaluation refuses it.
    std::optional<int64_t>
    foldExtentCall(const GCT::node_ptr_t &call, const camel::core::type::ExtentValues &values);
    /// Reports a refusal at `origin`, naming `folded.call`. Never returns.
    [[noreturn]] void reportFoldRefusal(const FoldedCall &folded, const GCT::node_ptr_t &origin);

    std::optional<node_handle_t> nodeAt(const std::string &name) {
        EXEC_WHEN_DEBUG({
            std::stringstream ss;
            nodeScope_->dump(
                ss,
                [](std::ostream &os, const std::string &key, const node_handle_t &value) {
                    os << "[" << key << "] ";
                    if (value == nullptr) {
                        os << "<invalid>";
                        return;
                    }
                    auto *graph = DraftGraphBuilder::fromRef(value);
                    os << (graph ? graph->name() : std::string{"<detached>"}) << "#" << value.id;
                });
            CAMEL_LOG_DEBUG_S("GIR Builder", "Accessing node '{}' from scope {}", name, ss.str());
        });
        auto found = nodeScope_->get(name);
        // A value of the top level written further down, or in a module not yet built: built
        // now (the top level does not depend on the order it is written in).
        if (!found.has_value() && buildTopLevelValueNamed(name)) {
            found = nodeScope_->get(name);
        }
        return found;
    }
    std::optional<graph_set_ptr_t> graphsAt(const std::string &name) {
        EXEC_WHEN_DEBUG({
            std::stringstream ss;
            graphScope_->dump(
                ss,
                [&](std::ostream &os,
                    const std::string &key,
                    const std::shared_ptr<graph_vec_t> &value) {
                    os << "[" << key << "]";
                    for (const auto &graph : *value) {
                        os << " " << (graph ? graph->name() : std::string{"<null>"});
                    }
                });
            CAMEL_LOG_DEBUG_S("GIR Builder", "Accessing graph '{}' from scope {}", name, ss.str());
        });
        return graphScope_->get(name);
    }
    std::optional<compile_graph_ptr_t> decoratedGraphAt(const std::string &name) {
        return decoratedScope_ ? decoratedScope_->get(name) : std::nullopt;
    }

    bool insertNode(const std::string &name, node_handle_t node);
    bool insertGraph(const std::string &name, const compile_graph_ptr_t &graph);
    bool insertDecoratedGraph(const std::string &name, const compile_graph_ptr_t &graph);

    // Enters the scope of the function `name` whose declared type is the object `funcType`,
    // creating its graph the first time. Functions of one name in one block are overloads;
    // the declared type object identifies which one is meant. `parameterOrigins` are the
    // positions the parameters are written at, `with` ones first, by slot: the ports of the new
    // graph carry them.
    compile_graph_ptr_t enterScope(
        FunctionType *funcType, const std::string &name = "",
        const std::vector<camel::source::origin_id_t> &parameterOrigins = {});
    // A second function of this name with the same parameter types in the same block, or an
    // ordinary declaration under a generic function of the name (`plain`): reports
    // Redeclaration at `gct` and abandons the declaration.
    void rejectRedeclaredFunction(
        const std::string &name, FunctionType *funcType, const GCT::node_ptr_t &gct,
        bool plain = false);
    // The declared types of the functions rejected so (the forward declaration reports, the
    // definition that follows is skipped quietly).
    std::unordered_set<FunctionType *> redeclaredFuncTypes_;
    void leaveScope();

    // Reports a name imported from two modules with the same signature (ImportNameConflict).
    void reportImportNameConflicts();
    // A use of the function `graph` in the current graph: its function value
    // (`callableAsResult`), or a direct call of it (`allowParameterization`; a FUNC node, or a
    // CALL of its value when its value was made before).
    node_handle_t createFuncDataNode(
        const compile_graph_ptr_t &graph, bool callableAsResult, bool allowParameterization);
    // The FUNC node of a direct call of `callee` in the current graph: its type is the value
    // the call hands on (callValueTypeOf, from the mask of captured variables the callee
    // writes), which is also what the run time packs it from (GCFuncRef::reserved).
    node_handle_t addCallNodeOf(const compile_graph_ptr_t &callee);
    // The one place a CALL node is constructed: every construction site in the builder comes
    // through here and passes, as `exitType`, the type the call hands on exactly as that site
    // states it today -- the declared exit type at five of them, `pullType` (itself the exit type
    // of the step it calls) at the loop's pull. Unifying the construction is what gives a later
    // rule one place to stand; which of those answers a site asks for is a different change and
    // this one does not make it. The derivation the rule will ask for (`graphExitTypeOf`) is not
    // taken here: it answers a tuple for a signature that states a `var` parameter, while a call
    // still hands a bare value, so taking it at all five sites would break cases. The FUNC node of
    // a direct call is the other half and is already one place: `addCallNodeOf` above.
    node_handle_t addCallSite(const compile_graph_ptr_t &graph, Type *exitType);
    // The value node of a visited expression: a node as is, or a function literal (a graph) as
    // its callable function value.
    node_handle_t valueNodeOf(const std::any &res);
    // The value node of a call or with-argument: also lowers functions named as values.
    node_handle_t argumentNodeOf(const std::any &res, const GCT::node_ptr_t &origin);
    // `node` when it is a value; when it is the name of exactly one function (a DREF node),
    // that function's value. A name that stands for an operator or for several overloads has
    // no single value and is returned as it is.
    node_handle_t functionValueOf(node_handle_t node, const GCT::node_ptr_t &origin);
    // The value of the element `name` of the composite literal `literal`: a bound value, or
    // the value of the function of that name.
    node_handle_t elementNodeOf(const std::string &name, const GCT::node_ptr_t &literal);
    /// The tags written on field `index` of the struct type `subject`, as a compile-time struct:
    /// the third thing the element of `fields T` gives, bound to the third name of `(n, F, tags)`.
    /// One field per tag, named by the tag (`width`), whose value is the record of that tag's
    /// arguments, one field per declared parameter (`{ width: { w: 8 } }` for `#width(8)`); a tag
    /// with no arguments is the empty record, and so is a field with no tags at all. Empty for a
    /// type that is not a named struct and for a type declared by another module (the facts of a
    /// field live in the module that declares the type).
    /// `head` is the `static` node the tags are read at: two tags of the field that are written
    /// with the same name, and an argument the reading cannot give as a value, are reported there.
    node_handle_t staticFieldTagsNode(
        Type *subject, size_t index, const GCT::node_ptr_t &where, const GCT::node_ptr_t &head);
    /// The record of a tag's arguments: one field per argument, named by the parameter it was
    /// written for (`w` for `#width(8)` under `tag width(w: int)`). A tag with no arguments is the
    /// empty record; several arguments were kept as a tuple and are separated here. `qualified` is
    /// the tag's qualified name, for a report that has no declaration to read.
    data_ptr_t tagArgumentsRecord(
        const camel::core::tag::Decl *decl, const std::string &qualified,
        camel::core::attr::AttrValueId id, const GCT::node_ptr_t &head);
    /// One argument of a tag as the compile-time value the program reads it as: the type the tag's
    /// declaration gives that parameter decides the kind, never the kind the fact is stored as
    /// (`#width(true)` under `w: bool` reads back as a `bool`, not as the 1 the fact holds, and a
    /// real under `f32` as an `f32`). A parameter declared `func` has no value the compiler can
    /// give here yet: its fact is a graph reference, an internal number, so the reading is refused
    /// at `head` instead of giving that number as a string.
    data_ptr_t tagArgumentValue(
        const camel::core::tag::Decl *decl, const std::string &qualified, size_t index,
        camel::core::attr::AttrValueId id, const GCT::node_ptr_t &head);
    // functionValueOf, and FunctionNameAsValue when `name` has no single function value.
    node_handle_t
    namedValueOf(node_handle_t node, const std::string &name, const GCT::node_ptr_t &origin);
    // The node that stands where a value was dropped -- the tail of a block in a position whose
    // value nothing takes: a `: void` body's or arm's tail (`acceptsAsResult`), a statement whose
    // value the block drops (`{ len };` in a `sync` block, or in any block). A name there is not
    // used as a value and produces no node, so the null constant -- what a void graph exits at --
    // stands in its place. One rule, one function: every such position calls this.
    node_handle_t droppedValueAt(const GCT::node_ptr_t &last);
    // Reports FunctionNameAsValue at `origin` when `node` is still such a name (`name`) in
    // a place that needs a value.
    void rejectNameWithoutValue(
        node_handle_t node, const std::string &name, const GCT::node_ptr_t &origin);
    // A function with the parameters of the operator `op` that calls it: what a library
    // operator named as a value (`xs->map<trim>`) stands for. Null when the operator has no
    // such function (it changes an argument in place).
    compile_graph_ptr_t
    operatorValueGraphOf(const oper_idx_ptr_t &op, const GCT::node_ptr_t &origin);
    /// A function of no parameters that gives `answer`: what a name whose call is already its own
    /// answer deserves when it is used as a value. Its body is the value itself -- there is no
    /// operator to call and no argument to read (`FuncTypeResolver::valueFromTypeArgs`).
    compile_graph_ptr_t
    answerValueGraphOf(Type *answerType, slot_t answer, const GCT::node_ptr_t &origin);
    /// The answer of a call that is a fact of the type arguments it names and of nothing a run
    /// reads, together with the type that answer has: the rule says both itself
    /// (`FuncTypeResolver::valueFromTypeArgs`, `FuncTypeResolver::resolveForCall`), and nothing
    /// here knows which rule it is.
    ///
    /// This is the whole of the rule, and it is asked by the three places a name of such a builtin
    /// can stand in: the call (`visitLinkNode`), the name of a position that states a function
    /// type (`overloadValueFor`) and the name of a position that states none
    /// (`functionValueOf`). Each of them builds what its position needs from the answer -- the
    /// call a constant node, a name a function of no parameters that gives it
    /// (`answerValueGraphOf`) -- so a second builtin whose value is a fact of its type arguments
    /// adds its own declaration and no branch here or there. `ruleUri` selects among the rules of
    /// `ops` where the call is already resolved to one ("" asks every rule in turn); `knownType`,
    /// when given, is the result type that resolution already answered.
    struct SettledAnswer {
        slot_t value;
        Type *type;
    };
    std::optional<SettledAnswer> settledAnswerOf(
        const oper_group_ptr_t &ops, const std::string &ruleUri,
        const camel::core::type::type_vec_t &types, Type *knownType = nullptr);
    /// `attempt(f)` (design principles 3.9): the function value whose parameters are `f`'s and
    /// whose result is `f`'s result plus `!`. It is a closure -- a graph of its own that captures
    /// `f` and whose body is one marked call of it -- so no node of the calling graph stands for
    /// the transform. `f` is the resolved argument: a function value.
    node_handle_t attemptFunctionValue(const Argument &f, const GCT::node_ptr_t &origin);
    // The one function of the name `node` (a DREF to several overloads or to an operator
    // group) that has exactly the parameters and the result of `expected`, as a value; null
    // when none or several do.
    node_handle_t
    overloadValueFor(node_handle_t node, FunctionType *expected, const GCT::node_ptr_t &origin);
    // A function with the declared parameters of `target` that captures the names `target`
    // captured and calls it with them: what a function value of `target` refers to once the
    // captures of `target` have become with-parameters (createFuncDataNode).
    compile_graph_ptr_t forwardingGraphOf(const compile_graph_ptr_t &target);
    /// `f<w>` used as a value (design principles 4.4): the function that calls `f` with the
    /// `with` arguments bound to `target` and takes the rest, as its function value. It is a
    /// closure: a graph of its own that captures the bound values, which enter it through
    /// ports like any captured name; no node kind is added. `expected`, when given, is the
    /// function type the position asks for and selects among overloads. Returns nullptr,
    /// leaving the binding in place, when `target` does not name one function for these
    /// arguments.
    node_handle_t partialApplicationOf(
        node_handle_t target, const GCT::node_ptr_t &origin,
        camel::core::type::FunctionType *expected = nullptr);
    /// The top-level declaration `graph` is, when it is the function a rule with `with`
    /// parameters is written as (design principles 5.5); nullptr for every other graph. The mark
    /// is on the declaration's FUNC node, so a use above the declaration and an imported rule
    /// are both found.
    const TopLevelDeclaration *ruleBindingOf(const compile_graph_ptr_t &graph) const;
    /// The one graph a DREF of a declaration holds, whichever of the two shapes the reference
    /// target has; nullptr when the name is not one declaration (an operator group, or a name
    /// with several graphs).
    compile_graph_ptr_t singleGraphOfDref(const DraftGraphBuilder::DrefTarget &target) const;
    /// Whether `node` is a use of such a name. A call of it binds the rule's parameters and
    /// gives the `Rule`; a function value is not what the name stands for.
    bool isRuleBindingTarget(node_handle_t node) const;
    /// `name` or `name<value...>` where `name` is a rule's binding function: the call that
    /// gives the `Rule`. The values already bound (`boundWithArgs_`) are the `with` arguments,
    /// and the parameters left over are filled from their defaults; a parameter that has none is
    /// `RuleWithParameterUnbound`, reported at `at`.
    node_handle_t ruleBindingValueOf(node_handle_t target, const GCT::node_ptr_t &at);
    /// The compile-time value `argument` is, held to `declared`, the type of one `with` parameter
    /// of the rule `ruleName` (`paramName` is the parameter's name). A rule value is bound to
    /// values that are part of its instance key, so the value is a constant of a kind an instance
    /// can be keyed by; one that is not is refused where it is written
    /// (`RuleWithArgumentNotConstant`), and the attempt throws.
    data_ptr_t ruleWithArgumentValue(
        const Argument &argument, Type *declared, const std::string &ruleName,
        const std::string &paramName, const GCT::node_ptr_t &at);
    /// `a op= b` is `a = a op b` (design principles 4.2): the new value is computed and the
    /// variable bound to it. One rule for every type, whoever declared it: `a op b` must be
    /// defined for these operands and must give `a`'s own type, and the rebinding applies only
    /// then. `group` is the operator group of the compound assignment and `operands` its two
    /// operands, already built; `normTypes` their types, the ones the plain operator is
    /// resolved with. Returns nullptr when the form does not apply, so that the call reports
    /// the compound assignment it wrote.
    node_handle_t compoundAssignmentByRebinding(
        const std::string &group, const GCT::node_ptr_t &gct, const std::vector<Argument> &operands,
        const camel::core::type::type_vec_t &normTypes);
    /// Whether the plain operator `group` has an overload for the types of `operands` (design
    /// principles 4.3, 5.7): a built-in or a module's own rule is asked by type, one written in
    /// the program is matched where the operator is resolved. Asked before an operator DREF
    /// exists, for `+=`, which follows the plain operator
    /// (`compoundAssignmentByRebinding`).
    bool plainOperatorAvailableFor(
        const std::string &group, const std::vector<Argument> &operands,
        const camel::core::type::type_vec_t &normTypes);
    /// An error at `call` when the conversion `group` (`int`, `i32`, `float`, ...) is given
    /// a literal that does not fit the type (LiteralNotRepresentable).
    void rejectLiteralConversion(
        const std::string &group, FunctionType *funcType, const std::vector<Argument> &operands,
        const GCT::node_ptr_t &call);
    /// An error at `origin` when `node` still carries `with` arguments no partial
    /// application could be made of (PartialApplicationRefused): the binding is never
    /// dropped without a word.
    void rejectUnappliedBinding(node_handle_t node, const GCT::node_ptr_t &origin);
    /// An error at `origin` when a call has several candidates in the pass it is making:
    /// the exact matches when there are any, otherwise the functions a literal enters
    /// (design principles 5.1). An ordinary call, an operator call and a partial
    /// application used as a value all report through this one, so they cannot drift.
    /// Declaration order never settles the choice; the candidates are listed and the help
    /// says how to choose one. Throws BuildAbortException.
    void rejectAmbiguousCall(
        const std::string &name, const std::string &argumentTypes,
        const std::vector<std::string> &candidates, const GCT::node_ptr_t &origin);
    /// The same, located at an origin that is already the whole expression (a partial
    /// application's `f<w>` rather than the `<w>` its node spans).
    void rejectAmbiguousCallAt(
        const std::string &name, const std::string &argumentTypes,
        const std::vector<std::string> &candidates, camel::source::origin_id_t origin);
    /// The same for candidates that are function types: their signatures are listed in the
    /// order they were written, which is all an ordinary call and a partial application
    /// have to show.
    void rejectAmbiguousCall(
        const std::string &name, const std::string &argumentTypes,
        const std::vector<camel::core::type::FunctionType *> &candidates,
        const GCT::node_ptr_t &origin);
    // The functions named `name` when `decorated` is one of several of that name (the set a
    // call chooses from); null when the decorated function is the only one.
    graph_set_ptr_t
    overloadsOfDecorated(const std::string &name, const compile_graph_ptr_t &decorated);
    // The function a decorated graph produces when its decorators run.
    node_handle_t lowerDecoratedGraphValue(
        const compile_graph_ptr_t &decoratedGraph, const GCT::node_ptr_t &origin);
    std::optional<node_handle_t> modifierOf(node_handle_t node) const;
    void setModifier(node_handle_t input, node_handle_t modifier);
    // An operation writes `variable`: later reads and writers are ordered after it. The write is
    // complete at `exit` (one node for a call; the JOIN of a branch). `throughCallee`: the write
    // is one a called function or a branch makes to a variable, which the summaries already
    // account for.
    void recordWrite(node_handle_t variable, node_handle_t exit, bool throughCallee);
    void recordWrite(node_handle_t variable, node_handle_t writer) {
        recordWrite(variable, writer, false);
    }
    // Orders `node` after the last writer of `variable` in the current graph.
    /// The last statement of a block, when that statement is an effect: every other effect of the
    /// same block is ordered before it, whatever order the node ids were recorded in. Per block,
    /// because an arm's last statement is the arm's, not the block's around it. Filled while a
    /// block is lowered and consumed by the ordering pass, which runs once the whole graph is
    /// built; emptied when that pass is done with the graph.
    std::unordered_map<runtime::gc_node_ref_t, uint32_t> blockTailEffects_;
    void orderAfterLastWriter(node_handle_t variable, node_handle_t node);
    // ---- The conservative writer set (design principles 3.1, 3.5) ---------------------------
    // A call through a function value has no callee at the call; which variable it writes is not
    // in its type yet. So the variables some function of the program writes are counted as its
    // possible writes, by the name each is written with -- the set the whole program gives before
    // a body is built (scanProgramWriters). Counting a writer the call does not reach costs the
    // call having to run and the reads after it being ordered after it; it never changes a value,
    // because the call is the variable's version (`:var/after`) and that is the variable as it
    // stands after the call. The functions are kept with the set until a function type carries
    // what it writes, which is when the set can be narrowed.
    std::unordered_map<std::string, std::set<const GCT::Node *>> programWriters_;
    // The names the program makes a value of, by the name each is written with: a function name
    // read where a value is wanted (`let k = f`) and not where a call is made (`f(1)`). A value
    // holds the values its captures had when it was made; a direct call is handed the cells.
    std::unordered_set<std::string> programValueNames_;
    // Fills `programWriters_` out of every module's construction tree. Runs before the bodies
    // are built: a function its module has not built yet still writes what its body says.
    void scanProgramWriters();
    // Whether the program makes a value of the function `name` writes.
    bool programMakesValueOf(const std::string &name) const {
        return programValueNames_.contains(name);
    }
    // Whether some function of the program writes a variable that `name` is written with.
    bool programWrites(const std::string &name) const { return programWriters_.contains(name); }
    static constexpr size_t kNoSourceOffset = static_cast<size_t>(-1);
    // The byte offset `origin`'s source span starts at, or `kNoSourceOffset` when it has none.
    size_t sourceOffsetOf(camel::source::origin_id_t origin) const;
    // The variables visible where the builder stands, by the name the source writes each with and
    // its cell: the innermost binding of each name, and only a binding that is a variable
    // (`isVariable`: a `let`, a parameter or a constant is no write of anybody).
    std::vector<std::pair<std::string, node_handle_t>> visibleVariables() const;
    // The cell of `origin` in `graph`, when `graph` already captured it: the port a read of the
    // variable there takes. Null when the graph has not captured it yet.
    node_handle_t capturedCellIn(DraftGraphBuilder *graph, node_handle_t origin) const;
    // The position in `graph`'s capture order of one of its capture ports: what a signature names
    // a capture by (`ResourceSignature::captures`). Nothing when `port` is not one of its captures.
    std::optional<uint8_t> capturePositionOf(DraftGraphBuilder *graph, node_handle_t port) const;
    // The calls of `graph` the conservative writer set counted as possible writers of a variable
    // the graph had not captured when they were built, by the variable's origin: a read of that
    // variable written after such a call takes `:var/after` of it (readVariableThrough), which is
    // what makes the call run and gives the read the value the call left.
    std::unordered_map<DraftGraphBuilder *, std::unordered_map<node_handle_t, node_handle_t>>
        claimedWriters_;
    /// The call `graph` was counted a possible writer of `origin` by, if any.
    node_handle_t claimedWriterOf(DraftGraphBuilder *graph, node_handle_t origin) const;
    // The version the variable had before a call through a function value was recorded as its
    // write, by the call and then the variable: `:var/after` takes it as its first argument, so the
    // write written before the call runs and the call follows it. A count that turns out to reach
    // no write then costs the call having to run, and never the value the body wrote.
    std::unordered_map<node_handle_t, std::unordered_map<node_handle_t, node_handle_t>>
        writeBeforeCall_;
    // The captured variables `graph` writes: by its own body, by its arms and by the functions
    // it calls directly, transitively. Exact once every graph reached is built; for a graph
    // whose body is still open (a recursive call) every variable it captured counts as written.
    std::set<node_handle_t> capturedWritesOf(DraftGraphBuilder *graph) const;
    // The captured variables of `callee` as nodes of the current graph, which becomes a
    // caller of `callee`.
    std::vector<CapturedUse> capturedUsesOf(const compile_graph_ptr_t &callee);
    // The graph of the function `node` stands for as a value: the body of a closure (a FILL of a
    // static function), a function value that captured nothing, or one behind a COPY. Null for a
    // value whose function is only known at run time (a parameter of the function being built, a
    // function value the program computes) -- nothing of it can be read where it is written.
    compile_graph_ptr_t functionValueGraphOf(node_handle_t node) const;
    // What a direct call of `callee` hands on: the callee's return value, then the new version
    // of each captured variable the callee writes, in the callee's capture order. `written` is
    // the mask of that table: bit k of the callee's k-th capture, which is where
    // linkCaptureSites puts its With input, after the declared `with` arguments. A call that
    // writes nothing hands on its return value alone, exactly as before; a `void` callee that
    // writes exactly one variable hands on that variable's version itself, not a tuple of one
    // element. The mask is recorded in the FUNC node's payload (GCFuncRef::reserved), which is
    // what the run time packs the tuple from, so the two are decided together.
    uint32_t captureWriteMaskOf(const compile_graph_ptr_t &callee) const;
    camel::core::type::Type *
    callValueTypeOf(const compile_graph_ptr_t &callee, uint32_t written) const;
    // The access node of part `part` of the value a call hands on: part 0 is the callee's
    // return value, then the versions in the order the mask numbers them, each reached from the
    // entry `CallValue::versions` that says which variable it is of.
    node_handle_t callValuePartOf(node_handle_t call, uint32_t part);
    // The node a read of `variable` takes its value from: the value the last write produced, or
    // the access node of the part of a call that wrote it; nullptr when the write produced no
    // value of its own, and the read is ordered after the write with a control input instead.
    node_handle_t valueVersionOf(node_handle_t variable);
    // Reports the writes of captured variables that turned out to be real.
    void reportIgnoredCapturedWrites();
    // Whether running `node` of `graph` is an effect: an operator that is neither pure nor
    // state-only, a call of a function whose clause names a resource or whose exit depends on one,
    // a branch with such an arm. A `var` parameter is not one (design principles 3.1 and 3.5):
    // what it writes is handed back where the call stands. An assignment is
    // that shape and is declared state-only, for the same reason.
    bool isEffectNode(DraftGraphBuilder *graph, node_handle_t node) const;
    // Whether a call built as `node` is a statement of the `sync` block it is written in: the chain
    // carries what has an effect or may fault, and a call is one of those by what its callee turns
    // out to be (design principles 3.4: "调用按被调函数推出的事实判" -- a body that holds a
    // computation able to fault, or that is recursive, is a call that may fault). The clause on the
    // declaration is read first and is the whole truth a call site has (3.3): a call a clause says
    // reaches a resource is a statement whatever its body does. Everything else here -- an operator
    // that is not pure, a cast that may fail, a branch or loop with a region -- is asked of the
    // node itself by `runtime::isChainStatement`.
    bool callIsChainStatement(node_handle_t node);
    // Whether a `sync` block's chain may pass a call of `callee` by: the body holds nothing a chain
    // carries -- no effect, nothing that may fault, no call that is itself not free -- and it is
    // not recursive, because a recursion may go deeper than the depth limit and so counts as able
    // to fault (design principles 3.4). Such a callee is one of "the computations the compiler
    // arranges freely", and a call of it is arranged freely too.
    bool calleeIsFreelyArranged(DraftGraphBuilder *callee);
    // The walk behind `calleeIsFreelyArranged`: one body's nodes, a direct call followed into the
    // body it names, and nothing else looked at.
    bool bodyHoldsNoChainStatement(DraftGraphBuilder *graph);
    // Once the body of `graph` is built: records whether its exit depends on an effect, and
    // reports a value nobody uses (a write to a `var` that no read takes, a `fail` on a line of
    // its own). A statement that does not run is not reported at all: what a region writes is a
    // root of that region, so a call, a loop and a block run with it.
    // With `report` false it only records whether the exit depends on an effect.
    void reportDroppedEffects(const compile_graph_ptr_t &graph, bool report = true);
    // Once every body of the program is built: settles which graphs are effectful (a callee
    // may be written after its caller, in another module).
    void settleEffectfulGraphs();
    // Once the bodies' inferred resources have been measured: connects every write a region owes --
    // an operator whose declaration writes outside the program or to a handle -- and every branch
    // written as a statement, by a sync edge to the exit of the region it is written in
    // (a write reaches its region's exit by a sync edge
    // laid when the graph is built), in the order the statements are written, and only for a
    // region that runs. This is the half of 3.1 the graph can carry; "does this region run, and
    // which arm does this statement belong to" is the region's roots
    // (camel/runtime/region_roots.h).
    void layRegionWriteEdges();
    // Whether `node` of `graph` is a write the region that runs it owes, in the one sense the edge
    // below and the region's roots share: an operator whose declaration writes outside the program
    // or to a handle (`writesForTheRegion`). A write to a `var` is not one of them,
    // and neither is a call, a branch or a loop: what a *statement* runs is asked by
    // the region's roots (camel/runtime/region_roots.h), and an edge would run it instead.
    bool writesForRegionOf(DraftGraphBuilder *graph, node_handle_t node) const;
    // One body's measurement as it is being walked: what it has been found to reach so far, which
    // parameter each of its ports is (the numbering a call uses), and whether a use was found that
    // the numbering cannot name at all. A body with such a use is recorded as reaching anything
    // rather than as reaching less than it does.
    struct BodyReach {
        camel::core::sem::ResourceSignature reach;
        std::unordered_map<draft_node_ref_t, size_t> ports;
        // Values the function captured from the one around it: a `with` port its type does not
        // count, and the closure nodes. Their resources are that function's, not a parameter's.
        std::unordered_set<draft_node_ref_t> captured;
        // The position in the capture order of each of those ports: the way this body's own
        // signature names a capture (`ResourceSignature::captures`), so that a caller can read it
        // back through the value it holds.
        std::unordered_map<draft_node_ref_t, uint8_t> capturePositions;
        // The resources this reach names by value rather than by parameter (design effects plan
        // 3.2): a handle access is an access of the value that names the handle, so two operations
        // on one reference reach one resource. A value the body received is keyed by its handle
        // type rather than by its position (`handleKeyOf`): two same-typed names may name one box
        // and nothing in the body tells them apart, so they are one resource; two handle types,
        // and a value the body made itself, are provably different. The keys are read by
        // orderEffectsOnOneResourceIn alone; a signature names its resources by parameter, and that
        // is what `reach` above holds.
        std::vector<std::string> valueKeys;
        bool unplaceable = false;
    };
    // The walk of one body, in the named steps it is made of: the body's ports, the uses one node
    // adds, and the three node kinds whose resources are not their own type's -- an operator, a
    // direct call and a call through a value. Each step says whether the node could be placed.
    // Every step reads the graph through the transaction that owns it, never the storage by name.
    void numberBodyPorts(
        BodyReach &walk, DraftGraphBuilder *graph, const runtime::GraphTransaction &transaction,
        const FunctionType &type) const;
    void addParamUse(
        BodyReach &walk, size_t index, camel::core::sem::ResourceClass cls, const std::string &name,
        camel::core::sem::AccessMode mode) const;
    void addAmbientUse(
        BodyReach &walk, const std::string &name, camel::core::sem::AccessMode mode,
        const camel::core::sem::ResourceModifiers &modifiers = {}) const;
    // A use of a value this body captured, read onto the body itself (design principles 3.3,
    // effect masking): the resource may be a variable of a module's top level, a capture of an
    // enclosing function, or a cell this body made, which no caller can reach. False when the walk
    // cannot place it at all -- the body is then measured as reaching anything, never as reaching
    // nothing.
    bool placeCapturedUse(
        BodyReach &walk, DraftGraphBuilder *graph, const runtime::GraphTransaction &transaction,
        draft_node_ref_t captured, camel::core::sem::AccessMode mode) const;
    // Whether this body can hand a closure it made to its caller: its result is a function type or
    // a composite that can hold one. A cell such a closure captured then outlives the call, so
    // writing it is an effect after all (design principles 3.3).
    bool bodyResultCanHoldAFunction(const camel::core::type::FunctionType &type) const;
    // One capture of a callee, read onto the body being measured: the value the caller hands over
    // for that capture, then the same question placeCapturedUse answers for a direct use.
    bool placeCalleeCapture(
        BodyReach &walk, DraftGraphBuilder *graph, const runtime::GraphTransaction &transaction,
        const compile_graph_ptr_t &callee, size_t position, draft_node_ref_t value) const;
    // One signature read onto one node's operands: `sig` is the clause, `calleeWithCount` how many
    // `with` parameters it numbers, `isCall` whether the callee travels in a `with` input of this
    // node (a call through a value) or is the node itself (a direct call), and `withArgBase` where
    // the callee's `with` parameters land among this node's `with` inputs -- the shared
    // `core::functionValueWithBase`, not carried apart here.
    bool readCalleeSignature(
        BodyReach &walk, DraftGraphBuilder *graph, const runtime::GraphTransaction &transaction,
        const camel::core::sem::ResourceSignature &sig, size_t calleeWithCount, bool isCall,
        size_t withArgBase, draft_node_ref_t id, const compile_graph_ptr_t &calleeGraph) const;
    /// The function value standing at one of a node's operands, and what its type says: the
    /// builder's one operand lookup (`functionValueAt`).
    struct FunctionValueAt {
        camel::core::FunctionValueClause site;
        compile_graph_ptr_t body;
    };
    /// The function value at the operand the binding names, found where the graph stores it: the
    /// `Norm`/`With` input at that index (a call's callee is its `With` 0), and the type it
    /// carries. `nullopt` when the operand holds no value, or one that is not a function. `site` is
    /// `core::functionValueClauseAt`'s answer about that type -- the clause (absent: the type
    /// writes none, keep the conservative reading), the base its `with` parameters land at, how
    /// many there are -- and `body` is the graph behind the value when the program names one
    /// statically. The builder's half of `runtime::clauseOfOperand`/`clauseOfCall`, so the
    /// ordering, the effect summary and the footprint answer alike about one type.
    std::optional<FunctionValueAt> functionValueAt(
        const runtime::GraphTransaction &transaction, draft_node_ref_t node,
        const camel::core::sem::ResourceBinding &where) const;
    /// How the function operand of a higher-order operator was read (`readFunctionOperandReach`).
    enum class OperandReach : uint8_t {
        Placed,      // the clause was read onto the operands it names
        Unreadable,  // nothing to read, or a type that writes no clause: read conservatively
        CannotPlace, // the operand names no value this walk can place the uses on
    };
    OperandReach readFunctionOperandReach(
        BodyReach &walk, DraftGraphBuilder *graph, const runtime::GraphTransaction &transaction,
        draft_node_ref_t id, const camel::core::sem::ResourceBinding &where,
        camel::core::sem::ElementShape shape) const;
    void readUnknownValue(BodyReach &walk) const;
    // Merges the measured reach of a closure the program writes where an operator takes it into a
    // body's own reach: what the operator runs is what that body reaches, so the ambient, class,
    // allocation, external and spelling parts of the measurement are the caller's too. Nothing is
    // placed: a reach is merged where it was measured, not moved onto an operand, which is why the
    // closure's parameters and captures are not read here (`readFunctionOperandReach` reads a
    // closure with no parameters only; that is this round's scope, not the rule's shape -- a
    // closure that takes parameters says its footprint at each call site, and that instantiation is
    // not measured yet). The measurement is the one `footprintOf` takes from the
    // closure's own statements -- a signature is what a body was measured to reach, never the other
    // way round.
    void mergeKnownClosureReach(
        BodyReach &walk, const camel::core::sem::ResourceSignature &measured,
        const std::vector<std::string> &handleKeys) const;
    bool reachOfOper(
        DraftGraphBuilder *graph, const runtime::GraphTransaction &transaction, BodyReach &walk,
        draft_node_ref_t id) const;
    bool reachOfFunc(
        DraftGraphBuilder *graph, const runtime::GraphTransaction &transaction, BodyReach &walk,
        draft_node_ref_t id) const;
    bool reachOfCall(
        DraftGraphBuilder *graph, const runtime::GraphTransaction &transaction, BodyReach &walk,
        draft_node_ref_t id) const;
    void addVarParameters(BodyReach &walk, const FunctionType &type) const;
    // The key of the resource a handle value names (design effects plan 3.2): the value itself,
    // read through the nodes that only name the same value again (a GATE, a COPY, and a result the
    // operator says is the operand it was handed). Two uses with one key reach one resource; two
    // uses with two keys do not, which is what makes two references two resources and keeps two
    // operations on one reference in the order they are written. False when the value cannot be
    // pinned to one handle, which the caller records as reaching any resource.
    // The key of a `kDraft` access is the draft the handle belongs to,
    // not the handle's value. A read or a write on a handle taken from a draft is an access to that
    // draft, so `erase(n)` inside a callback and `commit(d)` beside it name one resource and
    // are ordered by it. The draft is not a value this body can point at -- the handle a statement
    // took from it is a node handle, and the walk cannot prove which draft a node handle came from
    // once it has been through a callback's parameter -- so every `kDraft` access in one body is
    // read as that body's draft: one key, which can add an order edge between two accesses to the
    // draft and never drops one. Two drafts open in one body are read as one; that is the
    // conservative side, and the side an undeclared operator already takes.
    bool draftKeyOf(
        BodyReach &walk, DraftGraphBuilder *graph, const runtime::GraphTransaction &transaction,
        draft_node_ref_t value, std::string &key) const;
    bool handleKeyOf(
        BodyReach &walk, DraftGraphBuilder *graph, const runtime::GraphTransaction &transaction,
        draft_node_ref_t value, std::string &key) const;
    // The key a handle access puts on its body: the key of the container the handle names
    // (`handleKeyOf`), and an empty key when the value cannot be pinned to one handle. A handle
    // taken from a draft is an access to the draft instead: its key is the draft's one
    // key (`draftKeyOf`), chosen by the resource the access names (`kDraftResourceName`). One
    // reader for both, so a call site names its resource and not which key function to call.
    void handleAccessKey(
        BodyReach &walk, DraftGraphBuilder *graph, const runtime::GraphTransaction &transaction,
        draft_node_ref_t value, std::string_view resourceName) const;
    // How a node's result relates to its operands' resources, read from the operator or the callee
    // the node names -- the reading handleKeyOf needs to see through a value handed back.
    std::optional<camel::core::sem::ResultAlias> resultAliasOf(
        DraftGraphBuilder *graph, const runtime::GraphTransaction &transaction,
        draft_node_ref_t id) const;
    // The resources a body touches, from what its nodes already publish: an operator's own
    // signature, a callee's, and the signature of the function value a call goes through. Empty
    // when the body touches nothing. A call through a value that writes no clause promises
    // nothing, so the call is read conservatively (any class, any ambient resource) rather than
    // as touching nothing: a body is never measured as pure because the measurement gave up.
    // `nullopt` when something in the body cannot be placed at all -- a resource the walk cannot
    // name, which the measurement records as reaching anything rather than as reaching nothing.
    // With `only`, one node's own reach, which is what tells apart a use the clause names from one
    // it does not.
    std::optional<camel::core::sem::ResourceSignature> footprintOf(
        DraftGraphBuilder *graph, std::optional<draft_node_ref_t> only = std::nullopt,
        std::vector<std::string> *valueKeys = nullptr) const;
    // Once every body is built: measures each one and settles the measurements against each other
    // (a callee may be written after its caller, in another module, and a body may call itself).
    // The measurements start empty and grow, so a recursive function settles at the least set its
    // body satisfies rather than never settling. The settled measurement is also published on the
    // signature of a function that wrote no clause, so that the signature stays the one place a
    // function's resources are read from. This reports nothing: it runs before the module-by-module
    // reporting begins.
    void measureInferredResources();
    // Once every body is built and measured: orders the effects that reach one resource by the
    // order they are written in (design principles 3.3, "同一资源自动有序"), with one order edge
    // between two adjacent effects on it. It runs after measureInferredResources because a call's
    // resources are the set its callee settled at (an operator's are its own declaration's), which
    // is not known while the caller is being built. Only the block an effect is written in is
    // ordered: an effect in an arm and one outside it are separated by a region, and the ordering
    // across a region is the branch's, not this pair's.
    void orderEffectsOnOneResource();
    void orderEffectsOnOneResourceIn(DraftGraphBuilder *graph);
    // Then holds each declaration of the current module to the clause it wrote: `uses` is an
    // upper bound and `pure` promises no write (design principles 3.3: a read is a dependency, not
    // an effect), so a body that writes past its clause is UsesPromiseViolated at the declaration.
    // Reported with the other per-module diagnostics, while the bodies are still in hand.
    void checkInferredResources();
    // Records one place where two occurrences of a type variable asked for one type and the two
    // types differed in their resources alone (resource_conflict.h): the type layer asks, while the
    // bodies are being built, and the pair is judged once every body is measured, so that the
    // answer does not depend on which of the two bodies happened to be built first. Answers false
    // when neither side is a declaration this build measured, which leaves the type layer the
    // reading it had.
    bool recordResourceConflict(
        const camel::core::type::Type &left, const camel::core::type::Type &right);
    // Makes this builder the one the type layer records such pairs with, and puts the previous one
    // back when it goes out of scope.
    class ResourceConflictScope {
      public:
        explicit ResourceConflictScope(Builder &self)
            : previous_(camel::core::type::resourceConflictSink()) {
            camel::core::type::resourceConflictSink() =
                [&self](const camel::core::type::Type &left, const camel::core::type::Type &right) {
                    return self.recordResourceConflict(left, right);
                };
        }
        ~ResourceConflictScope() { camel::core::type::resourceConflictSink() = previous_; }
        ResourceConflictScope(const ResourceConflictScope &)            = delete;
        ResourceConflictScope &operator=(const ResourceConflictScope &) = delete;

      private:
        camel::core::type::ResourceConflictSink previous_;
    };
    // Then holds every reference in the module to the content rule of `Ref<T>`:
    // a reference may hold any type but one that holds a reference, because
    // the boxes are reclaimed by counting the handles that point at them. The walk goes one layer
    // into what `T` holds -- a field, an element, a variant's payload, what a function takes or
    // returns, and the values a closure captured -- and the report is a RefContentHoldsRef at the
    // place the box is made (builder_refs.cpp).
    void checkRefContents();
    // The place a reference is reached at through the values `call` hands to a box of `content`:
    // a closure's captures are a fact about its graph and its type does not spell them, so the
    // walk follows the content into the value the call hands in -- a record's field, a tuple's
    // part, an array's element, however many layers down -- and opens the closures it finds there,
    // for as long as the graphs hold values it has not opened yet.
    std::optional<std::string>
    refInsideACapturedValue(node_handle_t call, camel::core::type::Type *content) const;
    // The first node of `graph` whose own reach the clause does not cover: the use where the body
    // stopped matching it, which is what the report points at. 0 when no such node is found.
    camel::source::origin_id_t firstUnpromisedEffectOrigin(
        const compile_graph_ptr_t &graph,
        const camel::core::sem::ResourceSignature &promised) const;
    // The report of one declaration whose body reaches past the clause it wrote, at the use
    // `noteOrigin` names.
    void reportResourceViolation(
        const compile_graph_ptr_t &graph, const camel::core::sem::ResourceSignature &promised,
        const camel::core::sem::ResourceSignature &measured, camel::source::origin_id_t noteOrigin);
    // The report of one body that reads the spelling of the program while its type does not write
    // `spelling` (design principles 9.5): anchored at the declaration, naming the type it wrote.
    void reportSpellingNotDeclared(const compile_graph_ptr_t &graph);
    // The report of one place where one type variable was asked for two function types that write
    // different resources (recordResourceConflict): anchored at the declaration of the side the
    // position may repair, naming both signatures. Reported with the other per-module diagnostics.
    void reportResourceConflict(
        const ResourceConflict &conflict, DraftGraphBuilder *leftOwner,
        DraftGraphBuilder *rightOwner);
    // Then warns for each body of the current module.
    void reportDroppedEffectsOfBodies();
    // Reports EffectInRuleCondition: a rule's condition may not have an effect. The condition is
    // evaluated by the rewrite engine while it holds a session on the program it is rewriting, so
    // a commit or a rewrite in it acts inside that session (see the diagnostic). The rule is a
    // value of the module's top level, whose maker call the condition (and the effect) hangs
    // below. Reported once per module, like the warnings above, so that the position and the
    // module are the ones the rule is written in.
    void reportEffectfulConditions();
    // The condition graphs of the `rule ... when ...` declarations written in `graph`, with the
    // place each rule is written. A maker call the front end wrote for a rule whose head has no
    // type parameters carries its condition as a function value; a generic rule carries its
    // templates instead, and its condition is read from the template here and from the instance
    // where the tuple is known (`reportEffectInRuleInstance`). `ownedByUnit` reads only the values
    // of the current module, for the root graph, which holds the top levels of every module.
    struct RuleCondition {
        // The condition graph of an ordinary rule, null for a generic one.
        compile_graph_ptr_t graph;
        // Where the rule is written: the maker call of the declaration.
        camel::source::origin_id_t where = camel::source::kInvalidOriginId;
        // The templates of a generic rule, null for an ordinary one.
        const GenericRuleEntry *entry = nullptr;
    };
    std::vector<RuleCondition> ruleConditionsIn(
        const compile_graph_ptr_t &graph, std::unordered_set<const void *> &visited,
        bool ownedByUnit) const;
    // The node of `graph` (or of a function it calls) that makes running the graph an effect,
    // null when there is none. `inside` names the function the node was found in, or the graph
    // itself. A call of an effectful function is not the effect: the effect is what that function
    // does, which is what the report has to point at.
    node_handle_t effectOfGraph(
        const compile_graph_ptr_t &graph, std::unordered_set<const void *> &visited,
        compile_graph_ptr_t &inside) const;
    // What an effect of a generic rule's condition is, and where it is written: the body of a
    // template is built once per type tuple, so at the declaration only the tree the declaration
    // wrote can be read. `found` false: the rule's own writing has no effect, and only the
    // instance can still say (`reportEffectInRuleInstance`).
    struct TemplateEffect {
        bool found = false;
        std::string subject;
        camel::source::origin_id_t origin = camel::source::kInvalidOriginId;
    };
    TemplateEffect effectOfConditionTemplate(const GenericRuleEntry &entry);
    // Whether the name is a call of a generic function: its body exists per type tuple, and only
    // the type arguments of an instance say which candidate it takes.
    bool calleeIsGeneric(const std::string &name) const;
    // Whether an overload of the operator group `name` has an effect.
    bool operatorGroupHasEffect(const std::string &name) const;
    // The wording of the report: what the effect is and, when it was found in a function the
    // condition calls, which function that is.
    std::string
    describeEffect(const compile_graph_ptr_t &inside, node_handle_t effect, bool insideACall) const;
    // Reports EffectInRuleCondition for the condition of one instance of a generic rule, when the
    // type arguments are what revealed the effect (a call whose candidate the types decide). The
    // report is about the rule, not about the attempt at one tuple, so it goes to the sink the
    // user reads (`userSink`) and is made once for the rule. `module` declares the rule: the report
    // is named after it, which matters where the sink it reaches has no module of its own.
    void reportEffectInRuleInstance(
        const GenericRuleEntry &entry, const camel::core::module::module_ptr_t &module,
        const compile_graph_ptr_t &condition);
    // The sink the user reads, whatever speculative scope the compiler is in: a verdict about the
    // program itself goes here, so that a scope holding what one attempt said cannot swallow it.
    camel::core::error::Diagnostics *userSink();
    // The conditions already reported, so that a condition reached twice (through the root graph
    // and through the module that wrote it) is one error.
    std::unordered_set<const void *> conditionsReported_;
    // The conditions of generic rules already reported, by their template: an effect that only the
    // type arguments reveal is reported once for the rule, and a rule already reported where it is
    // written is not reported again where it is instantiated.
    std::unordered_set<const void *> templateConditionsReported_;
    compile_graph_ptr_t buildDecoratedGraph(
        const std::string &funcName, const compile_graph_ptr_t &rawGraph,
        const std::vector<GCT::node_ptr_t> &annoNodes);
    node_handle_t applyDecoratorAnno(const GCT::node_ptr_t &annoNode, node_handle_t funcValueNode);
    node_handle_t resolveNodeByRef(const std::string &name);
    /// The cell of another module's exported top-level `var`: the module exports the cell it
    /// declares, and the module that imports the name reads and writes that one place
    /// (design principles 10.1: a module exports a value, and a capture binds by module and name).
    /// Such a `var` has no export place of its own -- `graphsAt` gives nothing and `declaredTag`
    /// gives nothing -- because its export exit is `moduleVariableResources_`, the record
    /// program.cpp keeps of the cells a module's top level declares. Nullopt for every other
    /// name: a function, a tag, a constant, or a `var` of this module.
    std::optional<node_handle_t> importedModuleVariableCell(const std::string &name);
    bool isVariable(node_handle_t node) const { return variables_.contains(node); }
    // A new variable holding the value of `value` (`:var/new`).
    node_handle_t newVariable(node_handle_t value);
    /**
     * A new variable of `type` with no value in it yet (`:var/new/empty`): its slot holds nothing
     * until the write that fills it. A declaration whose value is written where the statement
     * stands, and not where the cell is made, is built this way (a local of a generator body:
     * design principles 5.4).
     */
    node_handle_t newVariableOfType(Type *type);
    // The value `variable` holds when the returned node runs (`:var/get`), ordered after the
    // variable's last writer in this graph and, in a sync block, in the block's chain.
    node_handle_t readVariable(node_handle_t variable);
    // `:var/get` or `:var/peek` applied to `variable`, recorded as a read.
    node_handle_t readVariableThrough(node_handle_t variable, camel::core::OperId oper);
    /**
     * `value` as a name of its own: the second name `:var/get` makes for a read out of a cell, for
     * a value a name is bound to where there is no cell to read -- a state a loop head carries
     * (secondNameOfCarriedName). The value's storage is the resource (design principles 10.5), so
     * the value that has storage a write could reach leaves with its own (`:struct/copy_arr`, the
     * operator the loop rewrite already uses for a carried array); every other value, a scalar
     * above all, is handed out as it is (`shareForSecondName` says the same thing).
     */
    node_handle_t secondNameOf(node_handle_t value);
    /**
     * `value`, read as it is by `initializer`, as a second name when `initializer` is a name the
     * loop head carries: a `let` binds the name to the value the round had at that statement, and
     * the name has to be one of that value's names, or the path write further down the body would
     * change what the name holds (valueOf, design principles 10.5). Any other initializer, and a
     * `var` (whose cell counts what it is given), come back unchanged.
     */
    node_handle_t secondNameOfCarriedName(const GCT::node_ptr_t &initializer, node_handle_t value);
    // The value `variable` holds (`:var/peek`): the same as readVariable, but the variable keeps
    // its array available for writing in place (the read does not take the array away).
    node_handle_t peekVariable(node_handle_t variable);
    // `node` as a value: read when it is a variable, itself otherwise.
    node_handle_t valueOf(node_handle_t node) {
        // ① first cut: a version read where it was not bound -- another arm, another loop body,
        // another graph -- has left the context that declared the name. The cell is made then, and
        // the read is the one a cell's read is; a read in the binding's own epoch takes the version
        // itself, with nothing stored and nothing read out of a cell.
        if (const VersionBinding *binding = versionBindingOf(node);
            binding != nullptr && binding->epoch != contextEpoch_) {
            node = materializeCell(node);
        }
        if (isVariable(node)) {
            return readVariable(node);
        }
        // A state of the loop being built is no variable of this graph: the round's value is the
        // port itself, or the value the round wrote to it before this read (`x = e` in a loop body,
        // visitLoopNode). A read written before any write takes the value the round started from,
        // which is what the port is.
        if (!loopStateWrites_.empty()) {
            const auto written = loopStateWrites_.find(node);
            if (written != loopStateWrites_.end()) {
                return written->second;
            }
        }
        return node;
    }
    // An operand of a call. A variable named directly stays a variable: whether the callee
    // takes the variable or its value is only known once the callee is resolved.
    node_handle_t visitOperand(const GCT::node_ptr_t &expr, const GCT::node_ptr_t &call);
    // The node of `:var/new` or `:var/get` applied to `input`.
    node_handle_t variableOperator(camel::core::OperId oper, node_handle_t input);
    /// The variable as it stands after `call`: `:var/after(cell, call)`, the version a read takes
    /// when the call that wrote the variable is a call through a function value (valueVersionOf).
    node_handle_t variableAfterCall(node_handle_t variable, node_handle_t call);
    /// The group of an operator the compiler emits itself (`oper::EnumMake` and the like): the
    /// built-in module registered it; an id is fixed at start-up, the group when that module is
    /// loaded, which is before any module of a program is compiled.
    oper_group_ptr_t internalOperatorGroup(camel::core::OperId oper);
    /// The DREF of such an operator: the construction node carries the id, so the group is not
    /// looked up by a name the program could shadow (visitDRefNode).
    GCT::node_ptr_t internalOperatorDref(camel::core::OperId oper);
    // Whether a name can be stored back into through a path that starts at it: a variable, a `var`
    // the graph built as a value (`ssaAssignmentOf`), or a `var` a loop head carries as state
    // (`loopStateAssignmentOf`) -- and not a name the closure being built captured
    // (`closureCapturedName`). The path assignment and the `var` argument side ask this one
    // question (design principles 3.5, 197 and 198).
    bool isWritableNameRoot(const std::string &name);
    // Refuses a `var` argument, or the target of a write, that starts at a name the program may not
    // write (`s`, `s.x`, `xs[i]` with `s`, `xs` bound by `let`; `isWritableNameRoot` says which
    // names may be written). A name a closure captured is answered by the capture rule
    // (`requireCapturedNameWritable`), any other by `ImmutablePassedToVarParam`. An expression that
    // starts at no name is left alone. Throws BuildAbortException after reporting.
    void requireWritableRoot(const GCT::node_ptr_t &expr, const std::string &callee);
    // The capture rules a name handed to a `var` parameter of a function is asked
    // (requireCapturedNameWritable), and the record that the name escapes to the callee.
    void requireMutableArgument(const Argument &arg);
    // The argument `argument`, written at position `at` of `call`, as the place it names: a path
    // handed to a parameter that may be a `var` (argumentMayWriteBack) has each of its indices
    // evaluated here, once, and named, so that the read the call is handed and the write-back after
    // the call address the same element even when the call writes a name an index reads (design
    // principles 3.5, 198: the place is fixed where the call is written, as Swift's `inout` fixes
    // it). Any other argument is returned as it is.
    GCT::node_ptr_t argumentPlaceOf(
        const GCT::node_ptr_t &argument, const GCT::node_ptr_t &call, size_t at);
    // The write-back of a path handed to a `var` parameter (design principles 3.5, 198): the
    // parameter's final value is what the callee left in `cell`, read after the call, and it is
    // assigned to `place` the way `place = value` is written (pathAssignmentOf, 3.5, 210), so the
    // whole variable the path starts at is rebound.
    void writeBackPath(node_handle_t cell, const GCT::node_ptr_t &place);

    std::any visit(const GCT::node_ptr_t &gct);

    void_ptr_t visitDeclNode(const GCT::node_ptr_t &gct);
    compile_graph_ptr_t visitFuncNode(const GCT::node_ptr_t &gct);
    /// The signature of a lambda whose parameters leave their type out (design principles 5.9),
    /// with those types taken from the function type the position of the lambda expects
    /// (`expected`, the one channel of the expected type). A parameter that type does not
    /// determine is reported, at the parameter, with a located diagnostic. Any other signature
    /// is returned as it is.
    FunctionType *
    completeLambdaSignature(const GCT::node_ptr_t &gct, FunctionType *funcType, Type *expected);
    node_handle_t visitDataNode(const GCT::node_ptr_t &gct);
    Type *visitTypeNode(const GCT::node_ptr_t &gct);
    /**
     * The type a type expression denotes once its `typeof` placeholders are resolved: the type of
     * the value the expression would have, inferred without evaluating it (see `inferTypeOf`).
     * Any other type is bound by `boundType`. A placeholder nested inside a larger type is
     * refused: `typeof` stands for a whole type.
     *
     * A placeholder is a type variable the front end made, named `typeof#<n>`; the expression it
     * stands for is the tree's, under that number (`GCT::Tree::makeTypeOfPlaceholder`), found
     * through `at`, the node the type was written at. The type layer holds no part of it.
     */
    Type *resolveTypeNode(Type *type, const GCT::node_ptr_t &at);
    /**
     * The type `e` would have, with nothing of `e` left behind: `typeof e` reads a type and does
     * not evaluate a value (design principles 5.4), so `e` is built in a graph of its own that is
     * dropped with it -- no node of the graph the type is used in, no effect in its chain. What
     * the inference says about `e` is kept in a sink of its own: `e` is checked where it is
     * evaluated, so an inference that fails reports nothing and an `e` written only inside a
     * `typeof` reports its first error here.
     */
    Type *inferTypeOf(const GCT::node_ptr_t &expression);
    node_handle_t visitNRefNode(const GCT::node_ptr_t &gct);
    /// A name: its value node, or the build-time tuple a rest parameter names (no node).
    std::any visitDRefNode(const GCT::node_ptr_t &gct);
    /// The resolution visitDRefNode wraps: the node the name stands for, before a name that is a
    /// rule's binding function is made the call that binds its parameters.
    std::any resolveDRefNode(const GCT::node_ptr_t &gct);
    /// A DREF is being visited as the callee of `name<...>` (`visitWithNode`) or of a call
    /// (`visitLinkNode`): the binding is made there, where the angled values are known, so the
    /// name itself stays the name.
    bool ruleBindingCallee_ = false;
    node_handle_t visitCastNode(const GCT::node_ptr_t &gct);
    node_handle_t visitVariNode(const GCT::node_ptr_t &gct);
    /// A write (NodeKind::ASSIGN): the three lowerings that make it not a store -- SSA, a loop
    /// head that carries the name, a rebinding to an in-place operator's result -- and, for the
    /// rest, the store itself, which is the call of the store operator with the cell and the
    /// value.
    node_handle_t visitAssignNode(const GCT::node_ptr_t &gct);
    /// The reference to the operator that writes the cell a write names (Plain and Rebuilt: the
    /// group of one overload per type, by name, the rebuild under the prefix that says the compiler
    /// made it; Compound: the compound group the node carries; Owned: the rebinding operator, by
    /// id).
    GCT::node_ptr_t makeStoreOperator(const GCT::node_ptr_t &gct);
    /// The origin of that reference: the place of the operator (the token), not of the statement.
    camel::source::origin_id_t storeOperatorOrigin(const GCT::node_ptr_t &gct);
    /// A call. `store`, when it has a value, says this call is the store a write makes: the two
    /// arguments are the cell and the value, the result is the cell's new state, and what the
    /// call is worth differs from an ordinary call's (see the argument typing and the value a
    /// write gives).
    node_handle_t visitLinkNode(
        const GCT::node_ptr_t &gct, std::optional<GCT::AssignmentForm> store = std::nullopt);
    /// `a..b` (the GCT link of `kCompositionCall`) and `a <> b` (`kComposeCall`): the interval of
    /// two integers, or the composition of two functions (design principles 4.2). The token the
    /// program wrote decides which: `intervalOnly` is set for `..`, which is the interval and has
    /// no other reading; `<>` is the composition and nothing else. `expected` is the type of the
    /// position the whole expression stands in: for a composition, a function type there is the
    /// type the lambda `(x) => g(f(x))` would have and instantiates the operands (
    /// section generic-operands-of-composition).
    node_handle_t buildComposition(const GCT::node_ptr_t &gct, Type *expected, bool intervalOnly);
    /// The same, from two operands already built: the sequence position of a loop builds them
    /// itself, to know whether the interval is the loop's form before the rest of `..` is built.
    /// `opText` is the operator the program wrote, which the refusals name.
    node_handle_t buildCompositionWith(
        const GCT::node_ptr_t &gct, node_handle_t lhs, node_handle_t rhs, bool intervalOnly,
        std::string_view opText);
    /// Whether `expr` is written `a..b`: the GCT link of `kCompositionCall`.
    static bool isIntervalExpr(const GCT::node_ptr_t &expr);
    /// The composition `f <> g` as the lambda `(x) => g(f(x))`: a graph of one parameter whose body
    /// calls `f` and then `g`, both of them captures of it.
    node_handle_t composeFunctionValue(
        node_handle_t lhs, node_handle_t rhs, FunctionType *lhsType, FunctionType *rhsType,
        const GCT::node_ptr_t &gct);
    /// The interval `a..b` of two integers as the range it is: the value of the library's type
    /// `Range`, which is `to_range(a, b, 1)`; the array of the same integers is `range(a, b, 1)`
    /// and is built only where one is asked for (design principles 4.2, 5.4). The form it is
    /// written in is `a..b` and nothing else: there is no two-parameter `range(a, b)` as the same
    /// operation.
    node_handle_t intervalValue(node_handle_t lhs, node_handle_t rhs, const GCT::node_ptr_t &gct);
    node_handle_t visitWithNode(const GCT::node_ptr_t &gct);
    node_handle_t visitTypeApplication(const GCT::node_ptr_t &gct);
    /// The signature the arguments of a call take their expected types from. `withWritten` is the
    /// number of `with` arguments the call writes: an overload with fewer `with` parameters
    /// cannot be the one meant, so it does not keep the others from agreeing.
    FunctionType *signatureForArgumentContext(node_handle_t target, size_t withWritten = 0) const;
    node_handle_t visitAccsNode(const GCT::node_ptr_t &gct);
    node_handle_t visitBrchNode(const GCT::node_ptr_t &gct);
    /// `match type`: selects a case from the shape of the subject type and builds only that
    /// case's body, in the current graph (no branch node).
    node_handle_t visitTypeMatchNode(const GCT::node_ptr_t &gct);
    /// `static for n, F in fields T`: the body is built once per field, in the current graph.
    /// With `values`, each round's value is collected instead of dropped (a comprehension); with
    /// `shape`, the type the fields were taken from is handed back for the caller to pack.
    node_handle_t visitStaticForNode(
        const GCT::node_ptr_t &gct, std::vector<node_handle_t> *values = nullptr,
        Type **shape = nullptr);
    /// `{ static for ... }` / `( static for ... )`: the rounds' values are packed into a struct or
    /// tuple of the same fields with one FILL; the comprehension leaves no node of its own.
    /// The packed struct, or the build-time tuple of a tuple comprehension (no node).
    std::any visitStaticComprehensionNode(const GCT::node_ptr_t &gct);
    /// `static loop s1 = a1, ..., sk = ak for n, F in fields T do body`: the body is built
    /// once per field, in the current graph, with the state names bound to the previous round's
    /// values; the value is the last state (a tuple FILL when there are several).
    node_handle_t visitStaticLoopNode(const GCT::node_ptr_t &gct);
    /// The pack a `static for` over a struct or tuple makes: a static value of `values.size()`
    /// slots and a FILL whose type has the fields of `shape` (a tuple of the values' types when
    /// `shape` is not a struct). The origins are recorded against `origin` under `originKind`.
    node_handle_t packStaticValues(
        bool isStruct, Type *shape, const std::vector<node_handle_t> &values,
        const GCT::node_ptr_t &origin, const char *originKind);
    /// The FILL of `type` over `values`: what materializeStaticTuple and the tuple half of
    /// packStaticValues build.
    node_handle_t fillStaticValues(
        Type *type, const std::vector<node_handle_t> &values, const GCT::node_ptr_t &origin,
        const char *originKind);
    /// `t.[key]`: the field or tuple element is chosen at compile time.
    node_handle_t visitStaticAccessNode(const GCT::node_ptr_t &gct);
    bool typeCaseMatches(Type *subject, const GCT::node_ptr_t &caseNode) const;

    /// Whether a name read in a case body that is not selected names something. It walks the
    /// same layers as visitDRefNode, but builds no node and checks no type (step 1, Q10).
    bool valueNameExists(const std::string &written, const GCT::node_ptr_t &gct);

    /// Resolve the names of a case body that is not selected: its own `let`/`var` names bind,
    /// and every other name must exist. No graph node is made and no type is checked.
    void resolveStaticBodyNames(const GCT::node_ptr_t &body);
    /// Resolve the names of a generic declaration where it is declared:
    /// the parameters bind, every other name its body writes must exist, and the declaration-site
    /// half of its `when` clause is answered. No graph node is made and no type is read, so what
    /// the check needs from the type parameters -- an operator overload, a field, the argument of
    /// a call -- stays with the instantiation. A name that is not one at all is reported here, on
    /// the declaration's line, and the module does not load.
    void resolveGenericTemplateNames(const generic_template_ptr_t &tmpl);
    /// The names a function's own parameters bind, for a body read where it is written: every
    /// parameter's name, and the names a parameter destructured as a tuple binds
    /// (`((a, b)) => ...`, builder.cpp declares them the same way).
    void insertParameterNames(
        const GCT::node_ptr_t &func, const FunctionType *signature,
        std::unordered_set<std::string> &into);
    /// Whether the module's source declares `written` anywhere: the fallback of the
    /// declaration-site check for a name a later declaration gives.
    bool moduleSourceDeclares(const std::string &written);
    void walkStaticBodyNames(
        const GCT::node_ptr_t &node, std::vector<std::unordered_set<std::string>> &locals,
        bool intoFunctions = false);
    static constexpr size_t kMaxStaticMatchDepth = 256;
    /// A loop (design principles 3.10; camel/runtime/loop.h): the first values and the array
    /// where the loop is, its condition and its body as regions of the current graph (built where
    /// they are written, like the arms of a branch), and one LOOP node that has them.
    node_handle_t visitLoopNode(const GCT::node_ptr_t &gct);
    /// An EACH node: one region for the rounds' body and, when the rounds are told apart, one for
    /// the condition that keeps a round.
    node_handle_t visitEachNode(const GCT::node_ptr_t &gct);
    /// Whether the rounds of an EACH may conflict, read the way the ordering walk reads a body: the
    /// reach of every node the comprehension's arms made, from `first` on. `made` collects their
    /// ids so a lowering that gives the EACH up can erase them. The criterion is the kernel's
    /// `roundConflictsWithItself`, so the build and the commit refuse the same accesses; an access
    /// the walk cannot place and one it cannot name (`anyOf`) both count as a conflict, and a
    /// conflict is never reported -- it decides the shape, not the program's meaning. `reason`
    /// receives the first criterion that stopped the EACH (`unplaced`, `unnamed`, `writes`), which
    /// the LOOP carries afterwards so the fallback can be read off the graph.
    bool eachRoundsConflict(
        DraftGraphBuilder *graph, draft_node_ref_t first, std::vector<draft_node_ref_t> &made,
        std::string *reason) const;
    /// The LOOP a repetition falls back to when its rounds conflict: the EACH draft is given up
    /// (its regions end and the nodes the arms made are erased, because a region's kind cannot
    /// change once it is made) and the rounds run in the rounds' order, in the shape the join asks
    /// for. `collect` and `keep` collect the rounds' values into an array -- the shape
    /// `values.cml`'s non-conflicting entries keep, the one a `for` with `xs->append<v>` has
    /// (design principles 3.10, 4.2). `find` and `race` keep one round's result in a `T?` and stop
    /// at the first round that gave one: `if c then v else state` with `while state is null`, so
    /// the rounds after the hit are not started at all -- which is what a `find` is even when the
    /// rounds are not ordered (`docs/design/repetition`), and the round an ordered `race` meets
    /// first. A range's space is materialized as the array it stands for (`to_array`, the
    /// prelude's declaration): the EACH form computes a round's element from the two bounds and
    /// the round's number, and a LOOP has no such round. `reason` is the criterion
    /// `eachRoundsConflict` named; the LOOP carries it as `fallback.reason` (a symbol), so a reader
    /// of the graph can tell a fallback apart from a loop the program wrote and say which
    /// criterion made it one.
    node_handle_t buildCollectedLoop(
        const GCT::node_ptr_t &gct, runtime::EachJoin join, node_handle_t sequence,
        Type *elementType, Type *resultType, const arm_ptr_t &bodyPart, const arm_ptr_t &condPart,
        std::vector<draft_node_ref_t> &made, const std::string &reason);
    /// The one place the written form of a repetition is mapped to the way its rounds join: `each`
    /// and the bracket comprehension collect by position (or keep, when a condition tells the
    /// rounds apart); `find` stops at the first round whose condition holds and `race` at the
    /// fastest round, and both take one round's result, so their value is a `T?` (W8).
    struct EachCombiner {
        runtime::EachJoin join;
        bool unordered; ///< the program declared that the rounds have no order
    };
    EachCombiner eachJoinOf(const GCT::node_ptr_t &gct);
    /// `for x in s` where `s` is a stream (design principles 5.4; the shape the rule gives): the
    /// rounds are the pulls of the stream's step function, so the loop is the `while` the graph
    /// already has, whose state is the pull together with the state the program wrote. `sequence`
    /// is the stream value, `initial` the program's first values (in the head's order),
    /// `stateTypes` their types and `carried` the `var`s the body writes. The first
    /// `declaredStates` of those states are the ones the head declares -- the value the program's
    /// body gives is their next values -- and the rest are the `var`s, whose next values are the
    /// writes the round made (visitLoopNode, "The next state the body hands on").
    node_handle_t buildStreamLoop(
        const GCT::node_ptr_t &gct, node_handle_t sequence,
        const std::vector<node_handle_t> &initial,
        const std::vector<camel::core::type::Type *> &stateTypes, size_t declaredStates,
        std::vector<LoopCarriedState> &carried);
    /// The value a LOOP hands the program, once the loop is built (visitLoopNode, buildStreamLoop):
    /// the states its head declares, and nothing of the loop's own -- not the collection slots
    /// beside a state (collectLoopAppends), not the `var`s the body wrote, and not the machine's
    /// parts (the stream a `for` pulls from and the flag that says it is over). `states` are the
    /// declared states' types, in order, and `firstState` is the index of the first of them among
    /// the LOOP's With inputs. One state is its own value; several are a tuple whose FILL reads
    /// the state components and leaves what else the loop carries to autodiff and the exporter.
    node_handle_t attachVisibleLoopState(
        node_handle_t loopNode, const std::vector<camel::core::type::Type *> &states,
        uint32_t firstState, const GCT::node_ptr_t &gct);
    /// The value a loop leaves each carried `var` with, once the loop is built: the component of
    /// the loop's value at the state's position among the loop's states (visitLoopNode,
    /// buildStreamLoop). `states` are the loop's state types in order, so `firstState` is the index
    /// of the first carried `var` among them, and `firstMember` is where the first of them sits in
    /// the LOOP's With inputs. A `var` the body wrote a value for is a state of the head, so the
    /// name is rebound to what the head hands out and the write is recorded where the loop is
    /// written (noteLoopStateWrite); a `var` still held by a cell takes the value as its version.
    void handCarriedStatesOut(
        node_handle_t loopNode, const std::vector<LoopCarriedState> &carried,
        const std::vector<camel::core::type::Type *> &states, size_t firstState,
        uint32_t firstMember, const GCT::node_ptr_t &gct);
    /// The tail every LOOP node shares once its node and its parts are built (visitLoopNode,
    /// buildStreamLoop): the With inputs are the parts' results (the body's, then the condition's)
    /// and the slot the rounds are counted in, the parts are its regions, and running the loop is
    /// like entering an arm, so it uses every variable its parts used and writes those they wrote.
    /// What is left to report is a write by a callee the parts call to a variable that callee
    /// captured (design principles 3.1: a write to a `var` is a value, so what the body writes is
    /// the states the LOOP hands on, not an effect). The loop then takes the place of a statement
    /// of the block, like a call.
    void attachLoopParts(
        node_handle_t loopNode, const arm_ptr_t &bodyPart, const arm_ptr_t &condPart,
        const GCT::node_ptr_t &gct);
    /// Rewrites the body of a loop whose state values are handed back as `xs->append<v>`, when
    /// that state's first value is a fresh literal, to the form that may append to the state in
    /// place (design principles 10.5): the state's old value cannot be seen once the next round
    /// begins, the same criterion as `t = t->relu`. The decision is made per state, so a loop
    /// that appends to one state and counts in another rewrites only the appended one; with one
    /// state the body hands the append call back directly, with several it returns a tuple whose
    /// j-th component is state j's next value.
    void markLoopStateInPlace(
        const arm_ptr_t &body, const GCT::node_ptr_t &loop, std::vector<node_handle_t> &initial,
        const std::vector<bool> &privateInitial = {});
    /// The per-state half of markLoopStateInPlace: rewrites state `index` when each of its next
    /// values (`nexts`: one for a body that gives the state directly, one per arm for a body that
    /// ends in an `if` or `match`) is `state->append<v>` or the state itself, the body uses that
    /// state's parameter nowhere else, and nothing outside the round's state keeps the value an
    /// append hands back (`stateValues`: the values the round hands on as the next state; a reader
    /// that is not one of them, or that assembles one out of the value, is a second holder the
    /// runtime's reference count cannot see). `initialIsPrivate`: the first value is a projection
    /// of a value the loop does not own (a part of a struct state); it is copied once before the
    /// loop either way. `portBase`: where state `index`'s port sits in the body's ports -- 1 for a
    /// `while` head that has an iterable, and 2 for the stream machine, whose ports are the
    /// sequence and the flag that says it is over in front of the states.
    void markLoopStateInPlaceOne(
        const arm_ptr_t &body, const GCT::node_ptr_t &loop, std::vector<node_handle_t> &initial,
        size_t index, const std::vector<node_handle_t> &nexts, bool initialIsPrivate,
        const std::vector<node_handle_t> &stateValues, size_t portBase);
    /// Recognises a state that starts as an empty array and whose only use is appending one
    /// value per round, and gives the loop a collection slot for the appended values
    /// (design principles 3.10). The state itself stays: it is the value the program sees and
    /// the channel its gradient uses. The slot is an extra, internal output; a FILL (or an
    /// access, for one state) projects the loop's value back to the states alone. Must run
    /// before autodiff and before `std::opt`: both read the loop's shape. The body then gives
    /// the tuple of the next states and the appended values.
    std::vector<Type *> collectLoopAppends(
        const arm_ptr_t &body, const GCT::node_ptr_t &loop, const std::vector<Type *> &stateTypes,
        const std::vector<bool> &emptyInitial);
    /// Rewrites an empty-array state's `void[]` type once the body's append has told us the
    /// element type it appends (design principles 5.1: `loop losses = [] for ...` infers from
    /// the value appended), in the ports of the condition (when given) and of the body. Returns
    /// false when the next value is not such an append.
    bool inferLoopStateFromAppend(
        const arm_ptr_t &body, const arm_ptr_t &cond, const GCT::node_ptr_t &loop,
        std::vector<node_handle_t> &initial, std::vector<Type *> &stateTypes, size_t index,
        node_handle_t next);
    /// The BRCH/JOIN pair of a branch on `condNode`. The arms come from the CASE children of
    /// `gct`, or, when `arms` is given, are those arms in order (built by buildArm).
    /// No arm is added to those the program wrote (design principles 3.7).
    /// `valueless` (with `arms`): the branch is an `if` without `else`, whose join takes no
    /// value from its arms.
    /// `firstCase`: the first CASE child the arms come from. The cases before it were already
    /// dispatched, so a guard that did not hold sends the value on to a branch over the cases
    /// from `firstCase` on, built exactly like this one.
    node_handle_t buildBranch(
        const GCT::node_ptr_t &gct, node_handle_t condNode,
        const std::vector<arm_ptr_t> *arms = nullptr, bool valueless = false);
    /// One case of a `match` whose cases carry guards: the form `buildCaseChain` lowers them
    /// in.
    struct CaseStep {
        GCT::node_ptr_t exec = {};       // the arm of the case: its region, and its body
        node_handle_t condition{};       // the test of its pattern, none for the case that ends
        GCT::node_ptr_t guard = nullptr; // its guard, when it has one
        std::function<void()> bind{};    // takes out the names its pattern binds, in the arm
    };
    /// Whether a CASE child of `gct`, from `first` on, carries a guard.
    bool hasGuardedCase(const GCT::node_ptr_t &gct, size_t first);
    /// The steps `steps` as one decision list, and the value of the `match`. A case is entered
    /// where the test of its pattern holds and, when it has one, its guard holds as well; the
    /// guard of a case whose pattern matched decides whether that case is taken at all, and the
    /// cases written after it are the `else` of its step, so a guard that does not hold leaves
    /// the value to them. The last step is the case
    /// that ends the list: it has no test of its own.
    node_handle_t buildCaseChain(std::vector<CaseStep> &steps, const GCT::node_ptr_t &origin);
    /// The general `match` `gct`, when its cases carry guards. It cannot be dispatched by case
    /// value alone -- the runtime branch takes the first arm whose case value matches and cannot
    /// be told to try the next when a guard refuses -- so it is one decision list over the cases
    /// in written order.
    node_handle_t buildGuardedMatch(const GCT::node_ptr_t &gct, node_handle_t condNode);
    /// The `bool` constant `value`, as a static data node registered against `origin`: the value
    /// a branch arm and a loop's condition both hand out where the program wrote none.
    node_handle_t staticBool(bool value, const GCT::node_ptr_t &origin);
    /// `!value`: a branch that gives true where the value is false, and false where it is true.
    node_handle_t negateCondition(node_handle_t value, const GCT::node_ptr_t &origin);
    /// Refuses the `match` `gct` when it can meet a value none of its cases matches: it has
    /// no `case _` and does not list both values of a bool (MatchWithoutDefault, an error).
    void requireMatchDefault(const GCT::node_ptr_t &gct, node_handle_t scrutinee);
    /// One branch arm, or the condition or the body of a loop (`kind`): a region of the current
    /// graph. Its body is the block `exec`, or what `body` builds (called inside the region's
    /// scope) when given; `exec` then only locates the region. `declare` is called first, inside
    /// the scope: a loop part declares its ports there.
    arm_ptr_t buildArm(
        const GCT::node_ptr_t &exec, const std::function<node_handle_t()> &body = {},
        runtime::GCRegionKind kind                     = runtime::GCRegionKind::Arm,
        const std::function<void(ArmBuild &)> &declare = {});
    /// The value a sync block hands back: a block that ends in a value gives it behind a `GATE`
    /// (visitExecNode), so the value the block is worth is the one the `GATE` forwards. Anything
    /// that is not a `GATE`, and a `GATE` with no input, is itself (design principles 3.4).
    node_handle_t behindSyncGate(node_handle_t value);
    /// Gives the arm `arm` the value `result` (the last expression of its body) unless a
    /// `return` has given one.
    void setArmResult(ArmBuild &arm, node_handle_t result);
    /// The arm enters the form `target` at its end (the `CAST` is part of the arm).
    void coerceArmExit(const arm_ptr_t &arm, Type *target, const GCT::node_ptr_t &origin);
    /// Gives arm `arm` the tuple its JOIN carries when the branch carries several declarations: the
    /// components in the join's order, filled in the arm's own region (the tuple is the arm's
    /// result, not a node of the branch's region).
    node_handle_t branchArmTuple(
        const arm_ptr_t &arm, Type *tupleType, const std::vector<node_handle_t> &components,
        const GCT::node_ptr_t &origin);
    /// Whether the branch `gct` stands where nothing takes its value: the statement whose value
    /// its block drops (visitExecNode), or a position written `void` (the value of a `return` in
    /// a function that returns nothing, the tail of such a body). A `let` without a type has no
    /// expected type either and does take the value, so a missing type is not this position.
    bool branchTakesNoValue(const GCT::node_ptr_t &gct) const;
    /// An arm whose value is a cell gives the value the cell holds instead: a cell is not a
    /// value, and its type never reaches the join. The read is made in the arm's own region.
    void readArmCellValue(const arm_ptr_t &arm);
    /// The nodes of each arm that read nothing the arm computes wait for the BRCH.
    void linkArmEntries(const std::vector<arm_ptr_t> &arms, node_handle_t brchNode);
    /// After the JOIN is there: the variables the arms changed are changed by the branch.
    void mergeArmVariables(
        const std::vector<arm_ptr_t> &arms, node_handle_t joinNode,
        std::vector<node_handle_t> &written);
    /// The tail every statement whose parts are regions shares (a branch, a loop): running the
    /// parts is like entering an arm, so the statement uses every variable they used and writes
    /// those they wrote. `mergeArmVariables` puts that on `node`, the node the statement's value
    /// is; the parts' callees become callees of the arm the statement is in; a write by one of
    /// those callees to a variable it captured is reported, and `subject` and `verb` are how that
    /// report names the statement and the write; and the statement takes its one place in the
    /// block's chain, which enters `chainEntry` and continues from `chainExit`. `versionOf` is the
    /// variable whose version `node` becomes, when there is one (a branch: what its JOIN joins).
    void attachRegionStatement(
        node_handle_t node, const std::vector<arm_ptr_t> &parts, const GCT::node_ptr_t &gct,
        node_handle_t chainEntry, node_handle_t chainExit, const std::string &subject,
        const char *verb, node_handle_t versionOf = nullptr);
    /// The names of a block that is not a graph (an arm).
    void enterBlockScope();
    void leaveBlockScope();

    // ---- The tagged forms `T?` and `T!` (design principles 3.8;
    // docs/technical/29_nullable_and_fallible_values.md). Each construct below is a branch on
    // the one-bit tag of a value; nothing here adds a node kind. ----
    /// `a ?? b`, `a !! b`.
    node_handle_t visitTaggedBrchNode(const GCT::node_ptr_t &gct);
    /// `x!` (design principles 3.9): the value out, and the failure it carries raised as a fault.
    /// The tag `x` carries decides both the arm that raises the fault and the one that takes the
    /// value out, so both arms are made here.
    node_handle_t visitUnwrapBrchNode(const GCT::node_ptr_t &gct);
    /// The fault `<kind>: <message>` of a value taken out by `!`: the call `fail(<kind>,
    /// <message>)` the program would write, built from the operands the branch already holds.
    /// `location` is the position the error value records, said beside the `!`; it is null where
    /// there is none, as when the taken value was `null`.
    node_handle_t faultNodeOf(
        node_handle_t kind, node_handle_t message, node_handle_t location,
        const GCT::node_ptr_t &origin);
    /// The value a declaration without a right side stands for: the C++ module's registered value.
    node_handle_t nativeValueNode(const GCT::node_ptr_t &gct, Type *declared);
    /// The pipe `x -> f` (design principles 3.9). The call is built with `x` as it is, and the
    /// overloads of `f` (their `when` conditions included) are asked first; when none takes it and
    /// `x` is a `T?` or a `T!`, the call takes the value out of `x` (peelPipeReceiver).
    ///
    /// Three builds of one call, told apart by `PipeState::mode`. `Detect` builds it as written and
    /// stops (PipeTagged) the moment its receiver turns out to be tagged, before any other argument
    /// is built. `Scratch` asks the overloads: the call is built in an arm that is dropped, so
    /// whatever the other arguments do is not done twice, and a refusal for want of an overload
    /// (PipeNoMatch) is the answer "no". `Direct` is the call built for real with the receiver as
    /// it is.
    class PipeNoMatch {};
    class PipeTagged {};
    enum class PipeMode : uint8_t { Detect, Scratch, Direct };
    struct PipeState {
        /// The call being built, the node standing for its receiver when the receiver has been
        /// taken apart (null before), and the receiver's node once it is built.
        GCT::node_ptr_t call        = nullptr;
        GCT::node_ptr_t replacement = nullptr;
        node_handle_t receiver      = nullptr;
        /// The receiver as the place it names (argumentPlaceOf), made with the receiver's node and
        /// handed on with it: its indices were evaluated then, and every build of the call reads
        /// them by name instead of evaluating them again.
        GCT::node_ptr_t place = nullptr;
        PipeMode mode               = PipeMode::Detect;
        PipeState *previous         = nullptr;
    };
    PipeState *pipe_ = nullptr;
    node_handle_t visitPipeLink(const GCT::node_ptr_t &call, const GCT::node_ptr_t &replacement);
    node_handle_t peelPipeReceiver(const GCT::node_ptr_t &call, node_handle_t receiver);
    /// Called where a call is refused for want of an overload (or of a `when` condition that
    /// holds): the pipe's call whose receiver is a tagged value does not report, it takes the
    /// receiver apart instead.
    void yieldToPipe(const GCT::node_ptr_t &call);
    /// `match x { case null => ..  case v => .. }` and `case error e` over a tagged `x`.
    node_handle_t visitTaggedMatch(
        const GCT::node_ptr_t &gct, node_handle_t scrutinee, camel::core::type::TupleType *type);
    // ---- The enum (design principles 5.3). A value is a tag and the data of its variant; a
    // `match` reads the tag and takes the fields out in the arm of their variant. Nothing here
    // adds a node kind: the builder inserts the ordinary operators of operators/enum.h. ----
    /// The enum type a type name denotes: the declaration's own instance when the name is
    /// written without arguments. nullptr when the name denotes no enum.
    camel::core::type::EnumType *enumTypeOfName(const Reference &name);
    /// The declaration, variant and tag that the written variant `Shape::Rect` names. False
    /// when the name is not a qualified name at all; an enum name whose variant does not
    /// exist is reported here.
    bool enumVariantOfName(
        const std::string &written, const GCT::node_ptr_t &origin,
        camel::core::type::EnumType *&type, size_t &tag);
    /// `Shape::Circle(1.0)`, `Shape::Rect { w: 1.0, h: 2.0 }`, `Shape::Empty`.
    node_handle_t visitEnumConstruction(
        const GCT::node_ptr_t &gct, camel::core::type::EnumType *type, size_t tag);
    /// `match e { case Shape::Circle(r) => ... }`.
    node_handle_t visitEnumMatch(
        const GCT::node_ptr_t &gct, node_handle_t scrutinee, camel::core::type::EnumType *type);
    /// A call of the compiler's own operator `oper` over the given GCT operands (a DREF of the
    /// operator and the operands), built like any call. The operator is the built-in module's,
    /// found by the id the table fixed at start-up (there is no name lookup, so nothing the
    /// program declares under an internal name changes what the compiler emits).
    /// `typeArgument` is given as `f::<T>`, for an operator whose result type is decided by a
    /// type the program does not write. The operands are GCT nodes; the call is lowered as a
    /// written one would be.
    node_handle_t applyInternalOperator(
        camel::core::OperId oper, camel::core::type::Type *typeArgument,
        const std::vector<GCT::node_ptr_t> &operands, const GCT::node_ptr_t &origin);
    /// The same, for an operator group the program may overload (`__eq__`): the overloads of
    /// every layer are the ones a written call of the name would use (design principles 10.2).
    node_handle_t applyInternalOperator(
        const char *op, camel::core::type::Type *typeArgument,
        const std::vector<GCT::node_ptr_t> &operands, const GCT::node_ptr_t &origin);
    /// The call with the given callee DREF: what both applyInternalOperator forms make.
    node_handle_t applyInternalOperatorCall(
        const GCT::node_ptr_t &callee, camel::core::type::Type *typeArgument,
        const std::vector<GCT::node_ptr_t> &operands, const GCT::node_ptr_t &origin);
    /// The type of a node whose value is of enum type: its result slot is of that type too
    /// (the operator's placeholder type is not what the value is kept as; a slot of a type
    /// the collector does not trace would hide the value's references from it).

    // ---- Conditions (design principles 3.8). `&&` and `||` are branches; a `T?` can
    // be compared with `null`; and where such a comparison is the condition (or an operand
    // `&&` joins in it), the name is a `T` in the arm that excludes null. Each is the
    // BRCH/JOIN pair the equivalent `if` or `match` gives: nothing here adds a node kind. ----
    /// The branch of `a && b`, `a || b`, or of an `if` whose condition compares names with
    /// `null`. nullptr (nothing built) for any other branch, which visitBrchNode builds.
    node_handle_t visitConditionBrchNode(const GCT::node_ptr_t &gct);
    /// `x == null` / `x != null` (either order) where `x` is a `T?`: the test of its tag, a
    /// `bool`. Where `x` has a type that is never null, the constant result of the test, with
    /// a warning (NullTestNeverNull; design principles 3.8). nullptr when the call `gct` of
    /// the operator group `group` is not that.
    node_handle_t nullComparison(
        const std::string &group, const GCT::node_ptr_t &gct, const std::vector<Argument> &operands,
        const camel::core::type::type_vec_t &types);
    /// The values a narrowing `if` binds its names to in the arm that excludes null: the name
    /// `x` in the then arm of `if x != null then ...` stands for one of these (design
    /// principles 3.8). A lookup that finds one of these nodes found a narrowed name;
    /// a declaration that shadows the name finds another node.
    std::unordered_set<node_handle_t> narrowedValues_;
    /// Whether `expr` is a name narrowed to a `T` by an `if` around it (see narrowedValues_).
    bool isNarrowedName(const GCT::node_ptr_t &expr);
    /// `subject`, the left side `expr` of a construct written for a `T?` that cannot be null
    /// (a plain value, or the narrowed name of `isNarrowedName`), put back into `T?` so that
    /// the construct (`??`, a `match` with `case null`) applies to it exactly as it does to a
    /// `T?`, with a warning that its value is known not to be null (KnownNotNull; design
    /// principles 3.8). `construct` names the construct in the warning.
    node_handle_t reopenKnownNotNull(
        const GCT::node_ptr_t &expr, node_handle_t subject, const GCT::node_ptr_t &at,
        const char *construct);
    /// Warns about every `T!` that is evaluated in a body and that nothing takes
    /// (UnusedFallibleValue): a statement of a body, a block's statement, the arm of an `if`
    /// without `else`, and what a `main` without a declared return type ends with.
    void reportUnusedFallibleValues();
    /// Values dropped on purpose by `let _ = e`.
    std::unordered_set<node_handle_t> discardedValues_;
    /// The graph nodes that are stores, and which write each one is (AssignmentForm). Filled
    /// where a write's store is built: the report of a dropped value and the walk that runs after
    /// a body is built ask this, not the name of the operator the store calls.
    std::unordered_map<node_handle_t, GCT::AssignmentForm> writeNodes_;

    // ---- Operator overloads of the program (design principles 10.2) ----------------------
    //
    // `func operator +(a: V, b: V): V` declares a function under the operator's reserved name
    // (`__add__`). Unlike every other name, an operator does not take the first layer that has
    // it (local, this module, imported, built-in): its overloads from every layer are one set,
    // and a call takes the one overload of the set that accepts its arguments; two that do are
    // an error, as is an overload whose parameters a built-in or imported overload takes.

    /// The overloads of one operator visible at a use of it.
    struct OperatorOverloads {
        /// The program's own, from every enclosing scope and every module that exports some.
        std::vector<compile_graph_ptr_t> graphs;
        /// The generic ones (a head that declares type parameters), in this module and imported.
        std::vector<generic_template_ptr_t> templates;
        /// Those of the built-in module and of the C++ modules imported, one group.
        oper_group_ptr_t ops;
        /// The module each imported overload comes from, for diagnostics (absent: this one).
        std::unordered_map<const void *, std::string> moduleOf;
        /// The name the set is of: what the reports call it. A set gathered for a name can have
        /// no operator group (`count` is a function of a module and not an operator), and the
        /// name is then the only thing the set is known by.
        std::string name;
    };
    /// The DREF of an operator (`__add__`) whose set has overloads of the program, with that
    /// set. A DREF of an operator without any is an ordinary DREF to the operator group.
    std::unordered_map<node_handle_t, OperatorOverloads> operatorOverloads_;
    /// The `!=` operators whose overloads (in operatorOverloads_) are those of `==`: an
    /// overload of `==` gives `!=`, the negation of its result (design principles 4.3).
    std::unordered_set<node_handle_t> negatedEqualities_;
    /// The generic overloads of an operator declared in this module, each with the scope it
    /// was declared in (visible from that scope and the scopes inside it).
    std::unordered_map<
        std::string, std::vector<std::pair<template_scope_ptr_t, generic_template_ptr_t>>>
        operatorTemplates_;
    /// Signatures already checked by rejectOperatorConflict (a function is declared ahead and
    /// then defined).
    std::unordered_set<FunctionType *> checkedOperatorSignatures_;

    /// Collects the overloads of the operator `group` visible here.
    OperatorOverloads operatorOverloadsOf(const std::string &group);
    /// The entries a call to `target` reaches, as signatures: the operator group's rules
    /// (`fixedSignature`, else `declaredSignature`, else `graftedSignature`) and the functions the
    /// built-in layer declares under the same spelling, gathered in one list. A call site has no
    /// "rule" and "body" to tell apart, so the two sources are gathered here once, and every
    /// question about which entry a call reaches reads this list rather than gathering its own.
    std::vector<camel::core::type::FunctionType *>
    callCandidateSignatures(node_handle_t target) const;
    /// The one overload set `name` stands for when a body-less `#op` declaration of it and a
    /// declaration of it with a body are both THIS layer's (design principles 6.4): the rules of
    /// its operator group and the functions its body declarations make, as the candidates of one
    /// call. The two used to be two pools of which the name lookup kept the one it found first --
    /// a declaration with a body hid the operator group of the same name, so a call only the
    /// declaration took found no function at all.
    ///
    /// Only this module's layer is gathered: design principles 10.2 gives a name the first layer
    /// that has it, and the layers are not one set (an operator's is the exception, and
    /// `operatorDrefOf` takes every layer for it). A name of a layer below -- the prelude's
    /// `filter` and `map` among them -- answers only where this module has no such name.
    ///
    /// Nullopt when either side is absent: a name with no operator group is resolved as the
    /// functions it declares, exactly as before.
    std::optional<OperatorOverloads> mergedOverloadsNamed(const std::string &name);
    /// The overload set one layer's entity stands for: the entity a module exports under a name
    /// is one name's whole set (6.4; `ProgramExports::exportedEntity`), so it may carry the rules
    /// of a body-less `#op` declaration and the functions of the same name with a body at once,
    /// and a call site that took one half of it was taking one half of the name.
    ///
    /// Nullopt when the entity carries one form only: the plain branches of `resolveDRefNode`
    /// resolve a group, a set of functions or a template on their own.
    std::optional<OperatorOverloads> overloadsOfLayer(const camel::core::module::entity &e);
    /// What one entity carries of a name, into a set being assembled: the rules of its body-less
    /// `#op` declaration, the functions of the name with a body, the generic ones. Unlike
    /// `overloadsOfLayer` it asks for no completeness: a caller joining two halves of one layer
    /// needs each half as it is, and one half alone is what an entity of one form holds.
    void gatherOverloads(const camel::core::module::entity &e, OperatorOverloads &out);
    /// The built-in layer's name, assembled from the two places its halves live: the rules of the
    /// built-in module's group of `name` and the functions the prelude declares under it. The
    /// prelude IS the built-in layer (design principles 10.2), and a `#op` declaration of the
    /// prelude installs its rules into the built-in group rather than keeping them
    /// (`builder_modules.cpp`, the `preludeModule` branch), so `filter`, `map`, `len` and `reduce`
    /// are one set here -- the array's function and the range's, not one of the two -- even
    /// though a lookup that reads one half alone reports the other's argument types as unfitted.
    ///
    /// `answered` is the entity the layer already answered with, so nothing that entity carries
    /// is lost; the prelude's and the built-in module's forms of the name are added to it.
    /// Nullopt when the assembled set has no rules to choose among or no function to choose.
    std::optional<OperatorOverloads>
    builtinLayerNamed(const std::string &name, const camel::core::module::entity &answered);
    /// The entity a name the current module imports stands for in this program
    /// (ProgramExports::importedEntity): the import bindings resolved against this program's
    /// exported entities. The same module in two programs may see different graphs (task).
    std::optional<camel::core::module::entity> importedEntity(
        const Reference &ref,
        camel::core::module::ImportLayer layer = camel::core::module::ImportLayer::All) {
        return exports_->importedEntity(*module_, ref, layer);
    }
    /// A name the prelude exports, as the last layer carries it: the prelude is the built-in
    /// module's declaration file, and what it exports is what every module has unasked
    /// (design principles 10.2, layer 5). Null for a name the prelude does not export, for a
    /// tag (a tag does not enter the value namespace, 6.2), and inside the prelude itself,
    /// whose own names are layer 2.
    std::optional<camel::core::module::entity> preludeEntity(const std::string &name);
    /// What a row of the name order says a written value name stands for: the entity an import
    /// brings, or a name of this module that a `using namespace` opened (which is a name of the
    /// module again, resolved from its head).
    struct ValueName {
        std::optional<camel::core::module::entity> entity;
        std::string openedName;
    };
    /// The rows of the one order in `name_layers.h` that a module-level lookup reads, asked in
    /// that order: an import by name or through a prefix and the overloads an operator takes from
    /// every binding (`NameRow::ImportedByName`, `EveryImport`), a `using namespace`, what the
    /// imports bring unasked, then the prelude. The two rows above them -- the scopes and the
    /// module's own names -- are answered before a name reaches this point, from the graph,
    /// template and decorated scopes of `visitDRefNode`. The type names of `lookupType` read the
    /// same rows, of that table, once its own copy of them is joined to it.
    camel::compile::RowAnswer<ValueName> valueNameByRow(
        const std::string &written, const std::string &preludeName, const GCT::node_ptr_t &at);
    /// The type an imported name stands for. A type declaration is the module's own and the
    /// same in every program, so this does not consult the program's table.
    std::optional<Type *> importedType(
        const Reference &ref,
        camel::core::module::ImportLayer layer = camel::core::module::ImportLayer::All) {
        return module_->getImportedType(ref, layer);
    }
    /// The overloads of `group` the current module imported
    /// (ProgramExports::importedOperatorOverloads), the operator groups merged into one;
    /// computed once per module and operator (the module changes while an instance of an
    /// imported generic function is built).
    const OperatorOverloads &importedOperatorOverloadsOf(const std::string &group);
    std::map<std::pair<const void *, std::string>, OperatorOverloads> importedOperators_;
    /// The overloads of `group` the prelude declares with a body
    /// (ProgramExports::exportedOperatorOverloads of the ambient layer): the layer a name needs
    /// no import for, and the one the import sets do not bring. Computed once per operator: the
    /// prelude does not change while a program is built.
    const OperatorOverloads &preludeOperatorOverloadsOf(const std::string &group);
    std::map<std::string, OperatorOverloads> preludeOperators_;
    /// The two types the range conversion is declared with, and the declaration itself, read once
    /// (`rangeValueType`).
    bool rangeTypesRead_                     = false;
    camel::core::type::Type *rangeValueType_ = nullptr;
    camel::core::type::Type *rangeArrayType_ = nullptr;
    compile_graph_ptr_t rangeConversionGraph_;
    /// The DREF for a use of the operator `group` (visitDRefNode).
    node_handle_t operatorDrefOf(const std::string &group, const GCT::node_ptr_t &gct);
    /// The program's overload a call of an operator takes (an instance for a generic one), or
    /// nullptr when the call is the built-in group's to resolve (no overload of the program
    /// accepts the arguments; then the group reports what does not fit). Reports
    /// AmbiguousCall when more than one overload, built-in ones included, accepts them.
    compile_graph_ptr_t chooseOperatorOverload(
        const OperatorOverloads &set, std::vector<Argument> &withInputs,
        std::vector<Argument> &normInputs, camel::core::type::type_vec_t &withTypes,
        camel::core::type::type_vec_t &normTypes, const GCT::node_ptr_t &call,
        const std::function<bool(FunctionType *, bool)> &accepts);

    // ---- An operator of the module that declares the operand's type (design principles 5.7) --
    //
    // Names are looked up lexically where the expression is written; a value of a dependent
    // type variable is also operated on as its type's declaration means, so an instance looks
    // for the operator in the module that declares the operand's named type as well, not only
    // in the module the generic function is written in. What the caller imported is not looked
    // at. The types are concrete by the time an instance is built, so the modules are found
    // from the operand types.

    /// The modules whose overloads an operator call over these operand types may also use:
    /// for each named struct or enum type among the operand value types, the module that
    /// declares it (with the type's name as written), unless that is this module. Each module
    /// is the module itself, the one its declaration records (design principles 5.2), so no
    /// collection of loaded modules is searched by name to reach it. Empty outside a generic
    /// instance, and for anonymous, builtin and alias types, which have no declaring module.
    /// Duplicates (two operands of the same type) appear once.
    std::vector<std::pair<camel::core::module::Module *, std::string>> declaringModulesOf(
        const camel::core::type::type_vec_t &withTypes,
        const camel::core::type::type_vec_t &normTypes);
    /// The type of the elements a `for` over a value of `type` reads: an array's element type,
    /// else the element type of the stream the type's `__iter__` answers. This is the loop's own
    /// resolution asked for its answer alone (the loop builds the call it reads; this needs the
    /// type), and it is the one place the element type of a walked value is taken from -- a
    /// comprehension's element function and a call that applies a function to the elements both
    /// ask it, so neither says "the element is this" a second time. Null for a type nothing
    /// walks, and for a type that still has a type variable.
    camel::core::type::Type *walkedElementTypeOf(camel::core::type::Type *type);
    /// Whether this function is a list comprehension's element function: the one the compiler
    /// makes from `[e for x in xs]`, which has no name and wrote no clause about resources. Its
    /// signature keeps saying no clause -- a measurement of its body is a fact about the body,
    /// not a promise the element function makes (design principles 3.3) -- and this is the one
    /// place that answers "which function is a comprehension's element function": the
    /// measurement of a body asks it, and the refusal of a comprehension asks it, so the
    /// compiler-made function is identified once, by the label it was made with.
    bool isElementFunction(const GCT::node_ptr_t &func) const;
    /// Adds what the declaring modules of the operands export as overloads of `group` to the
    /// set of `dref`, once each: an overload the module also imports (or one found by both
    /// routes) stays one candidate. `!=` takes the `==` overloads, as it does for the ones the
    /// program declares (design principles 4.3); `writtenGroup` is the group the program wrote,
    /// because the built-in rule's own group is already `==`'s and so does not say it by its
    /// name. Returns whether anything was added.
    bool addDeclaringModuleOverloads(
        node_handle_t dref, const std::string &group,
        const camel::core::type::type_vec_t &withTypes,
        const camel::core::type::type_vec_t &normTypes, const std::string &writtenGroup);
    /// Whether a module that declares one of the operand types exports an overload of `group`
    /// (design principles 5.7). Asked before an operator DREF exists, for `+=`, which follows the
    /// plain operator (`compoundAssignmentByRebinding`) — together with the group's own rules
    /// and the program's, `plainOperatorAvailableFor`.
    bool hasDeclaringModuleOperator(
        const std::string &group, const camel::core::type::type_vec_t &withTypes,
        const camel::core::type::type_vec_t &normTypes);
    /// The scope the diagnostic names when no overload fits: the module the expression is
    /// written in, and the declaring modules of the operands. Empty when the declaring-module
    /// lookup does not apply, so that the diagnostic of an ordinary operator failure is
    /// unchanged.
    std::string operatorSearchScopeText(
        const camel::core::type::type_vec_t &withTypes,
        const camel::core::type::type_vec_t &normTypes);
    /// Whether the generic overload `tmpl` takes this call: its `with` parameters are supplied
    /// (or defaulted), its type variables bind to the arguments' types, every argument then fits
    /// its parameter, and its own `when` holds for the types those arguments bind
    /// (`chooseGenericOverload`'s rule, without the diagnostics). An argument that is a composite
    /// literal enters its parameter's type, as it does in a call (design principles 5.1).
    ///
    /// A false `when` makes this candidate inapplicable, not the call erroneous: the caller drops
    /// it and goes on to the others (design principles 4.4). The conditions it could not meet are
    /// appended to `unmetConditions`, which a caller that ends up with no candidate at all reports
    /// as what it filtered, rather than as a call that had none.
    bool genericCandidateBinds(
        const generic_template_ptr_t &tmpl, const std::vector<Argument> &withInputs,
        const std::vector<Argument> &normInputs, const camel::core::type::type_vec_t &withTypes,
        const camel::core::type::type_vec_t &normTypes, std::vector<std::string> *unmetConditions);
    /// A candidate as a report names it: its name, its type, and the condition it wrote.
    std::string describeGenericCandidate(const generic_template_ptr_t &tmpl);
    /// OperatorOverloadConflict when the overload `funcType` of the operator `group` takes
    /// parameter types a built-in, C++ module or imported overload of it takes.
    void rejectOperatorConflict(
        const std::string &group, FunctionType *funcType, const GCT::node_ptr_t &gct);
    /// `export func operator ...`: exports the module's overloads of `group` (a generic one
    /// under `group#k`). Every module that imports this one, in any form, finds them there
    /// (Module::importedOperatorOverloads); they are not names an import lists.
    void exportOperatorOverloads(const std::string &group, const GCT::node_ptr_t &gct);
    /// True when the program has an overload of the operator `group` visible here.
    bool hasProgramOperatorOverloads(const std::string &group);

    // ---- Collections are not changed in place (design principles 11.3) --------------------

    /// The statement of the block being built whose value nothing takes: every statement but
    /// the last (which is the block's value), while it is visited. A call that is this
    /// statement may be the rebinding `acc = acc->append<v>` (inPlaceRebindingOf, with the
    /// in-place form `append` declares) or a pure operation whose result is lost
    /// (rejectUnusedPureResult).
    const GCT::Node *unusedStatement_ = nullptr;

    //  ---- Comprehensions and static access (steps 3 and 4) ------------------------------
    //
    // `t.[n].[m]` inside a `static for` names the same parent once per inner round. The parent's
    // value does not change between the rounds of one expansion (the target is the same node:
    // a parameter or a `let`), so the second `t.[n]` would be a second ACCS on the same parent.
    // The access is remembered for the duration of the expansion and reused: a bound name and
    // the access written out build the same graph. Only an expansion reuses it; outside one the
    // cache is not consulted. Keyed by the target's draft node and the resolved field, both
    // already compared by identity; a target that makes a fresh node (a `var` read, a call)
    // therefore never matches an earlier round.
    std::map<std::pair<node_handle_t, std::string>, node_handle_t> staticAccessCache_;
    size_t staticExpansionDepth_ = 0;
    /// `xs = xs->op<w...>` (or `xs = op<w...>(xs)`) as the statement `gct` of a sync block,
    /// `xs` a variable holding an array and `op` an operator of a module that declares an
    /// in-place form for the overload the call resolves to (OperatorTable::setInPlaceForm;
    /// design principles 4.3: `xs = xs->sort`). The same rebinding, written
    /// `:op/assn_owned(xs, <in-place form><w...>(:var/take(xs)))`, which works on the
    /// variable's own array when nothing else refers to it and on a copy otherwise
    /// (__builtin__var_take__). Returns nullptr when `gct` is not that form; the statement
    /// is then built as written.
    node_handle_t inPlaceRebindingOf(const GCT::node_ptr_t &gct);
    /// A path assignment (design principles 3.5): `v.f = e`, `v[i] = e`, `v[i].f += e`, any
    /// combination of fields and indices starting at a variable `v`. The whole value of `v` is
    /// rebound to a `set` chain:
    ///   ASSIGN(<path>, e)  ->
    ///   ASSIGN(Rebuilt, v,
    ///          LINK(__set_index__, v, i, LINK(__set_field__, v[i], f, e)))
    /// and nothing downstream learns that a field or an element was written. In a sync block an
    /// array variable is written where it is: the outermost index set is the in-place form and
    /// the variable's array is the one `:var/take` gives it. Returns nullptr when `gct` is not
    /// such a write (the store is then built as written).
    node_handle_t pathAssignmentOf(const GCT::node_ptr_t &gct);
    /// The calls inPlaceRebindingOf wrote: visitLinkNode calls the in-place form of the
    /// operator they resolve to.
    std::unordered_set<const GCT::Node *> inPlaceCalls_;
    /// The operator group the name `name` stands for here when it is an operator a module
    /// brings (the built-in module or an imported one) that nothing of the program shadows (the
    /// lookup order of visitDRefNode); nullptr otherwise.
    oper_group_ptr_t importedOperatorGroupNamed(const std::string &name);
    /// The built-in operator group `name` stands for, taken from the builtins module alone: the
    /// group the prelude's `#op` rules joined (builder_modules.cpp, "the rules of the prelude join
    /// the built-in group of their name"). No scope is consulted, so no binding, parameter or
    /// import of the program can shadow it -- which is what a call the compiler wrote itself
    /// needs (`cast`, `copy`): the conversion a `var` binding makes is the language's, not the
    /// program's. nullptr when the builtins module exports no operator group under that name,
    /// which only a prelude missing its `#op` declaration produces.
    oper_group_ptr_t builtinOperatorGroupNamed(const std::string &name);
    /// UnusedPureResult at the statement `stmt` when it is a call of an operator declared
    /// pure (`xs->append<5>` on its own line): the operation returns a new value and changes
    /// nothing, so the statement does nothing. `node` is what the statement built.
    void rejectUnusedPureResult(const GCT::node_ptr_t &stmt, node_handle_t node);
    /// The reads of variables (`:var/get`) made in a sync block, and the nodes the sync chain
    /// orders (reads, calls, operators and branches made in a sync block, in the order they
    /// were made): what markNonRetainingReads needs to know about a read and its users.
    /// The last statement of the body of each graph and the node it made: the value of the
    /// body. Where that value is dropped (a body declared `: void`, the element function of
    /// `foreach`, the arm of an `if` without `else`), rejectDiscardedValue checks it as a
    /// statement whose value nothing takes.
    ///
    /// The key names the body, not the address of the object that was the body: a loop's condition
    /// and body arms die when the loop is built, their addresses are handed to the bodies built
    /// after them, and an address-keyed map then read a dead body's last statement -- reporting a
    /// value the loop itself takes as one nobody took. An arm is named by `ArmBuild::bodyId` and a
    /// function body by its `GraphId`, which the program never reuses.
    struct BodyKey {
        bool arm       = false;
        std::size_t id = 0;
        bool operator==(const BodyKey &other) const { return arm == other.arm && id == other.id; }
    };
    struct BodyKeyHash {
        std::size_t operator()(const BodyKey &key) const {
            return std::hash<std::size_t>{}(key.id * 2 + (key.arm ? 1 : 0));
        }
    };
    std::unordered_map<BodyKey, std::pair<GCT::node_ptr_t, node_handle_t>, BodyKeyHash>
        bodyValueStatement_;
    /// The last statement of the block visitExecNode finished most recently, and its node.
    std::pair<GCT::node_ptr_t, node_handle_t> lastBlockStatement_{};
    /// A `fail` written in a block with statements after it, and those statements (design
    /// principles 3.9): a `fail` never returns, so where it is
    /// executed nothing after it in the block is reached. Whether it is executed is decided when
    /// the body is complete, not where the block is built: a `fail` whose value nothing wants
    /// does not run, and the statements after it are reached then (FailNotExecuted and the walk
    /// over `needed` in reportDroppedEffects answer that question). Recorded per graph so that
    /// the decision reads the same walk.
    struct StatementsAfterFail {
        compile_graph_ptr_t graph;
        node_handle_t fail = nullptr;
        std::vector<camel::source::origin_id_t> statements;
    };
    std::vector<StatementsAfterFail> statementsAfterFail_;
    /// UnusedPureResult at the last statement of the body of `graph` when it is a call of a
    /// pure operator: the body's value is dropped where `graph` is used (see above).
    void rejectDiscardedValue(BodyKey body);
    /// The key of a body being built: the arm that is being built, else the graph of the function.
    BodyKey currentBodyKey() const;
    /// The key of a `DraftGraphBuilder`'s body.
    static BodyKey bodyKeyOf(const DraftGraphBuilder *graph);
    /// The graph of each function written in place (a lambda), by its construction node.
    std::unordered_map<const GCT::Node *, const DraftGraphBuilder *> lambdaGraphs_;
    std::vector<node_handle_t> syncedReads_;
    std::unordered_set<node_handle_t> chainedNodes_;
    /// Once every body is built: turns into `:var/peek` each read whose value cannot be kept by
    /// anything but the variable, so that the read leaves the variable's sole-reference mark
    /// set and the next `acc = acc->append<v>` still appends in place
    /// (`out = out->append<i>; total += len(out)` in a loop stays linear). See the definition
    /// for the conditions; a read that does not meet every one of them stays `:var/get`.
    void markNonRetainingReads();
    /// Function graphs whose return type is not declared but taken from their body, by `GraphId`:
    /// the graph is built and dropped long before this question is asked, so its address says
    /// nothing.
    std::unordered_set<uint32_t> inferredExitGraphs_;

    /// Binds `node` to a fresh name no program can write, so that arms can capture it.
    std::string bindTemporary(node_handle_t node);
    /// The call `oper(<name>)` of one of the built-in operators over tagged values, by the id of
    /// the compiler's own operator (`oper::TagIsNull` and the like; internalOperatorDref).
    node_handle_t applyTagOperator(
        camel::core::OperId oper, const std::string &name, const GCT::node_ptr_t &origin);
    /// The call `<op>(<name>)` of a group the program may overload (`__not__`).
    node_handle_t
    applyTagOperator(const char *op, const std::string &name, const GCT::node_ptr_t &origin);
    /// The call with the given callee DREF: what both applyTagOperator forms make.
    node_handle_t applyTagOperatorCall(
        const GCT::node_ptr_t &callee, const std::string &name, const GCT::node_ptr_t &origin);
    /// A CAST of `value` to `target`, made by the compiler (no conversion rule is consulted).
    node_handle_t
    castNodeTo(node_handle_t value, camel::core::type::Type *target, const GCT::node_ptr_t &origin);
    /// **Entering**: the step the compiler inserts to make two types meet, written as the operator
    /// it is (`enter::<T, U>` of the prelude). It always succeeds and it asks no safety table
    /// (design principles 5.1, "entering is not a conversion"); a conversion the *program* writes
    /// is `conversionNodeOf` below, which is `:op/cast` and does check the pair.
    ///
    /// The caller is `castNodeTo`, which first asks `Type::castEntersFrom` and refuses the program
    /// where the step could fail. Call this one only for a step that relation admits.
    ///
    /// `sourceType` names the type that enters where the node's value type is not the answer: a
    /// **cell** is not a value, so a `var` argument enters a `var` port as the cell it is
    /// (design principles 3.5). Left out, the source is the value type of `value`.
    node_handle_t enterNodeOf(
        node_handle_t value, camel::core::type::Type *target, const GCT::node_ptr_t &origin,
        camel::core::type::Type *sourceType = nullptr);
    /// A conversion written as the operator it is (`cast::<T, U>` of the prelude): an OPER
    /// node whose written type arguments are the operand's type and the target, and whose result
    /// type is the target. Where no declaration answers -- a program that shadows `cast` -- the
    /// call is still written, by its URI (`:op/cast`), which no name in scope can shadow.
    node_handle_t conversionNodeOf(
        node_handle_t value, camel::core::type::Type *target, const GCT::node_ptr_t &origin);
    /// The shape check the compiler makes where a shape is not in the type (design principles 5.4):
    /// the value checked against the extents the call bound, or against the element of an open rank
    /// it is read as (`T[..]` -> `T`, where the rank is the value's), handed on when it has that
    /// shape and stopping the program where it does not. An OPER node of `:op/refine_extent`, an
    /// operator of the compiler's own -- no program declares or writes it -- and **not** a
    /// conversion: `:op/cast` is the one the program wrote, and a graph that holds this URI says
    /// the compiler put the check there. Its record states `panic`, so a reader of the graph sees
    /// that it can fail.
    node_handle_t refineExtentNodeOf(
        node_handle_t value, camel::core::type::Type *target, const GCT::node_ptr_t &origin);
    /// A copy written as the operator it is (`copy::<T>` of the prelude): an OPER node whose one
    /// written type argument is the type copied and whose one ordinary operand is the value, which
    /// is the whole of what a copy is about -- nothing about it configures the call. Where no
    /// declaration answers, the call is still written, by its URI (`:op/copy`), which no name in
    /// scope can shadow. The caller registers the origin, as it does today: what a copy of a
    /// constant says about where it came from is the constant's own answer.
    node_handle_t copyNodeOf(node_handle_t value, camel::core::type::Type *type);
    /// A construction written as the operator it is (`fill::<T, ...F>` of the prelude): an OPER
    /// node whose ordinary operands are the template the compiler made and then the values, in
    /// component order. Nothing about a construction configures the call -- `with` is what says
    /// which function this is -- so the whole call is ordinary parameters: the declaration says so,
    /// and the order the components are written in is the operand order. `target` is the type being
    /// made and the values' types are the declaration's `...F`. Falls back to `addFillNode` where
    /// no declaration answers, so a construction the rule does not cover keeps the node kind it
    /// had.
    node_handle_t fillNodeOf(
        node_handle_t tmpl, camel::core::type::Type *target,
        const std::vector<node_handle_t> &values);
    /// A member read written as the operator it is (`access::<T, U>` by place, `access_key::<T, U>`
    /// by name, of the prelude): an OPER node whose first ordinary operand is the place or the name
    /// -- a constant of the program, so a DATA node -- and whose second is the value it reads,
    /// which is the order the declaration writes. `target` is the member's type and the value's
    /// type is the aggregate's; the two are the call's written type arguments. Falls back to
    /// `addAccsNode` where no declaration answers, so a read the rule does not cover keeps the node
    /// kind it had instead of disappearing.
    node_handle_t memberReadNodeOf(
        node_handle_t value, camel::core::type::Type *target, uint32_t at,
        const GCT::node_ptr_t &origin = nullptr);
    node_handle_t memberReadNodeOf(
        node_handle_t value, camel::core::type::Type *target, const std::string &key,
        const GCT::node_ptr_t &origin = nullptr);
    /// The range type and the array of integers it converts to, read from the one conversion the
    /// library declares for it (`to_array` in the prelude): the parameter type and the exit type
    /// of that declaration. A range is a value of its own type, and the array is what a position
    /// that expects it materializes (design principles 5.4: `let xs: int[] = 0..n`). null inside
    /// the prelude's own build -- the layer the answer comes from -- and for a program built
    /// without it.
    camel::core::type::Type *rangeValueType();
    camel::core::type::Type *rangeArrayType();
    /// Fills the two above from that declaration, once (`rangeTypesRead_`).
    void readRangeConversion();
    /// Whether a value of type `value` reaches the array `param` through that conversion: the
    /// question a call asks before its callee is known (builder_call.cpp, enteringTypes), the
    /// same one `coerceTo` answers with the conversion itself. `param` states the array the
    /// conversion makes (`int[]`), or an array whose element a variable still holds (`xs: T[]`),
    /// where the variable takes that element.
    bool rangeEntersArray(camel::core::type::Type *param, camel::core::type::Type *value);
    /// The non-`with` argument types of a call to a grouped set, with every range that a declared
    /// rule of the group takes as an array written as that array (`int[]`). A group answers for
    /// the types it is asked with, and a rule that declares `(xs: int[])` or `(xs: T[])` does not
    /// take a `Range` as written; asking again with the array the conversion makes is how such a
    /// rule is found (builder_call.cpp, the retry after a failed resolution). Positions whose
    /// declared parameter is not an array are left as written: a type variable, or a parameter
    /// with no shape stated, keeps the range a value -- a range enters an array position only
    /// where the expected type writes the array shape (design principles 5.4, ranges are values).
    /// Returns `normTypes` itself, the same vector, when no position changes.
    camel::core::type::type_vec_t
    rangeEnteredTypes(const oper_group_ptr_t &ops, const camel::core::type::type_vec_t &normTypes);
    /// The range `node` materialized as its array, by that same conversion. The call is written
    /// the way a program writes it (`to_array(r)`) except that its callee is the declaration
    /// itself and not a name of the program.
    node_handle_t rangeArrayNode(node_handle_t node, const GCT::node_ptr_t &origin);
    /// `node` where a value of type `target` is expected (design principles 5.5): `node`
    /// itself when its type is assignable; otherwise the value put into `T?` / `T!` (one
    /// CAST per level), `null` as a `T?`, or the empty literal `[]` given the element type of
    /// `target`. A literal whose value the target type can hold takes the target type (design
    /// principles 5.1: `let x: float = 1`, `return 2` under `f32`), and so does an array or
    /// struct literal: its elements (fields) are positions with an expected type.
    /// nullptr when the value does not enter (camel::core::type::entersImplicitly).
    node_handle_t
    coerceTo(node_handle_t node, camel::core::type::Type *target, const GCT::node_ptr_t &origin);
    /// Applies the expected type of a position to the value built there, in the one place it is
    /// done: a value that names a generic function is instantiated for `expected`, then the
    /// value takes the type (coerceTo: literals, empty arrays, struct copies, `T?` / `T!`).
    /// nullptr when the value does not enter the type; callers that can report it do.
    node_handle_t checkValue(
        node_handle_t node, camel::core::type::Type *expected, const GCT::node_ptr_t &origin);
    /// Builds `gct` in a position that expects `expected`: the type is in force while the
    /// expression is built (a generic function value reads it), and checkValue applies it to
    /// the result. `expected` may be nullptr (no position).
    node_handle_t visitInPosition(const GCT::node_ptr_t &gct, camel::core::type::Type *expected);
    /// The literal at `gct` built as `expected` while it is made, so that no literal of its own
    /// type is left unused in the graph; nullptr when `gct` is not a literal that takes the
    /// type or the literal already is of it. Used by visitInPosition.
    node_handle_t literalDataInType(const GCT::node_ptr_t &gct, camel::core::type::Type *expected);
    /// `value` as the struct type `target`, field by field and by name: a real copy, made when
    /// the fields are the same but not in the same order, or when a field type is refined. No
    /// copy is made when the layouts already agree (that conversion is a CAST, CastSafety).
    /// nullptr when `value` is not a struct whose fields are the target's fields, by name and
    /// with a field-by-field conversion for each. A named struct type is a copy of its fields
    /// in the declaration's order (design principles 5.2); an unnamed value may enter it this
    /// way, and an explicit `as` may convert between two named types this way.
    node_handle_t convertStructValue(
        node_handle_t value, camel::core::type::StructType *target, const GCT::node_ptr_t &origin);
    /// The constant an array / struct literal written at `origin` becomes when the position
    /// gives its elements / fields the type `target` (design principles 5.1): `f([1, 2])` with
    /// `f(xs: float[])`, `return { a: 1 }` under `{ a: float }`. nullptr when `node` is not a
    /// literal of that shape, or when a part of it cannot take the type it is given (a literal
    /// the type cannot hold is reported here).
    node_handle_t compositeLiteralInType(
        node_handle_t node, camel::core::type::Type *target, const GCT::node_ptr_t &origin);
    /// Whether the array / struct literal written at `origin` can be given `target` as its type,
    /// with the same walk as compositeLiteralInType but without building the converted value and
    /// without reporting: an argument enters its parameter's type while overloads are tried
    /// (design principles 5.1), and the conversion — which may report a value that does not fit
    /// — is made once the callee is known (coerceTo). A value of the right kind that is out of
    /// the type's range still enters: it is the conversion that refuses it. An element that is a
    /// name is a value of its own type and does not enter; neither does one of another kind.
    bool compositeLiteralEntersIn(
        node_handle_t node, camel::core::type::Type *target, const GCT::node_ptr_t &origin);
    /// `data` with every element (field) in `type`, recursively; nullptr when a part of it is
    /// not a value of the type. The exact value an element was written as, kept by the GCT for
    /// a composite literal, is used rather than the double it was lowered to, so an element is
    /// rounded once (design principles 5.1).
    camel::core::data::data_ptr_t compositeDataInType(
        const camel::core::data::data_ptr_t &data, camel::core::type::Type *type,
        const GCT::node_ptr_t &origin);
    /// The same walk as compositeDataInType for a literal that is not one constant: some of its
    /// elements are computed (`refNames` / `refTypes` are the names the GCT gave them and the
    /// types of the nodes they stand for, in the literal's reference order), and the elements it
    /// did write take the types `position` states for them — a tuple, array or struct field the
    /// position does not reach otherwise (design principles 5.1). A computed element takes no
    /// type from the position: it is checked against the type the position gives it, and, at an
    /// array element, a tuple element or a struct field alike, one that is not of that type is
    /// reported at the element itself (`ElementTypeMismatch`) — the argument position, the
    /// declaration position and the receiver of `->` then name the element the literal computed
    /// instead of ending in a call without a matching function. A field the literal computed
    /// takes the same path as an element, and a field of a struct whose fields are all computed
    /// is judged like any other. nullptr when the position does not fit the literal in any other
    /// way: another kind or shape, a struct field the position does not name, or a field whose
    /// type it does not state — the literal then keeps the type its own elements give it, and the
    /// place it was written in reports the mismatch. The converted literal is a value of
    /// `position` itself, a named struct type included (design principles 5.2).
    /// `refHoles` is where the computed elements sit in the literal's own type, parallel to
    /// `refNames`; on success `holeSlots` holds where they sit in `position`, which is what the
    /// fill of the value reads. An array and a tuple are positional, so the indexes are the same;
    /// the fields of a struct are the same by name but a named type states its own order (design
    /// principles 5.2), so the slot of a computed field is the field of that name in `position`,
    /// not the index it had in the literal's type.
    camel::core::data::data_ptr_t compositeWithHolesInType(
        const camel::core::data::data_ptr_t &data, camel::core::type::Type *position,
        const GCT::node_ptr_t &origin, const std::vector<std::string> &refNames,
        const camel::core::type::type_vec_t &refTypes, const std::vector<size_t> &refHoles,
        std::vector<size_t> &holeSlots);
    /// One element (field) of a composite literal as a value of `type`: the value itself when
    /// the type accepts it, the exact conversion when it is a literal (`written` is the
    /// element as it was written, when the GCT kept it: its value and its position), nullptr
    /// for a type a literal cannot be given this way (`T?` / `T!`, a shape that does not
    /// match). A value the type cannot hold is reported at the element's own position,
    /// quoting it as written.
    camel::core::data::data_ptr_t literalElementInType(
        const camel::core::data::data_ptr_t &data, camel::core::type::Type *type,
        const GCT::node_ptr_t &origin, const GCT::Tree::LiteralElement *written = nullptr);
    // ---- Literals: the value as written, until the context gives it a type (5.1) ----
    /// The exact value of the expression `expr` when it is a literal: a numeric literal
    /// written in the program, or an expression of literals only that folds to one. A name
    /// bound to a constant is NOT one: a variable keeps the type it has.
    std::optional<camel::compile::literal::Value> literalValueOfExpr(const GCT::node_ptr_t &expr);
    /// The exact value of `gct`, a literal of the construction tree, when it has one.
    static const camel::compile::literal::Value *literalValueOfGct(const GCT::node_ptr_t &gct);
    /// The value as a constant of `type`. Reports SemanticDiag::LiteralNotRepresentable at the
    /// whole expression (the literal, or the expression it was folded from) and aborts when the
    /// type cannot hold it (a literal that does not fit its context is an error, not a value
    /// cut to size).
    node_handle_t makeLiteralNode(
        const camel::compile::literal::Value &value, camel::core::type::Type *type,
        const GCT::node_ptr_t &origin);
    /// The value as a constant of `type`, or nullptr when it does not fit (nothing reported).
    node_handle_t literalInType(
        const camel::compile::literal::Value &value, camel::core::type::Type *type,
        const GCT::node_ptr_t &origin, bool report);
    /// The type a literal of this kind has when its context does not say: `int` for an
    /// integer, `float` for a decimal or exponent form (design principles 5.1).
    static camel::core::type::Type *defaultTypeOf(const camel::compile::literal::Value &value);
    /// The value of a literal-only operator expression, computed exactly; nothing when `gct`
    /// is not one (a name, a call of a function, an operator the program overloads, a
    /// division by zero, a string). Used to fold an expression and to know what an operand is
    /// worth before the operator picks its types.
    std::optional<camel::compile::literal::Value> foldedLiteralValue(const GCT::node_ptr_t &gct);
    /// The constant a literal-only operator expression computes to, or nullptr when `gct` is
    /// not one. The value takes the expected type when it is numeric, and otherwise the
    /// default type of its kind (design principles 5.1). A value the type cannot hold is
    /// reported at `gct` and aborts.
    node_handle_t foldLiteralCall(const GCT::node_ptr_t &gct, camel::core::type::Type *expected);
    /// The design principles 5.1 resolution order for the operands of an operator: a literal
    /// operand takes the type of the other operand when that one is numeric, and then the
    /// value is converted exactly (an operand that does not fit is reported). With
    /// `anyOperatorCall`, a named operator call (`add(x, 2.0)`) is adapted as well; without it
    /// only the infix operators whose operands are related that way.
    void adaptLiteralOperands(
        const std::string &group, std::vector<Argument> &inputs,
        camel::core::type::type_vec_t &types, const GCT::node_ptr_t &call,
        bool anyOperatorCall = false);
    /// The return type the function around the current position declares (looking out of
    /// branch arms), or nullptr when it declares none.
    camel::core::type::Type *declaredExitTypeHere() const;
    /// The type a `return` here is expected to have (design principles 5.1): the declared
    /// return type of the function, or, for a `return` in a branch arm, the type the arm's
    /// position expects (the branch's expected type; nullptr when nothing expects one, and
    /// then the other arms decide through the join). The declared return type of the function
    /// is not the expected type of an arm's `return`: the value of an arm is the branch's, and
    /// the declared type is checked where the function itself returns (language reference
    ///  7.3).
    camel::core::type::Type *expectedExitTypeHere() const;
    /// What `return value` / `throw value` hands back: the value put into the declared
    /// `T?` / `T!`, or the failed form of the declared `T!`.
    node_handle_t adaptExitValue(const GCT::node_ptr_t &gct, node_handle_t value);
    /// `file:line:column` of an origin, for the `location` of an error; empty when unknown.
    std::string sourceLocationOf(uint64_t origin) const;
    size_t tagTemporaries_ = 0;
    node_handle_t visitAnnoNode(const GCT::node_ptr_t &gct);
    node_handle_t visitExitNode(const GCT::node_ptr_t &gct);
    /// Builds the statements of a block. `tailExpected` is the type of the position the block's
    /// last value stands at (a body's value; see visitBodyNode), nullptr when nothing expects a
    /// value.
    node_handle_t
    visitExecNode(const GCT::node_ptr_t &gct, camel::core::type::Type *tailExpected = nullptr);
    // The body of a graph (function, lambda, branch arm): a block of its own, whatever block
    // the function or arm is written in.
    node_handle_t visitBodyNode(const GCT::node_ptr_t &gct);
    // Makes `result` the result of `graph` when its body set none with `return`.
    void setBodyResult(const compile_graph_ptr_t &graph, node_handle_t result);
    /// The exit's anchor, made to use the write the body leaves in each `var` parameter: the cell
    /// is the caller's and outlives the call, so the last write into it is a result of the function
    /// beside the returned value (design principles 3.1). Inside a `sync` block the chain already
    /// carries that write to the exit, and the walk here finds it there and adds nothing; outside
    /// one this edge is what keeps it, and what makes it run (3.5, F3: an effect does not vanish in
    /// silence). Returns `anchor` when there is nothing to add.
    node_handle_t
    exitUsesVariableParameterWrites(const compile_graph_ptr_t &graph, node_handle_t anchor);
    /// Reports SemanticDiag::ArgumentNeedsConversion (and aborts) when the arguments of `call`
    /// fit exactly one of `candidates` but for types that leave open what a parameter fixes,
    /// i.e. when writing `as` at those arguments makes the call compile. Returns otherwise.
    void reportConversionGaps(
        const std::vector<std::pair<std::string, camel::core::type::FunctionType *>> &candidates,
        const std::vector<Argument> &withInputs, const std::vector<Argument> &normInputs,
        const camel::core::type::type_vec_t &withTypes,
        const camel::core::type::type_vec_t &normTypes, const GCT::node_ptr_t &call);
    /// Reports SemanticDiag::ReturnTypeMismatch when `graph` declares a return type that the
    /// value it returns cannot be assigned to (the rule arguments are held to:
    /// Type::assignableFrom, no numeric conversion), or SemanticDiag::ReturnNeedsConversion when a
    /// conversion written with `as` leads there. `origin` locates the returned expression, or 0 for
    /// the function; `value` is the returned expression when it is known (its text is quoted in the
    /// suggested conversion).
    void checkDeclaredReturn(
        const compile_graph_ptr_t &graph, camel::core::type::Type *resultType, uint64_t origin,
        const GCT::node_ptr_t &value = nullptr);
};

} // namespace camel::compile::gir