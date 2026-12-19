// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The program-wide side of the GIR builder (design principles 10.1 "模块"; the graph model,
 * docs/design/graph-model/README.cn.md 3.9.4): one builder per program, and loading in three
 * steps.
 *
 * 1. Declare (declareModule): each module, once its construction tree is built, makes the
 *    graphs of its functions without bodies, registers its generic functions, its top-level
 *    values and its types, and fills its export table. Nothing of another module is looked
 *    at, so modules may import each other.
 * 2. Build (buildProgram, buildModuleBody): the modules in the order of their imports, each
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
 * A library (buildLibrary) is built the same way by a builder of its own, from the library
 * module instead of the entry module and without a call of `main`: the definition libraries
 * of operators (docs/design/op-semantics, section 9), compiled when a definition is first
 * asked for, after the program itself is built.
 */

#include "builder.h"
#include "builder_support.h"

#include "camel/core/mm.h"
#include "camel/core/module/userdef.h"
#include "camel/core/operator_names.h"
#include "camel/core/operator_table.h"
#include "camel/core/rule_index.h"
#include "camel/core/tags.h"
#include "camel/core/type/composite/func.h"
#include "camel/graph/draft_view.h"
#include "camel/runtime/graph.h"
#include "camel/utils/log.h"
#include "camel/utils/phase_timer.h"

#include "camel/compile/gir/reachable.h"
#include "camel/compile/gir/rule_templates.h"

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
    const camel::core::module::module_ptr_t &module, const std::function<void(Builder &)> &body) {
    const auto unit = program_->units_.find(module.get());
    if (unit == program_->units_.end()) {
        return false;
    }
    Builder &target = builderFor(*unit->second);
    if (&target != this) {
        return target.inModule(module, body);
    }
    GuardScope guardScope(*this);
    TagScope tagScope(*this);
    ResourceConflictScope conflictScope(*this);
    UnitContext context(*this, *unit->second);
    // The sides of a rule are functions of the module's top level: no decorator is around them
    // (language reference 7.6), as for the declarations built above.
    AttrScope attrs(currentAttrs_, camel::core::attr::kNoAttrs);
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

/// The names a top-level value declaration binds: `let x = ...` (NREF), `var x = ...` (VARI of
/// an NREF), `let a, b = ...` and the unpacking forms (an EXEC of NREFs, the first of which
/// may be a temporary the compiler names with a number).
void collectBoundNames(const GCT::node_ptr_t &node, std::vector<std::string> &names) {
    switch (node->type()) {
    case GCT::NodeKind::NREF:
        names.push_back(node->name());
        break;
    case GCT::NodeKind::VARI:
    case GCT::NodeKind::EXEC:
        for (size_t i = 0; i < node->size(); ++i) {
            if (node->at(i)->type() == GCT::NodeKind::NREF) {
                names.push_back(node->at(i)->name());
            } else if (node->type() == GCT::NodeKind::VARI) {
                collectBoundNames(node->at(i), names);
            }
        }
        break;
    default:
        break;
    }
}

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
    : context_(camel::core::context::Context::handleOf(context)), program_(&program) {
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

void Builder::claimRootNodes(size_t firstNode) {
    const size_t count = program_->rootGraph_->view().nodeSlotCount();
    if (program_->rootNodeOwners_.size() < count) {
        program_->rootNodeOwners_.resize(count, nullptr);
    }
    for (size_t id = firstNode; id < count; ++id) {
        if (program_->rootNodeOwners_[id] == nullptr) {
            program_->rootNodeOwners_[id] = currentUnit();
        }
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
        ++graphCount;
        const auto found = program_->rootSubGraphOwners_.find(graph.get());
        const ModuleUnit *owner =
            found != program_->rootSubGraphOwners_.end() ? found->second : nullptr;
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
    for (const ModuleUnit *unit : program_->unitOrder_) {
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
    const GCT::node_ptr_t &root = tree.root();
    try {
        // The generic functions of the top level are templates; the other functions get their
        // graphs (with their declared types, without bodies) from the DECL nodes the
        // construction tree puts ahead of everything else.
        registerGenericTemplates(root);
        for (size_t i = 0; i < root->size(); ++i) {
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
        // The body-less declarations are exported as the operator groups of their names once
        // all of them have been read: the group of a name is its set of overloads (design
        // principles 10.2). A module written in Camel otherwise exports through the program's
        // table; an operator group is the module's own, as it is for a C++ module. The export
        // list is read first: a declaration the module does not export is a private operator of
        // the module.
        GCT::node_ptr_t expt = nullptr;
        for (size_t i = 0; i < root->size(); ++i) {
            if (root->at(i)->type() == GCT::NodeKind::EXPT) {
                expt = root->at(i);
                break;
            }
        }
        exportNativeOperators(expt);
        // The `#impl` functions of this module, once every body-less declaration of it is
        // known: each kernel is checked against the function it stands for, and the function's
        // body graph is recorded as the semantic body a call does not use (design principles
        // 10.4).
        resolveImplDeclarations(root);
        // What step two builds, in the order it is written.
        for (size_t i = 0; i < root->size(); ++i) {
            const GCT::node_ptr_t &child = root->at(i);
            auto declaration             = std::make_unique<TopLevelDeclaration>();
            declaration->gct             = child;
            declaration->unit            = &unit;
            if (child->type() == GCT::NodeKind::EXPT) {
                expt = child;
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
                if (!unit.entry) {
                    // Shown with its module wherever it is shown (dumps, diagnostics, the
                    // debugger), unless it is the entry module's (design principles 10.2).
                    declaration->graph->setName(qualifiedName(unit, child->name()));
                }
                program_->topLevelFunctions_[declaration->graph.get()] = declaration.get();
                unit.declarations.push_back(std::move(declaration));
                continue;
            }
            collectBoundNames(child, declaration->names);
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
        if (expt) {
            unit.exportList = expt;
            exportDeclarations(expt, false);
        }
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
    // A declaration of the top level: no decorator is around it (language reference 7.6).
    AttrScope attrs(currentAttrs_, camel::core::attr::kNoAttrs);
    // Built in the namespace it is declared in, with the `using namespace` of its blocks.
    namespacePath_ = namespacesOf(declaration);
    UsingScope usings(*this, declaration.unit->tree->usingsOf(declaration.gct));
    const size_t firstNode = program_->rootGraph_->view().nodeSlotCount();
    try {
        (void)visit(declaration.gct);
        reportTopLevelValueEffect(declaration, firstNode);
        declaration.state = BuildState::Built;
        if (declaration.isVar) {
            for (const std::string &name : declaration.names) {
                if (const auto cell = declaration.unit->nodeScope->get(name, false);
                    cell.has_value()) {
                    moduleVariableResources_[*cell] = declaration.unit->module->name() + ":" + name;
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
        claimRootNodes(firstNode);
        program_->buildStack_.pop_back();
        throw;
    }
    claimRootNodes(firstNode);
    program_->buildStack_.pop_back();
}

void Builder::reportTopLevelValueEffect(const TopLevelDeclaration &declaration, size_t firstNode) {
    // A module's top level holds the values it declares; a statement that writes outside the
    // program belongs in a function or in the entry (design principles 205). The top level is
    // evaluated once, when the module is loaded -- in every program that imports it, whether or
    // not it reads the value -- so a printing or writing call written here would run before
    // `main` starts. The question asked of the nodes of this build is the narrow one: which of
    // them **writes**, not which of them has an effect. A read is a dependence and not a write,
    // and a module that declares a box of its own is a value like any other -- `state::ref`
    // allocates a resource and writes nothing -- so neither is a statement to move into a
    // function (design principles 10.1). `writesOutsideAtLoad` states the test; the diagnostic
    // names the value it was written in.
    auto &draft = program_->rootGraph_->transaction().edit();
    for (draft_node_ref_t id = static_cast<draft_node_ref_t>(firstNode); id < draft.nodeSlotCount();
         ++id) {
        if (!draft.alive(id)) {
            continue;
        }
        if (!writesOutsideAtLoad(program_->rootGraph_.get(), draft.ref(id))) {
            continue;
        }
        if (!topLevelEffectsReported_.insert(static_cast<size_t>(id)).second) {
            continue; // a declaration built inside this one reported it
        }
        diags_->of(SemanticDiag::TopLevelValueHasEffect)
            .atOrigin(draft.nodeOrigin(id))
            .commit(shownName(declaration));
        return;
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
    if (unit.exportList) {
        try {
            exportDeclarations(unit.exportList, true);
        } catch (const BuildAbortException &) {
        }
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

// ---- Steps two and three for the program ----

bool Builder::buildProgram() {
    cacheReadEnabled_ = true;
    cacheProgram_     = true;
    ensureRootGraph();
    const auto entryIt = program_->units_.find(context_ ? context_->mainModule().get() : nullptr);
    if (entryIt == program_->units_.end()) {
        return false;
    }
    // The entry unit's own builder builds its program, its link and its entry call; the tables
    // the program shares are the same tables this builder reaches.
    const bool built = builderFor(*entryIt->second).buildUnits(*entryIt->second, true);
    // The reading of what the guards of a `match type` cost: how many predicates ran, how many
    // were answered from the cache by (function, type arguments), and how many pairs that is.
    logPredicateCounts();
    return built;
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
        ++graphs;
        const auto found = program_->rootSubGraphOwners_.find(graph.get());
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
        if (found == program_->rootSubGraphOwners_.end() || found->second == nullptr) {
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
        if (found == program_->rootSubGraphOwners_.end() || found->second == nullptr) {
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
    for (const ModuleUnit *unit : program_->unitOrder_) {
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
bool Builder::buildLibrary(const module_ptr_t &module) {
    cacheReadEnabled_ = false;
    ensureRootGraph();
    const auto it = program_->units_.find(module.get());
    if (it == program_->units_.end()) {
        return false;
    }
    const bool built = builderFor(*it->second).buildUnits(*it->second, false);
    logPredicateCounts();
    return built;
}

bool Builder::buildLibraryEntry(
    const module_ptr_t &module, const std::string &entryFunction, FunctionType *expected) {
    ensureRootGraph();
    const auto it = program_->units_.find(module.get());
    if (it == program_->units_.end()) {
        return false;
    }
    // The entry call is made by the entry unit's builder, which holds the per-build state of that
    // unit; the program's caller still reads the problem from this builder.
    cacheReadEnabled_ = false;
    Builder &target = builderFor(*it->second);
    if (&target != this) {
        const bool ok        = target.buildLibraryEntry(module, entryFunction, expected);
        libraryEntryProblem_ = target.libraryEntryProblem_;
        return ok;
    }
    libraryEntryFunction_ = entryFunction;
    libraryEntryExpected_ = expected;
    struct ClearEntryFunction {
        std::string &name;
        FunctionType *&expected;
        ~ClearEntryFunction() {
            name.clear();
            expected = nullptr;
        }
    } clearEntryFunction{libraryEntryFunction_, libraryEntryExpected_};
    return buildUnits(*it->second, true);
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
    // The cache's question is asked here, after the module is declared and its imports are known
    // (the imports were built before it, so their interfaces are fingerprints the key can use). A
    // hit does not open the per-unit `gir` row: no function body of the unit is built.
    if (readUnitFromTheCache(unit)) {
        return true;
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
    // A transform finds a rule for a primitive by the head of the rule's left side, and the
    // family it asks is a module that marks a type it declares with `#ruleset`
    // (`declarationIsARuleSet`). The heads were read while the module's declarations
    // were read (a rule's `__lhs` has no body at that stage, so nothing here could read them);
    // they are filed here, where the module and its diagnostics are in hand: one index per
    // module that wrote rules, read from the module's own pool. A second rule under one head is
    // refused rather than chosen by order -- in a family, and only there: a module that
    // declares no family keeps its rules as values a transform may be handed (`rewrite`,
    // `saturate`), two laws of one head written there are two writings whose choice is the
    // engine's, and no index is asked which of them applies. The pool is read and not emptied,
    // so a module built a second time in this process files the same rules again rather than
    // none.
    std::vector<camel::core::RuleObject> rules;
    bool family = false;
    if (!unit.failed && unit.module) {
        // The module's name is the name its diagnostics carry: a module's diagnostics are made
        // with the module's own name and nothing renames them afterwards, so the pool the
        // reader filed its heads in is this module's.
        rules = camel::core::ruleHeads(unit.module->name());
        // The mark a module writes to say that these rules are one rule set: `#ruleset` on a
        // type it declares (`stdlib/rewrite.cml`). The fact was read where the type was
        // declared, whose tags are the facts just attached (`declarationIsARuleSet`, set on
        // the unit there): reading it here would have to resolve the tag name, and that
        // enters the imports of a module this step is still compiling. Nothing here reads the
        // module's name or the shape of a type, so a module that declares an empty nominal
        // struct without the mark declares no rule set and keeps its rules as values a
        // transform may be handed.
        family = unit.declaresRuleSet;
    }
    if (!rules.empty()) {
        const std::string ruleset = unit.module->name();
        // What each rule's left side names, resolved here: this is the phase where the
        // module's names are in scope and its operator groups exist, and the answer is a fact
        // about the declaration, not about an instance. The head is a token or a callee as the
        // declaration wrote it (`parse/ast/rule_head.cpp`); the token names one of the
        // language's overloadable forms (`overloadableOperatorGroup`, the table the compiler's
        // own `+`/`-`/`*` come from) and the callee names an entity of the module. An entity
        // that is an operator group names every operator the spelling can mean: `*` is the
        // group `__mul__`, whose rules are `mul_d`, `mul_f`, `mul_i32`, and a generic rule is
        // one law over them all. An entity that is a function names no operator -- the rule
        // states its left side with a function of the ruleset, and the index has nothing to
        // file it under, which the reading of the index reports.
        const auto groupNamed = [&](const std::string &name) -> oper_group_ptr_t {
            // The answer a call of that name gets, asked of the same table a call's target is
            // read from: the program's exports for this module (its own declarations and the
            // names its imports bring, `ProgramExports::exportedEntity`), and then the built-in
            // module, which is where the language's own operators are declared.
            if (const auto entity =
                    program_->exports_->exportedEntity(*unit.module, Reference(name));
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
                if (const auto entity =
                        program_->exports_->exportedEntity(*source, Reference(name));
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
            if (const auto byToken =
                    camel::core::overloadableOperatorGroup(rule.head, rule.arity)) {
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
            // operator it belongs to: `#op('std:op/idx_arr')` on `index_into_axis` makes that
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
    if (!inError(&unit)) {
        finishUnitCache(unit);
    }
    return !inError(&unit);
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

    // The modules in the order of their imports: a module after those it imports, except
    // around a cycle of imports, where one of them comes first (its uses of the others build
    // what it needs of them on demand).
    std::vector<ModuleUnit *> order;
    std::unordered_set<ModuleUnit *> seen;
    std::function<void(ModuleUnit &)> visitUnit = [&](ModuleUnit &unit) {
        if (!seen.insert(&unit).second) {
            return;
        }
        for (const auto &site : unit.module->importSites()) {
            if (auto it = program_->units_.find(site.mod.get()); it != program_->units_.end()) {
                visitUnit(*it->second);
            }
        }
        order.push_back(&unit);
    };
    visitUnit(entry);

    const auto inError = [](const ModuleUnit *unit) {
        return unit->failed || (unit->diags && unit->diags->hasErrors());
    };
    for (ModuleUnit *unit : order) {
        builderFor(*unit).buildFrom(*unit);
    }
    bool ok = std::none_of(order.begin(), order.end(), inError);

    // Step three: link.
    if (ok) {
        UnitContext context(*this, entry);
        refOrigin_             = camel::source::kInvalidOriginId;
        const size_t firstNode = program_->rootGraph_->view().nodeSlotCount();
        try {
            // Every direct call gets the captures of its callee; then the entry call, made
            // once `main` has all of its captures (its value holds them); then the captures
            // that call needed.
            linkCaptureSites();
            if (callEntry) {
                buildEntryCall();
                linkCaptureSites();
            }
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
    if (ok) {
        // A declaration's clause is a promise; the bodies measure what it actually touches, and
        // the declaration is held to the promise (design effects plan, step 5). The measurement
        // runs here, while the bodies are still in hand; the report runs per module below, with
        // the other diagnostics of the module being reported.
        //
        // It runs before the two walks below because
        // a region's use of its writes is an edge laid at build time from every node
        // whose *inferred effect* writes (a call, a loop, a branch and an operator alike), and the
        // effect of a call is the measured signature of its callee, so the measurements have to
        // exist before the edges are laid. The measurement reads no edge of this kind --
        // `footprintOf` walks bodies and callee signatures -- so the two may stand in this order.
        effects().withHost(*this).settleInferredResources();
        // The edges themselves, once: what a write owes its region is not derived by each
        // walk that asks what runs (the warning's, the liveness of a graph, the encode, the
        // execution order) -- they follow these edges.
        layRegionWriteEdges();
        effects().withHost(*this).settleEffectfulGraphs();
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
                // The content rule of `Ref<T>`: a reference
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
        ok = std::none_of(order.begin(), order.end(), inError);
    }

    // The functions of an imported module are part of the program as far as something calls
    // them or makes their value, like any function the program does not use: they are not
    // the root graph's own functions, which every reachability walk (encoding, the passes)
    // starts from.
    //
    // The semantic body of an `#impl` function is the exception (design principles 10.4): it is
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

} // namespace camel::compile::gir
