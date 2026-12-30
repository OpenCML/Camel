// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The program-wide side of the GIR builder (design principles 14.1 "模块"; the graph model,
 * docs/design/modules/units.cn.md 6): one builder per program, and loading in three
 * steps.
 *
 * 1. Declare (declareModule): each module, once its construction tree is built, makes the
 *    graphs of its functions without bodies, registers its generic functions, its top-level
 *    values and its types, and fills its export table. Nothing of another module is looked
 *    at, so modules may import each other.
 * 2. Build (buildClosure, buildModuleBody): the modules in the order of their imports, each
 *    top-level declaration in the order it is written; but a function or a value is built
 *    when it is first needed, by whichever module needs it (ensureFunctionBuilt,
 *    buildTopLevelValue). So the top level of a module does not depend on the order it is
 *    written in, and a function's return type and captures are known where it is used. A
 *    value needed while it is being built depends on itself: ModuleValueCycle.
 * 3. Link: the captures a call is still owed (linkCaptureSites, a least fixpoint; the ones the
 *    call was built with are already its `with` inputs), the call of the entry module's `main`,
 *    the summaries of effects (another fixpoint) and the warnings
 *    that need them, per module.
 *
 * A library is built the same way (buildClosure without the call of an entry function) from
 * the library module instead of the entry module: the definition libraries of operators
 * (docs/internals/operators.cn.md, section 4), compiled when a definition is first asked for,
 * after the program itself is built.
 */

#include "builder.h"
#include "builder_support.h"

#include "camel/compile/gir/ruleset_tag.h"
#include "camel/core/mm.h"
#include "camel/core/module/userdef.h"
#include "camel/core/operator_names.h"
#include "camel/core/operator_table.h"
#include "camel/core/rule_index.h"
#include "camel/core/tags.h"
#include "camel/core/type/composite/func.h"
#include "camel/graph/draft_view.h"
#include "camel/runtime/draft_clone.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/program.h"
#include "camel/runtime/static_constant_table.h"
#include "camel/utils/log.h"
#include "camel/utils/phase_timer.h"

#include "camel/compile/gir/reachable.h"
#include "camel/compile/gir/rule_templates.h"
#include "camel/core/error/diagnostics/messages/internal.h"
#include "camel/core/error/diagnostics/messages/runtime.h"
#include "camel/core/error/diagnostics/messages/semantic.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <format>
#include <functional>
#include <iostream>
#include <memory>
#include <unordered_map>
#include <unordered_set>

using namespace camel::core::error;
using namespace camel::core::context;
using namespace camel::core::module;
using camel::runtime::gc_node_ref_t;

namespace camel::compile::gir {

/// Puts the builder at the top level of a module (its tree, diagnostics and scopes, the root
/// graph as the current graph, nothing of an enclosing construct in force) for as long as it
/// lives, and back to where it was. Step two builds one module's declarations from inside
/// another's body: everything the builder keeps of "where it is" is saved here.
class Builder::UnitContext {
  public:
    UnitContext(Builder &builder, ModuleUnit &unit)
        : self_(builder), state_(builder.unitState_), module_(builder.module_),
          diags_(builder.diags_), tree_(builder.tree_), graph_(builder.currGraph_),
          nodeScope_(builder.nodeScope_), graphScope_(builder.graphScope_),
          decoratedScope_(builder.decoratedScope_), templateScope_(builder.templateScope_),
          bindings_(builder.typeBindings_), depth_(builder.instantiationDepth_),
          synced_(builder.synced_), varied_(builder.varied_),
          declaresVariable_(builder.declaresVariable_),
          calleeAllowed_(builder.genericCalleeAllowed_), lastSynced_(builder.lastSyncedNode_),
          refOrigin_(builder.refOrigin_), namespacePath_(builder.namespacePath_),
          usingFrames_(builder.usingFrames_) {
        builder.enterUnitTopLevel(unit);
    }
    ~UnitContext() {
        self_.unitState_            = state_;
        self_.module_               = module_;
        self_.diags_                = diags_;
        self_.tree_                 = tree_;
        self_.currGraph_            = graph_;
        self_.nodeScope_            = nodeScope_;
        self_.graphScope_           = graphScope_;
        self_.decoratedScope_       = decoratedScope_;
        self_.templateScope_        = templateScope_;
        self_.typeBindings_         = std::move(bindings_);
        self_.instantiationDepth_   = depth_;
        self_.synced_               = synced_;
        self_.varied_               = varied_;
        self_.declaresVariable_     = declaresVariable_;
        self_.genericCalleeAllowed_ = calleeAllowed_;
        self_.lastSyncedNode_       = lastSynced_;
        self_.refOrigin_            = refOrigin_;
        self_.namespacePath_        = std::move(namespacePath_);
        self_.usingFrames_          = std::move(usingFrames_);
    }
    UnitContext(const UnitContext &)            = delete;
    UnitContext &operator=(const UnitContext &) = delete;

  private:
    Builder &self_;
    UnitState *state_;
    module_ptr_t module_;
    diagnostics_ptr_t diags_;
    GCT::Tree *tree_;
    compile_graph_ptr_t graph_;
    node_scope_ptr_t nodeScope_;
    graph_scope_ptr_t graphScope_;
    decorated_scope_ptr_t decoratedScope_;
    template_scope_ptr_t templateScope_;
    camel::core::type::type_bindings_t bindings_;
    size_t depth_;
    bool synced_, varied_, declaresVariable_, calleeAllowed_;
    node_handle_t lastSynced_;
    camel::source::origin_id_t refOrigin_;
    std::vector<std::string> namespacePath_;
    std::vector<const std::vector<Reference> *> usingFrames_;
};

namespace {
/// The namespaces of a qualified name (`A::B` of `A::B::f`).
std::vector<std::string> namespacesOf(const std::string &name) { return Reference(name).paths(); }
} // namespace

bool Builder::inModule(
    const camel::core::module::module_ptr_t &module, const std::function<void(Builder &)> &body,
    const diagnostics_ptr_t &diags) {
    const auto unit = program_->units_.find(module.get());
    if (unit == program_->units_.end()) {
        return false;
    }
    Builder &target = builderFor(*unit->second);
    if (&target != this) {
        return target.inModule(module, body, diags);
    }
    GuardScope guardScope(*this);
    TagScope tagScope(*this);
    ResourceConflictScope conflictScope(*this);
    UnitContext context(*this, *unit->second);
    // The sides of a rule are functions of the module's top level: no decorator is around them
    // (docs/reference/tags.cn.md 1), as for the declarations built above.
    AttrScope attrs(currentAttrs_, camel::core::attr::kNoAttrs);
    if (diags != nullptr) {
        diags_ = diags;
    }
    body(*this);
    return true;
}

std::vector<std::string> Builder::namespacesOf(const TopLevelDeclaration &declaration) const {
    // An operator overload says its block apart from its name (GCT::Tree::namespaceOf).
    if (const auto *path = declaration.unit->tree->namespaceOf(declaration.gct)) {
        return *path;
    }
    return ::camel::compile::gir::namespacesOf(declaration.names.front());
}

namespace {

/// Whether a name was written in the program (the compiler names its temporaries with a
/// number or a `$`).
bool isWrittenName(const std::string &name) {
    return !name.empty() && !std::isdigit(static_cast<unsigned char>(name.front())) &&
           name.front() != '$';
}

/// Whether the rule set type this module declares says its transform reads a rule's callee name and
/// calls *that* function, never the rule's right side: such a family has nothing to bind its
/// pattern's names with, so its rules may not read them
/// (`SemanticDiag::RuleRightUsesOuterVariable`).
///
/// The fact is a mark on the rule set type (`#calls_its_callee`, stdlib/rewrite.cml), beside
/// `#ruleset`, and not a name the compiler keeps a list of: a module that adds a rule set of this
/// shape writes the mark once, where it declares its type. `jvp`'s rules are not marked this way:
/// `jvp` calls the right side itself, once with the operands and then with what it answers, so its
/// rules write `x` and `w` on the right side and must (`modules/transforms/jvp.cpp`). `vmap`'s are:
/// the batched graph has no unbatched value to give the outer arrow, so the transform reads the
/// rule's `rhsCallee` and calls the named function with the batch
/// (`modules/transforms/vmap.cpp`), and a rule that reads `x` has nothing to read.
bool familyCallsOnlyItsCallee(const camel::core::module::Module &module) {
    const std::optional<camel::core::tag::TagId> tag =
        camel::core::tag::find("rewrite", "calls_its_callee");
    if (!tag.has_value()) {
        return false;
    }
    const camel::core::tag::Decl *declaration = camel::core::tag::get(*tag);
    if (declaration == nullptr || declaration->key == camel::core::attr::kNoKey) {
        return false;
    }
    const camel::core::attr::AttrSetId facts =
        camel::core::tag::ofDeclaration(module, Reference("RuleSet"));
    if (facts == camel::core::attr::kNoAttrs) {
        return false;
    }
    return camel::core::attr::valueOf(facts, declaration->key) != camel::core::attr::kNoValue;
}

} // namespace

Builder::ProgramState::~ProgramState() {
    // The unit builders hold the scopes and graphs of the units they built; they go first. The
    // scope trees they leave behind are released next: a scope owns the scopes entered under it,
    // each of those owns its parent, and the generic templates a template scope holds own the
    // scopes and graphs of their declarations. A tree no builder holds any more would keep all of
    // that alive after the program is done.
    unitBuilders_.clear();
    for (auto &entry : units_) {
        ModuleUnit *unit = entry.second.get();
        if (unit == nullptr) {
            continue;
        }
        if (unit->nodeScope) {
            unit->nodeScope->releaseTree();
        }
        if (unit->graphScope) {
            unit->graphScope->releaseTree();
        }
        if (unit->decoratedScope) {
            unit->decoratedScope->releaseTree();
        }
        if (unit->templateScope) {
            unit->templateScope->releaseTree();
        }
    }
}

std::string Builder::qualifiedName(const ModuleUnit &unit, const std::string &name) {
    return unit.entry ? name : std::format("{}::{}", unit.module->name(), name);
}

Builder &Builder::builderFor(ModuleUnit &unit) {
    auto &slot = program_->unitBuilders_[&unit];
    if (!slot) {
        slot = std::unique_ptr<Builder>(new Builder(*program_, context_, unit));
    }
    return *slot;
}

Builder::Builder(ProgramState &program, const context_ptr_t &context, ModuleUnit &unit)
    : context_(camel::core::context::Context::handleOf(context)),
      draftOwners_(&ensureDraftOwners(*context_)), draftOwnersScope_(*draftOwners_),
      program_(&program) {
    enterUnitTopLevel(unit);
    // The unit's scopes and tree stay with it, but outside a build scope it holds no report sink:
    // a rule instantiated after the build reports to the run's channel, as it did with one builder.
    diags_ = nullptr;
}

Builder::UnitState &Builder::unitStateOf(ModuleUnit &unit) {
    auto &slot = program_->unitStates_[&unit];
    if (!slot) {
        slot       = std::make_unique<UnitState>();
        slot->unit = &unit;
    }
    return *slot;
}

void Builder::enterUnitTopLevel(ModuleUnit &unit) {
    unitState_            = &unitStateOf(unit);
    module_               = unit.module;
    diags_                = unit.diags;
    tree_                 = unit.tree;
    recorder_             = static_cast<camel::compile::SemanticRecorder *>(
        context_ ? context_->semanticRecorder() : nullptr);
    // The builder stands on the program root at a unit's top level; a top-level value's build
    // moves to the unit's own top graph (`buildTopLevelValue`). A function declared at the top
    // level is a subgraph of the root.
    currGraph_            = program_->rootGraph_;
    nodeScope_            = unit.nodeScope;
    graphScope_           = unit.graphScope;
    decoratedScope_       = unit.decoratedScope;
    templateScope_        = unit.templateScope;
    typeBindings_         = {};
    instantiationDepth_   = 0;
    synced_               = false;
    varied_               = false;
    declaresVariable_     = false;
    genericCalleeAllowed_ = false;
    lastSyncedNode_       = {};
    namespacePath_.clear();
    // The `using namespace` of the module's top level are in force everywhere in it.
    usingFrames_.clear();
    if (unit.tree != nullptr && unit.tree->root() != nullptr) {
        if (const auto *usings = unit.tree->usingsOf(unit.tree->root())) {
            usingFrames_.push_back(usings);
        }
    }
}

Builder &Builder::of(const context_ptr_t &context) {
    GUARD(context != nullptr, "The graph builder of a program needs its context.");
    auto &session = context->graphBuildSession();
    if (!session) {
        // The context's own program declares its modules into the context's export table: other
        // readers of the program (the semantic analysis, definition lookups) see the same names.
        session = std::make_shared<Builder>(context, context->programExports());
    }
    return *std::static_pointer_cast<Builder>(session);
}

void Builder::claimRootNodesFromSource(size_t firstNode) {
    const auto *sourceContext = context_ != nullptr ? context_->sourceContext().get() : nullptr;
    const std::size_t count   = program_->rootGraph_->view().nodeSlotCount();
    if (program_->rootNodeOwners_.size() < count) {
        program_->rootNodeOwners_.resize(count, nullptr);
    }
    if (sourceContext == nullptr) {
        for (std::size_t id = firstNode; id < count; ++id) {
            if (program_->rootNodeOwners_[id] == nullptr) {
                program_->rootNodeOwners_[id] = currentUnit();
            }
        }
        return;
    }
    std::unordered_map<std::string, const ModuleUnit *> unitOfFile;
    for (const ModuleUnit *unit : program_->unitOrder_) {
        if (unit->module != nullptr) {
            unitOfFile.emplace(unit->module->path(), unit);
        }
    }
    const camel::graph::DraftGraphAdapter view(program_->rootGraph_->view());
    for (std::size_t id = firstNode; id < count; ++id) {
        if (program_->rootNodeOwners_[id] != nullptr) {
            continue;
        }
        const ModuleUnit *owner = currentUnit();
        if (view.contains(static_cast<camel::graph::NodeRef>(id))) {
            const auto origin = static_cast<camel::source::origin_id_t>(
                view.originOf(static_cast<camel::graph::NodeRef>(id)));
            if (origin != camel::source::kInvalidOriginId) {
                const std::string file = sourceContext->pathForOrigin(origin);
                if (!file.empty()) {
                    const auto found = unitOfFile.find(file);
                    if (found != unitOfFile.end()) {
                        owner = found->second;
                    }
                }
            }
        }
        // A node written in no module's file was made by the build, not by a unit's source: the
        // link makes capture ports and the call of the entry that way. It is the current unit's,
        // and the reading counts them apart so that "the current unit's" never quietly becomes a
        // place a node of another unit hides.
        program_->rootNodeOwners_[id] = owner;
    }
}

Builder::SegmentOutline Builder::segmentOutline() const {
    SegmentOutline outline;
    if (program_->rootGraph_ == nullptr) {
        return outline;
    }
    // A graph is walked once: a body that is also listed as a nested graph of another would
    // otherwise be counted twice and its children walked twice with it.
    std::unordered_set<const DraftGraphBuilder *> walked;
    std::function<void(const compile_graph_ptr_t &, const ModuleUnit *)> claim;
    claim = [&](const compile_graph_ptr_t &graph, const ModuleUnit *inherited) {
        if (!walked.insert(graph.get()).second) {
            return;
        }
        const auto found = program_->rootSubGraphOwners_.find(graph.get());
        const ModuleUnit *owner =
            found != program_->rootSubGraphOwners_.end() ? found->second : inherited;
        // A graph another program's build added to the same builder is not this program's.
        if (owner != nullptr && !isProgramUnit(owner)) {
            return;
        }
        outline.ownerOf[static_cast<std::uint32_t>(camel::runtime::toValue(graph->graphId()))] =
            owner;
        if (owner != nullptr) {
            ++outline.graphs[owner];
        }
        for (const compile_graph_ptr_t &child : graph->subGraphs()) {
            claim(child, owner);
        }
    };
    outline.ownerOf[static_cast<std::uint32_t>(
        camel::runtime::toValue(program_->rootGraph_->graphId()))] = currentUnit();
    for (const compile_graph_ptr_t &graph : program_->rootGraph_->subGraphs()) {
        claim(graph, currentUnit());
    }
    return outline;
}

Builder::UnitOwnership Builder::unitOwnership() const {
    const auto *sourceContext = context_ != nullptr ? context_->sourceContext().get() : nullptr;
    if (sourceContext == nullptr || program_->rootGraph_ == nullptr) {
        return {};
    }
    // The file an origin is written in: a node's owner is the module that file belongs to, and the
    // two are one reading only when they name the same path.
    const auto fileOf = [sourceContext](camel::source::origin_id_t origin) -> std::string {
        return origin == camel::source::kInvalidOriginId ? std::string{}
                                                         : sourceContext->pathForOrigin(origin);
    };
    size_t nodeCount       = 0;
    size_t unownedNodes    = 0;
    size_t sourcelessNodes = 0;
    size_t crossNodes      = 0;
    UnitOwnership::CrossUnit firstCrossNode;
    // The root read through the face both representations share, so the answers are the graph's
    // own.
    const camel::graph::DraftGraphAdapter view(program_->rootGraph_->view());
    for (const camel::graph::NodeRef ref : view.nodes()) {
        ++nodeCount;
        const ModuleUnit *owner =
            ref < program_->rootNodeOwners_.size() ? program_->rootNodeOwners_[ref] : nullptr;
        if (owner == nullptr) {
            ++unownedNodes;
            continue;
        }
        const std::string file =
            fileOf(static_cast<camel::source::origin_id_t>(view.originOf(ref)));
        if (file.empty()) {
            // A node the build made itself (a port, a constant folded out of one) has no file to be
            // attributed to; it belongs to the unit whose build made it.
            ++sourcelessNodes;
            continue;
        }
        if (file == owner->module->path()) {
            continue;
        }
        ++crossNodes;
        if (!firstCrossNode.present) {
            firstCrossNode.id        = ref;
            firstCrossNode.owner     = owner->module->name();
            firstCrossNode.writtenIn = file;
            firstCrossNode.present   = true;
        }
    }
    size_t graphCount     = 0;
    size_t unownedGraphs  = 0;
    size_t crossGraphs    = 0;
    size_t instanceGraphs = 0;
    std::vector<std::string> instanceOwners;
    UnitOwnership::CrossUnit firstCrossGraph;
    for (const compile_graph_ptr_t &graph : program_->rootGraph_->subGraphs()) {
        const auto found = program_->rootSubGraphOwners_.find(graph.get());
        const ModuleUnit *owner =
            found != program_->rootSubGraphOwners_.end() ? found->second : nullptr;
        if (owner != nullptr && !isProgramUnit(owner)) {
            continue;
        }
        ++graphCount;
        if (owner == nullptr) {
            ++unownedGraphs;
            continue;
        }
        // An instance's body is the template's: it belongs to the unit that asked for it while its
        // nodes are written in the declaring unit's file, and the two naming different files is the
        // point. Who asked is the reading a unit's piece of the program needs, so it is named here.
        if (program_->genericInstanceGraphs_.contains(graph.get())) {
            ++instanceGraphs;
            const std::string &asker = owner->module->name();
            if (std::find(instanceOwners.begin(), instanceOwners.end(), asker) ==
                instanceOwners.end()) {
                instanceOwners.push_back(asker);
            }
            continue;
        }
        const std::string file = fileOf(
            static_cast<camel::source::origin_id_t>(
                sourceContext->debugMap().graphOrigin(graph->graphId())));
        if (file.empty() || file == owner->module->path()) {
            continue;
        }
        ++crossGraphs;
        if (!firstCrossGraph.present) {
            firstCrossGraph.id =
                static_cast<std::uint32_t>(camel::runtime::toValue(graph->graphId()));
            firstCrossGraph.owner     = owner->module->name();
            firstCrossGraph.writtenIn = file;
            firstCrossGraph.present   = true;
        }
    }
    // ---- The segments: a unit's piece of the program, and whether those pieces refer to each
    // other ----
    //
    // A segment is a unit's part of the program: the root subgraphs it owns and the graphs nested
    // in them (an inner function of a body is the body's unit's). This is the boundary a compile
    // per unit and a cache entry are cut on, so the reading below answers the two questions the
    // cache design turns on: how many segments there are, and whether a segment's graphs refer to
    // another segment's.
    const SegmentOutline outline = segmentOutline();
    std::size_t segmentTotal     = 0;
    std::vector<std::string> segmentNames;
    for (const ModuleUnit *unit : programUnits()) {
        const auto found = outline.graphs.find(unit);
        if (found == outline.graphs.end()) {
            continue;
        }
        segmentTotal += found->second;
        segmentNames.push_back(unit->module->name());
    }
    // A call names its callee by value as a `GraphId`, so a reference that lands in another segment
    // is one a segment cannot carry alone: it would have to name a graph the loaded program
    // numbers, and the number only exists once the segments are one program again.
    std::size_t crossRefs   = 0;
    std::size_t callSites   = 0;
    std::size_t payloadRefs = 0;
    UnitOwnership::CrossSegment firstCrossRef;
    std::unordered_set<const DraftGraphBuilder *> scanned;
    std::function<void(const compile_graph_ptr_t &, const ModuleUnit *)> scan;
    scan = [&](const compile_graph_ptr_t &graph, const ModuleUnit *inherited) {
        if (!scanned.insert(graph.get()).second) {
            return;
        }
        const auto found = program_->rootSubGraphOwners_.find(graph.get());
        const ModuleUnit *owner =
            found != program_->rootSubGraphOwners_.end() ? found->second : inherited;
        if (owner != nullptr && !isProgramUnit(owner)) {
            return;
        }
        // A graph names another graph in a node payload: a call names its callee, an operator body
        // names the graphs it runs. Those are the numbers a segment would have to carry, so they
        // are what this reading counts -- once per graph, from the payload table the draft keeps.
        const camel::graph::DraftGraphAdapter view(graph->view());
        for (const camel::graph::NodeRef ref : view.nodes()) {
            if (view.kindOf(ref) == camel::graph::NodeKind::Call) {
                ++callSites;
            }
        }
        for (const camel::runtime::GraphId referenced : graph->view().payloadGraphs()) {
            ++payloadRefs;
            const auto target = outline.ownerOf.find(
                static_cast<std::uint32_t>(camel::runtime::toValue(referenced)));
            if (target == outline.ownerOf.end() || target->second == owner) {
                continue;
            }
            ++crossRefs;
            if (!firstCrossRef.present) {
                firstCrossRef.graph =
                    static_cast<std::uint32_t>(camel::runtime::toValue(graph->graphId()));
                firstCrossRef.from = owner != nullptr ? owner->module->name() : std::string("?");
                firstCrossRef.referenced =
                    static_cast<std::uint32_t>(camel::runtime::toValue(referenced));
                firstCrossRef.to =
                    target->second != nullptr ? target->second->module->name() : std::string("?");
                firstCrossRef.present = true;
            }
        }
        for (const compile_graph_ptr_t &child : graph->subGraphs()) {
            scan(child, owner);
        }
    };
    for (const compile_graph_ptr_t &graph : program_->rootGraph_->subGraphs()) {
        scan(graph, currentUnit());
    }
    UnitOwnership ownership;
    ownership.nodes                      = static_cast<std::uint32_t>(nodeCount);
    ownership.unownedNodes               = static_cast<std::uint32_t>(unownedNodes);
    ownership.sourcelessNodes            = static_cast<std::uint32_t>(sourcelessNodes);
    ownership.crossUnitNodes             = static_cast<std::uint32_t>(crossNodes);
    ownership.firstCrossNode             = std::move(firstCrossNode);
    ownership.graphs                     = static_cast<std::uint32_t>(graphCount);
    ownership.unownedGraphs              = static_cast<std::uint32_t>(unownedGraphs);
    ownership.crossUnitGraphs            = static_cast<std::uint32_t>(crossGraphs);
    ownership.instanceGraphs             = static_cast<std::uint32_t>(instanceGraphs);
    ownership.instanceOwners             = std::move(instanceOwners);
    ownership.firstCrossGraph            = std::move(firstCrossGraph);
    ownership.segments                   = static_cast<std::uint32_t>(outline.graphs.size());
    ownership.segmentNames               = std::move(segmentNames);
    ownership.segmentGraphs              = static_cast<std::uint32_t>(segmentTotal);
    ownership.payloadGraphReferences     = static_cast<std::uint32_t>(payloadRefs);
    ownership.crossSegmentReferences     = static_cast<std::uint32_t>(crossRefs);
    ownership.callSites                  = static_cast<std::uint32_t>(callSites);
    ownership.firstCrossSegmentReference = std::move(firstCrossRef);
    return ownership;
}

void Builder::reportUnitOwnership() const {
    // Nothing is walked when the line would not be written: this is a reading, not a build step.
    if (!::Logger::ShouldEmit(::LogLevel::Info, "UnitOwnership")) {
        return;
    }
    const auto *sourceContext = context_ != nullptr ? context_->sourceContext().get() : nullptr;
    if (sourceContext == nullptr || program_->rootGraph_ == nullptr) {
        return;
    }
    const UnitOwnership ownership = unitOwnership();
    const auto join               = [](const std::vector<std::string> &names) {
        std::string joined;
        for (const std::string &name : names) {
            if (!joined.empty()) {
                joined += ",";
            }
            joined += name;
        }
        return joined;
    };
    const std::string crossNode  = ownership.firstCrossNode.present
                                       ? std::format(
                                             "node {} owned by {} but written in {}",
                                             ownership.firstCrossNode.id,
                                             ownership.firstCrossNode.owner,
                                             ownership.firstCrossNode.writtenIn)
                                       : std::string("none");
    const std::string crossGraph = ownership.firstCrossGraph.present
                                       ? std::format(
                                             "graph {} owned by {} but written in {}",
                                             ownership.firstCrossGraph.id,
                                             ownership.firstCrossGraph.owner,
                                             ownership.firstCrossGraph.writtenIn)
                                       : std::string();
    const std::string crossRef   = ownership.firstCrossSegmentReference.present
                                       ? std::format(
                                             "graph {} ({}) names graph {} ({}) in a payload",
                                             ownership.firstCrossSegmentReference.graph,
                                             ownership.firstCrossSegmentReference.from,
                                             ownership.firstCrossSegmentReference.referenced,
                                             ownership.firstCrossSegmentReference.to)
                                       : std::string();
    CAMEL_LOG_INFO_S(
        "UnitOwnership",
        "root nodes {} (unowned {}, no file {}, cross-unit {}); root subgraphs {} (unowned {}, "
        "cross-unit {}, generic instances {}, asked by {}); segments {} ({}); segment graphs {}; "
        "payload graph refs {} (cross-segment {}); call sites {}; first cross-unit: {}{}{}",
        ownership.nodes,
        ownership.unownedNodes,
        ownership.sourcelessNodes,
        ownership.crossUnitNodes,
        ownership.graphs,
        ownership.unownedGraphs,
        ownership.crossUnitGraphs,
        ownership.instanceGraphs,
        ownership.instanceOwners.empty() ? std::string("none") : join(ownership.instanceOwners),
        ownership.segments,
        ownership.segmentNames.empty() ? std::string("none") : join(ownership.segmentNames),
        ownership.segmentGraphs,
        ownership.payloadGraphReferences,
        ownership.crossSegmentReferences,
        ownership.callSites,
        crossNode,
        crossGraph.empty() ? "" : "; ",
        crossRef.empty() ? crossGraph : crossRef);
}

void Builder::reportProgramReferences() const {
    if (!program_->programFrozen_ || program_->programGraphs_.empty()) {
        return;
    }
    if (!::Logger::ShouldEmit(::LogLevel::Info, "ProgramReferences")) {
        return;
    }
    // The program is the graphs the freeze recorded, and its segments are the units those graphs
    // belong to. A graph's owner is the unit whose build made it (`program_->rootSubGraphOwners_`);
    // a graph the table does not name belongs to the entry unit, because that is the unit the
    // program is built from.
    std::unordered_map<const ModuleUnit *, std::size_t> segmentGraphs;
    std::unordered_map<camel::runtime::GraphId, const ModuleUnit *> ownerOfGraphId;
    for (const compile_graph_ptr_t &graph : program_->programGraphs_) {
        const auto found = program_->rootSubGraphOwners_.find(graph.get());
        const ModuleUnit *owner =
            found != program_->rootSubGraphOwners_.end() ? found->second : currentUnit();
        ownerOfGraphId[graph->graphId()] = owner;
        if (owner != nullptr) {
            ++segmentGraphs[owner];
        }
    }
    std::size_t segmentTotal = 0;
    std::string segmentNames;
    for (const ModuleUnit *unit : program_->unitOrder_) {
        const auto found = segmentGraphs.find(unit);
        if (found == segmentGraphs.end()) {
            continue;
        }
        segmentTotal += found->second;
        if (!segmentNames.empty()) {
            segmentNames += ",";
        }
        segmentNames += unit->module->name();
    }
    // One reference per entry of a graph's reference table. What it means for the cache: the same
    // segment, another segment (the reference the segment cannot carry alone), or a graph the
    // frozen program does not hold (pruning took it, and the body still names it).
    std::size_t sameSegment   = 0;
    std::size_t crossSegment  = 0;
    std::size_t notInProgram  = 0;
    std::size_t namelessFuncs = 0;
    std::string firstCross;
    std::string firstNotInProgram;
    for (const compile_graph_ptr_t &graph : program_->programGraphs_) {
        const auto found = program_->rootSubGraphOwners_.find(graph.get());
        const ModuleUnit *owner =
            found != program_->rootSubGraphOwners_.end() ? found->second : currentUnit();
        const camel::graph::DraftGraphAdapter view(graph->view());
        for (const camel::graph::NodeRef ref : view.nodes()) {
            if (view.kindOf(ref) != camel::graph::NodeKind::Func) {
                continue;
            }
            if (camel::runtime::isValid(graph->view().calleeIdOf(ref))) {
                continue;
            }
            // A FUNC node that names no callee yet. It calls nothing the graph stores: whatever it
            // becomes is decided when the function value is built, so it is not a reference of the
            // graph and is counted here so that an empty reference count is read as what it is.
            ++namelessFuncs;
        }
        for (const camel::runtime::GraphId referenced : graph->view().payloadGraphs()) {
            const auto target = ownerOfGraphId.find(referenced);
            if (target == ownerOfGraphId.end()) {
                ++notInProgram;
                if (firstNotInProgram.empty()) {
                    firstNotInProgram = std::format(
                        "graph {} ({}) names graph {} (no graph of the frozen program)",
                        camel::runtime::toText(graph->graphId()),
                        owner != nullptr ? owner->module->name() : std::string("?"),
                        camel::runtime::toText(referenced));
                }
                continue;
            }
            if (target->second == owner) {
                ++sameSegment;
                continue;
            }
            ++crossSegment;
            if (firstCross.empty()) {
                firstCross = std::format(
                    "graph {} ({}) names graph {} ({}) in its reference table",
                    camel::runtime::toText(graph->graphId()),
                    owner != nullptr ? owner->module->name() : std::string("?"),
                    camel::runtime::toText(referenced),
                    target->second != nullptr ? target->second->module->name() : std::string("?"));
            }
        }
    }
    CAMEL_LOG_INFO_S(
        "ProgramReferences",
        "program graphs {}; segments {} ({}); graph references {} (same segment {}, cross-segment "
        "{}, not in program {}); funcs naming no callee {}; first cross-segment: {}; first not in "
        "program: {}",
        program_->programGraphs_.size(),
        segmentGraphs.size(),
        segmentNames.empty() ? std::string("none") : segmentNames,
        sameSegment + crossSegment + notInProgram,
        sameSegment,
        crossSegment,
        notInProgram,
        namelessFuncs,
        firstCross.empty() ? std::string("none") : firstCross,
        firstNotInProgram.empty() ? std::string("none") : firstNotInProgram);
}

// ---- Step one: declare ----

void Builder::declareModule(const module_ptr_t &module, GCT::Tree &tree, diagnostics_ptr_t diags) {
    ensureRootGraph();
    // A module's catalogue declaration facts were read from its record by the context's program
    // (the only program whose declarations are read from records before parsing): a program of
    // its own declares the same module from the same facts.
    adoptCatalogueDeclarations(*module);
    // The tags and resources a record states outside the declaration catalogue are declared
    // before the module's names are read: a declaration row of the module may name one of them.
    declareCatalogueAuxRows(module);
    if (program_->nameTable_.find(module.get()) == nullptr) {
        // A module declared without its name phase (a unit restored from the cache): read its
        // names from the tree now. The table is the one the name phase builds, so the export set
        // is still read in one place.
        declareNames(module, tree);
    }
    auto &slot = program_->units_[module.get()];
    if (!slot) {
        slot = std::make_unique<ModuleUnit>();
        program_->unitOrder_.push_back(slot.get());
        ModuleUnit &fresh    = *slot;
        fresh.module         = module;
        fresh.tree           = &tree;
        fresh.diags          = diags;
        fresh.entry          = context_ && context_->mainModule() == module;
        fresh.nodeScope      = node_scope_t::create();
        fresh.graphScope     = graph_scope_t::create();
        fresh.decoratedScope = decorated_scope_t::create();
        fresh.templateScope  = template_scope_t::create();
    }
    ModuleUnit &unit = *slot;
    // A unit's declarations and their graphs are built by the unit's own builder: its scopes and
    // its current tree, diagnostics and graph stay there, while the program's tables are shared.
    Builder &target = builderFor(unit);
    if (&target != this) {
        target.declareModule(module, tree, diags);
        return;
    }
    // A signature is read here, before any body is built, and a type in it may be a `match type`
    // whose guard decides it (`func f(x: ShapeOf<string>)`) or whose case names a tag: both have to
    // be answerable here too, or the type would look like one no case selects.
    GuardScope guardScope(*this);
    TagScope tagScope(*this);
    // And it records the pairs of function types one type variable is asked for, which are judged
    // once every body is measured: a type in a top-level declaration is read here too
    // (resource_conflict.h).
    ResourceConflictScope conflictScope(*this);
    recorder_ = static_cast<camel::compile::SemanticRecorder *>(
        context_ ? context_->semanticRecorder() : nullptr);

    UnitContext context(*this, unit);
    declareUnitNodes(unit, tree);
    // The pending rows of the names the unit's fact rows and pending rows share are read with its
    // declaration: the declaration's names find the fact rows and do not ask the pending store, so
    // the read stands here, before the interface freezes and the hit row counts the rows.
    if (program_->eagerPendingNames_.find(module.get()) != program_->eagerPendingNames_.end()) {
        const std::vector<std::string> names = program_->eagerPendingNames_.at(module.get());
        // The unit's operator groups wait for these reads (a name in this map defers their
        // export): a read the declaration makes while it is read waits for the same export, so
        // no rule of a name is exported on its own before the ones its source puts beside it
        // are read. The map entry goes when the reads are done or when one of them throws.
        struct PendingNames {
            ProgramState *program;
            const camel::core::module::Module *module;
            ~PendingNames() { program->eagerPendingNames_.erase(module); }
        } pendingNames{program_, module.get()};
        for (const std::string &name : names) {
            ensurePending(*module, name);
        }
        // The read above declared the pending rows of the unit's mixed names into its operator
        // groups; the export the declaration deferred (`declareUnitNodes`) stands here.
        program_->eagerPendingNames_.erase(module.get());
        exportNativeOperators();
    }
    // The declarations are complete and their signatures are the ones the bodies will be built
    // against: the interface the cache reads and writes is taken here, before any body exists.
    freezeDeclaredInterface(unit);
    // A program of its own takes the hit body the context's program read for a unit: the
    // declarations stand as its tree states them and the function graphs are the body's,
    // loaded at this program's encoding. No record is read here and none is written.
    takeContextUnitBodyHit(unit);
    // A record whose body carries no graph is answered here, for a unit that declares its
    // functions and builds none of their bodies: a module of types and templates or the ambient
    // prelude. A unit whose bodies are in its record is read at its build.
    readDeclarationRecord(unit);
}

void Builder::declareUnitNodes(ModuleUnit &unit, GCT::Tree &tree, std::size_t from) {
    // The declarations of the unit are read against the unit's scopes, its diagnostics and its
    // tree; the caller keeps them in force (the scopes are the caller's for the whole declaration).
    const GCT::node_ptr_t &root = tree.root();
    try {
        // The generic functions of the top level are templates; the other functions get their
        // graphs (with their declared types, without bodies) from the DECL nodes the
        // construction tree puts ahead of everything else.
        const bool savedDeclaringTopLevel = declaringTopLevelTemplates_;
        declaringTopLevelTemplates_       = true;
        try {
            registerGenericTemplates(root, from);
        } catch (...) {
            declaringTopLevelTemplates_ = savedDeclaringTopLevel;
            throw;
        }
        declaringTopLevelTemplates_ = savedDeclaringTopLevel;
        for (size_t i = from; i < root->size(); ++i) {
            const GCT::node_ptr_t &child = root->at(i);
            if (child->type() != GCT::NodeKind::DECL) {
                continue;
            }
            try {
                visitDeclNode(child);
            } catch (const BuildAbortException &) {
                // Reported (a redeclaration); the declaration is left out.
            }
        }
        // The prelude operators the unit's record states as facts: their rows were not parsed and
        // are no declarations of the tree, so their rules are given the URI, the signature and the
        // call form here, with the declarations the tree has, before the operator groups are
        // exported and the claims of the prelude are checked. The facts are declared once: a
        // later call reads only the declarations the unit gained and its groups already hold the
        // rules the facts made.
        declareCatalogueNativeOperators(unit);
        // The body-less declarations are exported as the operator groups of their names once
        // all of them have been read: the group of a name is its set of overloads (design
        // principles 14.2). A module written in Camel otherwise exports through the program's
        // table; an operator group is the module's own, as it is for a C++ module. The name
        // table read the export list: a declaration the module does not export is a private
        // operator of the module.
        // A name whose fact rows and pending rows mix reads its pending rows with the
        // declaration (`declareModule`), after the facts are in the unit's group: the export
        // waits for that read so the group holds a name's rules in the order of the source, facts
        // and parsed declarations together. A read the declaration makes while it is read waits
        // for the same export, so the facts are not exported on their own before the rules their
        // source puts beside them are read.
        const bool pendingNamesWait = program_->eagerPendingNames_.find(unit.module.get()) !=
                                      program_->eagerPendingNames_.end();
        if (!pendingNamesWait) {
            exportNativeOperators();
        }
        // The `#impl` functions of this module, once every body-less declaration of it is
        // known: each kernel is checked against the function it stands for, and the function's
        // body graph is recorded as the semantic body a call does not use (design principles
        // 8.8).
        resolveImplDeclarations(root, from);
        // What step two builds, in the order it is written.
        for (size_t i = from; i < root->size(); ++i) {
            const GCT::node_ptr_t &child = root->at(i);
            auto declaration             = std::make_unique<TopLevelDeclaration>();
            declaration->gct             = child;
            declaration->unit            = &unit;
            if (child->type() == GCT::NodeKind::EXPT) {
                // The export list is read by the name table; nothing follows from it here.
                continue;
            }
            if (child->type() == GCT::NodeKind::FUNC && child->nativeDeclaration()) {
                continue; // a declaration of an operator: no graph of its own
            }
            if (child->type() == GCT::NodeKind::FUNC) {
                FunctionType *declared = tt::as_ptr<FunctionType>(child->at(0)->dataType());
                if (isGenericHere(declared, child)) {
                    continue; // a template: its instances are built where they are called
                }
                // The graph its DECL made: found by the declared type object, like overloads.
                if (auto graphs = graphScope_->get(child->name(), false); graphs.has_value()) {
                    for (const auto &graph : **graphs) {
                        if (graph->funcType() == declared) {
                            declaration->graph = graph;
                        }
                    }
                }
                if (declaration->graph == nullptr) {
                    continue; // its declaration was refused
                }
                declaration->names = {child->name()};
                // The signature the declaration writes, before any body settles it: the name the
                // environment table gives this function (model.cn.md 27: a name comes from the
                // declaration and is fixed), taken here while the declared type still reads it.
                declaration->declaredSignature = declared->toString();
                if (!unit.entry) {
                    // Shown with its module wherever it is shown (dumps, diagnostics, the
                    // debugger), unless it is the entry module's (design principles 14.2).
                    declaration->graph->setName(qualifiedName(unit, child->name()));
                }
                program_->topLevelFunctions_[declaration->graph.get()] = declaration.get();
                unit.declarations.push_back(std::move(declaration));
                continue;
            }
            camel::compile::name::collectTopLevelBoundNames(child, declaration->names);
            if (declaration->names.empty()) {
                continue; // a `using`, a type: nothing to build
            }
            declaration->isVar = child->type() == GCT::NodeKind::VARI;
            for (const std::string &name : declaration->names) {
                // A second declaration of a name is reported where it is built.
                unit.values.try_emplace(name, declaration.get());
            }
            unit.declarations.push_back(std::move(declaration));
        }
        exportDeclarations(false);
        // Whether the module marks a type with the standard `#ruleset` tag is read from the
        // construction tree here, after the names and tag exports are in place and before any body
        // (and its rule entries) exists: the rules registered while the body is built read it from
        // the unit, and so does the entry of every rule that is instantiated, registered here from
        // its declaration (`registerDeclaredRules`) -- the same step cold and on a cache hit.
        unit.declaresRuleSet =
            camel::compile::gir::moduleDeclaresRuleSet(*unit.module, exports(), tree);
        registerDeclaredRules(unit);
        // A namespace block whose tags no declaration there can take reports at the tag, even
        // when no declaration of the block reached tagFactsOf (an empty or non-function block).
        try {
            validateNamespaceScopes();
        } catch (const BuildAbortException &) {
        }
    } catch (const BuildAbortException &) {
        // Reported where it was raised.
    } catch (Diagnostic &d) {
        diags_->add(std::move(d));
    }
}

void Builder::declarePendingUnit(const module_ptr_t &module, ModuleUnit &unit, std::size_t from) {
    if (module == nullptr || unit.tree == nullptr) {
        return;
    }
    Builder &target = builderFor(unit);
    if (&target != this) {
        target.declarePendingUnit(module, unit, from);
        return;
    }
    // The declarations of the rows read on demand are read the way the unit's first declaration
    // read its declarations. The interface the unit froze when it was declared from the record's
    // interface stays, and the declaration record is not read again: the record stated the
    // interface the unit has, and the rows just read are the rows that interface was written
    // from (units.cn.md 6).
    // The rules the rows just read are declarations the unit did not hold when it was first
    // declared: its rules' operator URIs resolved then without them, so the answer it remembers
    // is the one of a unit that declared fewer rules than it has now.
    unit.resolvedRulesDone = false;
    unit.resolvedRules.clear();
    GuardScope guardScope(*this);
    TagScope tagScope(*this);
    ResourceConflictScope conflictScope(*this);
    recorder_ = static_cast<camel::compile::SemanticRecorder *>(
        context_ ? context_->semanticRecorder() : nullptr);
    UnitContext context(*this, unit);
    declareUnitNodes(unit, *unit.tree, from);
}

// ---- Step two: build ----

std::string Builder::shownName(const TopLevelDeclaration &declaration) const {
    std::string name;
    for (const std::string &candidate : declaration.names) {
        if (isWrittenName(candidate)) {
            name = candidate;
            break;
        }
    }
    if (name.empty() && !declaration.names.empty()) {
        name = declaration.names.front();
    }
    if (declaration.unit != nullptr && module_ && declaration.unit->module != module_) {
        return std::format("{}::{}", declaration.unit->module->name(), name);
    }
    return name;
}

void Builder::reportValueCycle(const TopLevelDeclaration &declaration) {
    // The chain from where the declaration started to be built to the reference that asks
    // for it again, each with where it is declared.
    const auto start =
        std::find(program_->buildStack_.begin(), program_->buildStack_.end(), &declaration);
    std::string chain;
    for (auto it = start; it != program_->buildStack_.end(); ++it) {
        const std::string where = sourceLocationOf((*it)->gct->origin());
        chain += shownName(**it) + (where.empty() ? "" : " (" + where + ")") + " -> ";
    }
    chain += shownName(declaration);
    // A function in the chain is named as the function; the value that closes it is the one
    // whose node would need itself.
    const TopLevelDeclaration *value = &declaration;
    if (declaration.graph != nullptr) {
        for (auto it = start; it != program_->buildStack_.end(); ++it) {
            if ((*it)->graph == nullptr) {
                value = *it;
                break;
            }
        }
    }
    auto diag = diags_->of(SemanticDiag::ModuleValueCycle);
    diag.atOrigin(
        refOrigin_ != camel::source::kInvalidOriginId ? refOrigin_ : declaration.gct->origin());
    diag.commit(shownName(*value), chain);
    throw BuildAbortException();
}

void Builder::buildTopLevelValue(TopLevelDeclaration &declaration) {
    // Top-level values are not part of any `static` expansion, even when one asks for a value
    // whose build reaches here: entering an explicit empty scope says so instead of relying on
    // a member default. `buildTopLevelValueNamed` reaches this entry through delegation.
    StaticExpansionScope emptyScope(*this, nullptr);
    switch (declaration.state) {
    case BuildState::Built:
        return;
    case BuildState::Failed:
        // Its error was reported; what uses it follows from that error.
        throw BuildAbortException();
    case BuildState::Building:
        // The reference that asks for it is in this builder's module, so the cycle is named from
        // here; the declaration's own builder is not the one that needs an answer.
        reportValueCycle(declaration);
    case BuildState::Declared:
        break;
    }
    // A declaration is built by its own unit's builder, wherever it is asked for: the unit's
    // scopes and per-build state stay in force, and the tables it writes are the program's.
    if (declaration.unit != nullptr) {
        Builder &target = builderFor(*declaration.unit);
        if (&target != this) {
            target.buildTopLevelValue(declaration);
            return;
        }
    }
    GuardScope guardScope(*this);
    TagScope tagScope(*this);
    ResourceConflictScope conflictScope(*this);
    declaration.state = BuildState::Building;
    program_->buildStack_.push_back(&declaration);
    UnitContext context(*this, *declaration.unit);
    // A declaration of the top level: no decorator is around it (docs/reference/tags.cn.md 1).
    AttrScope attrs(currentAttrs_, camel::core::attr::kNoAttrs);
    // Built in the namespace it is declared in, with the `using namespace` of its blocks.
    namespacePath_ = namespacesOf(declaration);
    UsingScope usings(*this, declaration.unit->tree->usingsOf(declaration.gct));
    // Every unit's top value is built in that unit's top graph, the entry's included; the nodes
    // reach the program root by the splice `assembleProgram` makes.
    const compile_graph_ptr_t topGraph = ensureUnitTopGraph(*declaration.unit);
    currGraph_                         = topGraph;
    const size_t firstNode             = topGraph->view().nodeSlotCount();
    try {
        (void)visit(declaration.gct);
        reportTopLevelValueEffect(declaration, firstNode, topGraph);
        declaration.state = BuildState::Built;
        if (declaration.isVar) {
            for (const std::string &name : declaration.names) {
                if (const auto cell = declaration.unit->nodeScope->get(name, false);
                    cell.has_value()) {
                    moduleVariableResources_[*cell] =
                        camel::compile::name::moduleQualifiedKey(*declaration.unit->module, name);
                }
            }
        }
    } catch (...) {
        declaration.state = BuildState::Failed;
        for (const std::string &name : declaration.names) {
            if (!nodeScope_->has(name, false)) {
                poisonedNames_[nodeScope_].insert(name);
            }
        }
        program_->buildStack_.pop_back();
        throw;
    }
    program_->buildStack_.pop_back();
}

void Builder::reportTopLevelValueEffect(
    const TopLevelDeclaration &declaration, size_t firstNode, const compile_graph_ptr_t &graph) {
    // A module's top level holds the values it declares; a statement that writes outside the
    // program belongs in a function or in the entry (design principles 14.1). The top level is
    // evaluated once, when the module is loaded -- in every program that imports it, whether or
    // not it reads the value -- so a printing or writing call written here would run before
    // `main` starts. The question asked of the nodes of this build is the narrow one: which of
    // them **writes**, not which of them has an effect. A read is a dependence and not a write,
    // and a module that declares a box of its own is a value like any other -- `state::ref`
    // allocates a resource and writes nothing -- so neither is a statement to move into a
    // function (design principles 14.1). `writesOutsideAtLoad` states the test; the diagnostic
    // names the value it was written in.
    auto &draft = graph->transaction().edit();
    for (draft_node_ref_t id = static_cast<draft_node_ref_t>(firstNode); id < draft.nodeSlotCount();
         ++id) {
        if (!draft.alive(id)) {
            continue;
        }
        if (!writesOutsideAtLoad(graph.get(), draft.ref(id))) {
            continue;
        }
        if (!topLevelEffectsReported_.insert(draft.ref(id)).second) {
            continue; // a declaration built inside this one reported it
        }
        diags_->of(SemanticDiag::TopLevelValueHasEffect)
            .atOrigin(draft.nodeOrigin(id))
            .commit(shownName(declaration));
        return;
    }
}

void Builder::spliceUnitTopGraphs(const std::vector<ModuleUnit *> &order) {
    if (!program_->rootGraph_) {
        return;
    }
    struct Candidate {
        ModuleUnit *unit = nullptr;
        compile_graph_ptr_t graph;
        std::vector<node_handle_t> nodes;
        std::vector<node_handle_t> ports;
        std::unordered_set<gc_node_ref_t> skip;
        std::unordered_map<gc_node_ref_t, gc_node_ref_t> targets;
        size_t base = 0;
    };
    std::unordered_set<node_handle_t> capturePorts;
    for (const auto &[graph, captured] : capturedValues_) {
        (void)graph;
        for (const CapturedValue &value : captured) {
            capturePorts.insert(value.port);
        }
    }
    std::vector<Candidate> candidates;
    for (ModuleUnit *unit : order) {
        if (unit == nullptr || !unit->topGraph || unit->topGraph == program_->rootGraph_) {
            continue;
        }
        Candidate candidate;
        candidate.unit    = unit;
        candidate.graph   = unit->topGraph;
        const auto &draft = candidate.graph->view();
        for (draft_node_ref_t id = 0; id < draft.nodeSlotCount(); ++id) {
            if (!draft.alive(id)) {
                continue;
            }
            const node_handle_t node = candidate.graph->view().ref(id);
            if (capturePorts.contains(node)) {
                candidate.ports.push_back(node);
                candidate.skip.insert(id);
            } else {
                candidate.nodes.push_back(node);
            }
        }
        unit->topGraphInfo.present    = true;
        unit->topGraphInfo.topGraphId = camel::runtime::toValue(candidate.graph->graphId());
        unit->topGraphInfo.nodeMap.clear();
        candidates.push_back(std::move(candidate));
    }
    if (candidates.empty()) {
        return;
    }

    // Targets of the copied nodes are ids in the root the clone is about to append; they are
    // not handles yet, because `view().ref` answers the null handle for a node not made.
    std::unordered_map<node_handle_t, gc_node_ref_t> topTarget;
    size_t nextRoot = program_->rootGraph_->view().nodeSlotCount();
    for (Candidate &candidate : candidates) {
        candidate.base = nextRoot;
        for (const node_handle_t node : candidate.nodes) {
            const gc_node_ref_t targetId = static_cast<gc_node_ref_t>(nextRoot++);
            topTarget.emplace(node, targetId);
            candidate.targets.emplace(nodeIdOf(node), targetId);
        }
    }

    struct Resolved {
        DraftGraphBuilder *graph = nullptr;
        gc_node_ref_t id         = 0;
    };
    std::function<std::optional<Resolved>(node_handle_t, int)> resolve =
        [&](node_handle_t node, int depth) -> std::optional<Resolved> {
        GUARD(node != nullptr, "A unit top graph's capture has no origin.");
        GUARD(depth < 64, "A unit top graph's capture chain does not end at a value.");
        const DraftGraphBuilder *graph = nodeGraphOf(node);
        if (graph == program_->rootGraph_.get()) {
            if (capturePorts.contains(node)) {
                const auto origin = captureOriginOf_.find(node);
                if (origin != captureOriginOf_.end()) {
                    return resolve(origin->second, depth + 1);
                }
            }
            return Resolved{program_->rootGraph_.get(), nodeIdOf(node)};
        }
        if (isTopLevelGraph(graph)) {
            if (capturePorts.contains(node)) {
                const auto origin = captureOriginOf_.find(node);
                GUARD(
                    origin != captureOriginOf_.end(),
                    "A unit top graph's capture port has no origin in the capture table.");
                return resolve(origin->second, depth + 1);
            }
            const auto target = topTarget.find(node);
            if (target != topTarget.end()) {
                return Resolved{program_->rootGraph_.get(), target->second};
            }
            return std::nullopt;
        }
        return Resolved{const_cast<DraftGraphBuilder *>(graph), nodeIdOf(node)};
    };

    std::unordered_map<node_handle_t, gc_node_ref_t> portTargetIds;
    for (Candidate &candidate : candidates) {
        for (const node_handle_t port : candidate.ports) {
            const auto target = resolve(port, 0);
            GUARD(
                target.has_value() && target->graph == program_->rootGraph_.get(),
                "A unit top graph's capture port has no root value after the splice.");
            portTargetIds.emplace(port, target->id);
            candidate.targets[nodeIdOf(port)] = target->id;
        }
    }
    std::unordered_map<node_handle_t, gc_node_ref_t> rootPortIds;
    if (auto rootCaptures = capturedValues_.find(program_->rootGraph_.get());
        rootCaptures != capturedValues_.end()) {
        for (const CapturedValue &captured : rootCaptures->second) {
            const auto target = resolve(captured.port, 0);
            if (target.has_value() && target->graph == program_->rootGraph_.get()) {
                rootPortIds.emplace(captured.port, target->id);
            }
        }
    }

    for (Candidate &candidate : candidates) {
        const auto baseNow =
            static_cast<gc_node_ref_t>(program_->rootGraph_->view().nodeSlotCount());
        GUARD(
            baseNow == candidate.base,
            "A unit top graph splice found the root's node count moved under it.");
        camel::runtime::DraftGraphCloneOptions options;
        options.nodeTargets = &candidate.targets;
        options.skipNodes   = &candidate.skip;
        (void)cloneDraftGraphIntoDraft(
            program_->rootGraph_->transaction(),
            candidate.graph->transaction(),
            0,
            options);
        for (const node_handle_t node : candidate.nodes) {
            const auto target = topTarget.find(node);
            GUARD(target != topTarget.end(), "A copied unit top node has no root node.");
            const gc_node_ref_t targetId   = target->second;
            const node_handle_t rootHandle = program_->rootGraph_->view().ref(targetId);
            GUARD(
                rootHandle != nullptr,
                "A copied unit top node is not in the root after the clone.");
            if (program_->rootNodeOwners_.size() <= targetId) {
                program_->rootNodeOwners_.resize(targetId + 1, nullptr);
            }
            program_->rootNodeOwners_[targetId] = candidate.unit;
            // A cloned node is a new node of the root: the builder-side facts the node was
            // registered with travel with it, the same way its payload and edges do.
            if (candidate.graph->hasFuncTarget(node)) {
                program_->rootGraph_->registerFuncTarget(
                    rootHandle,
                    candidate.graph->funcTarget(node));
            }
            if (candidate.graph->hasDrefTarget(node)) {
                program_->rootGraph_->registerDrefTarget(
                    rootHandle,
                    candidate.graph->drefTarget(node));
            }
            if (const auto *oper = candidate.graph->operTarget(node)) {
                program_->rootGraph_->registerOperTarget(rootHandle, *oper);
            }
            candidate.unit->topGraphInfo.nodeMap.emplace_back(node, rootHandle);
        }
        for (const compile_graph_ptr_t &sub : candidate.graph->subGraphs()) {
            if (sub == nullptr || sub == program_->rootGraph_) {
                continue;
            }
            const compile_graph_ptr_t outer = sub->outerGraph();
            if (outer == candidate.graph) {
                sub->setOuterGraph(program_->rootGraph_);
            }
            program_->rootGraph_->addSubGraph(sub);
            if (!program_->rootSubGraphOwners_.contains(sub.get())) {
                program_->rootSubGraphOwners_[sub.get()] = candidate.unit;
                noteUnitBuilt(candidate.unit);
            }
        }
        // The builder-side graph reference lists are what the encoder reads (the draft's own
        // lists are not the same thing): a call a top node holds names its callee in them, so
        // they travel to the root with the nodes. A graph a function value the root holds names
        // is not copied here: the encoder reads that table from the root's own static slots, the
        // same way a commit re-encodes it from the live ones.
        for (const compile_graph_ptr_t &dep : candidate.graph->dependencyGraphs()) {
            program_->rootGraph_->addDependencyGraph(dep);
        }
        for (const compile_graph_ptr_t &ref : candidate.graph->ruleGraphs()) {
            program_->rootGraph_->addRuleGraphRef(ref);
        }
    }

    // A root capture port was a placeholder for a value of a unit top graph; the value is a root
    // node now, so the root's nodes name it directly and the placeholder goes.
    if (!rootPortIds.empty()) {
        auto &rootDraft = program_->rootGraph_->transaction().edit();
        std::unordered_map<gc_node_ref_t, gc_node_ref_t> portIds;
        for (const auto &[port, target] : rootPortIds) {
            portIds[nodeIdOf(port)] = target;
        }
        const auto rewrite = [&](std::span<const gc_node_ref_t> inputs,
                                 std::vector<gc_node_ref_t> &out) {
            out.assign(inputs.begin(), inputs.end());
            for (gc_node_ref_t &ref : out) {
                const auto found = portIds.find(ref);
                if (found != portIds.end()) {
                    ref = found->second;
                }
            }
        };
        std::vector<gc_node_ref_t> rewritten;
        for (gc_node_ref_t id = 0; id < rootDraft.nodeSlotCount(); ++id) {
            if (!rootDraft.alive(id)) {
                continue;
            }
            rewrite(rootDraft.normInputsOf(id), rewritten);
            rootDraft.setNormInputs(id, rewritten);
            rewrite(rootDraft.withInputsOf(id), rewritten);
            rootDraft.setWithInputs(id, rewritten);
            rewrite(rootDraft.orderInputsOf(id), rewritten);
            rootDraft.setOrderInputs(id, rewritten);
            rewrite(rootDraft.syncInputsOf(id), rewritten);
            rootDraft.setSyncInputs(id, rewritten);
        }
        for (const auto &[port, target] : rootPortIds) {
            (void)target;
            rootDraft.eraseNode(nodeIdOf(port));
        }
    }

    // The root's capture ports were placeholders for values of unit top graphs: their nodes are
    // erased above, and the frame slots they held go with them. A slot that no live node names
    // is not a value of the root, so the root's frame is its values' slots, in their order: a
    // build from source and a build whose bodies came back from the cache give the root the
    // same frame, the same bytes.
    {
        auto &rootDraft     = program_->rootGraph_->transaction().edit();
        const auto oldTypes = rootDraft.runtimeSlotTypes();
        if (oldTypes.size() > 1) {
            std::vector<bool> held(oldTypes.size(), false);
            for (draft_node_ref_t id = 0; id < rootDraft.nodeSlotCount(); ++id) {
                const camel::runtime::DraftNodeHeader *header = rootDraft.header(id);
                if (header != nullptr && header->dataIndex > 0 &&
                    static_cast<size_t>(header->dataIndex) < held.size()) {
                    held[static_cast<size_t>(header->dataIndex)] = true;
                }
            }
            std::vector<camel::runtime::gc_slot_idx_t> remap(oldTypes.size(), 0);
            std::vector<camel::core::type::Type *> kept;
            kept.reserve(oldTypes.size());
            kept.push_back(oldTypes[0]);
            bool dropped = false;
            for (size_t slot = 1; slot < oldTypes.size(); ++slot) {
                if (!held[slot]) {
                    dropped = true;
                    continue;
                }
                remap[slot] = static_cast<camel::runtime::gc_slot_idx_t>(kept.size());
                kept.push_back(oldTypes[slot]);
            }
            if (dropped) {
                for (draft_node_ref_t id = 0; id < rootDraft.nodeSlotCount(); ++id) {
                    const camel::runtime::DraftNodeHeader *header = rootDraft.header(id);
                    if (header != nullptr && header->dataIndex > 0) {
                        rootDraft.setNodeDataIndex(
                            id,
                            remap[static_cast<size_t>(header->dataIndex)]);
                    }
                }
                rootDraft.setRuntimeSlotTypes(kept);
            }
        }
    }

    std::unordered_map<node_handle_t, node_handle_t> remap;
    for (const auto &[top, rootId] : topTarget) {
        const node_handle_t rootHandle = program_->rootGraph_->view().ref(rootId);
        if (rootHandle != nullptr) {
            remap.emplace(top, rootHandle);
        }
    }
    for (const auto &[port, rootId] : portTargetIds) {
        const node_handle_t rootHandle = program_->rootGraph_->view().ref(rootId);
        if (rootHandle != nullptr) {
            remap.emplace(port, rootHandle);
        }
    }
    for (const auto &[port, rootId] : rootPortIds) {
        const node_handle_t rootHandle = program_->rootGraph_->view().ref(rootId);
        if (rootHandle != nullptr) {
            remap.emplace(port, rootHandle);
        }
    }
    const auto mapNode = [&](node_handle_t node) -> node_handle_t {
        if (node == nullptr) {
            return nullptr;
        }
        const auto found = remap.find(node);
        return found != remap.end() ? found->second : node;
    };
    const auto isCapture = [&](node_handle_t node) { return capturePorts.contains(node); };

    auto remapKeyMap = [&](auto &table) {
        using Table = std::decay_t<decltype(table)>;
        Table updated;
        for (auto &entry : table) {
            const node_handle_t key = mapNode(entry.first);
            if (key != nullptr) {
                updated.emplace(key, std::move(entry.second));
            }
        }
        table.swap(updated);
    };
    auto remapSet = [&](auto &set) {
        using Set = std::decay_t<decltype(set)>;
        Set updated;
        for (const node_handle_t node : set) {
            const node_handle_t mapped = mapNode(node);
            if (mapped != nullptr) {
                updated.insert(mapped);
            }
        }
        set.swap(updated);
    };

    remapKeyMap(program_->topLevelValues_);
    remapKeyMap(originNames_);
    remapKeyMap(moduleVariableResources_);
    remapKeyMap(operatorOverloads_);
    remapKeyMap(typeFoldedValues_);
    remapKeyMap(arrayElementStatics_);
    remapKeyMap(constantNodes_);
    remapKeyMap(boundWithCallee_);
    remapKeyMap(boundWithOrigin_);
    remapKeyMap(defaultsOfValue_);
    remapKeyMap(writeNodes_);
    remapSet(negatedEqualities_);
    remapSet(narrowedValues_);
    remapSet(discardedValues_);
    remapSet(topLevelEffectsReported_);

    {
        std::unordered_map<node_handle_t, node_handle_t> updated;
        for (const auto &[key, value] : machinePortOrigin_) {
            if (isCapture(key) && key != nullptr &&
                (nodeGraphOf(key) == program_->rootGraph_.get() ||
                 isTopLevelGraph(nodeGraphOf(key)))) {
                continue;
            }
            const node_handle_t newKey   = mapNode(key);
            const node_handle_t newValue = mapNode(value);
            if (newKey != nullptr && newValue != nullptr) {
                updated.emplace(newKey, newValue);
            }
        }
        machinePortOrigin_.swap(updated);
    }
    {
        std::unordered_map<node_handle_t, node_handle_t> updated;
        for (const auto &[key, value] : captureOriginOf_) {
            if (isCapture(key) && key != nullptr &&
                (nodeGraphOf(key) == program_->rootGraph_.get() ||
                 isTopLevelGraph(nodeGraphOf(key)))) {
                continue;
            }
            const node_handle_t newKey   = mapNode(key);
            const node_handle_t newValue = mapNode(value);
            if (newKey != nullptr && newValue != nullptr) {
                updated.emplace(newKey, newValue);
            }
        }
        captureOriginOf_.swap(updated);
    }
    {
        std::unordered_map<DraftGraphBuilder *, std::vector<CapturedValue>> updated;
        for (auto &[graph, captured] : capturedValues_) {
            if (graph == program_->rootGraph_.get() || isTopLevelGraph(graph)) {
                continue;
            }
            std::vector<CapturedValue> values;
            values.reserve(captured.size());
            for (CapturedValue &value : captured) {
                value.origin = mapNode(value.origin);
                if (value.origin != nullptr) {
                    values.push_back(std::move(value));
                }
            }
            updated.emplace(graph, std::move(values));
        }
        capturedValues_.swap(updated);
    }
    {
        std::vector<CaptureSite> updated;
        for (CaptureSite &site : captureSites_) {
            if (site.caller && isTopLevelGraph(site.caller.get()) &&
                site.caller != program_->rootGraph_) {
                site.caller = program_->rootGraph_;
            }
            site.call = mapNode(site.call);
            if (site.call != nullptr) {
                updated.push_back(std::move(site));
            }
        }
        captureSites_.swap(updated);
    }
    {
        std::unordered_map<node_handle_t, std::vector<Argument>> updated;
        for (auto &[key, arguments] : boundWithArgs_) {
            const node_handle_t newKey = mapNode(key);
            if (newKey == nullptr) {
                continue;
            }
            for (Argument &argument : arguments) {
                argument.node = mapNode(argument.node);
            }
            updated.emplace(newKey, std::move(arguments));
        }
        boundWithArgs_.swap(updated);
    }
    {
        std::unordered_map<node_handle_t, node_handle_t> updated;
        for (const auto &[key, value] : loopStateWrites_) {
            const node_handle_t newKey   = mapNode(key);
            const node_handle_t newValue = mapNode(value);
            if (newKey != nullptr && newValue != nullptr) {
                updated.emplace(newKey, newValue);
            }
        }
        loopStateWrites_.swap(updated);
    }
    {
        std::unordered_map<node_handle_t, node_handle_t> updated;
        for (const auto &[key, value] : handedBackPlaces_) {
            const node_handle_t newKey   = mapNode(key);
            const node_handle_t newValue = mapNode(value);
            if (newKey != nullptr && newValue != nullptr) {
                updated.emplace(newKey, newValue);
            }
        }
        handedBackPlaces_.swap(updated);
    }
    {
        std::unordered_map<node_handle_t, std::vector<node_handle_t>> updated;
        for (auto &[key, parts] : callParts_) {
            const node_handle_t newKey = mapNode(key);
            if (newKey == nullptr) {
                continue;
            }
            for (node_handle_t &part : parts) {
                part = mapNode(part);
            }
            updated.emplace(newKey, std::move(parts));
        }
        callParts_.swap(updated);
    }
    {
        std::map<std::pair<node_handle_t, std::string>, node_handle_t> updated;
        for (const auto &[key, value] : staticAccessCache_) {
            const node_handle_t newKey   = mapNode(key.first);
            const node_handle_t newValue = mapNode(value);
            if (newKey != nullptr && newValue != nullptr) {
                updated.emplace(std::make_pair(newKey, key.second), newValue);
            }
        }
        staticAccessCache_.swap(updated);
    }
    {
        std::unordered_map<const void *, std::unordered_map<const void *, node_handle_t>> updated;
        for (const auto &[graphKey, nodes] : defaultNodes_) {
            DraftGraphBuilder *newGraph =
                const_cast<DraftGraphBuilder *>(static_cast<const DraftGraphBuilder *>(graphKey));
            if (newGraph != nullptr && isTopLevelGraph(newGraph) &&
                newGraph != program_->rootGraph_.get()) {
                newGraph = program_->rootGraph_.get();
            }
            auto &destination = updated[newGraph];
            for (const auto &[declaration, node] : nodes) {
                const node_handle_t mapped = mapNode(node);
                if (mapped != nullptr) {
                    destination.emplace(declaration, mapped);
                }
            }
        }
        defaultNodes_.swap(updated);
    }
    {
        std::vector<ValueSite> updated;
        for (ValueSite &site : valueSites_) {
            if (site.owner && isTopLevelGraph(site.owner.get()) &&
                site.owner != program_->rootGraph_) {
                site.owner = program_->rootGraph_;
            }
            site.node = mapNode(site.node);
            if (site.node != nullptr) {
                updated.push_back(std::move(site));
            }
        }
        valueSites_.swap(updated);
    }

    for (auto &[unit, builder] : program_->unitBuilders_) {
        (void)unit;
        if (builder) {
            builder->ssa_.remapNodes(remap);
        }
    }

    for (ModuleUnit *unit : order) {
        if (unit == nullptr || !unit->nodeScope) {
            continue;
        }
        for (auto &[name, node] : unit->nodeScope->map()) {
            (void)name;
            const node_handle_t mapped = mapNode(node);
            if (mapped != nullptr) {
                node = mapped;
            }
        }
        for (auto &exported : unit->exportedValues) {
            if (exported) {
                exported->node = mapNode(exported->node);
            }
        }
    }
}

void Builder::ensureFunctionBuilt(const compile_graph_ptr_t &graph) {
    const auto known = program_->topLevelFunctions_.find(graph.get());
    if (known == program_->topLevelFunctions_.end()) {
        return; // not a function of a module's top level: built where it is written
    }
    TopLevelDeclaration &declaration = *known->second;
    switch (declaration.state) {
    case BuildState::Built:
    case BuildState::Failed:
        return;
    case BuildState::Building: {
        // A recursive use, fine in itself; but a value that started to be built since the
        // function did is needed by the function's body and needs the function: a cycle.
        // The reference that asks is in this builder's module, so name the cycle from here.
        const auto at =
            std::find(program_->buildStack_.begin(), program_->buildStack_.end(), &declaration);
        for (auto it = at; it != program_->buildStack_.end(); ++it) {
            if ((*it)->graph == nullptr) {
                reportValueCycle(declaration);
            }
        }
        return;
    }
    case BuildState::Declared:
        break;
    }
    if (declaration.unit != nullptr) {
        Builder &target = builderFor(*declaration.unit);
        if (&target != this) {
            target.ensureFunctionBuilt(graph);
            return;
        }
    }
    GuardScope guardScope(*this);
    TagScope tagScope(*this);
    ResourceConflictScope conflictScope(*this);
    declaration.state = BuildState::Building;
    program_->buildStack_.push_back(&declaration);
    {
        UnitContext context(*this, *declaration.unit);
        AttrScope attrs(currentAttrs_, camel::core::attr::kNoAttrs);
        namespacePath_ = namespacesOf(declaration);
        UsingScope usings(*this, declaration.unit->tree->usingsOf(declaration.gct));
        try {
            (void)visitFuncNode(declaration.gct);
            declaration.state = BuildState::Built;
        } catch (const BuildAbortException &) {
            declaration.state = BuildState::Failed;
        } catch (Diagnostic &d) {
            diags_->add(std::move(d));
            declaration.state = BuildState::Failed;
        }
    }
    program_->buildStack_.pop_back();
}

bool Builder::buildTopLevelValueNamed(const std::string &name) {
    if (!module_) {
        return false;
    }
    const auto unit = program_->units_.find(module_.get());
    if (unit == program_->units_.end()) {
        return false;
    }
    const auto value = unit->second->values.find(name);
    if (value == unit->second->values.end() || value->second->state == BuildState::Built) {
        return false;
    }
    if (value->second->state == BuildState::Building) {
        // The reference that asked by name is here, not in the declaration's own builder.
        reportValueCycle(*value->second);
    }
    if (value->second->state == BuildState::Failed) {
        throw BuildAbortException();
    }
    Builder &target = builderFor(*unit->second);
    if (&target != this) {
        return target.buildTopLevelValueNamed(name);
    }
    buildTopLevelValue(*value->second);
    return true;
}

node_handle_t Builder::exportedValueNode(ExportedValue &value) {
    if (value.node == nullptr) {
        auto &declaration = *static_cast<TopLevelDeclaration *>(value.declaration);
        buildTopLevelValue(declaration);
        const auto node = declaration.unit->nodeScope->get(value.name, false);
        if (!node.has_value()) {
            throw BuildAbortException();
        }
        value.node = *node;
    }
    return value.node;
}

void Builder::buildModuleBody(ModuleUnit &unit) {
    UnitContext context(*this, unit);
    // A dropped body is written and read within the module it is written in (see droppedBodies_):
    // the nodes of a finished module's tree are gone, and their addresses are handed back to the
    // next module's tree.
    droppedBodies_.clear();
    droppedByPosition_.clear();
    try {
        reportImportNameConflicts();
    } catch (const BuildAbortException &) {
        unit.failed = true;
        return;
    }
    for (const auto &declaration : unit.declarations) {
        try {
            if (declaration->graph != nullptr) {
                ensureFunctionBuilt(declaration->graph);
            } else {
                buildTopLevelValue(*declaration);
            }
        } catch (const BuildAbortException &) {
            // Reported where it was raised; the next declaration is still built.
        } catch (Diagnostic &d) {
            diags_->add(std::move(d));
        }
    }
    try {
        exportDeclarations(true);
    } catch (const BuildAbortException &) {
    }
    // Every exported value is built by now; its entity says which node it is (the language
    // service reads its type there).
    for (const auto &value : unit.exportedValues) {
        if (value->node == nullptr) {
            if (const auto node = unit.nodeScope->get(value->name, false); node.has_value()) {
                value->node = *node;
            }
        }
    }
    // The module's top level is complete: a resource-generic function written there is checked
    // once, whether or not anything calls it.
    if (!unit.failed && !diags_->hasErrors()) {
        buildModuleDeclarationChecks(unit);
    }
}

void Builder::buildTopLevelValues(ModuleUnit &unit) {
    // A unit taken from the cache keeps its function graphs in the body, which carries no
    // top-level segment: the values are built from their declarations here, so the nodes a
    // cached function's captures and another unit's reads name exist before the program is
    // encoded. The function declarations are already Built and are skipped.
    UnitContext context(*this, unit);
    droppedBodies_.clear();
    droppedByPosition_.clear();
    for (const auto &declaration : unit.declarations) {
        if (declaration == nullptr || declaration->graph != nullptr) {
            continue;
        }
        try {
            buildTopLevelValue(*declaration);
        } catch (const BuildAbortException &) {
            // Reported where it was raised; the next declaration is still built.
        } catch (Diagnostic &d) {
            diags_->add(std::move(d));
        }
    }
    try {
        exportDeclarations(true);
    } catch (const BuildAbortException &) {
    }
    // Every exported value is built by now; its entity says which node it is (the language
    // service reads its type there).
    for (const auto &value : unit.exportedValues) {
        if (value->node == nullptr) {
            if (const auto node = unit.nodeScope->get(value->name, false); node.has_value()) {
                value->node = *node;
            }
        }
    }
}

// ---- Steps two and three for a closure of units ----

bool Builder::buildClosure(
    const module_ptr_t &module, bool callEntry, const std::string *entryFunction,
    FunctionType *expected) {
    // Only the program's own build reads the cache and marks a program being compiled: a
    // library, and a library built as a program of its own, are compiled apart from it.
    cacheReadEnabled_ = callEntry && entryFunction == nullptr;
    if (cacheReadEnabled_) {
        cacheProgram_ = true;
    }
    ensureRootGraph();
    const auto entryIt = program_->units_.find(module.get());
    if (entryIt == program_->units_.end()) {
        if (callEntry && entryFunction == nullptr) {
            cacheEntryCompiling_ = false;
        }
        return false;
    }
    // The entry unit's own builder builds its closure, its link and its entry call; the tables
    // the program shares are the same tables this builder reaches.
    Builder &target = builderFor(*entryIt->second);
    if (&target != this) {
        const bool ok = target.buildClosure(module, callEntry, entryFunction, expected);
        if (entryFunction != nullptr) {
            libraryEntryProblem_ = target.libraryEntryProblem_;
            if (ok) {
                // The program's builder is the one that owns the library's root graph; it says
                // whose entry the program was built for as well as the entry unit's builder does.
                libraryEntryFunction_ = *entryFunction;
                libraryEntryModule_ =
                    context_ != nullptr ? context_->moduleIdentity(*module) : module->name();
            }
        }
        if (callEntry && entryFunction == nullptr) {
            cacheEntryCompiling_ = false;
        }
        return ok;
    }
    if (entryFunction == nullptr) {
        const bool built = buildUnits(*entryIt->second, callEntry);
        if (callEntry) {
            // The entry program is done: a library built later reads its source as before.
            cacheEntryCompiling_ = false;
        }
        // The reading of what the guards of a `match type` cost: how many predicates ran, how many
        // were answered from the cache by (function, type arguments), and how many pairs that is.
        logPredicateCounts();
        return built;
    }
    // A library used as a program of its own: the entry call is made by the entry unit's builder,
    // which holds the per-build state of that unit; the program's caller still reads the problem
    // from this builder.
    libraryEntryFunction_ = *entryFunction;
    libraryEntryModule_ = context_ != nullptr ? context_->moduleIdentity(*module) : module->name();
    libraryEntryExpected_ = expected;
    struct ClearEntryFunction {
        std::string &name;
        FunctionType *&expected;
        ~ClearEntryFunction() {
            name.clear();
            expected = nullptr;
        }
    } clearEntryFunction{libraryEntryFunction_, libraryEntryExpected_};
    return buildUnits(*entryIt->second, true);
}

auto Builder::programUnits() const -> const std::vector<ModuleUnit *> & {
    // Before the program's build there is no closure to name: the units declared in this builder
    // are the program's. A library build on the same builder leaves the program's closure as the
    // program's build set it.
    return program_ != nullptr && !program_->programUnits_.empty() ? program_->programUnits_
                                                                   : program_->unitOrder_;
}

bool Builder::isProgramUnit(const ModuleUnit *unit) const {
    if (unit == nullptr || program_ == nullptr) {
        return false;
    }
    if (program_->programUnits_.empty()) {
        return std::find(program_->unitOrder_.begin(), program_->unitOrder_.end(), unit) !=
               program_->unitOrder_.end();
    }
    return program_->programUnitSet_.contains(unit);
}

std::uint32_t Builder::unitIndexOf(const ModuleUnit *unit) const {
    if (unit == nullptr) {
        return kNoUnitIndex;
    }
    // The order the walk took the units in, which is the order the segments are laid out in: that
    // is why this index, and not the unit's address, is what a table keeps.
    for (std::size_t i = 0; i < program_->unitOrder_.size(); ++i) {
        if (program_->unitOrder_[i] == unit) {
            return static_cast<std::uint32_t>(i);
        }
    }
    return kNoUnitIndex;
}

std::uint32_t Builder::unitIndexOf(const DraftGraphBuilder *graph) const {
    if (graph == nullptr) {
        return kNoUnitIndex;
    }
    const auto owner = program_->rootSubGraphOwners_.find(const_cast<DraftGraphBuilder *>(graph));
    return unitIndexOf(
        owner != program_->rootSubGraphOwners_.end() ? owner->second : currentUnit());
}

camel::source::origin_id_t Builder::graphOriginOf(const DraftGraphBuilder *graph) const {
    if (!graph) {
        return camel::source::kInvalidOriginId;
    }
    const auto sourceContext = context_ ? context_->sourceContext() : nullptr;
    if (!sourceContext) {
        return camel::source::kInvalidOriginId;
    }
    const std::uint32_t unitIndex = unitIndexOf(graph);
    const auto local = static_cast<std::uint32_t>(camel::runtime::toValue(graph->graphId()));
    if (unitIndex != kNoUnitIndex) {
        if (const auto origin = sourceContext->debugMap().unitGraphOrigin(unitIndex, local);
            origin != camel::source::kInvalidOriginId) {
            return origin;
        }
    }
    // No unit table answers -- a graph built outside the walk, or an entry a caller has only under
    // the program id: every registration fills both tables until the loader republishes one from
    // the other.
    return sourceContext->debugMap().graphOrigin(graph->graphId());
}
Builder::UnitGraphKey Builder::unitGraphKeyOf(const compile_graph_ptr_t &graph) const {
    if (!graph) {
        return UnitGraphKey{};
    }
    // Every graph has an owner in `program_->rootSubGraphOwners_`, and no graph is nested inside
    // another; a graph the table does not name is the unit being built, which is the only way one
    // is left.
    const auto owner = program_->rootSubGraphOwners_.find(graph.get());
    return UnitGraphKey{
        owner != program_->rootSubGraphOwners_.end() ? owner->second : currentUnit(),
        static_cast<uint32_t>(camel::runtime::toValue(graph->graphId()))};
}

Builder::UnitNumbers Builder::unitNumbers() const {
    UnitNumbers numbers;
    if (program_->rootGraph_ == nullptr) {
        return numbers;
    }
    // A graph id comes from one counter per context (`context.graphIds().allocate()`, builder.cpp
    // and builder_generics.cpp), so a unit built after another starts at a higher base and the ids
    // it gets are only its own up to that base. Two numbers per unit say what a compile per unit
    // needs to know: the base (which a load relocates) and a digest of the ids relative to it
    // (which must not depend on the order the units were built in).
    //
    // The counts before them say how much of the program is a unit's at all: a graph written down
    // as a unit's top-level one is `owned`; one made inside a body (`nested`) belongs to the unit
    // whose function holds it, which the ownership table does not say -- the segment walk does, by
    // handing a root subgraph's owner down to the graphs nested in it (`segmentOutline`), and that
    // walk is where `segmentGraphs` comes from. `graphs` is every graph of the program.
    struct Block {
        std::size_t count  = 0;
        std::uint32_t base = UINT32_MAX;
        std::uint32_t top  = 0;
    };
    std::unordered_map<const ModuleUnit *, Block> blocks;
    const auto idOf = [](const compile_graph_ptr_t &graph) {
        return static_cast<std::uint32_t>(camel::runtime::toValue(graph->graphId()));
    };
    std::size_t graphs = 0;
    std::size_t owned  = 0;
    for (const compile_graph_ptr_t &graph : program_->rootGraph_->subGraphs()) {
        const auto found = program_->rootSubGraphOwners_.find(graph.get());
        if (found != program_->rootSubGraphOwners_.end() && found->second != nullptr &&
            !isProgramUnit(found->second)) {
            continue;
        }
        ++graphs;
        if (found == program_->rootSubGraphOwners_.end() || found->second == nullptr) {
            continue;
        }
        ++owned;
        Block &entry = blocks[found->second];
        ++entry.count;
        entry.base = std::min(entry.base, idOf(graph));
        entry.top  = std::max(entry.top, idOf(graph));
    }
    // Order-independent, because the order the graphs inside a unit were made in is another
    // question: the digest answers only "is the set of the unit's own ids the same set".
    std::unordered_map<const ModuleUnit *, std::uint64_t> digests;
    for (const compile_graph_ptr_t &graph : program_->rootGraph_->subGraphs()) {
        const auto found = program_->rootSubGraphOwners_.find(graph.get());
        if (found == program_->rootSubGraphOwners_.end() || found->second == nullptr ||
            !isProgramUnit(found->second)) {
            continue;
        }
        std::uint64_t mixed = idOf(graph) - blocks[found->second].base;
        mixed               = (mixed ^ (mixed >> 30)) * 0xbf58476d1ce4e5b9ULL;
        mixed               = (mixed ^ (mixed >> 27)) * 0x94d049bb133111ebULL;
        digests[found->second] ^= (mixed ^ (mixed >> 31));
    }
    // The generic instances a unit asked for at the top level, by the name their graph carries. An
    // instance whose template has no name has no name either, and is not listed: a key made up for
    // it would be a key no other build answers the same way.
    std::unordered_map<const ModuleUnit *, std::vector<std::string>> instances;
    for (const compile_graph_ptr_t &graph : program_->rootGraph_->subGraphs()) {
        if (!program_->genericInstanceGraphs_.contains(graph.get()) || graph->name().empty()) {
            continue;
        }
        const auto found = program_->rootSubGraphOwners_.find(graph.get());
        if (found == program_->rootSubGraphOwners_.end() || found->second == nullptr ||
            !isProgramUnit(found->second)) {
            continue;
        }
        instances[found->second].push_back(graph->name());
    }
    for (auto &[unit, names] : instances) {
        std::sort(names.begin(), names.end());
        names.erase(std::unique(names.begin(), names.end()), names.end());
    }
    const SegmentOutline outline = segmentOutline();
    numbers.graphs               = static_cast<std::uint32_t>(graphs);
    numbers.owned                = static_cast<std::uint32_t>(owned);
    numbers.nested               = static_cast<std::uint32_t>(graphs - owned);
    numbers.segments             = static_cast<std::uint32_t>(outline.graphs.size());
    for (const ModuleUnit *unit : programUnits()) {
        const auto found = blocks.find(unit);
        if (found == blocks.end()) {
            continue;
        }
        UnitNumbers::Unit entry;
        entry.module         = unit->module.get();
        entry.functionGraphs = static_cast<std::uint32_t>(found->second.count);
        entry.base           = found->second.base;
        entry.span           = static_cast<std::uint32_t>(
            static_cast<std::uint64_t>(found->second.top) - found->second.base + 1);
        entry.contiguous  = entry.span == entry.functionGraphs;
        entry.relativeIds = digests[unit];
        if (const auto segment = outline.graphs.find(unit); segment != outline.graphs.end()) {
            entry.topLevelSegments = 1;
            entry.segmentGraphs    = segment->second;
        }
        if (const auto named = instances.find(unit); named != instances.end()) {
            entry.genericInstances = named->second;
        }
        numbers.units.push_back(std::move(entry));
    }
    return numbers;
}

void Builder::reportUnitNumbers() {
    if (program_->rootGraph_ == nullptr) {
        return;
    }
    const UnitNumbers numbers = unitNumbers();
    std::string line          = std::format(
        "graphs {} owned {} nested {} segments {}",
        numbers.graphs,
        numbers.owned,
        numbers.nested,
        numbers.segments);
    for (const UnitNumbers::Unit &unit : numbers.units) {
        line += std::format(
            "; {} graphs {} base {} span {} contiguous {} rel {:016x}",
            unit.module->name(),
            unit.functionGraphs,
            unit.base,
            unit.span,
            unit.contiguous ? 1 : 0,
            unit.relativeIds);
    }
    // The scope is Module on purpose: it is one the wall prints, so `-vv` alone shows this line
    // without asking for a scope by name.
    CAMEL_LOG_INFO_S("Module", "UnitNumbers {}", line);
}
// ---- The units' graphs become one program ----
void Builder::noteUnitBuilt(const ModuleUnit *unit) {
    if (program_ == nullptr || unit == nullptr) {
        return;
    }
    for (const ModuleUnit *seen : program_->linkOrder_) {
        if (seen == unit) {
            return;
        }
    }
    program_->linkOrder_.push_back(unit);
}

void Builder::linkUnits() {
    if (program_ == nullptr || program_->rootGraph_ == nullptr) {
        return;
    }
    // Every graph the program numbers, by the id the build gave it. A graph the build made before
    // any unit was in force -- the root graph, what the operator library makes -- belongs to no
    // unit: the numbering therefore starts with a stretch no unit owns, and a unit's stretch
    // begins after it. That stretch is a row like the others, which is bookkeeping and not an
    // exemption: every id the program has is in exactly one row.
    std::map<std::uint32_t, const ModuleUnit *> ownerOfGraph;
    std::uint32_t highest = 0;
    ownerOfGraph.emplace(
        static_cast<std::uint32_t>(camel::runtime::toValue(program_->rootGraph_->graphId())),
        nullptr);
    for (const auto &ownership : program_->rootSubGraphOwners_) {
        if (ownership.first == nullptr) {
            continue;
        }
        const auto id =
            static_cast<std::uint32_t>(camel::runtime::toValue(ownership.first->graphId()));
        ownerOfGraph[id] = ownership.second;
        highest          = std::max(highest, id);
    }
    // The rows: a maximal stretch of consecutive ids that one unit (or no unit) holds.
    std::vector<ProgramState::UnitBuild> rows;
    std::uint32_t unowned    = 0;
    const std::uint32_t span = highest + 1;
    for (std::uint32_t id = 0; id < span; ++id) {
        const auto found        = ownerOfGraph.find(id);
        const ModuleUnit *owner = found != ownerOfGraph.end() ? found->second : nullptr;
        const bool continues    = !rows.empty() && rows.back().owner == owner &&
                                  rows.back().firstGraphId + rows.back().graphCount == id;
        if (!continues) {
            ProgramState::UnitBuild row;
            row.owner        = owner;
            row.built        = owner != nullptr && !owner->failed;
            row.failed       = owner != nullptr && owner->failed;
            row.firstGraphId = id;
            rows.push_back(row);
        }
        ++rows.back().graphCount;
        if (owner == nullptr) {
            ++unowned;
        }
    }
    program_->unitBuilds_ = std::move(rows);

    // The assembly identity the numbering rests on: walking the units in the order `linkOrder_`
    // first handed a graph id to each, a unit's graphs are the next `count` ids from the base the
    // units before it left -- `id == base + local` -- and no id is missing in between. The rows
    // above keep their top-level owned counts; this walk reads the owner of every graph the
    // segment walk reaches (a body nested in a unit's function is that unit's, too), so a hole or
    // a stretch of another unit's inside a unit's ids is visible rather than rounded away.
    std::unordered_map<const ModuleUnit *, std::vector<std::uint32_t>> ownedIds;
    std::set<std::uint32_t> actualIds;
    const std::uint32_t rootId =
        static_cast<std::uint32_t>(camel::runtime::toValue(program_->rootGraph_->graphId()));
    actualIds.insert(rootId);
    const SegmentOutline outline = segmentOutline();
    for (const auto &entry : outline.ownerOf) {
        actualIds.insert(entry.first);
        if (entry.first != rootId && entry.second != nullptr) {
            ownedIds[entry.second].push_back(entry.first);
        }
    }
    for (auto &[unit, ids] : ownedIds) {
        std::sort(ids.begin(), ids.end());
    }
    std::uint32_t holes = 0;
    if (!actualIds.empty()) {
        const std::uint32_t last = *actualIds.rbegin();
        for (std::uint32_t id = 1; id <= last; ++id) {
            if (!actualIds.contains(id)) {
                ++holes;
            }
        }
    }
    // Graph ids start at 1 (0 is the invalid id), so the base is the first id a unit owns; every
    // id before it is the root graph or something the build made before a unit was in force. A
    // missing id before the first unit is a hole, not part of any unit's base.
    std::uint32_t base = 0;
    for (const auto &[unit, ids] : ownedIds) {
        if (!ids.empty()) {
            base = base == 0 ? ids.front() : std::min(base, ids.front());
        }
    }
    std::uint32_t offBase        = 0;
    std::uint32_t split = 0;
    std::uint32_t examinedUnits  = 0;
    std::uint32_t examinedGraphs = 0;
    std::unordered_set<const ModuleUnit *> ordered;
    for (const ModuleUnit *unit : program_->linkOrder_) {
        ordered.insert(unit);
        const auto found = ownedIds.find(unit);
        if (found == ownedIds.end() || found->second.empty()) {
            continue;
        }
        const std::vector<std::uint32_t> &ids = found->second;
        ++examinedUnits;
        examinedGraphs += static_cast<std::uint32_t>(ids.size());
        std::size_t stretches = 0;
        for (std::size_t at = 0; at < ids.size(); ++at) {
            if (at == 0 || ids[at] != ids[at - 1] + 1) {
                ++stretches;
            }
            if (ids[at] != base + static_cast<std::uint32_t>(at)) {
                ++offBase;
            }
        }
        if (stretches > 1) {
            ++split;
        }
        base += static_cast<std::uint32_t>(ids.size());
    }
    // A unit that owns graphs but is not in `linkOrder_` has been assembled outside the order the
    // numbering names; its graphs are reported with the units that are not at their base.
    for (const auto &[unit, ids] : ownedIds) {
        if (ordered.contains(unit) || ids.empty()) {
            continue;
        }
        ++examinedUnits;
        examinedGraphs += static_cast<std::uint32_t>(ids.size());
        offBase += static_cast<std::uint32_t>(ids.size());
    }
    program_->linkOffBase_        = offBase;
    program_->linkSplit_          = split;
    program_->linkHoles_          = holes;
    program_->linkExaminedUnits_  = examinedUnits;
    program_->linkExaminedGraphs_ = examinedGraphs;
    if (offBase != 0 || split != 0 || holes != 0) {
        CAMEL_LOG_WARN_S(
            "UnitAssembly",
            "the unit numbering is not the assembly {} names: offBase {} split {} holes {}; no "
            "reference is rewritten",
            "linkOrder_",
            offBase,
            split,
            holes);
    }
}

void Builder::reportUnitLink() const {
    std::uint32_t span    = 0;
    std::uint32_t unowned = 0;
    std::uint32_t unitIds = 0;
    std::map<const ModuleUnit *, std::size_t> stretchesOf;
    for (const ProgramState::UnitBuild &row : program_->unitBuilds_) {
        span += row.graphCount;
        if (row.owner == nullptr) {
            unowned += row.graphCount;
        } else {
            unitIds += row.graphCount;
            ++stretchesOf[row.owner];
        }
    }
    // The identity `linkUnits` checked against `linkOrder_`, kept with the program: a unit's graphs
    // at `base + local`, no unit split, no id missing; `linkUnits` says why when it is not.
    const std::uint32_t offBase = program_->linkOffBase_;
    const std::uint32_t split   = program_->linkSplit_;
    // What the rows account for, against what the outline says the segments hold. The unit rows and
    // the unowned row are read apart: the segment outline counts the graphs a segment holds, and a
    // graph no unit owns -- the root graph and what the build made before a unit was in force -- is
    // not in a segment, so it is neither added to the units' sum nor left out of the report. The
    // verdict is written out rather than left to be taken by subtraction: `yes` is the reading that
    // the numbering of the units is the numbering of the segments.
    const SegmentOutline outline = segmentOutline();
    std::uint32_t segmentGraphs  = 0;
    for (const auto &segment : outline.graphs) {
        segmentGraphs += segment.second;
    }
    std::uint32_t covered = 0;
    for (const ProgramState::UnitBuild &row : program_->unitBuilds_) {
        covered += row.graphCount;
    }
    const bool exactlyOnce      = program_->unitBuilds_.empty() ? covered == 0 : covered == span;
    const bool unitsAreSegments = unitIds == segmentGraphs;
    // A unit the rows missed shows here before anywhere else: the segments are what the outline
    // says the units are, so the two counts must agree, and both are printed.
    const bool rowsAreSegments = stretchesOf.size() == outline.graphs.size();
    CAMEL_LOG_INFO_S(
        "UnitLink",
        "units {}; segments {}; rows cover every segment {}; unit ids {} == segment graphs {} {}; "
        "unowned ids {} ({} = {} + {}); id ranges cover 0..{} exactly once {}; unit graphs not at "
        "base + local {} (examined {} units / {} graphs); units split across stretches {}; ids "
        "handed out {}, highest id {}",
        stretchesOf.size(),
        outline.graphs.size(),
        rowsAreSegments ? std::string("yes") : std::string("no"),
        unitIds,
        segmentGraphs,
        unitsAreSegments ? std::string("yes") : std::string("no"),
        unowned,
        span,
        unitIds,
        unowned,
        span == 0 ? 0 : span - 1,
        exactlyOnce ? std::string("true") : std::string("false"),
        offBase,
        program_->linkExaminedUnits_,
        program_->linkExaminedGraphs_,
        split,
        context_->graphIds().count(),
        span == 0 ? 0 : span - 1);
}
void Builder::freezeProgram() {
    program_->programGraphs_.clear();
    if (program_->rootGraph_ == nullptr) {
        program_->programFrozen_ = false;
        return;
    }
    for (const compile_graph_ptr_t &graph : program_->rootGraph_->subGraphs()) {
        program_->programGraphs_.push_back(graph);
    }
    program_->programFrozen_ = true;
}

bool Builder::pruneToTheProgram() {
    if (!program_->programFrozen_ || program_->rootGraph_ == nullptr) {
        return false;
    }
    std::unordered_set<const DraftGraphBuilder *> kept;
    kept.reserve(program_->programGraphs_.size());
    for (const compile_graph_ptr_t &graph : program_->programGraphs_) {
        kept.insert(graph.get());
    }
    std::vector<compile_graph_ptr_t> added;
    for (const compile_graph_ptr_t &graph : program_->rootGraph_->subGraphs()) {
        if (!kept.contains(graph.get())) {
            added.push_back(graph);
        }
    }
    for (const compile_graph_ptr_t &graph : added) {
        program_->rootGraph_->eraseSubGraph(graph);
    }
    return true;
}

std::vector<camel::core::RuleObject> Builder::resolvedRuleHeads(const ModuleUnit &unit) {
    if (unit.failed || unit.module == nullptr) {
        return {};
    }
    if (!unit.resolvedRulesDone) {
        unit.resolvedRules     = computeResolvedRuleHeads(unit);
        unit.resolvedRulesDone = true;
    }
    return unit.resolvedRules;
}

const camel::core::RuleObject *
Builder::resolvedRuleHeadOf(const ModuleUnit &unit, std::string_view name) {
    if (unit.failed || unit.module == nullptr) {
        return nullptr;
    }
    if (!unit.resolvedRulesDone) {
        unit.resolvedRules     = computeResolvedRuleHeads(unit);
        unit.resolvedRulesDone = true;
    }
    for (const camel::core::RuleObject &rule : unit.resolvedRules) {
        if (rule.name == name) {
            return &rule;
        }
    }
    return nullptr;
}

/// The rules a unit's module declares, with the operator URIs each head resolves to in this
/// program: the resolution `fileRuleHeads` files the index under, the writer writes a record's
/// rule rows from and the hit checks the record's rows against, so all three read one answer.
/// Resolved once per unit (`resolvedRuleHeads`) and kept on the unit.
std::vector<camel::core::RuleObject> Builder::computeResolvedRuleHeads(const ModuleUnit &unit) {
    // What each rule's left side names, resolved here: this is the phase where the module's names
    // are in scope and its operator groups exist, and the answer is a fact about the declaration,
    // not about an instance. The head is a token or a callee as the declaration wrote it
    // (`parse/ast/rule_head.cpp`); the token names one of the language's overloadable forms
    // (`overloadableOperatorGroup`, the table the compiler's own `+`/`-`/`*` come from) and the
    // callee names an entity of the module. An entity that is an operator group names every
    // operator the spelling can mean: `*` is the group `__mul__`, whose rules are `mul_d`, `mul_f`,
    // `mul_i32`, and a generic rule is one law over them all. An entity that is a function names no
    // operator -- the rule states its left side with a function of the ruleset, and the index has
    // nothing to file it under, which the reading of the index reports.
    std::vector<camel::core::RuleObject> rules;
    if (unit.failed || unit.module == nullptr) {
        return rules;
    }
    // The pool is keyed by the module's identity (`Context::moduleIdentity`), the key a unit's
    // record rows carry and the one the parser's diagnostics name their module by: two modules
    // called `lib` are two entries, and each is handed only its own heads.
    const std::string moduleKey =
        context_ != nullptr ? context_->moduleIdentity(*unit.module) : unit.module->name();
    rules = camel::core::ruleHeads(moduleKey);
    if (rules.empty()) {
        return rules;
    }
    const auto groupNamed = [&](const std::string &name) -> oper_group_ptr_t {
        // The answer a call of that name gets, asked of the same table a call's target is
        // read from: the program's exports for this module (its own declarations and the
        // names its imports bring, `ProgramExports::exportedEntity`), and then the built-in
        // module, which is where the language's own operators are declared.
        if (const auto entity = program_->exports_->exportedEntity(*unit.module, Reference(name));
            entity.has_value() && entity->isOperGroup()) {
            return entity->operGroup();
        }
        // A name the module imports by name stands for the exporting module's own
        // declaration: the sources its `import { name } from ...` bind, each asked for
        // the name it exports under.
        for (const auto &source : unit.module->namedImportSourcesOf(Reference(name))) {
            if (source == nullptr) {
                continue;
            }
            if (const auto entity = program_->exports_->exportedEntity(*source, Reference(name));
                entity.has_value() && entity->isOperGroup()) {
                return entity->operGroup();
            }
        }
        if (const auto builtins = context_->importModule(""); builtins != nullptr) {
            if (const auto entity = builtins->getNativeEntity(Reference(name));
                entity.has_value() && entity->isOperGroup()) {
                return entity->operGroup();
            }
        }
        return nullptr;
    };
    // A head that is not a name (`a.b`, an empty one) names no entity, and the rule is
    // refused where its left side is read; asking the exports for it would be a question
    // no table can answer.
    const auto isReferenceName = [](const std::string &name) {
        if (name.empty() ||
            !(std::isalpha(static_cast<unsigned char>(name.front())) || name.front() == '_')) {
            return false;
        }
        for (const char c : name) {
            if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '_')) {
                return false;
            }
        }
        return true;
    };
    for (camel::core::RuleObject &rule : rules) {
        std::string groupName = rule.head;
        bool token            = false;
        if (const auto byToken = camel::core::overloadableOperatorGroup(rule.head, rule.arity)) {
            groupName = std::string(*byToken);
            token     = true;
        } else if (!isReferenceName(rule.head)) {
            // Not a token and not a name: the left side is refused where it is read,
            // and no entity table has an answer for it.
            continue;
        }
        const oper_group_ptr_t group = groupNamed(groupName);
        if (group != nullptr) {
            for (const auto &entry : group->resolvers()) {
                if (entry.second == nullptr) {
                    continue;
                }
                rule.lhsOperatorUris.push_back(entry.first);
            }
            if (!token) {
                // The left side is written as a call, and the name it wrote is the word a
                // node answers by when the operator's URI ends in it (`tensor:add` is
                // `add`; `forward.cpp#ruleKeyOf`). A token names no such word.
                rule.lhsOperatorUris.push_back(rule.head);
            }
            continue;
        }
        // The name resolved to no group, but a declaration of the name may say which
        // operator it belongs to: `from 'std:op/idx_arr'` on `index_into_axis` makes that
        // function the operator whose own spelling is a bracket form a rule's left side
        // cannot be written with, so a call named `index_into_axis` at three operands is
        // that operator. The name, its operand count and the operator are the declaration's
        // own statement, kept where declarations are kept; this is the one place that
        // reading is used, and the count is the law's own -- not the operator's fewest.
        if (const auto named =
                camel::core::OperatorTable::instance().uriOfCallForm(rule.head, rule.arity);
            named.has_value()) {
            rule.lhsOperatorUris.push_back(*named);
        }
        // A head the tables place nothing for is filed under the name it was written with:
        // that is the key the operators whose law states them as a function are answered by
        // (`forward.cpp`'s rows), and a law no operator is about keeps its written name.
        rule.lhsOperatorUris.push_back(rule.head);
    }
    return rules;
}

void Builder::fileRuleHeads(ModuleUnit &unit) {
    // The unit is in error when it failed or carries errors, the reading `buildFrom` makes; the
    // filing below sets the flag it reads.
    const auto inError = [](const ModuleUnit *u) {
        return u->failed || (u->diags && u->diags->hasErrors());
    };
    // A transform finds a rule for a primitive by the head of the rule's left side, and the
    // family it asks is a module that marks a type it declares with the standard `#ruleset`
    // tag (`ruleset_tag.h`, read on the unit before its body was built). The heads were read while
    // the module's declarations were read (a rule's `__lhs` has no body at that stage, so nothing
    // here could read them); they are filed here, where the module and its diagnostics are in hand:
    // one index per module that wrote rules, read from the module's own pool. A second rule under
    // one head is refused rather than chosen by order -- in a family, and only there: a module that
    // declares no family keeps its rules as values a transform may be handed (`rewrite`,
    // `saturate`), two laws of one head written there are two writings whose choice is the
    // engine's, and no index is asked which of them applies. The pool is read and not emptied,
    // so a module built a second time in this process files the same rules again rather than
    // none.
    std::vector<camel::core::RuleObject> rules;
    bool family = false;
    if (!unit.failed && unit.module) {
        // The rules the module declares, with the operator URIs their heads resolve to: the same
        // resolution the record writes a rule's identity from and the hit checks the record
        // against (`resolvedRuleHeads`).
        rules = resolvedRuleHeads(unit);
        // The mark a module writes to say that these rules are one rule set: the standard
        // `#ruleset` tag on a type it declares (`stdlib/rewrite.cml`), read on the unit before its
        // body was built. Nothing here reads the module's name or the shape of a type, so a module
        // that declares an empty nominal struct without the mark declares no rule set and keeps its
        // rules as values a transform may be handed.
        family = unit.declaresRuleSet;
    }
    if (!rules.empty()) {
        const std::string ruleset = unit.module->name();
        // Every instantiated rule of a declaration has its entry -- and with it its head -- from
        // the moment the module is declared (`registerDeclaredRules`): the head is registered with
        // the entry, not attached to it afterwards. A rule of the declaration's list that is
        // instantiated and has no entry here is an internal error, not a rule filed without a
        // head: the match site files an engine instance at a node by the head, and a rule whose
        // head is unknown cannot be filed. A rule with no template side is an ordinary rule: its
        // entry is made beside its value (`settleRuleMaker`), or it has none and needs none (its
        // value carries its sides).
        const std::string moduleKey = context_->moduleIdentity(*unit.module);
        for (const camel::core::RuleObject &rule : rules) {
            if (!unit.declaredRuleEntries.contains(rule.name)) {
                continue;
            }
            if (camel::compile::gir::genericRuleEntryOfDeclared(*context_, moduleKey, rule.name) ==
                nullptr) {
                unit.diags->of(camel::core::error::InternalDiag::UnknownInternalError)
                    .commit(
                        std::format(
                            "the rule '{}' of module '{}' has no entry in the rule table when the "
                            "module's heads are filed, though the declaration registers one",
                            rule.name,
                            unit.module->name()));
            }
        }
        // The key is the operator and how many operands it was given, not the token alone:
        // `-x` and `x - w` are two primitives (`__neg__` and `__sub__`) that write the same
        // token, so a key without the count files two rules as one and refuses the second.
        //
        // Filing is the same act as refusing a duplicate: `indexRule` answers the rule already
        // under that key when it is a different one, so the index cannot hold two rules for one
        // primitive and the table the transform will ask is the table built here -- one place,
        // not a table built to be thrown away.
        for (camel::core::RuleObject &rule : rules) {
            // What the declaration *compiled to*, filed with it: the types of its parameters
            // and its condition's signature, read off the sides the maker registered for this
            // very rule a moment ago. A rule's parameter types are types -- the text the
            // declaration was written with is not one, and an index that compared texts would
            // call two spellings of one type two laws and two types spelled alike one law
            // (`include/camel/core/rule_index.h`). The parse-time collection could not answer
            // this: a syntactically read declaration has no types.
            std::vector<const camel::core::type::Type *> parameterTypes;
            // The condition's signature is compiled here and deliberately not stored: a rule's
            // applicability condition belongs to the rule value the transform carries and the
            // match reads, and this type is transitional. It held a field for it that nothing
            // read; a written-but-unread field claims a reader that does not exist.
            const camel::core::type::FunctionType *conditionSignature = nullptr;
            if (camel::compile::gir::compiledRuleTypes(
                    *context_,
                    rule.name,
                    parameterTypes,
                    conditionSignature)) {
                rule.parameterTypes = std::move(parameterTypes);
            }
            if (!rule.shape.empty()) {
                auto diag = unit.diags->of(SemanticDiag::RuleLeftIsNotAnOperator);
                diag.at(TokenRange{rule.tokenStart, rule.tokenEnd});
                diag.commit(rule.name, rule.shape);
                continue;
            }
            // A family whose transform reads a rule's callee name and calls that function with
            // the batch never calls the rule's right side itself, so nothing binds the names
            // its left side's pattern writes. A rule that reads one of them is a rule no such
            // transform can use -- and the place to say so is here, where the rule is written,
            // not the call that would have used it:
            // the outer arrow is not called, so nothing may depend on it.
            if (familyCallsOnlyItsCallee(*unit.module) && !rule.outerUses.empty()) {
                auto diag = unit.diags->of(SemanticDiag::RuleRightUsesOuterVariable);
                diag.at(TokenRange{rule.tokenStart, rule.tokenEnd});
                diag.commit(rule.name, rule.outerUses);
                continue;
            }
            // Filing is everyone's: the index is also what a reader lists a program's rules
            // with (`std::rulesets`), so a module that declares no family is filed like any
            // other. Refusing a second law of one head is the family's alone -- there, and only
            // there, an index is asked which of the two applies, and the answer has to be that
            // it cannot be both.
            const std::string first = camel::core::indexRule(ruleset, rule);
            if (family && !first.empty()) {
                auto diag = unit.diags->of(SemanticDiag::DuplicateRuleForOperator);
                diag.at(TokenRange{rule.tokenStart, rule.tokenEnd});
                diag.commit(first, rule.name, rule.head, std::to_string(rule.arity));
                continue;
            }
        }
        unit.failed = inError(&unit);
    }
}

void Builder::registerDeclaredRules(ModuleUnit &unit) {
    if (unit.module == nullptr || unit.failed) {
        return;
    }
    const std::string moduleKey = context_->moduleIdentity(*unit.module);
    // The sides of a rule that is instantiated are templates: the declaration's own functions
    // (`name__lhs`, `name__rhs`, `name__when`) are generic functions or functions of a `constas`
    // parameter, and the top level of the module holds their templates (`registerGenericTemplates`,
    // read before this). A rule whose left side and condition are ordinary functions and whose
    // right side is a template reads a matched `const` parameter under a `static` step; an
    // ordinary rule has no template side at all and is registered beside its value
    // (`settleRuleMaker`), after its value exists.
    const auto templateOf = [&](const std::string &name) -> generic_template_ptr_t {
        const auto group = genericAt(name);
        return group.has_value() ? group->one() : nullptr;
    };
    const auto graphOf = [&](const std::string &name) -> compile_graph_ptr_t {
        for (const auto &declaration : unit.declarations) {
            if (declaration == nullptr || declaration->graph == nullptr) {
                continue;
            }
            if (std::find(declaration->names.begin(), declaration->names.end(), name) !=
                declaration->names.end()) {
                return declaration->graph;
            }
        }
        return nullptr;
    };
    const auto withCountOf = [](const generic_template_ptr_t &tmpl) {
        size_t count = 0;
        if (tmpl != nullptr && tmpl->funcType != nullptr) {
            for (size_t i = 0; i < tmpl->funcType->normTypesCount(); ++i) {
                if (tmpl->funcType->normIsConstasAt(i)) {
                    ++count;
                }
            }
        }
        return count;
    };
    for (const camel::core::RuleObject &rule : resolvedRuleHeads(unit)) {
        if (genericRuleEntryOfDeclared(*context_, moduleKey, rule.name) != nullptr) {
            continue;
        }
        const generic_template_ptr_t lhsTmpl = templateOf(rule.name + "__lhs");
        const generic_template_ptr_t rhsTmpl = templateOf(rule.name + "__rhs");
        if (lhsTmpl == nullptr && rhsTmpl == nullptr) {
            continue; // an ordinary rule: its entry is registered beside its value
        }
        // An instantiated rule's entry is this module's declaration to make: the name is recorded
        // before the entry is asked for, so a registration that does not make it answers here and
        // at `fileRuleHeads` with the rule named instead of leaving the rule value to find no
        // entry.
        unit.declaredRuleEntries.insert(rule.name);
        const bool allTemplates = lhsTmpl != nullptr;
        std::vector<std::string> typeParams;
        std::vector<std::string> withParams;
        std::shared_ptr<void> lhs;
        std::shared_ptr<void> rhs;
        std::shared_ptr<void> when;
        if (allTemplates) {
            withParams = constasParameterNames(lhsTmpl, withCountOf(lhsTmpl));
            typeParams = typeParameterNames(lhsTmpl);
            lhs        = lhsTmpl;
            rhs        = rhsTmpl;
            if (const generic_template_ptr_t whenTmpl = templateOf(rule.name + "__when");
                whenTmpl != nullptr) {
                when = whenTmpl;
            }
        } else {
            lhs  = graphOf(rule.name + "__lhs");
            rhs  = rhsTmpl;
            when = graphOf(rule.name + "__when");
        }
        // The head the declaration wrote, resolved as the index, the record and the hit read it
        // (`resolvedRuleHeads`).
        GenericRuleHead head;
        head.head  = rule.head;
        head.arity = rule.arity;
        head.operatorHead =
            camel::core::overloadableOperatorGroup(rule.head, rule.arity).has_value();
        head.operatorUris = rule.lhsOperatorUris;
        // Where the rule is written: the declaration of the rule's value, or of its function of the
        // `with` parameters. A report about the rule's condition points here from wherever the
        // instance that revealed the effect is made.
        camel::source::origin_id_t where = camel::source::kInvalidOriginId;
        if (const auto value = unit.values.find(rule.name); value != unit.values.end()) {
            if (value->second != nullptr && value->second->gct != nullptr) {
                where = value->second->gct->origin();
            }
        } else {
            for (const auto &declaration : unit.declarations) {
                if (declaration != nullptr && declaration->gct != nullptr &&
                    declaration->gct->type() == GCT::NodeKind::FUNC &&
                    declaration->gct->ruleBinding() &&
                    std::find(declaration->names.begin(), declaration->names.end(), rule.name) !=
                        declaration->names.end()) {
                    where = declaration->gct->origin();
                    break;
                }
            }
        }
        const uint64_t ruleId         = allTemplates ? registerGenericRule(
                                                           *context_,
                                                           static_cast<void *>(this),
                                                           rule.name,
                                                           std::move(typeParams),
                                                           std::move(withParams),
                                                           lhs,
                                                           rhs,
                                                           when,
                                                           true,
                                                           true,
                                                           true,
                                                           moduleKey,
                                                           &head)
                                                     : registerGenericRule(
                                                           *context_,
                                                           static_cast<void *>(this),
                                                           rule.name,
                                                           {},
                                                           {},
                                                           lhs,
                                                           rhs,
                                                           when,
                                                           false,
                                                           true,
                                                           false,
                                                           moduleKey,
                                                           &head);
        GenericRuleEntry *const entry = genericRuleEntry(*context_, ruleId);
        if (entry == nullptr ||
            genericRuleEntryOfDeclared(*context_, moduleKey, rule.name) != entry) {
            unit.diags->of(camel::core::error::InternalDiag::UnknownInternalError)
                .commit(
                    std::format(
                        "the rule '{}' of module '{}' was registered as rule table entry {}, but "
                        "the "
                        "name the declaration writes does not resolve to that entry",
                        rule.name,
                        unit.module->name(),
                        ruleId));
            continue;
        }
        entry->where   = where;
        entry->ruleSet = unit.declaresRuleSet;
    }
}

bool Builder::buildFrom(ModuleUnit &unit) {
    // What the type layer asks while this unit is being built is answered by this unit's builder,
    // and the values it needs (the guard bindings, the pending case problem) are this build's.
    GuardScope guardScope(*this);
    TagScope tagScope(*this);
    ResourceConflictScope conflictScope(*this);
    // The unit's own state is in force for its whole build: its tree, diagnostics and scopes, the
    // graphs whose building it dropped or whose exit type it inferred, and the speculative scope
    // of its diagnostics.
    UnitContext context(*this, unit);
    const auto inError = [](const ModuleUnit *u) {
        return u->failed || (u->diags && u->diags->hasErrors());
    };
    // A module that imports a module in error is not built: its errors would only follow
    // from the other one's. It is told so at the import, as when the imported module
    // could not be loaded.
    bool blocked = false;
    for (const auto &site : unit.module->importSites()) {
        const auto imported = program_->units_.find(site.mod.get());
        if (imported == program_->units_.end() || imported->second.get() == &unit ||
            !inError(imported->second.get())) {
            continue;
        }
        auto diag = unit.diags->of(SemanticDiag::ImportedModuleHasErrors);
        if (site.origin != camel::source::kInvalidOriginId) {
            diag.atOrigin(site.origin);
        } else {
            diag.at(TokenRange{site.tokenStart, site.tokenEnd});
        }
        diag.commit(site.mod->name(), site.mod->path());
        blocked = true;
    }
    if (blocked) {
        unit.failed = true;
        return false;
    }
    // A unit whose body the context's program took from its record: its function graphs are
    // that body, loaded at this program's encoding, and only its top-level values, the captures
    // its cached graphs record and its rules are built here.
    if (buildUnitWithTakenBody(unit)) {
        return true;
    }
    // The cache's question is asked here, after the module is declared and its imports are known
    // (the imports were built before it, so their interfaces are fingerprints the key can use). A
    // hit does not open the per-unit `gir` row: no function body of the unit is built.
    if (readUnitFromTheCache(unit)) {
        return true;
    }
    if (program_ != nullptr && unit.module != nullptr &&
        program_->catalogueFactModules_.contains(unit.module.get())) {
        // The unit's declarations were read from the facts in its record: its tree carries no
        // declaration text a body could be built from, so a build without the cached body has
        // nothing to build the unit from.
        unit.diags->of(SemanticDiag::ModuleCacheBodyMissing).commit(unit.module->name());
        unit.failed = true;
        return false;
    }
    // The time report names each unit's build and keeps the outer `gir` line as the program's
    // total, so the per-unit lines are wanted only where a report is asked for; `std::profile`
    // records phases without counting and keeps the table it had.
    std::unique_ptr<camel::utils::phase::Scope> girPhase;
    if (camel::utils::phase::counting()) {
        girPhase = std::make_unique<camel::utils::phase::Scope>(
            "gir",
            unit.module != nullptr ? unit.module->name() : std::string());
    }
    try {
        buildModuleBody(unit);
    } catch (const camel::core::mm::MemoryExhausted &e) {
        // A memory space is at its limit: reported like any other limit the program runs
        // into, at the function that was being compiled (buildFuncBody says which). The
        // spaces are the program's, not the compiler's -- `docs/cli.cn.md` names the graph,
        // permanent, meta and auto spaces under RuntimeDiag::MemoryExhausted -- and the
        // compiler fills them while building the program, so a run-time fault is met (and
        // reported) here. The name is the runtime's on purpose; the stage line below says
        // which compile step was filling the space.
        camel::core::error::setPipelineStage("compile");
        auto diag = unit.diags->of(RuntimeDiag::MemoryExhausted);
        if (e.origin() != camel::source::kInvalidOriginId) {
            diag.atOrigin(e.origin());
        }
        diag.commit(std::string(), std::string(e.what()));
        camel::core::error::setPipelineStage("");
    }
    unit.failed = inError(&unit);
    // The rules the unit's module declared are filed in the index a transform asks: the same
    // filing a cached body gets (`fileRulesOfCachedUnit`), so a cold build and a hit hold the
    // same rules.
    fileRuleHeads(unit);
    if (!inError(&unit)) {
        // The unit's output is judged before it is handed on: what it produced is what a cache row
        // would carry and what its callers link against. The check asks the table of constants a
        // unit can carry, whatever the cache's switch says and for the entry unit too.
        checkUnitOutput(unit);
        // The unit's record is read back as what its bodies settled to. What a body reaches settles
        // over the calls it makes, so the unit's own inferred resources are published before the
        // record is taken: a function whose measurement only closes over a cycle of its own carries
        // the same signature in the record that its callers' manifest rows and their cached calls
        // name it by. The units this one imports were settled and recorded before it, so the
        // interfaces its key reads are the settled ones. Link does not re-settle the program.
        effects().withHost(*this).publishInferredResources(unit);
        finishUnitCache(unit);
    }
    return !inError(&unit);
}

void Builder::checkUnitOutput(const ModuleUnit &unit) {
    if (program_ == nullptr || unit.module == nullptr || unit.diags == nullptr) {
        return;
    }
    // The graphs the unit owns and the graphs nested in them. A root graph another unit owns is
    // that unit's output, not this one's, and the nested graphs of such a root go with it. The
    // pairs are (the declaration the graph belongs to, the graph): a nested graph has no
    // declaration of its own, so it is named by the one its root graph stands for.
    std::vector<std::pair<const DraftGraphBuilder *, const DraftGraphBuilder *>> graphs;
    std::unordered_set<const DraftGraphBuilder *> walked;
    std::function<void(const DraftGraphBuilder *, const DraftGraphBuilder *)> walk;
    walk = [&](const DraftGraphBuilder *graph, const DraftGraphBuilder *declaration) {
        if (graph == nullptr || !walked.insert(graph).second) {
            return;
        }
        graphs.emplace_back(declaration, graph);
        for (const compile_graph_ptr_t &child : graph->subGraphs()) {
            const auto owner = program_->rootSubGraphOwners_.find(child.get());
            if (owner != program_->rootSubGraphOwners_.end() && owner->second != &unit) {
                continue;
            }
            walk(child.get(), declaration);
        }
    };
    for (const DraftGraphBuilder *root : ownedGraphs(unit)) {
        walk(root, root);
    }
    for (const auto &[declaration, graph] : graphs) {
        const camel::runtime::GraphDraft &draft = graph->view();
        const auto slots                        = draft.staticSlots();
        const auto types                        = draft.staticSlotTypes();
        const std::size_t count                 = std::min(slots.size(), types.size());
        for (std::size_t i = 0; i < count; ++i) {
            const camel::core::type::Type *outside =
                camel::runtime::staticConstantOutsideTable(slots[i], types[i]);
            if (outside == nullptr) {
                continue;
            }
            // The kind is the type the table refused and where it stands; the module and the
            // declaration are the other two things the report names.
            const std::string kind =
                graph == declaration
                    ? std::format("a constant of type '{}' in the static area", outside->toString())
                    : std::format(
                          "a constant of type '{}' in the static area of graph '{}'",
                          outside->toString(),
                          graph->name());
            unit.diags->of(SemanticDiag::UnitOutputOutsideTheTable)
                .commit(unit.module->name(), declaration->name(), kind);
        }
    }
}

compile_graph_ptr_t
Builder::assembleProgram(ModuleUnit &entryUnit, const std::string *entryFunction, bool callEntry) {
    // The entry's builder assembles the program; another unit's builder links a library's closure
    // into the builder the program shares, which is why the body below reaches the same tables.
    Builder &entryBuilder = builderFor(entryUnit);
    if (&entryBuilder != this) {
        return entryBuilder.assembleProgram(entryUnit, entryFunction, callEntry);
    }
    if (entryFunction != nullptr) {
        libraryEntryFunction_ = *entryFunction;
    }
    UnitContext context(*this, entryUnit);
    // The captures a call in a top graph is still owed are linked there first: the root holds
    // copies of those nodes, made after the link, so a late capture or a reordered `with` input
    // is in the copied node.
    linkCaptureSites();
    // The top graphs are copies of the units' top-level nodes: the root is the program's top
    // graph, no unit's. They are copied in unit order (imports first, the entry last), so a
    // reference to a top value of another unit meets that unit's root node.
    spliceUnitTopGraphs(program_->assemblyUnits_);
    if (callEntry) {
        buildEntryCall();
        linkCaptureSites();
    }
    return program_->rootGraph_;
}

bool Builder::buildUnits(ModuleUnit &entry, bool callEntry) {
    // A program's units, its link and its entry call are built by the entry unit's builder.
    Builder &entryBuilder = builderFor(entry);
    if (&entryBuilder != this) {
        return entryBuilder.buildUnits(entry, callEntry);
    }
    // From here on this builder answers the `match type` cases whose guards decide them, and those
    // whose case names a tag: the type layer asks for the answer while it selects a case, and only
    // a build can read a predicate or a declaration's facts (typevar.h `typeCaseGuardEvaluator`,
    // `typeCaseTagEvaluator`).
    GuardScope guardScope(*this);
    TagScope tagScope(*this);
    // And it records the pairs of function types one type variable is asked for, judged once every
    // body is measured (resource_conflict.h).
    ResourceConflictScope conflictScope(*this);

    // The modules in the order of their imports: a module after those it imports and those whose
    // interface it reads, except around a cycle, where one of them comes first (its uses of the
    // others build what it needs of them on demand).
    std::vector<ModuleUnit *> order;
    std::unordered_set<ModuleUnit *> seen;
    std::function<void(ModuleUnit &)> visitUnit = [&](ModuleUnit &unit) {
        if (!seen.insert(&unit).second) {
            return;
        }
        for (const camel::core::module::Module *dependency : unit.module->dependencyModules()) {
            if (auto it = program_->units_.find(dependency); it != program_->units_.end()) {
                visitUnit(*it->second);
            }
        }
        order.push_back(&unit);
    };
    visitUnit(entry);

    // The prelude is ambient: no import site names it, so the import order never holds it, yet
    // its top values are declarations the program's root holds however the entry reaches them.
    // Build those values into the prelude's own top graph before the root is assembled, and
    // splice it with the imported units. Its functions stay on demand, as before.
    std::vector<ModuleUnit *> spliceUnits = order;
    ModuleUnit *preludeUnit               = nullptr;
    if (context_ != nullptr && context_->preludeModule() != nullptr) {
        const auto prelude = context_->preludeModule();
        if (auto found = program_->units_.find(prelude.get()); found != program_->units_.end()) {
            preludeUnit = found->second.get();
            if (preludeUnit != nullptr && preludeUnit != &entry &&
                std::find(order.begin(), order.end(), preludeUnit) == order.end()) {
                Builder &preludeBuilder = builderFor(*preludeUnit);
                for (const auto &declaration : preludeUnit->declarations) {
                    if (declaration == nullptr || declaration->graph != nullptr ||
                        declaration->names.empty()) {
                        continue;
                    }
                    try {
                        preludeBuilder.buildTopLevelValue(*declaration);
                    } catch (const BuildAbortException &) {
                    } catch (Diagnostic &d) {
                        preludeBuilder.diags_->add(std::move(d));
                    }
                }
                spliceUnits.push_back(preludeUnit);
            } else {
                preludeUnit = nullptr;
            }
        }
    }

    // A program assembled from its entry unit copies its top segments into the root in unit
    // order: the imported units, the prelude's values (ambient, built before the root is
    // assembled and spliced beside the imported units), and the entry last. The root is the
    // program's top graph, no unit's.
    std::vector<ModuleUnit *> assemblyUnits;
    for (ModuleUnit *unit : order) {
        if (unit != &entry) {
            assemblyUnits.push_back(unit);
        }
    }
    if (preludeUnit != nullptr) {
        assemblyUnits.push_back(preludeUnit);
    }
    assemblyUnits.push_back(&entry);

    // A program built from its entry unit holds that unit's closure: every unit buildable from
    // the entry through imports, the prelude beside them. That closure is what "the program's
    // graphs" means here (`programUnits_`); a unit declared into the same builder afterwards by
    // another program (a tool's, a definition library's) is not one of them. A library build
    // (callEntry false) links its closure into the shared builder and does not redefine the
    // program that builder already holds.
    const std::vector<ModuleUnit *> outerAssemblyUnits = program_->assemblyUnits_;
    program_->assemblyUnits_                           = assemblyUnits;
    if (callEntry) {
        program_->programUnits_ = spliceUnits;
        program_->programUnitSet_.clear();
        for (ModuleUnit *unit : spliceUnits) {
            program_->programUnitSet_.insert(unit);
        }
    }

    const auto inError = [](const ModuleUnit *unit) {
        return unit->failed || (unit->diags && unit->diags->hasErrors());
    };
    // Every unit of the closure builds its own declarations, its top-level values into its own
    // top graph, the entry's included; the entry is last in the import order.
    for (ModuleUnit *unit : order) {
        builderFor(*unit).buildFrom(*unit);
    }
    bool ok = std::none_of(spliceUnits.begin(), spliceUnits.end(), inError);

    // Step three: link.
    if (ok) {
        UnitContext context(*this, entry);
        refOrigin_             = camel::source::kInvalidOriginId;
        const size_t firstNode = program_->rootGraph_->view().nodeSlotCount();
        try {
            // The top graphs are spliced into the root in unit order, every direct call gets the
            // captures of its callee, the entry call is made once `main` has all of its captures,
            // and then the captures that call needed: `assembleProgram`.
            (void)assembleProgram(entry, nullptr, callEntry);
        } catch (const BuildAbortException &) {
            ok = false;
        } catch (Diagnostic &d) {
            diags_->add(std::move(d));
            ok = false;
        }
        // The units' ids are one numbering from here on: the numbers are written back before the
        // root nodes are claimed, so everything below reads a program already numbered as one.
        linkUnits();
        claimRootNodesFromSource(firstNode);
        // The tables are complete here and this is the last moment the whole program is in them:
        // the prunings below drop the graphs the program does not run and the imported module's
        // own. It is also the first moment the program is whole, so the numbering is read here.
        reportUnitLink();
        reportUnitOwnership();
    }
    // The assembly is over: a nested build that ran inside this one restored its own list, and
    // this build's units are done being spliced.
    program_->assemblyUnits_ = outerAssemblyUnits;
    // The private records stay in the table: a build of a library after this one (a ruleset the
    // optimizer asks for) is another build of the same program and reads the same instances and
    // units; the table lets its records go when the program goes.
    if (ok) {
        // A declaration's clause is a promise; the bodies measure what it actually touches, and
        // the declaration is held to the promise (docs/design/evaluation/resources.cn.md, step 4).
        // Each unit settled and recorded its measurements as it was built, within that unit and the
        // units it imports; link does not settle the program again. The report runs per module
        // below, with the other diagnostics of the module being reported.
        //
        // The measurements exist before the two walks below because
        // a region's use of its writes is an edge laid at build time from every node
        // whose *inferred effect* writes (a call, a loop, a branch and an operator alike), and the
        // effect of a call is the measured signature of its callee, so the measurements have to
        // exist before the edges are laid. The measurement reads no edge of this kind --
        // `runtime::footprintOf` walks bodies and callee signatures -- so the two may stand in this
        // order.
        // The edges themselves, once: what a write owes its region is not derived by each
        // walk that asks what runs (the warning's, the liveness of a graph, the encode, the
        // execution order) -- they follow these edges.
        layRegionWriteEdges();
        effects().withHost(*this).settleEffects();
        // The effects that reach one resource are ordered by the order they are written in
        // (design principles 3.3). This runs on the settled measurements, before anything reads
        // the graphs as a schedule: an order edge is not a use, so it neither runs an effect nor
        // changes what a body reaches.
        orderEffectsOnOneResource();
        for (ModuleUnit *unit : order) {
            // A unit's diagnostics, bodies and per-build readings are its builder's: run the
            // reports where the unit was built, with the program's shared tables behind them.
            Builder &unitBuilder = builderFor(*unit);
            GuardScope guardScope(unitBuilder);
            TagScope tagScope(unitBuilder);
            ResourceConflictScope conflictScope(unitBuilder);
            UnitContext context(unitBuilder, *unit);
            try {
                // Before the bodies are let go by reportDroppedEffectsOfBodies.
                unitBuilder.reportUnusedFallibleValues();
                unitBuilder.reportUnusedWaits();
                unitBuilder.reportEffectfulConditions();
                // Before the bodies are let go, like reportDroppedEffectsOfBodies below.
                unitBuilder.checkInferredResources();
                // The `atomic` blocks lock what their bodies touch, which is read from the settled
                // measurements and written into their regions before the graphs are encoded.
                unitBuilder.checkAtomicBlocks();
                // The content rule of `T&`: a reference
                // may hold any type but one that holds a reference, because the boxes are
                // reclaimed by counting the handles that point at them. Also before the bodies are
                // let go.
                unitBuilder.checkRefContents();
                // A block's handles do not leave it, are not held outside one, and an edit
                // operator is written in an edit block.
                unitBuilder.checkHandleScopes();
                unitBuilder.reportDroppedEffectsOfBodies();
                if (unit->entry) {
                    // The top-level declarations run only as far as the call of `main`
                    // depends on them.
                    unitBuilder.reportDroppedEffects(program_->rootGraph_);
                }
            } catch (const BuildAbortException &) {
            } catch (Diagnostic &d) {
                unitBuilder.diags_->add(std::move(d));
            }
        }
        ok = std::none_of(spliceUnits.begin(), spliceUnits.end(), inError);
    }

    // The functions of an imported module are not the root graph's own functions: the walk from
    // the root that the passes start from does not reach them unless something calls them or
    // makes their value. The encoding is not that walk: it encodes each source-built unit's
    // declared top-level functions beside what the entry reaches, so an imported function nothing
    // calls is still a graph of the program, named by the environment table, even though the
    // root's walk does not reach it. Erasing the nested reference below keeps the root's walk
    // what it was.
    //
    // The semantic body of an `#impl` function is the exception (design principles 8.8): it is
    // the meaning of the function even when the only call is a direct one, which runs the kernel
    // operator and names no graph. An entry module keeps its bodies because they are its own
    // subgraphs; an imported module's body would be erased here and, being unreachable from the
    // root, never encoded, so Program::implBodies (and every consumer that expands on demand)
    // would silently lose it. Keep it: it stays a nested reference, which Program::traceGraphs
    // skips for an ordinary dump or pass, and Program::implBodies still lists it.
    // The numbering the build gave each unit's graphs, read before the pruning below takes the
    // graphs the program does not keep: the ids were handed out while every unit's graphs were
    // here, so that is where they can be read, and this is the numbering a compile per unit has to
    // match.
    if (ok) {
        fillUnitManifests(spliceUnits);
    }
    reportUnitNumbers();

    std::vector<compile_graph_ptr_t> imported;
    for (const compile_graph_ptr_t &graph : program_->rootGraph_->subGraphs()) {
        // What drops a graph is the source it is written in, which is the declaring unit where the
        // build's own owner would answer differently: the instance of a top-level generic is made
        // by whoever asked for it but its nodes are the template's, so it leaves with the module
        // that declared the template, as a graph that module wrote does.
        const ModuleUnit *owner = nullptr;
        const auto declared     = program_->rootSubGraphDeclarers_.find(graph.get());
        if (declared != program_->rootSubGraphDeclarers_.end()) {
            owner = declared->second;
        } else if (
            const auto built = program_->rootSubGraphOwners_.find(graph.get());
            built != program_->rootSubGraphOwners_.end()) {
            owner = built->second;
        }
        const bool semanticBody = (graph->view().flags() & camel::runtime::kGraphFlagImplBody) != 0;
        if (owner != nullptr && !owner->entry && !semanticBody) {
            imported.push_back(graph);
        }
    }
    for (const compile_graph_ptr_t &graph : imported) {
        program_->rootGraph_->eraseSubGraph(graph);
    }

    // What the build linked is the program (`freezeProgram`, and `pruneToTheProgram` for the
    // reader that runs after it). A library build links no program: its graphs are the caller's
    // (a definition library, an imported module a program built), and nothing freezes here.
    if (callEntry) {
        freezeProgram();
        // What the program is, read where it is one: after the freeze the graphs are the ones the
        // build linked, so a reference that leaves a segment is a reference the loaded program has
        // to resolve rather than one the build made on the way.
        reportProgramReferences();
    }

    if (ok) {
        for (ModuleUnit *unit : order) {
            if (auto userModule = std::dynamic_pointer_cast<UserDefinedModule>(unit->module)) {
                userModule->setProgramGraph(program_->rootGraph_);
            }
        }
    }
    return ok;
}

namespace {

std::string joinNames(const std::vector<std::string> &names) {
    std::string text;
    for (const std::string &name : names) {
        text += (text.empty() ? "" : ",") + name;
    }
    return text;
}

std::string listText(const std::vector<std::string> &values) {
    return "[" + joinNames(values) + "]";
}

/// The environment-table key of an instance: the template's identity (declaration module
/// identity, qualified name, declaration overload signature, and the template's ordinal among
/// same-signature overloads), its type and constant arguments, the expanded argument list of a
/// rest/with-rest call expansion, the declaration and enclosing-instance fields of a template
/// written in a body (both present only then), and its kind, each field length-prefixed. The kind
/// keeps an instance apart from a plain function with the same module and name. The spelling is
/// the declaration side's encoder (typecheck/generics.h), which the instance table's keys are made
/// with too.
std::string manifestInstanceKeyOf(const Builder::UnitManifest::InstanceRow &row) {
    return camel::compile::typecheck::encodeInstanceKey(
        row.module,
        row.templateQualifiedName,
        row.templateSignature,
        row.templateOverload,
        row.typeArgs,
        row.constArgs,
        row.declarationIdentity,
        row.enclosingInstance,
        row.expandedArgs);
}

/// The manifest rows are asked for by name: a routine `-vv` build keeps its existing output, and
/// a reading that wants the rows passes `--log-include Manifest`.
bool manifestRowsRequested() {
    if (!Logger::ShouldEmit(LogLevel::Info, "Manifest")) {
        return false;
    }
    for (const std::string &prefix : Logger::GetScopeAllowPrefixes()) {
        if (prefix == "Manifest") {
            return true;
        }
    }
    return false;
}

void logManifest(const char *tag, const std::string &fields) {
    CAMEL_LOG_INFO_S("Manifest", "{} {}", tag, fields);
}

/// Writes one unit's manifest rows at the manifest log level. The rows are the same in-memory
/// rows the table builder reads; nothing here is encoded or written to a cache body.
void reportUnitManifestRows(const Builder::UnitManifest &manifest) {
    if (!manifestRowsRequested()) {
        return;
    }
    logManifest(
        "ManifestUnit",
        std::format(
            "module={} entry={} fromCache={} functions={} instances={} topValues={} "
            "captureRoots={} imports={}",
            manifest.moduleKey,
            manifest.entry ? 1 : 0,
            manifest.fromCache ? 1 : 0,
            manifest.functionRows.size(),
            manifest.instanceRows.size(),
            manifest.topValues.size(),
            manifest.captureRoots.size(),
            manifest.imports.size()));
    for (const Builder::UnitManifest::TableRow &row : manifest.functionRows) {
        logManifest(
            "ManifestFunction",
            std::format(
                "module={} qualifiedName={} signature={} overload={} localId={} programId={} "
                "exported={}",
                row.module,
                row.qualifiedName,
                row.signature,
                row.overload,
                row.localId,
                row.programId,
                row.exported ? 1 : 0));
    }
    for (const Builder::UnitManifest::InstanceRow &row : manifest.instanceRows) {
        logManifest(
            "ManifestInstance",
            std::format(
                "table={} templateModule={} templateName={} templateNamespace={} "
                "templateQualifiedName={} templateSignature={} templateOverload={} key={} "
                "typeArgs={} constArgs={} "
                "owner={} requesters={} localId={} programId={} instanceName={} "
                "qualifiedName={} signature={} closedSignature={}",
                row.module,
                row.templateModule,
                row.templateName,
                listText(row.templateNamespace),
                row.templateQualifiedName,
                row.templateSignature,
                row.templateOverload,
                row.key,
                listText(row.typeArgs),
                listText(row.constArgs),
                row.ownerModule,
                listText(row.requesters),
                row.localId,
                row.programId,
                row.instanceName,
                row.qualifiedName,
                row.signature,
                row.closedSignature));
    }
    for (const Builder::UnitManifest::ModuleRef &row : manifest.imports) {
        logManifest(
            "ManifestImport",
            std::format(
                "module={} targetModule={} targetUnitModule={} graphId={} syntaxImport={} "
                "graphRef={} nameRef={}",
                row.module,
                row.targetModule,
                row.targetUnitModule,
                row.graphId,
                row.syntaxImport ? 1 : 0,
                row.graphRef ? 1 : 0,
                row.nameRef ? 1 : 0));
    }
}

void reportProgramManifestRows(const Builder::ProgramManifest &manifest) {
    for (const auto &[module, table] : manifest.moduleTables) {
        logManifest(
            "ManifestTable",
            std::format(
                "module={} functions={} instances={}",
                module,
                table.functions.size(),
                table.instances.size()));
    }
    for (const auto &[key, row] : manifest.mergedInstances) {
        logManifest(
            "ManifestMergedInstance",
            std::format(
                "key={} table={} templateModule={} templateName={} templateNamespace={} "
                "templateQualifiedName={} templateSignature={} templateOverload={} typeArgs={} "
                "constArgs={} owner={} requesters={} programId={}",
                key,
                row.module,
                row.templateModule,
                row.templateName,
                listText(row.templateNamespace),
                row.templateQualifiedName,
                row.templateSignature,
                row.templateOverload,
                listText(row.typeArgs),
                listText(row.constArgs),
                row.ownerModule,
                listText(row.requesters),
                row.programId));
    }
}

} // namespace

std::unordered_map<std::string, std::string> Builder::moduleIdentitiesByName() const {
    std::unordered_map<std::string, std::string> byName;
    if (program_ == nullptr) {
        return byName;
    }
    for (ModuleUnit *unit : program_->unitOrder_) {
        if (unit != nullptr && unit->module != nullptr) {
            byName.try_emplace(
                unit->module->name(),
                context_ != nullptr ? context_->moduleIdentity(*unit->module)
                                    : unit->module->name());
        }
    }
    return byName;
}

void Builder::fillUnitManifest(ModuleUnit &unit) {
    fillUnitManifest(unit, moduleIdentitiesByName());
}

void Builder::fillUnitManifest(
    ModuleUnit &unit, const std::unordered_map<std::string, std::string> &moduleIdentityByName) {
    UnitManifest manifest;
    if (unit.module == nullptr) {
        unit.manifest = std::move(manifest);
        return;
    }
    const auto identityOfModule = [&](const camel::core::module::Module *module,
                                      const std::string &fallback) -> std::string {
        return module != nullptr && context_ != nullptr ? context_->moduleIdentity(*module)
                                                        : fallback;
    };
    const std::string moduleName = unit.module->name();
    const std::string moduleKey  = identityOfModule(unit.module.get(), moduleName);
    manifest.moduleKey           = moduleKey;
    const auto identityOfModuleName = [&](const std::string &name) -> std::string {
        if (const auto found = moduleIdentityByName.find(name);
            found != moduleIdentityByName.end()) {
            return found->second;
        }
        return name;
    };
    // The unit whose top values are the program root is the entry, including a library built as a
    // program of its own and a unit whose entry flag belongs to the outer program.
    manifest.entry =
        unit.entry || (unit.topGraph != nullptr && unit.topGraph == program_->rootGraph_);
    for (std::size_t i = 0; i < program_->unitOrder_.size(); ++i) {
        if (program_->unitOrder_[i] == &unit) {
            manifest.declarationOrder = static_cast<std::uint32_t>(i);
            break;
        }
    }
    for (std::size_t i = 0; i < program_->linkOrder_.size(); ++i) {
        if (program_->linkOrder_[i] == &unit) {
            manifest.linkOrder = static_cast<std::uint32_t>(i);
            break;
        }
    }
    const UnitNumbers numbers = unitNumbers();
    for (const UnitNumbers::Unit &row : numbers.units) {
        if (row.module == unit.module.get()) {
            manifest.base = row.base;
            manifest.span = row.span;
            break;
        }
    }

    if (auto found = program_->cacheUnits_.find(&unit);
        found != program_->cacheUnits_.end() && found->second.hit) {
        manifest.fromCache = true;
    }
    const camel::compile::cache::LoadedUnit *loaded = program_->loadedUnits_.find(moduleKey);
    if (loaded != nullptr) {
        manifest.fromCache = true;
    }

    const camel::compile::name::ModuleNames *unitNames =
        unit.module != nullptr ? nameTableFor(*unit.module) : nullptr;
    const auto exportedName = [&](const std::string &name) {
        return unitNames != nullptr && unitNames->isExported(name);
    };
    const auto graphNumber = [](const camel::runtime::GraphId id) {
        return static_cast<std::uint32_t>(camel::runtime::toValue(id));
    };

    std::vector<camel::runtime::GraphId> declaredIds;
    for (const auto &declaration : unit.declarations) {
        if (declaration == nullptr || declaration->graph == nullptr) {
            continue;
        }
        const camel::runtime::GraphId id = declaration->graph->graphId();
        if (camel::runtime::isValid(id)) {
            declaredIds.push_back(id);
        }
    }
    std::sort(declaredIds.begin(), declaredIds.end(), [&](auto a, auto b) {
        return graphNumber(a) < graphNumber(b);
    });
    declaredIds.erase(std::unique(declaredIds.begin(), declaredIds.end()), declaredIds.end());
    std::unordered_map<std::uint32_t, std::size_t> declaredLocal;
    for (std::size_t i = 0; i < declaredIds.size(); ++i) {
        declaredLocal.emplace(graphNumber(declaredIds[i]), i);
    }
    std::unordered_map<std::uint32_t, TopLevelDeclaration *> declarationByGraph;
    for (auto &declaration : unit.declarations) {
        if (declaration != nullptr && declaration->graph != nullptr &&
            camel::runtime::isValid(declaration->graph->graphId())) {
            declarationByGraph.emplace(
                graphNumber(declaration->graph->graphId()),
                declaration.get());
        }
    }
    std::unordered_map<const DraftGraphBuilder *, ProgramState::GenericInstanceRecord *>
        instanceOfGraph;
    const auto &instances = program_->genericInstances_;
    for (const auto &record : instances) {
        if (record.owner == &unit && record.graph != nullptr) {
            instanceOfGraph.emplace(
                record.graph.get(),
                const_cast<ProgramState::GenericInstanceRecord *>(&record));
        }
    }

    const auto programIdOfLocal = [&](std::uint32_t localId) -> std::uint32_t {
        if (loaded != nullptr && localId < loaded->graphs.size()) {
            return graphNumber(loaded->graphs[localId]);
        }
        if (localId < declaredIds.size()) {
            return graphNumber(declaredIds[localId]);
        }
        return 0;
    };

    const std::string rootModule = moduleKey;
    // The function rows' identities -- the declared signature the key names and the overload
    // ordinal -- come from the one walk the environment rows and the tables read
    // (`functionRowIdentities`), so a key cannot be computed two ways.
    for (const FunctionRowIdentity &identity : functionRowIdentities(unit)) {
        const std::uint32_t graphId = graphNumber(identity.declaration->graph->graphId());
        const auto local            = declaredLocal.find(graphId);
        if (local == declaredLocal.end()) {
            continue;
        }
        const FunctionType *type = identity.declaration->graph->funcType();
        UnitManifest::TableRow row;
        row.module            = moduleKey;
        row.qualifiedName     = identity.qualifiedName;
        row.signature         = identity.signature;
        row.declaredSignature = identity.declaredSignature;
        row.overload          = identity.overload;
        row.closedSignature   = type != nullptr ? type->closed()->toString() : std::string();
        row.localId           = static_cast<std::uint32_t>(local->second);
        row.programId         = loaded != nullptr ? programIdOfLocal(row.localId) : graphId;
        row.graph             = loaded != nullptr ? nullptr : identity.declaration->graph;
        row.installed         = row.programId != 0;
        row.exported          = exportedName(identity.declaration->names.front());
        manifest.functionRows.push_back(row);
    }
    if (loaded != nullptr) {
        for (std::size_t i = 0; i < loaded->graphs.size(); ++i) {
            const std::uint32_t programId = graphNumber(loaded->graphs[i]);
            UnitManifest::GraphRow row;
            row.localId     = static_cast<std::uint32_t>(i);
            row.programId   = programId;
            row.ownerModule = rootModule;
            row.parentProgramId =
                program_->rootGraph_ != nullptr ? graphNumber(program_->rootGraph_->graphId()) : 0;
            row.rootSubgraph       = true;
            row.installed          = programId != 0;
            row.fromCache          = true;
            const auto declaration = i < declaredIds.size()
                                         ? declarationByGraph.find(graphNumber(declaredIds[i]))
                                         : declarationByGraph.end();
            if (declaration != declarationByGraph.end() && declaration->second != nullptr) {
                row.name                 = declaration->second->graph != nullptr
                                               ? declaration->second->graph->name()
                                               : std::string();
                row.kind                 = "function";
                const FunctionType *type = declaration->second->graph != nullptr
                                               ? declaration->second->graph->funcType()
                                               : nullptr;
                row.signature            = type != nullptr ? type->toString() : std::string();
                row.closedSignature = type != nullptr ? type->closed()->toString() : std::string();
                if (!declaration->second->names.empty()) {
                    row.exported = exportedName(declaration->second->names.front());
                }
            } else {
                row.kind = "function";
            }
            row.declaringModule = row.ownerModule;
            manifest.graphs.push_back(row);
        }
    } else {
        std::vector<const DraftGraphBuilder *> owned;
        for (const auto &[graph, owner] : program_->rootSubGraphOwners_) {
            if (graph != nullptr && owner == &unit) {
                owned.push_back(graph);
            }
        }
        std::sort(
            owned.begin(),
            owned.end(),
            [&](const DraftGraphBuilder *a, const DraftGraphBuilder *b) {
                return graphNumber(a->graphId()) < graphNumber(b->graphId());
            });
        std::size_t nextLocal = declaredIds.size();
        for (const DraftGraphBuilder *graph : owned) {
            UnitManifest::GraphRow row;
            row.localId = static_cast<std::uint32_t>(
                declaredLocal.contains(graphNumber(graph->graphId()))
                    ? declaredLocal[graphNumber(graph->graphId())]
                    : nextLocal++);
            row.programId = graphNumber(graph->graphId());
            row.graph     = std::shared_ptr<DraftGraphBuilder>(
                const_cast<DraftGraphBuilder *>(graph),
                [](DraftGraphBuilder *) {});
            // The row names the graph without owning it: an empty deleter keeps the handle
            // readable while the build owns the graph itself.
            row.name        = graph->name();
            row.ownerModule = rootModule;
            row.signature =
                graph->funcType() != nullptr ? graph->funcType()->toString() : std::string();
            row.closedSignature = graph->funcType() != nullptr
                                      ? graph->funcType()->closed()->toString()
                                      : std::string();
            row.parentProgramId =
                program_->rootGraph_ != nullptr ? graphNumber(program_->rootGraph_->graphId()) : 0;
            row.rootSubgraph = true;
            row.installed    = true;
            // A cache hit's declared function graphs are the graphs of the body it read back,
            // though only the placeholder stands in for them until the body is loaded; the
            // instance graphs the hit built from source are its own builds.
            row.fromCache =
                manifest.fromCache && declaredLocal.contains(graphNumber(graph->graphId()));
            if (const auto instance = instanceOfGraph.find(graph);
                instance != instanceOfGraph.end()) {
                row.kind           = "instance";
                row.templateModule =
                    identityOfModule(instance->second->templateModule, std::string());
            } else if (
                program_->topLevelFunctions_.contains(const_cast<DraftGraphBuilder *>(graph))) {
                row.kind = "function";
            } else {
                row.kind = "lambda";
            }
            const auto declaration = declarationByGraph.find(graphNumber(graph->graphId()));
            if (declaration != declarationByGraph.end() && declaration->second != nullptr &&
                !declaration->second->names.empty()) {
                row.exported = exportedName(declaration->second->names.front());
            }
            if (const auto declarer =
                    program_->rootSubGraphDeclarers_.find(const_cast<DraftGraphBuilder *>(graph));
                declarer != program_->rootSubGraphDeclarers_.end() && declarer->second != nullptr &&
                declarer->second->module != nullptr) {
                row.declaringModule =
                    identityOfModule(declarer->second->module.get(), row.ownerModule);
            } else {
                row.declaringModule = row.ownerModule;
            }
            manifest.graphs.push_back(row);
        }
    }

    std::size_t nextInstanceLocal =
        declaredIds.size() + (manifest.graphs.size() > declaredIds.size()
                                  ? manifest.graphs.size() - declaredIds.size()
                                  : 0);
    for (const auto &record : instances) {
        const bool loadedInstance = record.graph == nullptr;
        if (record.owner != &unit) {
            continue;
        }
        if (loadedInstance && record.loadedGraphNumber == 0) {
            continue;
        }
        UnitManifest::InstanceRow row;
        row.module = loadedInstance
                         ? (record.loadedTemplateModuleKey.empty() ? moduleKey
                                                                   : record.loadedTemplateModuleKey)
                         : identityOfModule(record.templateModule, moduleKey);
        row.templateModule = row.module;
        row.templateName   = record.templateName;
        row.templateNamespace     = record.templateNamespace;
        row.templateQualifiedName = record.templateQualifiedName;
        row.templateSignature     = record.templateSignature;
        row.templateOverload      = record.templateOverload;
        row.instanceName          = record.instanceName;
        row.qualifiedName         = record.qualifiedName;
        row.signature             = record.signature;
        row.closedSignature       = record.closedSignature;
        row.typeArgs              = record.typeArgs;
        row.constArgs             = record.constArgs;
        row.expandedArgs          = record.expandedArgs;
        row.declarationIdentity   = record.declarationIdentity;
        row.enclosingInstance     = record.enclosingInstance;
        row.ownerModule           = record.owner != nullptr && record.owner->module != nullptr
                                        ? identityOfModule(record.owner->module.get(), moduleKey)
                                        : moduleKey;
        row.localId               = static_cast<std::uint32_t>(nextInstanceLocal++);
        row.programId =
            loadedInstance ? record.loadedGraphNumber : graphNumber(record.graph->graphId());
        row.graph                 = record.graph;
        row.requesters            = record.requesters;
        if (row.requesters.empty()) {
            row.requesters.push_back(row.ownerModule);
        }
        row.key = manifestInstanceKeyOf(row);
        // Key consistency: the manifest row's key is the declaration side's key, and the instance
        // table holds the checked copy's record under exactly this text. A row with no record
        // under its key would mean the two sides spell one instance differently.
        if (camel::compile::typecheck::GenericsState *state = generics(); state != nullptr) {
            camel::utils::phase::count(
                state->table.find(row.key) != nullptr ? "gir.instances.key_match"
                                                      : "gir.instances.key_missing",
                1);
        }
        // A unit whose body was loaded has graph rows only for the graphs its declarations name:
        // the instance graphs are the body's second segment or the top-level values' own builds,
        // and the row here is what gives the program's tables the graph at the instance's number.
        if (loaded != nullptr) {
            UnitManifest::GraphRow graphRow;
            graphRow.localId     = row.localId;
            graphRow.programId   = row.programId;
            graphRow.ownerModule = rootModule;
            graphRow.parentProgramId =
                program_->rootGraph_ != nullptr ? graphNumber(program_->rootGraph_->graphId()) : 0;
            graphRow.rootSubgraph    = true;
            graphRow.installed       = row.programId != 0;
            graphRow.fromCache       = loadedInstance;
            graphRow.name            = record.instanceName;
            graphRow.kind            = "instance";
            graphRow.templateModule  = row.module;
            graphRow.signature       = record.signature;
            graphRow.closedSignature = record.closedSignature;
            graphRow.declaringModule = row.module;
            graphRow.graph           = record.graph;
            manifest.graphs.push_back(std::move(graphRow));
        }
        manifest.instanceRows.push_back(row);
    }

    for (const auto &declaration : unit.declarations) {
        if (declaration == nullptr || declaration->graph != nullptr || declaration->names.empty()) {
            continue;
        }
        for (const std::string &name : declaration->names) {
            if (!unit.values.contains(name)) {
                continue;
            }
            const auto found = unit.nodeScope ? unit.nodeScope->get(name, false) : std::nullopt;
            if (!found.has_value()) {
                continue;
            }
            const node_handle_t node = *found;
            UnitManifest::TopValueRow row;
            row.module        = moduleKey;
            row.name          = name;
            row.qualifiedName = unit.module->qualifiedName(Reference(name));
            row.node          = node;
            row.rootNode      = nodeIdOf(node);
            row.topNode       = row.rootNode;
            for (const auto &[top, root] : unit.topGraphInfo.nodeMap) {
                if (root == node) {
                    row.topNode = nodeIdOf(top);
                    break;
                }
            }
            row.type     = nodeTypeOf(node)->toString();
            row.exported = exportedName(name);
            manifest.topValues.push_back(row);
        }
    }

    for (const auto &[graph, captured] : capturedValues_) {
        if (graph == nullptr) {
            continue;
        }
        if (const auto owner = program_->rootSubGraphOwners_.find(graph);
            owner == program_->rootSubGraphOwners_.end() || owner->second != &unit) {
            continue;
        }
        std::uint32_t localId = 0;
        for (const auto &row : manifest.graphs) {
            if (row.graph.get() == graph) {
                localId = row.localId;
                break;
            }
        }
        for (const CapturedValue &value : captured) {
            // A cached graph's captures are ports of its body, not nodes of the compile graph: the
            // row names the value and its root node, with no port to name.
            const std::uint32_t portId = value.port != nullptr ? nodeIdOf(value.port) : 0;
            node_handle_t target = value.origin;
            for (int depth = 0; depth < 64 && target != nullptr; ++depth) {
                const auto origin = captureOriginOf_.find(target);
                if (origin == captureOriginOf_.end() || origin->second == target) {
                    break;
                }
                target = origin->second;
            }
            UnitManifest::CaptureRootRow row;
            row.graphModule  = moduleKey;
            row.graphName    = graph->name();
            row.graphId      = graphNumber(graph->graphId());
            row.graphLocalId = localId;
            row.graph        = std::shared_ptr<DraftGraphBuilder>(
                const_cast<DraftGraphBuilder *>(graph),
                [](DraftGraphBuilder *) {});
            row.portLocalId    = portId;
            row.portId         = portId;
            row.port           = value.port;
            row.targetRootNode = target != nullptr ? nodeIdOf(target) : 0;
            row.target         = target;
            if (target != nullptr) {
                if (const auto top = program_->topLevelValues_.find(target);
                    top != program_->topLevelValues_.end()) {
                    row.bindingModule = identityOfModule(top->second.module, std::string());
                    row.bindingName = top->second.name;
                } else {
                    const auto named = originNames_.find(target);
                    row.bindingName  = named != originNames_.end() ? named->second : std::string();
                    const gc_node_ref_t rootId = nodeIdOf(target);
                    if (rootId < program_->rootNodeOwners_.size() &&
                        program_->rootNodeOwners_[rootId] != nullptr &&
                        program_->rootNodeOwners_[rootId]->module != nullptr) {
                        row.bindingModule = identityOfModule(
                            program_->rootNodeOwners_[rootId]->module.get(),
                            std::string());
                    }
                }
            }
            manifest.captureRoots.push_back(row);
        }
    }

    for (const auto &site : unit.module->importSites()) {
        if (site.mod == nullptr) {
            continue;
        }
        UnitManifest::ModuleRef ref;
        ref.module           = moduleKey;
        ref.targetModule     = identityOfModule(site.mod.get(), site.mod->name());
        ref.targetUnitModule = ref.targetModule;
        ref.syntaxImport     = true;
        manifest.imports.push_back(ref);
    }
    // A read of a module's interface is a dependency like an import, with no syntax import written.
    for (const auto &read : unit.module->interfaceReads()) {
        UnitManifest::ModuleRef ref;
        ref.module           = moduleKey;
        ref.targetModule     = identityOfModule(read.get(), read->name());
        ref.targetUnitModule = ref.targetModule;
        manifest.imports.push_back(ref);
    }
    for (const auto &row : manifest.captureRoots) {
        if (row.bindingModule.empty() || row.bindingModule == moduleKey) {
            continue;
        }
        UnitManifest::ModuleRef ref;
        ref.module           = moduleKey;
        ref.targetModule     = row.bindingModule;
        ref.targetUnitModule = row.bindingModule;
        ref.graphId          = row.graphId;
        ref.graphRef         = true;
        manifest.imports.push_back(ref);
    }

    // A graph reference names the graph, not the module it came from: the module that actually
    // holds a by-name function or a generic instance is the owner/declarer table's answer, which
    // is also the answer for a value reached through a wrapper, an alias or a re-export. A syntax
    // import says only where a name was written; the rows below add the modules the unit's graph
    // bodies actually name.
    std::map<std::string, std::uint32_t> nameRefs;
    auto recordNameRef = [&](const std::string &targetModule, std::uint32_t graphId) {
        if (targetModule.empty() || targetModule == moduleKey) {
            return;
        }
        nameRefs.try_emplace(targetModule, graphId);
    };
    if (loaded == nullptr) {
        std::unordered_map<const DraftGraphBuilder *, std::string> graphModules;
        auto addGraphModule = [&](const DraftGraphBuilder *graph, const ModuleUnit *unitOwner) {
            if (graph != nullptr && unitOwner != nullptr && unitOwner->module != nullptr &&
                !graphModules.contains(graph)) {
                graphModules.emplace(
                    graph,
                    identityOfModule(unitOwner->module.get(), unitOwner->module->name()));
            }
        };
        for (const auto &[graph, declared] : program_->rootSubGraphDeclarers_) {
            addGraphModule(graph, declared);
        }
        for (const auto &[graph, owner] : program_->rootSubGraphOwners_) {
            addGraphModule(graph, owner);
        }
        const auto graphModule = [&](const DraftGraphBuilder *graph) -> std::string {
            const auto found = graphModules.find(graph);
            return found == graphModules.end() ? std::string() : found->second;
        };
        const auto graphIsOwnedByUnit = [&](DraftGraphBuilder *graph) {
            const auto owner = program_->rootSubGraphOwners_.find(graph);
            return owner != program_->rootSubGraphOwners_.end() && owner->second == &unit;
        };
        std::unordered_set<const DraftGraphBuilder *> visited;
        std::vector<const DraftGraphBuilder *> work;
        for (const UnitManifest::GraphRow &row : manifest.graphs) {
            if (row.graph != nullptr) {
                work.push_back(row.graph.get());
            }
        }
        if (unit.topGraph != nullptr && unit.topGraph != program_->rootGraph_) {
            work.push_back(unit.topGraph.get());
        }
        if (unit.entry && program_->rootGraph_ != nullptr) {
            // The entry's top graph is the root. Its nodes can call another module's graph
            // directly, so its reference rows are the same reading as a unit top graph's.
            work.push_back(program_->rootGraph_.get());
        }
        while (!work.empty()) {
            const DraftGraphBuilder *graph = work.back();
            work.pop_back();
            if (graph == nullptr || !visited.insert(graph).second) {
                continue;
            }
            const bool fromTopGraph =
                graph == unit.topGraph.get() || graph == program_->rootGraph_.get();
            const std::uint32_t referencingGraphId =
                fromTopGraph ? 0U : graphNumber(graph->graphId());
            const auto visit = [&](DraftGraphBuilder *target) {
                if (target == nullptr || target == program_->rootGraph_.get()) {
                    return;
                }
                const std::string targetModule = graphModule(target);
                const bool local =
                    targetModule.empty() || targetModule == moduleKey || graphIsOwnedByUnit(target);
                recordNameRef(targetModule, referencingGraphId);
                if (local) {
                    work.push_back(target);
                }
            };
            for (const compile_graph_ptr_t &target : graph->dependencyGraphs()) {
                visit(target.get());
            }
            for (const compile_graph_ptr_t &target : graph->subGraphs()) {
                visit(target.get());
            }
            for (const compile_graph_ptr_t &target : graph->ruleGraphs()) {
                visit(target.get());
            }
        }
    } else if (program_ != nullptr && program_->runtimeProgram_ != nullptr) {
        // A loaded body has no compile-time reference table; its runtime reference table names
        // program graph ids. The source maps and the loaded units' numbering say which module
        // each id belongs to.
        std::unordered_map<std::uint32_t, std::string> graphModules;
        for (const auto &[graph, declared] : program_->rootSubGraphDeclarers_) {
            if (graph != nullptr && declared != nullptr && declared->module != nullptr) {
                graphModules.emplace(
                    graphNumber(graph->graphId()),
                    identityOfModule(declared->module.get(), declared->module->name()));
            }
        }
        for (const auto &[graph, owner] : program_->rootSubGraphOwners_) {
            if (graph != nullptr && owner != nullptr && owner->module != nullptr) {
                graphModules.try_emplace(
                    graphNumber(graph->graphId()),
                    identityOfModule(owner->module.get(), owner->module->name()));
            }
        }
        for (const auto &numbering : program_->loadedUnits_.numberings()) {
            const std::string identity = identityOfModuleName(numbering.moduleKey);
            for (std::uint32_t offset = 0; offset < numbering.graphCount; ++offset) {
                graphModules.try_emplace(numbering.firstGraphNumber + offset, identity);
            }
        }
        // A loaded unit's instance graphs belong to their template's module, as the graph rows say:
        // a reference to one of them is a reference to that module's graph.
        for (const UnitManifest::GraphRow &row : manifest.graphs) {
            if (!row.installed || row.programId == 0 || row.kind != "instance") {
                continue;
            }
            const std::string module =
                row.templateModule.empty() ? row.ownerModule : row.templateModule;
            if (!module.empty()) {
                graphModules.try_emplace(row.programId, module);
            }
        }
        // The name references are read from the unit's runtime graphs in the body's order: its
        // declared graphs and then its instance graphs.
        for (const UnitManifest::GraphRow &row : manifest.graphs) {
            if (!row.installed || row.programId == 0) {
                continue;
            }
            const camel::runtime::GraphId loadedId =
                static_cast<camel::runtime::GraphId>(row.programId);
            const std::uint32_t referencedId     = row.programId;
            const camel::runtime::GCGraph *graph = program_->runtimeProgram_->graph(loadedId);
            if (graph == nullptr) {
                continue;
            }
            for (const camel::runtime::GCGraph *targetGraph : graph->refs()) {
                if (targetGraph == nullptr) {
                    continue;
                }
                const auto targetModule =
                    graphModules.find(camel::runtime::toValue(targetGraph->id()));
                if (targetModule != graphModules.end()) {
                    recordNameRef(targetModule->second, referencedId);
                }
            }
        }
    }
    for (const auto &[targetModule, graphId] : nameRefs) {
        UnitManifest::ModuleRef ref;
        ref.module           = moduleKey;
        ref.targetModule     = targetModule;
        ref.targetUnitModule = targetModule;
        ref.graphId          = graphId;
        ref.nameRef          = true;
        manifest.imports.push_back(ref);
    }

    manifest.hasSegment            = unit.topGraphInfo.present;
    manifest.topSegment.present    = unit.topGraphInfo.present;
    manifest.topSegment.topGraphId = unit.topGraphInfo.topGraphId;
    manifest.topSegment.topNodes   = static_cast<std::uint32_t>(unit.topGraphInfo.nodeMap.size());
    manifest.topSegment.copied = unit.topGraph != nullptr && unit.topGraph == program_->rootGraph_
                                     ? 0
                                     : manifest.topSegment.topNodes;
    manifest.topSegment.rootNodes = manifest.topSegment.topNodes;
    if (program_->rootGraph_ != nullptr) {
        const auto &draft = program_->rootGraph_->view();
        for (draft_node_ref_t id = 0; id < draft.nodeSlotCount(); ++id) {
            if (draft.alive(id)) {
                ++manifest.topSegment.totalRootNodes;
            }
        }
    }
    for (const auto &[top, root] : unit.topGraphInfo.nodeMap) {
        manifest.topSegment.nodeMap.emplace_back(nodeIdOf(top), nodeIdOf(root));
    }
    manifest.filled = true;
    unit.manifest   = std::move(manifest);
    reportUnitManifestRows(unit.manifest);
}

void Builder::fillUnitManifests(const std::vector<ModuleUnit *> &order) {
    // One map for the whole pass: every module's identity is asked for (and read from its
    // module) once, not once per unit as each fill would.
    const std::unordered_map<std::string, std::string> moduleIdentityByName =
        moduleIdentitiesByName();
    for (ModuleUnit *unit : order) {
        if (unit != nullptr) {
            fillUnitManifest(*unit, moduleIdentityByName);
        }
    }
    reportProgramManifest();
}

std::vector<Builder::UnitManifest> Builder::unitManifests(bool allUnits) {
    const std::vector<ModuleUnit *> &order = allUnits ? program_->unitOrder_ : programUnits();
    std::unordered_map<std::string, std::string> moduleIdentityByName;
    bool haveIdentities = false;
    for (ModuleUnit *unit : order) {
        if (unit != nullptr && !unit->manifest.filled) {
            if (!haveIdentities) {
                moduleIdentityByName = moduleIdentitiesByName();
                haveIdentities       = true;
            }
            fillUnitManifest(*unit, moduleIdentityByName);
        }
    }
    std::vector<UnitManifest> manifests;
    manifests.reserve(order.size());
    for (ModuleUnit *unit : order) {
        if (unit != nullptr) {
            manifests.push_back(unit->manifest);
        }
    }
    return manifests;
}

Builder::ProgramManifest Builder::programManifest(bool allUnits) {
    ProgramManifest result;
    result.units               = unitManifests(allUnits);
    const auto mergeRequesters = [](UnitManifest::InstanceRow &into,
                                    const UnitManifest::InstanceRow &from) {
        for (const std::string &requester : from.requesters) {
            if (std::find(into.requesters.begin(), into.requesters.end(), requester) ==
                into.requesters.end()) {
                into.requesters.push_back(requester);
            }
        }
    };
    for (const UnitManifest &manifest : result.units) {
        result.moduleUnits[manifest.moduleKey] = manifest.moduleKey;
        ModuleTable &table                     = result.moduleTables[manifest.moduleKey];
        table.module                           = manifest.moduleKey;
        for (const UnitManifest::TableRow &row : manifest.functionRows) {
            table.functions.push_back(row);
        }
        for (const UnitManifest::InstanceRow &row : manifest.instanceRows) {
            // An instance is written in its template's module, whichever unit asked for it: its
            // row goes to the template module's table, not the requesting unit's table.
            ModuleTable &targetTable = result.moduleTables[row.module];
            targetTable.module       = row.module;
            auto found               = std::find_if(
                targetTable.instances.begin(),
                targetTable.instances.end(),
                [&](const UnitManifest::InstanceRow &existing) { return existing.key == row.key; });
            if (found == targetTable.instances.end()) {
                targetTable.instances.push_back(row);
            } else {
                mergeRequesters(*found, row);
            }
            const auto merged = result.mergedInstances.find(row.key);
            if (merged == result.mergedInstances.end()) {
                result.mergedInstances.emplace(row.key, row);
            } else {
                mergeRequesters(merged->second, row);
            }
        }
    }
    return result;
}

void Builder::reportProgramManifest() {
    if (!manifestRowsRequested()) {
        return;
    }
    reportProgramManifestRows(programManifest());
}

} // namespace camel::compile::gir
