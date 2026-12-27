// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "builder.h"
#include "builder_helpers.h"
#include "builder_support.h"

#include "camel/compile/expression_depth.h"
#include "camel/compile/gir/static_function.h"
#include "camel/core/error/abort.h"
#include "camel/core/numeric_convert.h"
#include "camel/core/operator_names.h"
#include "camel/core/rtdata/string.h"
#include "camel/core/slot.h"
#include "camel/execute/entry_args.h"
#include "camel/execute/executor.h"
#include "camel/execute/limits.h"
#include "camel/execute/pass/params.h"
#include "camel/runtime/control.h"
#include "camel/runtime/graph.h"
#include "camel/utils/log.h"
#include "camel/utils/scope.h"

#include "camel/utils/str.h"
#include "camel/utils/type.h"
#include "core/module/entity_internal.h"
#include <iostream>

#include "camel/core/operator_traits.h"
#include "camel/core/type/collection.h"
#include "camel/core/type/other.h"
#include "camel/core/type/text.h"
#include "camel/core/type/typevar.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <stdexcept>
#define DEBUG_LEVEL -1

using namespace std;
using namespace camel::core::error;
using namespace camel::core::context;
using namespace camel::core::module;
using namespace camel::core::data;
using namespace camel::core::type;

namespace camel::compile::gir {

void Builder::ensureRootGraph() {
    if (program_->rootGraph_) {
        return;
    }
    program_->rootGraph_ = createCompileGraph(
        draftOwners(),
        *context_->sourceContext(),
        context_->graphIds().allocate(),
        FunctionType::create(),
        nullptr,
        "__root__",
        {},
        false);
    if (auto sourceContext = context_ ? context_->sourceContext() : nullptr) {
        program_->rootGraph_->setExtra<camel::source::SourceContext, kSourceContextExtraIndex>(
            sourceContext.get());
    }
}

bool Builder::isTopLevelGraph(const DraftGraphBuilder *graph) const {
    if (graph == nullptr) {
        return false;
    }
    if (graph == program_->rootGraph_.get()) {
        return true;
    }
    return camel::runtime::toValue(graph->graphId()) >= kUnitTopGraphIdBase;
}

bool Builder::atTopLevel() const { return isTopLevelGraph(currGraph_.get()); }

compile_graph_ptr_t Builder::ensureUnitTopGraph(ModuleUnit &unit) {
    if (unit.entry) {
        unit.topGraph = program_->rootGraph_;
        if (unit.topGraph) {
            unit.topGraphInfo.present    = true;
            unit.topGraphInfo.topGraphId = camel::runtime::toValue(program_->rootGraph_->graphId());
        }
        return unit.topGraph;
    }
    if (unit.topGraph) {
        return unit.topGraph;
    }
    const auto id = static_cast<camel::runtime::GraphId>(program_->nextUnitTopGraphId_++);
    auto graph    = createCompileGraph(
        draftOwners(),
        *context_->sourceContext(),
        id,
        FunctionType::create(),
        nullptr,
        std::format("__unit_top_{}__", camel::runtime::toValue(id)),
        {},
        false);
    // The top graph is enclosed by the program root without being one of its subgraphs: what it
    // holds becomes root nodes at the splice, and nothing of it is a graph of the program.
    graph->setOuterGraph(program_->rootGraph_);
    unit.topGraph                = graph;
    unit.topGraphInfo.present    = true;
    unit.topGraphInfo.topGraphId = camel::runtime::toValue(id);
    unit.topGraphInfo.nodeMap.clear();
    return unit.topGraph;
}

void Builder::buildEntryCall() {
    // A program is entered at `main`; a library built as a program of its own (buildLibraryEntry)
    // at the function the caller runs, which is an ordinary top-level function of the module.
    const std::string entryName =
        libraryEntryFunction_.empty() ? std::string("main") : libraryEntryFunction_;
    compile_graph_ptr_t entryGraph = nullptr;
    if (libraryEntryFunction_.empty()) {
        if (auto decoratedMain = decoratedGraphAt(entryName)) {
            entryGraph = *decoratedMain;
        } else if (auto gv = graphsAt(entryName); gv.has_value() && !gv.value()->empty()) {
            entryGraph = gv.value()->front();
        } else if (auto group = genericAt(entryName); group.has_value()) {
            // The program's own `main` can itself be the host-called resource-generic entry:
            // the host supplies the callback value, so the entry is the one instance whose
            // open callbacks may reach any resource. It is named under the entry function.
            if (GenericGroup *templates = genericGroupOf(group.value()); templates != nullptr) {
                for (const generic_template_ptr_t &tmpl : *templates) {
                    if (tmpl != nullptr && tmpl->decl != nullptr &&
                        camel::compile::isResourceGenericTemplate(*tmpl->decl)) {
                        entryGraph = ensureGlobalResourceTemplateInstance(tmpl);
                        if (entryGraph) {
                            break;
                        }
                    }
                }
            }
        }
    } else {
        // A program entered at a library function reads the graph from the export table under
        // the export's name: a plain export's entity holds its graph, and an export whose entity
        // holds no single graph (a resource-generic export's host instance, a decorated one) is
        // recorded on the same table when the export is made. The entry of a generic function of
        // an expected type is the one instance made for the call, which no table holds.
        const camel::core::module::Module *module =
            currentUnit() != nullptr && currentUnit()->module != nullptr
                ? currentUnit()->module.get()
                : module_.get();
        if (module != nullptr) {
            const Reference entryRef(libraryEntryFunction_);
            using Access = camel::core::module::detail::EntityAccess;
            if (auto entity = exports().exportedEntity(*module, entryRef);
                entity.has_value() && Access::isGraphSet(*entity)) {
                const auto &set = Access::graphSet(*entity);
                if (set != nullptr && set->size() == 1) {
                    entryGraph = asCompileGraph((*set)[0]);
                }
            }
            if (entryGraph == nullptr && libraryEntryExpected_ == nullptr) {
                entryGraph = asCompileGraph(exports().exportedGraphHandle(*module, entryRef));
                if (entryGraph == nullptr) {
                    // A resource-generic export of a program of its own: the entity the table
                    // holds is its template, and the one real instance whose open callbacks reach
                    // every resource is made here for the program's entry. Binding it under the
                    // export's name leaves the table the one place a reader of the entry graph
                    // looks, as the entry program's export list leaves it.
                    if (auto group = genericAt(entryName); group.has_value()) {
                        if (GenericGroup *templates = genericGroupOf(group.value());
                            templates != nullptr) {
                            for (const generic_template_ptr_t &tmpl : *templates) {
                                if (tmpl != nullptr && tmpl->decl != nullptr &&
                                    camel::compile::isResourceGenericTemplate(*tmpl->decl)) {
                                    if (compile_graph_ptr_t instance =
                                            ensureGlobalResourceTemplateInstance(tmpl)) {
                                        exports().exportGraph(
                                            *module,
                                            entryRef,
                                            eraseCompileGraph(instance),
                                            instance->graphId());
                                        entryGraph = instance;
                                        break;
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
    if (entryGraph == nullptr && libraryEntryExpected_ != nullptr) {
        // A pass is a generic function of the function it transforms (`(f: F) => F!`, design
        // principles 9.1): the entry is its instance that is a function of the expected type.
        if (auto group = genericAt(entryName); group.has_value()) {
            if (GenericGroup *templates = genericGroupOf(group.value()); templates != nullptr) {
                for (const generic_template_ptr_t &tmpl : *templates) {
                    std::string why;
                    if (compile_graph_ptr_t instance =
                            instantiateGenericAs(tmpl, libraryEntryExpected_, tmpl->func, why)) {
                        entryGraph = instance;
                        break;
                    }
                    libraryEntryProblem_ = why;
                }
            }
        }
    }
    if (entryGraph) {
        // The entry graph stands for the entry function where a diagnostic is about the
        // program as a whole (a translation pass that finds nothing to translate): it
        // shares the origin of `main`, also after passes have inlined `main` into it.
        if (auto sourceContext = context_ ? context_->sourceContext() : nullptr) {
            const auto mainOrigin = graphOriginOf(entryGraph);
            if (mainOrigin != camel::source::kInvalidOriginId) {
                sourceContext->debugMap().registerGraphOrigin(
                    program_->rootGraph_->graphId(),
                    mainOrigin);
                sourceContext->debugMap().registerUnitGraphOrigin(
                    unitIndexOf(program_->rootGraph_),
                    static_cast<std::uint32_t>(
                        camel::runtime::toValue(program_->rootGraph_->graphId())),
                    mainOrigin);
                // Also as the origin of the entry function: the entry graph is rewritten (and
                // renamed) by passes, the question "where is main" outlives that. That question
                // is about the program the context runs, so only building that program records
                // it: a library built as a program of its own (`buildLibraryEntry`: a Camel pass
                // compiled on demand, such as stdlib/rules.cml) has its own entry function, and
                // recording it would move every later diagnostic about the running program to
                // that library's source.
                if (libraryEntryFunction_.empty()) {
                    sourceContext->debugMap().registerEntryOrigin(mainOrigin);
                }
            }
        }
        // `main` is a function like any other: its parameters are the inputs of the
        // program. The entry graph takes the same parameters (`with` ones first) and
        // passes them on, so it never calls `main` with fewer arguments than it takes.
        // Who supplies them is not decided here: a run binds values given from outside
        // (see camel/execute/entry_args.h), a translation takes them as the inputs of
        // what it produces.
        FunctionType *entryType = entryGraph->funcType();
        std::vector<node_handle_t> entryWithArgs, entryNormArgs;
        if (entryType->withTypesCount() + entryType->normTypesCount() > 0) {
            FunctionTypeFactory rootTypeFactory;
            const auto nameAt = [&](size_t argIndex, const char *prefix, size_t i) {
                return argIndex < entryType->argNamesCount()
                           ? std::string(entryType->argNameAt(argIndex))
                           : std::format("{}{}", prefix, i);
            };
            // The entry graph takes the same parameters, and a pack among the `with` ones is not
            // one of them: a pack is the arguments a call writes beyond the fixed parameters, and
            // the entry graph is called with the values given from outside, one per parameter
            // (design principles 4.4, 5.6).
            const size_t entryWithPorts =
                entryType->withTypesCount() - (entryType->hasWithRest() ? 1 : 0);
            for (size_t i = 0; i < entryWithPorts; ++i) {
                const std::string name = nameAt(i, "__w", i);
                const bool isVar       = entryType->withIsVarAt(i);
                Type *type             = entryType->withTypeAt(i);
                rootTypeFactory.addWithArg(name, type, isVar);
                entryWithArgs.push_back(program_->rootGraph_->addPortNode(
                    isVar ? TupleType::cell(type) : type,
                    name,
                    true));
            }
            for (size_t i = 0; i < entryType->normTypesCount(); ++i) {
                const std::string name = nameAt(entryType->withTypesCount() + i, "__n", i);
                const bool isVar       = entryType->normIsVarAt(i);
                Type *type             = entryType->normTypeAt(i);
                rootTypeFactory.addNormArg(name, type, isVar);
                entryNormArgs.push_back(program_->rootGraph_->addPortNode(
                    isVar ? TupleType::cell(type) : type,
                    name,
                    false));
            }
            if (!libraryEntryFunction_.empty()) {
                // A library built as a program of its own has the signature of the function it
                // runs: whoever calls its root (the pass runner) supplies the same arguments and
                // reads the same result as from a call of that function.
                rootTypeFactory.setExitType(entryType->exitType());
            }
            program_->rootGraph_->setFuncType(rootTypeFactory.build());
        } else if (!libraryEntryFunction_.empty()) {
            FunctionTypeFactory rootTypeFactory;
            rootTypeFactory.setExitType(entryType->exitType());
            program_->rootGraph_->setFuncType(rootTypeFactory.build());
        }
        auto entryFuncValue = createFuncDataNode(entryGraph, true, false);
        auto entryCall =
            addCallSite(program_->rootGraph_, entryGraph->funcType()->loweredExitType());
        linkNodes(LinkType::With, entryFuncValue, entryCall);
        for (node_handle_t arg : entryWithArgs) {
            linkNodes(LinkType::With, arg, entryCall);
        }
        for (node_handle_t arg : entryNormArgs) {
            linkNodes(LinkType::Norm, arg, entryCall);
        }
        setGraphReturnFromResult(
            program_->rootGraph_,
            nodeIdOf(entryCall),
            nodeIdOf(entryCall),
            entryGraph->funcType()->exitType());
    } else if (!libraryEntryFunction_.empty()) {
        // The caller checked that the module exports this function before asking for the build;
        // its body is in error if it has no graph.
        throw BuildAbortException();
    } else if (context_->requireEntry()) {
        diags_->of(SemanticDiag::EntryModuleMissingMain).commit(module_->name());
        throw BuildAbortException();
    } else {
        // A library module (no `main`) has no entry call. The root graph still needs a
        // well-formed exit: the graph dumps (std::gir, std::jgir, `inspect -g`) and every
        // reachability walk end at it, and an invalid exit is not a graph one can encode.
        // Nothing executes this root, so the exit is an empty (void) return.
        auto empty = program_->rootGraph_->addStaticDataNode(Data::null());
        setGraphReturnFromResult(
            program_->rootGraph_,
            nodeIdOf(empty),
            nodeIdOf(empty),
            Type::Void());
    }
    // The root graph is the program's own exit: a fault that no `try` block of the program caught
    // reaches it, and there the program ends at the position the fault carries (design principles
    // 3.9). A pass's root is the root of the program it runs, so this is also where a pass says
    // what happens to a fault that leaves it.
    program_->rootGraph_->edit().setExitBehavior(camel::runtime::GraphExitBehavior::Terminate);
    // The module's own root graph holds the top-level statements and is finished here, where no
    // `registerBuiltBody` sees it: an order edge from the module's earlier code into a loop it
    // writes is written on the loop node like the edges of every other body.
    program_->rootGraph_->edit().rehomeOrderEdges();
}

void Builder::registerBuiltBody(const compile_graph_ptr_t &graph) {
    GUARD(graph != nullptr, "A built body is a graph.");
    // A body is registered where it finishes, and a pass over the built bodies would judge a graph
    // registered twice twice: one graph is one body, once.
    for (const compile_graph_ptr_t &known : currentUnit()->builtBodies) {
        if (known.get() == graph.get()) {
            return;
        }
    }
    currentUnit()->builtBodies.push_back(graph);
    graph->edit().rehomeOrderEdges();
}

namespace {

/// The name of parameter `index` of `type`, or the spelling its position gives it when the
/// signature records none. A signature the transform built may record no names (`hasArgNames()`
/// false; `argNameAt` guards on it), and a place that needs a spelling -- a diagnostic naming the
/// parameter, a lookup of the binding a body writes -- must still produce one rather than ask for a
/// name the type does not have.
std::string argNameOrPosition(const FunctionType *type, size_t index) {
    return type->hasArgNames() && index < type->argNamesCount()
               ? std::string(type->argNameAt(index))
               : std::format("arg{}", index);
}

} // namespace

compile_graph_ptr_t Builder::enterScope(
    FunctionType *funcType, const std::string &name,
    const std::vector<camel::source::origin_id_t> &parameterOrigins) {
    // A new graph is a new set of draft nodes: an access remembered for an earlier graph can
    // never be reused here (staticAccessCache_).
    staticAccessCache_.clear();
    std::string scopeName = name;
    const bool topLevel             = atTopLevel();
    const compile_graph_ptr_t outer = topLevel ? program_->rootGraph_ : currGraph_;
    if (name.empty()) {
        currGraph_ = createCompileGraph(
            draftOwners(),
            *context_->sourceContext(),
            context_->graphIds().allocate(),
            funcType,
            outer,
            "",
            parameterOrigins);
        if (topLevel) {
            program_->rootSubGraphOwners_[currGraph_.get()] = currentUnit();
            noteUnitBuilt(currentUnit());
        }
    } else {
        // The functions of one name declared in one block are overloads, one graph each. A
        // graph is found again (the forward declaration of a module-level function, then its
        // definition) by the function type object the declaration carries, never by the name
        // alone: by name the second overload was built into the graph of the first.
        compile_graph_ptr_t found;
        size_t index = 0;
        if (auto graphs = graphScope_->get(name, false); graphs.has_value()) {
            for (; index < graphs.value()->size(); ++index) {
                if (graphs.value()->at(index)->funcType() == funcType) {
                    found = graphs.value()->at(index);
                    break;
                }
            }
        }
        if (!found) {
            found = createCompileGraph(
                draftOwners(),
                *context_->sourceContext(),
                context_->graphIds().allocate(),
                funcType,
                outer,
                name,
                parameterOrigins);
            insertGraph(name, found);
            if (topLevel) {
                program_->rootSubGraphOwners_[found.get()] = currentUnit();
                noteUnitBuilt(currentUnit());
            }
        }
        currGraph_ = found;
        // Each overload has its own scope: they may name their parameters alike.
        if (index > 0) {
            scopeName = std::format("{}#{}", name, index);
        }
    }
    enterGraphScope(currGraph_, scopeName);
    return currGraph_;
}

/// The type written with every type variable replaced by its positional name: two signatures
/// that differ only in the names of their type variables give one key.
std::string genericShapeText(Type *type, std::unordered_map<std::string, size_t> &seen) {
    if (type == nullptr) {
        return "?";
    }
    if (type->code() == camel::core::type::TypeCode::TypeVar) {
        const auto &name = static_cast<camel::core::type::TypeVarType *>(type)->name();
        auto found       = seen.find(name);
        size_t index     = found != seen.end() ? found->second : seen.size();
        if (found == seen.end()) {
            seen.emplace(name, index);
        }
        return "$" + std::to_string(index);
    }
    if (type->code() == camel::core::type::TypeCode::Function) {
        auto *func       = static_cast<FunctionType *>(type);
        std::string text = "(";
        for (size_t i = 0; i < func->withTypesCount(); ++i) {
            text += "with " + genericShapeText(func->withTypeAt(i), seen) + ", ";
        }
        for (size_t i = 0; i < func->normTypesCount(); ++i) {
            text += genericShapeText(func->normTypeAt(i), seen);
            text += i + 1 < func->normTypesCount() ? ", " : "";
        }
        text += ")";
        if (func->hasExitType()) {
            text += " => " + genericShapeText(func->exitType(), seen);
        }
        return text;
    }
    return type->toString();
}

/// Whether two generic declarations are one signature with the type variables renamed: the
/// second family writes the same call as the first (`generic_same_signature`).
bool sameGenericSignature(FunctionType *left, FunctionType *right) {
    if (left == nullptr || right == nullptr) {
        return false;
    }
    std::unordered_map<std::string, size_t> leftSeen;
    std::unordered_map<std::string, size_t> rightSeen;
    return genericShapeText(left, leftSeen) == genericShapeText(right, rightSeen);
}

/// Whether two declarations have the same parameters when the resources a position carries are
/// not read. A resource-only template stands in the ordinary overload set: two declarations that
/// differ only in their resources are the same overload and the second is a redeclaration.
bool sameParametersIgnoringResources(FunctionType *left, FunctionType *right) {
    if (left == nullptr || right == nullptr || left->withTypesCount() != right->withTypesCount() ||
        left->normTypesCount() != right->normTypesCount()) {
        return false;
    }
    for (size_t i = 0; i < left->withTypesCount(); ++i) {
        if (!camel::core::type::typeEqualsIgnoringResources(
                left->withTypeAt(i),
                right->withTypeAt(i))) {
            return false;
        }
    }
    for (size_t i = 0; i < left->normTypesCount(); ++i) {
        if (!camel::core::type::typeEqualsIgnoringResources(
                left->normTypeAt(i),
                right->normTypeAt(i))) {
            return false;
        }
    }
    return true;
}

void Builder::rejectRedeclaredFunction(
    const std::string &name, FunctionType *funcType, const GCT::node_ptr_t &gct, bool plain) {
    if (name.empty()) {
        return;
    }
    if (redeclaredFuncTypes_.contains(funcType)) {
        // Reported at the forward declaration of this function.
        throw BuildAbortException();
    }
    // A generic function of the name is a family of functions, one per type its parameters can
    // take, so an ordinary declaration of the same name in the same block would sit inside it.
    // The generic declarations were registered first, so this is where the ordinary one is
    // refused. A resource-only template is not a user-visible generic function: it takes part in
    // the ordinary overload set as a function whose open resources are filled at the call. Only a
    // declaration that differs from it solely in its resources is the same overload.
    if (plain && templateScope_->has(name, false)) {
        const auto group     = templateScope_->get(name, false);
        const auto templates = group.has_value() ? genericGroupOf(group.value()) : nullptr;
        bool explicitGeneric = false;
        bool duplicate       = false;
        if (templates != nullptr) {
            for (const auto &other : *templates) {
                if (other == nullptr || other->decl == nullptr) {
                    explicitGeneric = true;
                    continue;
                }
                if (!camel::compile::isResourceGenericTemplate(*other->decl)) {
                    explicitGeneric = true;
                    continue;
                }
                duplicate = duplicate || sameParametersIgnoringResources(other->funcType, funcType);
            }
        }
        if (explicitGeneric || duplicate) {
            redeclaredFuncTypes_.insert(funcType);
            diags_->of(SemanticDiag::Redeclaration).atOrigin(gct->origin()).commit(name);
            throw BuildAbortException();
        }
    }
    // A second generic declaration whose parameters are the same types is the same family of
    // signatures, one with other names for the type variables, so the second is a
    // redeclaration too: the two write the same call (`generic_same_signature`). Two that write
    // `when` conditions are told apart by them, exactly as two ordinary declarations of one
    // signature are (design principles 4.4: "同一检查适用于所有带 `when` 的同名重载（有函数体的
    // 普通函数也一样），不是 `#impl` 声明的特例"): the same separation the loop below asks about
    // ordinary functions, asked here about two generic ones.
    if (auto group = templateScope_->get(name, false);
        group.has_value() && !genericGroupOf(group.value())->empty()) {
        const auto *ownWhen = GCT::Tree::of(gct)->whenOf(gct);
        const bool ownResource = camel::compile::isResourceGenericTemplate(
            gct,
            funcType,
            GCT::Tree::of(gct)->headTypeParamsOf(gct) != nullptr);
        const bool ownExplicit =
            !ownResource && (GCT::Tree::of(gct)->headTypeParamsOf(gct) != nullptr ||
                             camel::core::type::containsTypeVar(funcType));
        for (const auto &other : *genericGroupOf(group.value())) {
            if (other == nullptr) {
                continue;
            }
            const bool otherResource =
                other->decl != nullptr && camel::compile::isResourceGenericTemplate(*other->decl);
            const bool otherExplicit =
                !otherResource && other->decl != nullptr &&
                (!other->headParams.empty() || camel::core::type::containsTypeVar(other->funcType));
            // A resource-only template is not a generic function in the language's sense: a
            // declaration that writes type parameters cannot share its name, in either order.
            if ((ownResource && otherExplicit) || (ownExplicit && otherResource)) {
                redeclaredFuncTypes_.insert(funcType);
                diags_->of(SemanticDiag::Redeclaration).atOrigin(gct->origin()).commit(name);
                throw BuildAbortException();
            }
            const bool same = ownResource && otherResource
                                  ? sameParametersIgnoringResources(other->funcType, funcType)
                                  : sameGenericSignature(other->funcType, funcType);
            if (!same) {
                continue;
            }
            if (ownWhen != nullptr) {
                if (const auto *otherWhen = GCT::Tree::of(other->func)->whenOf(other->func)) {
                    SpeculativeInstantiation quiet(*this);
                    std::string overlappingType;
                    const ConditionSeparation separation = separateWhenConditions(
                        ownWhen->condition,
                        otherWhen->condition,
                        [&](const camel::core::type::type_bindings_t &bindings) {
                            return evaluateWhenCondition(
                                ownWhen->condition,
                                funcType,
                                bindings,
                                {},
                                nullptr,
                                currentUnit());
                        },
                        [&](const camel::core::type::type_bindings_t &bindings) {
                            return evaluateWhenCondition(
                                otherWhen->condition,
                                other->funcType,
                                bindings,
                                {},
                                other,
                                currentUnit());
                        },
                        overlappingType);
                    if (separation == ConditionSeparation::Disjoint) {
                        continue; // one family of types each
                    }
                    if (separation == ConditionSeparation::Overlapping) {
                        redeclaredFuncTypes_.insert(funcType);
                        diags_->of(SemanticDiag::WhenDeclarationOverlap)
                            .atOrigin(gct->origin())
                            .commit(
                                name,
                                overlappingType,
                                other->funcType->toString() + " — when " + otherWhen->text,
                                funcType->toString() + " — when " + ownWhen->text);
                        throw BuildAbortException();
                    }
                }
            }
            redeclaredFuncTypes_.insert(funcType);
            diags_->of(SemanticDiag::Redeclaration).atOrigin(gct->origin()).commit(name);
            throw BuildAbortException();
        }
    }
    // A template declaration builds no graph of its own: its instances are the graphs. The
    // placeholders `registerOrdinaryFunctionGraphs` made belong to the ordinary declarations of
    // the block, so a template registration must not take one of them: doing so retypes that
    // ordinary declaration's graph and leaves the following ordinary declarations with the
    // placeholders of the wrong signatures.
    if (!plain) {
        return;
    }
    // A graph this block pre-registered stands for a declaration of the block, and the declaration
    // is what says which graph of the name it is: `registerOrdinaryFunctionGraphs` reads a type
    // before the body is built, so the resources the body writes are not in it yet. The i-th
    // declaration of a name takes the i-th placeholder of that name; a placeholder the declaration
    // computed the same type for is the declaration's graph as it stands, and one whose type the
    // declaration has since made different publishes the declaration's own type -- a call, and the
    // duplicate check below, read the type the declaration declares.
    compile_graph_ptr_t ownGraph;
    if (const auto pre = preRegisteredGraphs_.find(name); pre != preRegisteredGraphs_.end()) {
        if (!pre->second.empty()) {
            ownGraph = pre->second.front();
            pre->second.erase(pre->second.begin());
            if (pre->second.empty()) {
                preRegisteredGraphs_.erase(pre);
            }
            if (ownGraph->funcType() != funcType &&
                ownGraph->funcType()->toString() != funcType->toString()) {
                ownGraph->setFuncType(funcType);
            }
        }
    }
    auto graphs = graphScope_->get(name, false);
    if (!graphs.has_value()) {
        return;
    }
    // The placeholders still waiting for their declarations are not declarations yet: the `when`
    // condition of one is recorded when its declaration is walked, and the check below reads it
    // from there. Two declarations of one name are compared after both have said what they are,
    // so a placeholder of the one or of the other is skipped here.
    std::unordered_set<const DraftGraphBuilder *> placeholders;
    for (const auto &[pendingName, pendingGraphs] : preRegisteredGraphs_) {
        for (const auto &pending : pendingGraphs) {
            placeholders.insert(pending.get());
        }
    }
    for (const auto &graph : *graphs.value()) {
        if (graph == ownGraph || placeholders.contains(graph.get())) {
            continue;
        }
        if (graph->funcType() == funcType) {
            return; // this very function, declared ahead
        }
    }
    // Overloads are told apart by their parameter types alone: a call has nothing else to
    // choose by.
    const auto sameParameters = [](FunctionType *a, FunctionType *b) {
        if (a->withTypesCount() != b->withTypesCount() ||
            a->normTypesCount() != b->normTypesCount()) {
            return false;
        }
        for (size_t i = 0; i < a->withTypesCount(); ++i) {
            if (!a->withTypeAt(i)->equals(b->withTypeAt(i))) {
                return false;
            }
        }
        for (size_t i = 0; i < a->normTypesCount(); ++i) {
            if (!a->normTypeAt(i)->equals(b->normTypeAt(i))) {
                return false;
            }
        }
        return true;
    };
    for (const auto &graph : *graphs.value()) {
        if (graph == ownGraph || placeholders.contains(graph.get())) {
            continue;
        }
        if (sameParameters(graph->funcType(), funcType)) {
            // Two declarations of one name with the same parameters are told apart by their
            // conditions, if they write any: `when` is the applicability condition of an
            // overload (design principles 4.4), so two whose conditions exclude each other cover
            // one family of argument types each and are overloads (design principles 4.4: the same
            // check applies to every same-named overload that has `when`, ordinary functions with
            // bodies included).
            if (const auto *ownWhen = GCT::Tree::of(gct)->whenOf(gct)) {
                const auto other = whenClauses_.find(graph.get());
                if (other != whenClauses_.end()) {
                    SpeculativeInstantiation quiet(*this);
                    std::string overlappingType;
                    const ConditionSeparation separation = separateWhenConditions(
                        ownWhen->condition,
                        other->second.condition,
                        [&](const camel::core::type::type_bindings_t &bindings) {
                            return evaluateWhenCondition(
                                ownWhen->condition,
                                funcType,
                                bindings,
                                {},
                                nullptr,
                                currentUnit());
                        },
                        [&](const camel::core::type::type_bindings_t &bindings) {
                            return evaluateWhenCondition(
                                other->second.condition,
                                graph->funcType(),
                                bindings,
                                {},
                                nullptr,
                                currentUnit());
                        },
                        overlappingType);
                    if (separation == ConditionSeparation::Disjoint) {
                        continue; // one family of argument types each
                    }
                    if (separation == ConditionSeparation::NotComputable &&
                        ownWhen->text != other->second.text) {
                        continue; // two conditions on a value: the call that meets both is
                                  // ambiguous
                    }
                    if (separation == ConditionSeparation::Overlapping) {
                        redeclaredFuncTypes_.insert(funcType);
                        diags_->of(SemanticDiag::WhenDeclarationOverlap)
                            .atOrigin(gct->origin())
                            .commit(
                                name,
                                overlappingType,
                                graph->funcType()->toString() + " — when " + other->second.text,
                                funcType->toString() + " — when " + ownWhen->text);
                        throw BuildAbortException();
                    }
                }
            }
            redeclaredFuncTypes_.insert(funcType);
            diags_->of(SemanticDiag::Redeclaration).atOrigin(gct->origin()).commit(name);
            throw BuildAbortException();
        }
    }
}

void Builder::enterGraphScope(const compile_graph_ptr_t &graph, const std::string &name) {
    currGraph_ = graph;
    if (auto sourceContext = context_ ? context_->sourceContext() : nullptr) {
        currGraph_->setExtra<camel::source::SourceContext, kSourceContextExtraIndex>(
            sourceContext.get());
    }
    nodeScope_      = nodeScope_->enter(name);
    graphScope_     = graphScope_->enter(name);
    decoratedScope_ = decoratedScope_->enter(name);
    templateScope_  = templateScope_->enter(name);
}

void Builder::leaveScope() {
    nodeScope_      = nodeScope_->leave();
    graphScope_     = graphScope_->leave();
    decoratedScope_ = decoratedScope_->leave();
    templateScope_  = templateScope_->leave();
    currGraph_      = currGraph_ ? currGraph_->outerGraph() : nullptr;
}

bool Builder::insertNode(const std::string &name, node_handle_t node) {
    if (nodeScope_->has(name, false)) {
        return false;
    }
    nodeScope_->insert(name, node);
    return true;
}

void Builder::rebindNode(const std::string &name, node_handle_t node) {
    // The innermost scope that has the name is the one a read of it resolves in, so that is the
    // one the write rebinds: an inner scope's `var` of the same name keeps its own binding.
    for (node_scope_ptr_t scope = nodeScope_; scope; scope = scope->outer()) {
        if (scope->has(name, false)) {
            scope->map()[name] = node;
            return;
        }
    }
    nodeScope_->insert(name, node);
}

bool Builder::insertGraph(const std::string &name, const compile_graph_ptr_t &graph) {
    if (auto graphs = graphScope_->get(name, false); graphs.has_value()) {
        graphs.value()->push_back(graph);
        return true;
    }
    graphScope_->insert(name, std::make_shared<graph_set_t>(1, graph));
    return true;
}

bool Builder::insertDecoratedGraph(const std::string &name, const compile_graph_ptr_t &graph) {
    if (!decoratedScope_) {
        return false;
    }
    decoratedScope_->insert(name, graph);
    return true;
}

std::optional<node_handle_t> Builder::importedModuleVariableCell(const std::string &name) {
    const std::optional<camel::core::module::entity> imported = importedEntity(name);
    if (!imported.has_value() || !camel::core::module::detail::EntityAccess::isNode(*imported)) {
        return std::nullopt;
    }
    // The export names the value; the node is made on first use (exportedValueNode), which is
    // also where the module that declares it is built.
    ExportedValue &value =
        *static_cast<ExportedValue *>(camel::core::module::detail::EntityAccess::node(*imported));
    const node_handle_t cell = exportedValueNode(value);
    if (cell == nullptr || !moduleVariableResources_.contains(cell)) {
        return std::nullopt;
    }
    return cell;
}

node_handle_t Builder::resolveNodeByRef(const std::string &name) {
    auto optSrcNode = nodeAt(name);
    if (optSrcNode.has_value() && optSrcNode.value() == nullptr) {
        return unassignedValueOf(name);
    }
    if (!optSrcNode.has_value()) {
        // A name that is another module's exported top-level `var`: the place it stands for is
        // the module's own cell, and both sides read and write that one place (design principles
        // 10.1, the module's values). No version of the name is made here and no cell is made
        // where the name is used: the cell the module declares is what the name denotes.
        optSrcNode = importedModuleVariableCell(name);
    }
    if (!optSrcNode.has_value()) {
        EXEC_WHEN_DEBUG({
            nodeScope_->dump(
                std::cerr,
                [](std::ostream &os, const std::string &key, const node_handle_t &value) {
                    os << "[" << key << "] ";
                    if (value == nullptr) {
                        os << "<invalid>";
                        return;
                    }
                    auto *graph = nodeGraphOf(value);
                    os << graph->name() << "#" << nodeIdOf(value);
                },
                0);
        });
        if (isPoisonedName(name)) {
            throw BuildAbortException();
        }
        auto sourceContext = context_ ? context_->sourceContext() : nullptr;
        auto origin        = (sourceContext && currGraph_) ? graphOriginOf(currGraph_)
                                                           : camel::source::kInvalidOriginId;
        diags_->of(SemanticDiag::UnresolvedReference).atOrigin(origin).commit(name);
        throw BuildAbortException();
    }
    node_handle_t node = optSrcNode.value();

    // A value of an enclosing graph (a module's top level included) is captured.
    return captureInto(currGraph_, node, name);
}

bool Builder::isPoisonedName(const std::string &name) const {
    if (poisonedNames_.empty()) {
        return false;
    }
    for (node_scope_ptr_t scope = nodeScope_; scope; scope = scope->outer()) {
        auto it = poisonedNames_.find(scope);
        if (it != poisonedNames_.end() && it->second.contains(name)) {
            return true;
        }
    }
    return false;
}

bool Builder::isTerminalSealedName(const std::string &name) const {
    for (node_scope_ptr_t scope = nodeScope_; scope; scope = scope->outer()) {
        if (!scope->has(name, false)) {
            continue;
        }
        auto it = terminalSealedNames_.find(scope);
        return it != terminalSealedNames_.end() && it->second.contains(name);
    }
    return false;
}

void Builder::recordDeclaration(
    const std::string &name, node_handle_t node, const GCT::node_ptr_t &decl) {
    const auto origin                    = decl->origin();
    declOrigins_[nodeScope_.get()][name] = origin;
    // A `var` built as a value is still a `var` to the program: the recorder and the tools read
    // the declaration the writer wrote, and only the shape of the graph differs, so the
    // declaration is recorded as the variable it is.
    const bool variable = nameIsSsa(name);
    recorder_->valueDeclared(origin, name, valueTypeOf(nodeTypeOf(node)), variable);
    recorder_->valueBound(
        origin,
        name,
        currGraph_ ? currGraph_->graphId() : runtime::kInvalidGraphId,
        nodeDraftOf(node)->nodeOrigin(nodeIdOf(node)),
        nodeTypeOf(node),
        variable);
}

camel::source::origin_id_t Builder::declarationOf(const std::string &name) const {
    // A capture port is entered into the scopes between the reference and the declaration
    // without a record: the first scope that has one is the scope of the declaration.
    for (node_scope_ptr_t scope = nodeScope_; scope; scope = scope->outer()) {
        if (!scope->has(name, false)) {
            continue;
        }
        if (auto it = declOrigins_.find(scope.get()); it != declOrigins_.end()) {
            if (auto found = it->second.find(name); found != it->second.end()) {
                return found->second;
            }
        }
    }
    return camel::source::kInvalidOriginId;
}

node_handle_t Builder::capturedCellIn(DraftGraphBuilder *graph, node_handle_t origin) const {
    const auto table = capturedValues_.find(graph);
    if (table == capturedValues_.end()) {
        return nullptr;
    }
    for (const CapturedValue &captured : table->second) {
        if (captured.origin == origin) {
            return captured.port;
        }
    }
    return nullptr;
}

std::optional<uint8_t>
Builder::capturePositionOf(DraftGraphBuilder *graph, node_handle_t port) const {
    const auto table = capturedValues_.find(graph);
    if (table == capturedValues_.end()) {
        return std::nullopt;
    }
    for (size_t i = 0; i < table->second.size() && i <= 0xFF; ++i) {
        if (table->second[i].port == port) {
            return static_cast<uint8_t>(i);
        }
    }
    return std::nullopt;
}

namespace {

/// Whether a GCT node is one layer of expression nesting. The GCT builder counts every Data
/// expression it reads at `Builder::visitData`; the nodes named here carry a value through a
/// declaration, a function, a binding, a block, a `return`, an export list or a case, and are not
/// layers of the expression they carry. Everything else counts, as an expression whose operand
/// holds another expression does. A node not counted here still asks the native stack guard, as
/// every visit did before the count.
bool countsAsExpressionLayer(GCT::NodeKind kind) {
    switch (kind) {
    case GCT::NodeKind::DECL:
    case GCT::NodeKind::FUNC:
    case GCT::NodeKind::TYPE:
    case GCT::NodeKind::NREF:
    case GCT::NodeKind::VARI:
    case GCT::NodeKind::EXIT:
    case GCT::NodeKind::EXEC:
    case GCT::NodeKind::EXPT:
    case GCT::NodeKind::CASE:
    case GCT::NodeKind::TCASE:
        return false;
    default:
        return true;
    }
}

} // namespace

void Builder::recordResult(const GCT::node_ptr_t &gct, const std::any &res) {
    if (res.type() != typeid(node_handle_t)) {
        return;
    }
    node_handle_t node = any_cast<node_handle_t>(res);
    if (node == nullptr || isDrefNode(node)) {
        return;
    }
    recorder_->expressionTyped(gct->origin(), valueTypeOf(nodeTypeOf(node)));
}

any Builder::visit(const GCT::node_ptr_t &node) {
    // One layer per expression: a left-associative chain of `n` operands is `n` nested
    // expressions, and the count refuses the layer past
    // `camel::compile::kMaxExpressionNestingDepth`. The wrappers a value is carried through are
    // not layers (`countsAsExpressionLayer`), so the depth is the expression's and not the
    // builder's call depth. The token count is a contract: it is the same in every process, and
    // it names the layer it refused. The stack guard after it stays as the last resort for a
    // shape whose stack use is larger than a Release build's.
    const bool expressionLayer = countsAsExpressionLayer(node->type());
    const bool pastLimit =
        expressionLayer && expressionDepth_ >= camel::compile::kMaxExpressionNestingDepth;
    if (pastLimit) [[unlikely]] {
        diags_->of(SemanticDiag::ExpressionNestedTooDeep)
            .atOrigin(node->origin())
            .commit(camel::compile::kMaxExpressionNestingDepth);
        throw camel::core::error::BuildAbortException{};
    }
    if (camel::execute::nativeStackNearlyExhausted()) [[unlikely]] {
        diags_->of(SemanticDiag::ExpressionNestedTooDeep)
            .atOrigin(node->origin())
            .commit(camel::compile::kMaxExpressionNestingDepth);
        throw camel::core::error::BuildAbortException{};
    }
    struct ExpressionDepthScope {
        size_t &depth;
        bool counted;
        ExpressionDepthScope(size_t &depth, bool counted) : depth(depth), counted(counted) {
            if (counted) {
                ++depth;
            }
        }
        ~ExpressionDepthScope() {
            if (counted) {
                --depth;
            }
        }
    } depthScope(expressionDepth_, expressionLayer);
    if (recorder_ == nullptr) [[likely]] {
        return dispatch(node);
    }
    any res = dispatch(node);
    recordResult(node, res);
    return res;
}

any Builder::dispatch(const GCT::node_ptr_t &node) {
    switch (node->type()) {
    case GCT::NodeKind::DECL:
        return visitDeclNode(node);
    case GCT::NodeKind::FUNC:
        if (node->name().empty() && isGenericHere(node->at(0)->dataType(), node)) {
            return anonymousTemplateOf(node);
        }
        return visitFuncNode(node);
    case GCT::NodeKind::DATA:
        return visitDataNode(node);
    case GCT::NodeKind::TYPE:
        return visitTypeNode(node);
    case GCT::NodeKind::NREF:
        return visitNRefNode(node);
    case GCT::NodeKind::DREF:
        return visitDRefNode(node);
    case GCT::NodeKind::VARI:
        return visitVariNode(node);
    case GCT::NodeKind::LINK:
        return visitLinkNode(node);
    case GCT::NodeKind::ASSIGN:
        return visitAssignNode(node);
    case GCT::NodeKind::WITH:
        return visitWithNode(node);
    case GCT::NodeKind::TAPP:
        return visitTypeApplication(node);
    case GCT::NodeKind::ACCS:
        return visitAccsNode(node);
    case GCT::NodeKind::PICK:
        return visitPickNode(node);
    case GCT::NodeKind::ANNO:
        return visitAnnoNode(node);
    case GCT::NodeKind::EXIT:
        return visitExitNode(node);
    case GCT::NodeKind::EXEC:
        return visitExecNode(node);
    case GCT::NodeKind::EXPT:
        // The export list is read when the module is declared (exportDeclarations).
        return nullptr;
    case GCT::NodeKind::CAST:
        return visitCastNode(node);
    case GCT::NodeKind::LOOP:
        return visitLoopNode(node);
    case GCT::NodeKind::EACH:
    case GCT::NodeKind::COMPREHENSION:
        return visitEachNode(node);
    case GCT::NodeKind::TMTCH:
        return visitTypeMatchNode(node);
    case GCT::NodeKind::SFOR:
        return visitStaticForNode(node);
    case GCT::NodeKind::SCOMP:
        return visitStaticComprehensionNode(node);
    case GCT::NodeKind::SLOOP:
        return visitStaticLoopNode(node);
    case GCT::NodeKind::SACC:
        return visitStaticAccessNode(node);
    case GCT::NodeKind::SERR:
        return visitStaticErrorNode(node);
    case GCT::NodeKind::EVAR:
        return visitEnumVariantValue(node);
    case GCT::NodeKind::SPRD: {
        // A spread read where a value goes is the value of its operand: the run it stands for is
        // handed out by the place that reads it -- a repetition's round (whose region records that
        // its exit yields a run, `GCRegionExit`) or an array literal's item (`builder_rest.cpp`,
        // which builds the pieces itself). A rest argument and a `with` list read the node's own
        // shape before a value is built for it (`builder_call.cpp`, `builder_with.cpp`), so this
        // case never takes their place. The value is kept for the round's reader, because the
        // body's own value is the round's result and not the run (spreadValue_, visitLoopNode).
        any built          = dispatch(node->at(0));
        const auto *asNode = std::any_cast<node_handle_t>(&built);
        node_handle_t operand = asNode != nullptr ? *asNode : nullptr;
        // A string or a range written here is read as the sequence a round hands out: the
        // one-character strings its `__iter__` answers, the integers of a finite range as the
        // array `to_array` makes, or the stream an open-ended range counts on with. The round's
        // reader below sees an array or a stream in every supported case, and its two delivery
        // forms are the same two `GCRegionExit` markings. A value that is not a sequence stays as
        // written and is refused by name where the round is read.
        if (operand != nullptr) {
            bool streams = false;
            if (node_handle_t piece =
                    spreadPieceOf(operand, valueTypeOf(nodeTypeOf(operand)), node->at(0), streams);
                piece != nullptr) {
                operand = piece;
            }
        }
        spreadValue_ = operand;
        return operand != nullptr ? any(operand) : built;
    }
    default:
        throw std::runtime_error("Unknown GCT NodeType");
    }
    return nullptr;
}

bool Builder::isPassDeclaration(const GCT::node_ptr_t &gct) {
    if (!gct->nativeDeclaration()) {
        return false;
    }
    const auto *when = GCT::Tree::of(gct)->whenOf(gct);
    if (when == nullptr) {
        return false;
    }
    // A pass is a function transform `(f: F) => F!` (design principles 9.1): one ordinary
    // parameter and the same type, failable, as the result, and `when is_function::<F>()`. That is
    // the whole classification; what implements it does not enter. A body-less declaration of
    // another shape that is conditioned the same way declares an operator of a function value
    // (`graph_of::<F>(f: F): Graph when is_function::<F>()`).
    const auto *signature = asFunctionType(gct->at(0)->dataType());
    if (signature == nullptr || signature->normTypesCount() != 1 || !signature->hasExitType()) {
        return false;
    }
    const auto *answer = asFallible(signature->exitType());
    if (answer == nullptr || !answer->payloadType()->equals(signature->normTypeAt(0))) {
        return false;
    }
    // The condition's shape check recorded on the declaration whether its whole condition is the
    // pass applicability for the program's root function: a conjunction or disjunction, even one
    // that names the same query, is another condition and declares an operator. The pipeline's
    // pass declaration reads the same verdict; a body-less declaration whose condition is another
    // shape declares an operator, as before.
    if (!when->appliesToRootFunction) {
        return false;
    }
    // A pass takes the function it is applied to and nothing else. The same condition on a
    // declaration with more ordinary parameters is an operator that wants a function.
    if (const auto *declared = asFunctionType(gct->at(0)->dataType());
        declared != nullptr && declared->normTypesCount() != 1) {
        return false;
    }
    return true;
}

/// Whether the module implements the operator this body-less declaration names (`from`, or the
/// declaration's own `module:name`) for it. A name declared more than once is an operator beside
/// something else of the same name (`export_model`: the operator takes the function and an example,
/// the pass takes the function), and then the operator is the declaration that writes `from`.
bool Builder::declarationHasOperator(const GCT::node_ptr_t &gct) {
    std::string uri   = currentUnit()->module->name() + ":" + gct->name();
    const auto tagged = nativeOperatorUri(gct);
    if (tagged.has_value()) {
        uri = *tagged;
    }
    // The operator is registered or has a pass kernel, whether or not its record is installed
    // yet: a pass declaration's record is made from the declaration itself, so asking for the
    // record here would make the declaration look like no operator and defer that record until
    // after a cached body has already been tried.
    const bool registered = camel::core::OperatorTable::instance().lookup(uri).has_value();
    const bool passKernel = context_ != nullptr && context_->execMgr().passKernelOf(uri) != nullptr;
    if (!registered && !passKernel) {
        return false;
    }
    if (tagged.has_value()) {
        return true;
    }
    size_t same                                              = 0;
    const std::function<void(const GCT::node_ptr_t &)> count = [&](const GCT::node_ptr_t &node) {
        if (node->type() == GCT::NodeKind::DECL && node->nativeDeclaration() &&
            node->name() == gct->name()) {
            ++same;
        }
        for (size_t i = 0; i < node->size(); ++i) {
            count(node->at(i));
        }
    };
    if (currentUnit()->tree != nullptr && currentUnit()->tree->root() != nullptr) {
        count(currentUnit()->tree->root());
    }
    return same <= 1;
}

std::vector<camel::source::origin_id_t>
parameterPortOrigins(const context_ptr_t &context, const GCT::node_ptr_t &gct);

void_ptr_t Builder::visitDeclNode(const GCT::node_ptr_t &gct) {
    ENTER("DECL");
    if (gct->nativeDeclaration()) {
        if (isPassDeclaration(gct)) {
            // A pass is a function transform `(f: F) => F!` (design principles 9.1), and the
            // command line's word names it (9.3). This records the name: the export list reads it,
            // and that is where a pass that a program may call becomes an entity of the module --
            // when its declaration is the name the module answers under, which is a question about
            // the whole module rather than about this declaration alone.
            currentUnit()->passDeclarations.insert(gct->name());
            currentUnit()->passDeclarationNodes[gct->name()] = gct;
            // A pass-shaped declaration is also the operator it names when the operator table has
            // traits for that URI: those are the passes a program may call as a function through
            // the general pass-call entry (design principles 9.1, 9.3). A declaration whose `from`
            // names no such operator is the pass alone: its `from` names the kernel the pipeline's
            // word runs, checked where it is written, and no operator rule is made for it.
            if (!declarationHasOperator(gct)) {
                if (const auto uri = nativeOperatorUri(gct);
                    context_ != nullptr && uri.has_value()) {
                    // The URI names the kernel the pipeline's word runs, or an operator some module
                    // implements; one that names neither is refused where it is written.
                    const auto id     = camel::core::OperatorTable::instance().lookup(*uri);
                    const bool kernel = id.has_value() && passKernelOf(*id) != nullptr;
                    if (!kernel && !context_->execMgr().findWithoutImport(*uri).has_value()) {
                        diags_->of(SemanticDiag::NativeDeclarationNotLoaded)
                            .atOrigin(gct->origin())
                            .commit(gct->name(), *uri);
                        throw BuildAbortException();
                    }
                }
                LEAVE("DECL");
                return nullptr;
            }
        }
        // A body-less declaration declares an operator of a C++ module (design principles 6.4):
        // it is checked and kept as an operator rule, not as a graph (step 1).
        // A `constas` parameter is the declaration's compile-time parameter, and a body-less
        // declaration carries it the same way a function with a body does (design principles 5.4):
        // the parameter sits in the declaration's function type, and the call that supplies it is
        // held to a compile-time constant by that type. The operator it declares needs nothing
        // else -- the value reaches it as one of the call's `with` slots, as a `with` parameter's
        // value always does.
        declareNativeOperator(gct);
        if (isPassDeclaration(gct)) {
            // The declaration itself made the operator and its record; the export list must not
            // make them a second time when it reaches the pass.
            currentUnit()->passOperatorDeclarations.insert(gct->name());
        }
        LEAVE("DECL");
        return nullptr;
    }
    GCT::node_ptr_t typeNode = gct->at(0);
    Type *type               = typeNode->dataType();
    if (!gct->isFunc()) {
        currentUnit()->typeDecls[Reference(gct->name())] = type;
        // The tags written before the declaration (`#tag type P = ...`) belong to it, and so do
        // those written on the fields of the struct it writes (design principles 6.2). They are
        // read from C++ with tag::ofDeclaration / tag::ofField.
        const TagFacts tags = tagFactsOf(gct, camel::core::tag::Type);
        camel::core::tag::attachToDeclaration(*module_, Reference(gct->name()), tags.declaration);
        recordFieldTags(gct);
        LEAVE("DECL");
        return nullptr;
    }

    checkFunctionParameterUses(asFunctionType(type), gct);
    if (isGenericHere(type, gct)) {
        // A generic function is a template: its graphs are its instances.
        LEAVE("DECL");
        return nullptr;
    }
    FunctionType *funcType = asFunctionType(type);
    rejectRedeclaredFunction(gct->name(), funcType, gct, true);
    rejectOperatorConflict(gct->name(), funcType, gct);
    compile_graph_ptr_t graph =
        enterScope(funcType, gct->name(), parameterPortOrigins(context_, gct));
    // The signature this declaration's values are made from, so that a place where they meet at one
    // type variable is reported at the declaration (resource_conflict.h). The open signature is the
    // one place a function's resources are written, and no other function shares it; the interned
    // type the DECL carries is shared by every declaration with that shape, so it is not recorded.
    if (graph != nullptr && graph->funcType() != nullptr) {
        declaredFuncTypes_[graph->funcType()] = graph.get();
    }
    if (const auto *when = GCT::Tree::of(gct)->whenOf(gct)) {
        // The declaration's condition, kept while the declarations of one name are read: the
        // next declaration of the name is compared with this one before either body is built
        // (`rejectRedeclaredFunction`; design principles 4.4, and the rule on
        // `impl-declaration-arms`).
        whenClauses_[graph.get()] = *when;
    }
    // The declaration's parameter defaults are evaluated here, where the declaration is,
    // before any body is built: a call written above the definition fills them too, and every
    // call shares the one value (design principles 4.4).
    evaluateDefaults(gct, funcType, graph.get(), false);
    leaveScope();

    LEAVE("DECL");
    return nullptr;
}

/// The positions the parameters of a function are written at, `with` ones first, by slot. The
/// semantic parts the parameter list was parsed into carry them (one per parameter, with its
/// slot); the ports of the function's graph are made from this list, so that what is said about a
/// parameter -- the refusal of a function value that came in through it -- points at the
/// parameter itself.
///
/// A declaration is two nodes before it is one graph (design principles 6.4, step 1): the node the
/// declaration is read from and the node its body is built from may be entered in either order,
/// and the parameter list was parsed once, under the declaration they both come from. So the walk
/// follows the derivation chain and takes the first bundle that numbers its parameters.
std::vector<camel::source::origin_id_t>
parameterPortOrigins(const context_ptr_t &context, const GCT::node_ptr_t &gct) {
    std::vector<camel::source::origin_id_t> origins;
    if (!context || !gct) {
        return origins;
    }
    auto sourceContext = context->sourceContext();
    if (!sourceContext) {
        return origins;
    }
    camel::source::origin_id_t origin = gct->origin();
    for (int hop = 0; hop < 8 && origin != camel::source::kInvalidOriginId; ++hop) {
        for (const camel::source::SemanticBundle *bundle :
             {sourceContext->gctSemantic(origin), sourceContext->astSemantic(origin)}) {
            if (bundle == nullptr) {
                continue;
            }
            for (const camel::source::SemanticPart &part : bundle->parts) {
                if (part.role != camel::source::SemanticRole::Parameter || part.slot < 0) {
                    continue;
                }
                const size_t slot = static_cast<size_t>(part.slot);
                if (origins.size() <= slot) {
                    origins.resize(slot + 1, camel::source::kInvalidOriginId);
                }
                if (origins[slot] == camel::source::kInvalidOriginId) {
                    origins[slot] = part.origin;
                }
            }
        }
        if (!origins.empty()) {
            return origins;
        }
        const camel::source::OriginRecord *record = sourceContext->origin(origin);
        origin = record != nullptr ? record->parent : camel::source::kInvalidOriginId;
    }
    return origins;
}

void Builder::registerOrdinaryFunctionGraphs(const GCT::node_ptr_t &exec) {
    if (exec == nullptr || currGraph_ != program_->rootGraph_) {
        return;
    }
    // The declarations of the block this registration belongs to have not been walked yet, so
    // nothing of an earlier block is still a placeholder (a declaration that aborted leaves one
    // behind, and a graph of another block is never the graph of one here).
    preRegisteredGraphs_.clear();
    for (size_t i = 0; i < exec->size(); ++i) {
        const auto &child = exec->at(i);
        if (child->type() != GCT::NodeKind::FUNC || child->nativeDeclaration()) {
            continue;
        }
        const std::string name = child->name();
        if (name.empty()) {
            continue;
        }
        Type *type = child->at(0)->dataType();
        if (isGenericHere(type, child)) {
            continue;
        }
        enterScope(asFunctionType(boundType(type)), name, parameterPortOrigins(context_, child));
        // The graph is a placeholder until the declaration that owns it is walked: it is in the
        // scope now so that a default read above finds it, and the declaration takes it back
        // (`declareFunction`) instead of making a second graph of the same name and type.
        preRegisteredGraphs_[name].push_back(currGraph_);
        leaveScope();
    }
}
compile_graph_ptr_t Builder::visitFuncNode(const GCT::node_ptr_t &gct) {
    ENTER("FUNC");
    // The function type the position of this lambda expects (design principles 5.9). A body
    // clears the expected type, so it is read before the scope that does so.
    Type *const expectedHere = expectedValueType_;
    ExpectedValueScope functionScope(expectedValueType_, nullptr);
    std::string name         = gct->name();
    GCT::node_ptr_t typeLoad = gct->at(0);
    Type *type               = typeLoad->dataType();
    FunctionType *funcType   = asFunctionType(type);
    // The body's private records are its unit's: the checker walked the body under the unit
    // record of this function node, and the builder reads them with the same round path while
    // building it. The records are let go when this visit ends.
    struct UnitReadScope {
        camel::compile::typecheck::InstanceScope scope;
        camel::compile::typecheck::InstanceRecord *unit = nullptr;
        ~UnitReadScope() {
            if (unit != nullptr) {
                camel::compile::typecheck::releaseRecords(*unit);
            }
        }
    } unitScope;
    if (program_ != nullptr && program_->generics_ != nullptr && gct::Tree::of(gct) != nullptr) {
        const gct::Tree *tree          = gct::Tree::of(gct);
        const gct::Tree::NodeId bodyId = tree->idOf(gct);
        if (bodyId != gct::Tree::kInvalidNodeId) {
            if (auto *unit = program_->generics_->table.findUnit(tree, bodyId);
                unit != nullptr && !unit->records.empty()) {
                unitScope.unit = unit;
                unitScope.scope.enter(&program_->generics_->table, unit);
            }
        }
    }
    if (gct->nativeDeclaration()) {
        // A body-less declaration declares an operator rule; there is no body to build
        // (visitDeclNode, step 1).
        LEAVE("FUNC");
        return nullptr;
    }
    // The tags written before the declaration (design principles 6.2) are resolved here, before
    // the generic early return: they hold for the declaration (`on func`) or for the nodes of its
    // body (`on nodes`). The body's are handed to buildFuncBody below; a tag on a lambda has no
    // declaration to belong to.
    const TagFacts tags = tagFactsOf(gct, camel::core::tag::Func);
    // An operator is declared once per signature, and each overload has its own facts; every
    // other declaration has one entry under its name.
    const std::string signature =
        camel::core::isOverloadableOperatorGroup(name) ? funcType->toString() : std::string{};
    if (!name.empty() && tags.declaration != camel::core::attr::kNoAttrs) {
        camel::core::tag::attachToDeclaration(
            *module_,
            Reference(name),
            signature,
            tags.declaration);
    }
    if (!name.empty()) {
        // What the declaration grants: the permission tags written before it.
        camel::core::tag::attachPermissionsToDeclaration(
            *module_,
            Reference(name),
            signature,
            tags.permissions);
    }
    if (isGenericHere(type, gct)) {
        // A generic function: registered as a template when its block was entered
        // (registerGenericTemplates), built when a call asks for an instance.
        LEAVE("FUNC");
        return nullptr;
    }
    if (instantiationDepth_ > 0) {
        // Inside an instance every function and lambda of the body is built once per
        // instance, and a graph completes its function type in place: each needs its own,
        // with the type variables replaced.
        funcType = instantiateFunctionType(funcType, typeBindings_);
        if (const StaticErrorType *failure = findStaticErrorType(funcType); failure != nullptr) {
            // A signature of a lambda or function written inside an instance whose type expression
            // failed for the types that instance is built at (reference/types.cn.md 8.3).
            reportStaticError(failure, typeLoad->origin());
        }
    }
    // The signature as the source wrote it, kept for the body: once a lambda's unwritten parameters
    // are filled and its rest parameter expanded, `funcType` no longer carries the one name the
    // body writes (`xs` for `xs_0`, `xs_1`, ...), and the tuple that name stands for is built
    // there.
    const FunctionType *const written = funcType;
    if (name.empty()) {
        // A lambda's parameters that write no type take it from the function type of the
        // position the lambda stands in (design principles 5.9).
        funcType = completeLambdaSignature(gct, funcType, expectedHere);
        // The position may hand back nothing (`with <f: (item: int) => void>`): the value the
        // body of the function written there ends with is dropped, so its last statement is a
        // value nothing takes (design principles 11.3). Which position that is comes from the
        // parameter's type, not from where the lambda was written; a lambda that writes its own
        // result type is judged by that instead (`: void` follows the same rule below the body).
        // The position must write that `void`: a function type whose result is still open
        // (`(: int) => <null>`, what the pipe passes down before the body decides it) drops
        // nothing yet.
        const auto *expectedFunc =
            expectedHere != nullptr && expectedHere->code() == TypeCode::Function
                ? tt::as_ptr<FunctionType>(expectedHere)
                : nullptr;
        if (!funcType->hasExitType() && expectedFunc != nullptr && expectedFunc->hasExitType() &&
            isVoidGraphExitType(expectedFunc->exitType()) && gct->size() >= 2) {
            droppedByPosition_.insert(gct->at(1));
        }
    }
    rejectRedeclaredFunction(name, funcType, gct, true);
    rejectOperatorConflict(name, funcType, gct);
    compile_graph_ptr_t graph = enterScope(funcType, name, parameterPortOrigins(context_, gct));
    // A `try` block's body is its own fault boundary (design principles 3.9): what its graph does
    // with a fault that reaches its exit is written on the graph itself -- the faults that arise in
    // it become error values -- so a reader of the graph (a scheduler, a pass that must not weld
    // across the boundary) asks the graph and not the name of the call that made it.
    const bool tryBlock =
        gct != nullptr && GCT::Tree::of(gct) != nullptr && GCT::Tree::of(gct)->isTryBlock(gct);
    if (tryBlock) {
        graph->edit().setExitBehavior(camel::runtime::GraphExitBehavior::FaultsBecomeErrors);
    }
    // The construction node this graph is written as, so that a capture made inside the body can
    // ask whether the program wrote this block or the compiler made it for a body of its own (3.5).
    graphGctOf_[graph.get()] = gct;
    if (const auto *when = GCT::Tree::of(gct)->whenOf(gct)) {
        // The condition belongs to the function, not to its instance: it is evaluated when
        // this graph is selected by a call, where the types and the `with` arguments of the
        // call are known (design principles 4.4).
        whenClauses_[graph.get()] = *when;
        // A condition that is malformed -- not a bool, a name the declaration does not make
        // visible, a query an open type cannot answer -- is a declaration-site error, and is
        // reported here rather than only when a call happens to select the function. A
        // condition that reads a `with` parameter is left for the call, which alone knows the
        // value.
        const WhenResult early =
            evaluateWhenCondition(when->condition, funcType, typeBindings_, {});
        if (early.outcome != WhenOutcome::Holds && early.outcome != WhenOutcome::Fails &&
            early.outcome != WhenOutcome::NeedsWithValue) {
            reportWhenProblem(early, name, when->condition);
        }
    }
    {
        struct DeclarationScope {
            camel::core::attr::AttrSetId &slot;
            camel::core::attr::AttrSetId outer;
            ~DeclarationScope() { slot = outer; }
        } declarationScope{enclosingDeclaration_, enclosingDeclaration_};
        if (!name.empty()) {
            enclosingDeclaration_ = tags.declaration;
        }
        // `buildFuncBody` reads whether this body is written in the body being built from where
        // the declaration stands (`writtenInOpenBody`): a lambda or function written here is,
        // and a declaration this same call builds on demand from elsewhere is not.
        buildFuncBody(gct, graph, funcType, name, tags, written, nullptr);
        // A `try` block's body is the graph whose exit turns a fault into an error value: the
        // value that exit boxes is the body's own, so the type is read off the node the body
        // returns -- not off `funcType`, which an open signature leaves unset and a written
        // position may have narrowed, and not only where the call site takes the value. A
        // body with no value has nothing to box, and a graph that declares that exit without
        // one hands every back end a declared value with no node to read it from, so it is
        // refused here rather than left to a back end.
        if (tryBlock) {
            const runtime::gc_node_ref_t returned = graph->edit().returnNode();
            Type *const bodyValue                 = returned == runtime::kInvalidNodeRef
                                                        ? nullptr
                                                        : nodeTypeOf(graph->view().ref(returned));
            const bool voidBody = bodyValue == nullptr || isVoidGraphExitType(bodyValue);
            // A reference edit's commit answers `void`: the block's value is the fault boundary
            // over that nothing, `void!`, and the throwaway value the boundary boxes is a void
            // static node. The closure's exit still stands at the commit node, so the commit runs
            // before the boundary boxes its answer; only the value the return names is the empty
            // one. Another `try` body that gives no value has nothing to box and stays refused.
            const bool editBlock = GCT::Tree::of(gct)->blockKindOf(gct) == 2;
            if (voidBody && !editBlock) {
                diags_->of(SemanticDiag::BodyGivesNoValue)
                    .atOrigin(gct->origin())
                    .commit(graph->funcType()->toString(), std::string("T!"));
                throw BuildAbortException();
            }
            if (voidBody) {
                const runtime::gc_node_ref_t nothing =
                    graph->edit().materializeStaticValue(NullSlot, Type::Void());
                graph->edit().setReturnNode(nothing, runtime::GCReturnKind::Self);
                graph->setExitType(tryBlockExitType(Type::Void()));
            } else {
                graph->setExitType(tryBlockExitType(bodyValue));
            }
        }
    }
    // A declaration tag whose argument names a function (`#vjp(cube_rule)`) keeps that graph
    // in the reference table of the function's graph: the fact is a graph reference, and the
    // reader finds it in the frozen graph (the frozen graph's `ruleGraphs`).
    attachRuleGraphs(graph, tags.declaration);
    // A declaration fact that has to live on the graph itself: a scheduler reads
    // `#independent` from the exit node of the function it is about to call (design 3.6), and
    // `std::macro` reads `#macro` from the same node (design principles 8) — both are the
    // declaration's fact, not a flag written beside it. `#jit` is read the same way by
    // `jit::compile`, which replaces the calls of a function whose graph carries it, and
    // `#recompute` by `split`, which leaves the calls of such a function out of the residuals.
    if (!name.empty()) {
        camel::core::tag::markIndependentElements(graph->edit(), tags.declaration);
        camel::core::tag::markMacro(graph->edit(), tags.declaration);
        camel::core::tag::markJit(graph->edit(), tags.declaration);
    }
    if (name.empty()) {
        camel::core::tag::markMacro(graph->edit(), enclosingDeclaration_);
    }
    // The declaration's facts go with the graph (design principles 6.2, 10.1): a pass reads what
    // a declaration writes through the function it was given — `#jvp(rule)` names a rule graph,
    // a numeric permission is a flag — not through the module that declares it. A declaration
    // fact is not a node attribute (`attr::fateOf` records that), so it stays cold metadata of
    // the graph rather than an attribute of a node.
    graph->edit().setDeclarationFacts(tags.declaration);
    leaveScope();

    // The decorators make the decorated function; a decorated block applies its own where it is
    // called (visitDecoratedBlock).
    const std::vector<GCT::node_ptr_t> annoNodes =
        gct->decoratedBlock() ? std::vector<GCT::node_ptr_t>{} : appliedDecoratorsOf(gct);
    if (!annoNodes.empty()) {
        graph_ptr_t decorated = buildDecoratedGraph(name, graph, annoNodes);
        attachRuleGraphs(decorated, tags.declaration);
        // The decorated function has the declaration's parameters: a call that leaves a
        // defaulted one out fills the same value through it.
        if (const auto found = defaults_.find(graph.get()); found != defaults_.end()) {
            defaults_[decorated.get()] = found->second;
        }
        insertDecoratedGraph(name, decorated);
        decoratedOf_[graph.get()] = decorated;
    }

    LEAVE("FUNC");
    return graph;
}

FunctionType *Builder::completeLambdaSignature(
    const GCT::node_ptr_t &gct, FunctionType *funcType, Type *expected) {
    const auto *unwritten = GCT::Tree::of(gct)->unwrittenParamsOf(gct);
    // A pack among the `with` parameters (`<..ws> (..xs) => ...`) is open in the same sense a
    // parameter without a type is: the function type of the position says what it stands for
    // (the pack rule of design principles 5.6). It is not
    // in the GCT's unwritten list -- that list is about parameter types -- so it joins the holes
    // here, at its own index (the `with` parameters are numbered first).
    const bool withPack = funcType->hasWithRest();
    std::vector<GCT::Tree::UnwrittenParam> holes;
    if (unwritten != nullptr) {
        holes = *unwritten;
    }
    if (withPack) {
        holes.push_back({funcType->withTypesCount() - 1, gct->origin(), true});
        std::stable_sort(holes.begin(), holes.end(), [](const auto &a, const auto &b) {
            return a.index < b.index;
        });
    }
    if (holes.empty()) {
        return funcType;
    }
    // A lambda takes the types it does not write from the function type of the position it
    // stands in (design principles 5.9). That expected type reaches this point through the one
    // channel of the expected type (`expected`): an argument to a parameter of function type,
    // the value of a declared type, or the result of a function whose result type is a function
    // type.
    if (expected == nullptr) {
        const std::string name(argNameOrPosition(funcType, holes[0].index));
        diags_->of(SemanticDiag::LambdaParameterWithoutType)
            .atOrigin(holes[0].origin)
            .commit(name, "nothing here expects a function type");
        throw BuildAbortException();
    }
    if (expected->code() != TypeCode::Function) {
        const std::string name(argNameOrPosition(funcType, holes[0].index));
        diags_->of(SemanticDiag::LambdaParameterWithoutType)
            .atOrigin(holes[0].origin)
            .commit(
                name,
                std::format(
                    "the type expected here, '{}', is not a function type",
                    expected->toString()));
        throw BuildAbortException();
    }
    const auto *expectedFunc = tt::as_ptr<FunctionType>(expected);
    const size_t withCount   = funcType->withTypesCount();
    const size_t total       = withCount + funcType->normTypesCount();
    const auto report        = [&](const GCT::Tree::UnwrittenParam &param,
                                   const std::string &reason) -> void {
        const std::string name(argNameOrPosition(funcType, param.index));
        diags_->of(SemanticDiag::LambdaParameterWithoutType)
            .atOrigin(param.origin)
            .commit(name, reason);
        throw BuildAbortException();
    };
    // A rest parameter (`(..xs) => body`) stands for the parameters the lambda's list leaves over:
    // it absorbs the expected type's members from its index on, so it is the one shape where the
    // lambda's parameter count may be smaller than the expected type's. The flag is the written
    // parameter's (GCT recorded it), not a difference in arithmetic -- an omitted parameter type
    // keeps the strict comparison, because a hole that takes one type cannot stand for several.
    const GCT::Tree::UnwrittenParam *restHole = nullptr;
    for (const GCT::Tree::UnwrittenParam &param : holes) {
        if (param.rest) {
            restHole = &param;
            break;
        }
    }
    // A lambda takes the `with` list it does not write from the position it stands in as well
    // (design principles 5.9: the types it does not write come from the function type of the
    // position). A transform's result declares the differentiated function's own `with` list --
    // `Vjp<F>` is `<..WithOf<F>> (..ParamsOf<F>) => ...` -- and the library's `vjp` answers a
    // lambda written `(..xs) => ...`, so this is the one place the two lists differ: without
    // adopting the position's list the value would answer `(..ParamsOf<F>)` while the declaration
    // promises the `with` prefix too, and `vjp(f)<2.0>(3.0)` would pass a `with` argument to a
    // function with no `with` port. A lambda that *writes* a `with` list of its own keeps it, and
    // one that writes a different number of them than the position has is told so below.
    const size_t expectedWith = expectedFunc->withTypesCount();
    const size_t adoptedWith  = withCount == 0 && expectedWith > 0 ? expectedWith : size_t{0};
    // A pack among the `with` parameters stands for the position's `with` list from its own index
    // on, one `with` parameter each, exactly as an ordinary rest parameter stands for the ordinary
    // ones: the arity it leaves open is the position's, so the count compared below is the
    // position's too. A pack is last in the list (the parser refuses one that is not), so the
    // parameters before it are the written ones.
    const size_t withPackAt    = withPack ? withCount - 1 : withCount;
    const size_t effectiveWith = withPack ? expectedWith : withCount + adoptedWith;
    const size_t expectedTotal = expectedWith + expectedFunc->normTypesCount();
    if (withPack && expectedWith < withPackAt) {
        report(
            holes[0],
            std::format(
                "the expected type '{}' has {} `with` parameters and the lambda writes {} before "
                "its pack",
                expectedFunc->toString(),
                expectedWith,
                withPackAt));
    }
    if (restHole == nullptr) {
        if (expectedTotal != effectiveWith + funcType->normTypesCount()) {
            report(
                holes[0],
                std::format(
                    "the expected type '{}' takes {} parameters and the lambda {}",
                    expectedFunc->toString(),
                    expectedTotal,
                    effectiveWith + funcType->normTypesCount()));
        }
    } else if (
        restHole->index >= withCount &&
        expectedFunc->normTypesCount() < restHole->index - withCount) {
        // An ordinary rest parameter stands for the expected type's ordinary members from its own
        // position on, and for however many there are -- none included -- so the one thing the
        // position owes it is to reach it. The position is counted among the expected type's
        // ordinary members: the lambda's `with` parameters are numbered before them, and a `with`
        // list the lambda writes is never longer or shorter than the position's (only a pack
        // absorbs a difference, and a pack has its own comparison above), so counting them here as
        // well would demand `with` members' worth of ordinary ones that nothing stands in for.
        //
        // A pack among the `with` parameters is not this comparison's subject: it sits at a `with`
        // index, so the position it needs in front of it is a number of `with` members, which the
        // comparison above already states, and the members past that point are what it stands for.
        report(
            *restHole,
            std::format(
                "the expected type '{}' ends before the rest parameter, which stands for the "
                "parameters from position {} on",
                expectedFunc->toString(),
                restHole->index - withCount + 1));
    }
    const auto typeAt = [&](size_t index) -> Type * {
        return index < withCount ? funcType->withTypeAt(index)
                                 : funcType->normTypeAt(index - withCount);
    };
    const auto nameAt = [&](size_t index) -> std::string {
        return funcType->hasArgNames() ? std::string(funcType->argNameAt(index)) : std::string{};
    };
    FunctionTypeFactory factory;
    factory.setHasCompileInfo(funcType->hasArgNames());
    // The result type: the one written, or the one the expected function type gives. An
    // expected result that still holds a type variable says nothing, and the body decides.
    Type *exitType = funcType->hasExitType() ? funcType->exitType() : nullptr;
    if (exitType == nullptr && expectedFunc->hasExitType() &&
        !containsTypeVar(expectedFunc->exitType())) {
        exitType = expectedFunc->exitType();
    }
    factory.setExitType(exitType);
    // The `with` list a lambda does not write is the position's (design principles 5.9), and a call
    // numbers `with` parameters before the ordinary ones, so the adopted list goes in first.
    for (size_t k = 0; k < adoptedWith; ++k) {
        factory.addWithArg(
            expectedFunc->hasArgNames() ? std::string(expectedFunc->argNameAt(k)) : std::string(),
            expectedFunc->withTypeAt(k),
            expectedFunc->withIsVarAt(k),
            expectedFunc->withNeedsCompileTimeAt(k));
    }
    size_t hole = 0;
    for (size_t i = 0; i < total; ++i) {
        Type *type  = typeAt(i);
        bool isHole = hole < holes.size() && holes[hole].index == i;
        if (isHole) {
            const GCT::Tree::UnwrittenParam &param = holes[hole++];
            if (param.rest && i < withCount) {
                // A pack among the `with` parameters stands for the position's `with` list from its
                // own index on, one `with` parameter each, named after the pack (`ws_0`, `ws_1`,
                // ...) as an ordinary rest parameter names the parameters it stands for. The body
                // reads the pack itself as the tuple of them, built where the body is
                // (buildFuncBody), so what it can forward is `ws` and not one name per element.
                const std::string base = nameAt(i);
                for (size_t k = i; k < expectedWith; ++k) {
                    Type *const expanded = expectedFunc->withTypeAt(k);
                    if (expanded == nullptr) {
                        report(
                            param,
                            "the expected function type does not say what this parameter is");
                    }
                    factory.addWithArg(
                        base + "_" + std::to_string(k - i),
                        expanded,
                        expectedFunc->withIsVarAt(k),
                        expectedFunc->withNeedsCompileTimeAt(k));
                }
                continue;
            }
            if (param.rest) {
                // The rest parameter stands for the expected type's members from this position on:
                // one parameter each, named after the rest parameter (`xs_0`, `xs_1`, ...), typed
                // by that member. The single `void` slot the GCT signature kept stands for none of
                // them, so nothing is added for it. A rest parameter stands for any number of
                // parameters including none, which is why the arity check above only requires the
                // expected type to reach this position.
                const std::string base = nameAt(i);
                // The ordinary parameters the rest hole stands for, and only them: the expected
                // type's `with` list is not one of the lambda's parameters (a `with` value reaches
                // the body as a value of the function, not as an argument), so the range is the
                // expected type's ordinary count, not its total.
                for (size_t k = i; k - withCount < expectedFunc->normTypesCount(); ++k) {
                    Type *const expanded = k < withCount ? expectedFunc->withTypeAt(k)
                                                         : expectedFunc->normTypeAt(k - withCount);
                    if (expanded == nullptr) {
                        report(
                            param,
                            "the expected function type does not say what this parameter is");
                    }
                    factory.addNormArg(base + "_" + std::to_string(k - i), expanded, false);
                }
                continue;
            }
            // A hole is filled from a member the position has. A rest parameter, or a pack among
            // the `with` parameters, is the one shape where the lambda's list may be longer than
            // what the comparison above measures -- that comparison is about the hole the shape
            // stands for -- so a parameter written after it asks here whether the position reaches
            // it at all. Reading past the end instead would take whatever lies next in the type's
            // storage.
            const size_t memberAt = i < withCount ? i : i - withCount;
            const size_t members  = i < withCount ? expectedWith : expectedFunc->normTypesCount();
            if (memberAt >= members) {
                report(
                    param,
                    std::format(
                        "the expected type '{}' ends before the parameter at position {}, which "
                        "the lambda writes",
                        expectedFunc->toString(),
                        i + 1));
            }
            Type *const wanted = i < withCount ? expectedFunc->withTypeAt(i)
                                               : expectedFunc->normTypeAt(i - withCount);
            if (wanted == nullptr) {
                report(param, "the expected function type does not say what this parameter is");
            }
            if (containsTypeVar(wanted)) {
                std::vector<std::string> names;
                GCT::collectTypeVarsWithoutPlaceholders(wanted, names);
                report(
                    param,
                    std::format(
                        "the expected type '{}' still holds the type variable '{}', which this "
                        "position does not bind",
                        expectedFunc->toString(),
                        names.empty() ? std::string("?") : names.front()));
            }
            type = wanted;
        }
        if (i < withCount) {
            factory.addWithArg(
                nameAt(i),
                type,
                funcType->withIsVarAt(i),
                funcType->withNeedsCompileTimeAt(i));
        } else {
            factory.addNormArg(nameAt(i), type, funcType->normIsVarAt(i - withCount));
        }
    }
    return factory.buildOpen();
}

void Builder::stampPermissions(node_handle_t operNode) const {
    if (operNode != nullptr) {
        nodeDraftOf(operNode)->setNodePermissions(nodeIdOf(operNode), numericPermissions_);
        nodeDraftOf(operNode)->setNodeAttrs(nodeIdOf(operNode), currentAttrs_);
    }
}

namespace {

/// Whether `gct` is the function node a `try` block's body was built as: the tree marks it where
/// the expression is visited (`GCT::Tree::isTryBlock`), and the graph built from it is the one
/// whose exit turns a fault into the error value of the block's own value.
bool isTryBody(const GCT::node_ptr_t &gct) {
    return gct != nullptr && GCT::Tree::of(gct) != nullptr && GCT::Tree::of(gct)->isTryBlock(gct);
}

/// Whether the GCT `node`, or something it contains, reads the value `name`. The body of a lambda
/// is a GCT node by the time its graph is built, and a name the body does not declare stands in it
/// as the reference it makes (NREF for a value, DREF for something reached as a declaration), so
/// the question is asked of the graph the body already is rather than of the source it came from.
/// GIR asks it before building the tuple a rest parameter stands for: a lambda that never reads its
/// rest parameter gets no node, and its graph is what it was.
bool graphNamesValue(const GCT::node_ptr_t &node, const std::string &name) {
    if (node == nullptr) {
        return false;
    }
    const GCT::NodeKind kind = node->type();
    if ((kind == GCT::NodeKind::NREF || kind == GCT::NodeKind::DREF) && node->name() == name) {
        return true;
    }
    if (kind == GCT::NodeKind::FUNC) {
        // A function or lambda written inside the body has a body of its own, and its names are not
        // this body's.
        return false;
    }
    for (size_t i = 0; i < node->size(); ++i) {
        if (graphNamesValue(node->at(i), name)) {
            return true;
        }
    }
    return false;
}

} // namespace
std::vector<camel::source::origin_id_t>
Builder::parameterCheckerOrigins(const GCT::node_ptr_t &gct) const {
    return parameterPortOrigins(context_, gct);
}

bool Builder::writtenInOpenBody(const GCT::Node *func) const {
    if (func == nullptr) {
        return false;
    }
    const GCT::Tree *tree      = GCT::Tree::of(func);
    const GCT::Node *enclosing = tree != nullptr ? tree->enclosingFunctionOf(func) : nullptr;
    if (enclosing == nullptr) {
        return false;
    }
    for (const GCT::Node *open : openFunctions_) {
        if (open == enclosing) {
            return true;
        }
        // An instance copy stands for the declaration it was made from: a body open on the copy
        // is the body that declaration is written in. The record of the copy names the template,
        // and the template names the declaration it copied.
        if (open == nullptr || program_ == nullptr || !program_->generics_) {
            continue;
        }
        const GCT::Tree *openTree = GCT::Tree::of(open);
        if (openTree == nullptr) {
            continue;
        }
        const camel::compile::typecheck::InstanceRecord *record =
            program_->generics_->table.findByBody(openTree, openTree->idOf(open));
        if (record != nullptr && record->body == open && record->tmpl != nullptr &&
            record->tmpl->func == enclosing) {
            return true;
        }
    }
    return false;
}

void Builder::buildFuncBody(
    const GCT::node_ptr_t &gct, const compile_graph_ptr_t &graph, FunctionType *funcType,
    const std::string &name, const TagFacts &bodyTags, const FunctionType *written,
    const ConstasValues *bodyConstas,
    const std::vector<GenericValueParameter> *genericValueParameters) {
    // A rule's right side is expanded where the rule is applied: while the pattern is built its
    // `static` calls stay marked calls (design principles 6.5). A lambda written in the right side
    // is part of it; a function it calls is a body of its own and is built as one. The rule
    // declaration marked the function's syntax and the mark travelled to its construction node;
    // the graph carries it on so that the rewrite engines and rulesets read the graph, not its
    // name.
    const GCT::RuleSide ruleSide = gct != nullptr && gct->type() == GCT::NodeKind::FUNC
                                       ? gct->ruleSide()
                                       : GCT::RuleSide::None;
    if (ruleSide != GCT::RuleSide::None) {
        graph->edit().setRuleSide(static_cast<camel::runtime::GraphRuleSide>(ruleSide));
    }
    const bool outerRuleRightSide = buildingRuleRightSide_;
    struct RuleRightSideRestore {
        bool &flag;
        bool outer;
        ~RuleRightSideRestore() { flag = outer; }
    } ruleRightSideRestore{buildingRuleRightSide_, outerRuleRightSide};
    buildingRuleRightSide_ =
        ruleSide == GCT::RuleSide::Right || (name.empty() && outerRuleRightSide);
    // A rule's right side that is built where its declaration stands -- one whose head declares no
    // type or `with` parameters and whose `static loop` reads none of the matched values -- is not
    // an instance of anything: a `static` step that cannot be done in it voids this application
    // of the rule, with `why_not` naming the reason (principles 9.7; reference graph 3.5). An
    // instance of a template is built under `instantiationDepth_`, and its `static` step stays
    // the attempt's verdict (the body does not come about, the application is void without an
    // instance). The two are told apart by where the body is built, which is the one thing the
    // step can leave its wording on: the graph node, or the reason of the instance that failed.
    const bool outerRuleRhsStaticRefusal = ruleRhsStaticRefusal_;
    struct RuleRhsStaticRefusalRestore {
        bool &flag;
        bool outer;
        ~RuleRhsStaticRefusalRestore() { flag = outer; }
    } ruleRhsStaticRefusalRestore{ruleRhsStaticRefusal_, outerRuleRhsStaticRefusal};
    ruleRhsStaticRefusal_ =
        (ruleSide == GCT::RuleSide::Right || (name.empty() && outerRuleRhsStaticRefusal)) &&
        instantiationDepth_ == 0;
    // A body built on the way of an expanded `static` call (an instance the call asks for, a
    // lambda written in its body) is a body of its own: the values the marked call bound are not
    // the values its own computations read (design principles 6.5). Entering the scope explicitly
    // gives this body an empty expansion context and restores the enclosing one when it ends.
    StaticExpansionScope expansionScope(*this, nullptr);
    // The function's graph has the permissions of its own body (which include those of the
    // code it is written in), not those of the place that asked for it to be built (a call
    // that instantiates a generic function, a block that declares it). The permission tags
    // written before the declaration (`#[contract] func f`) grant to the body too.
    // A lambda is different: its body is an expression written where the lambda is, so it also
    // inherits the permissions in force there (`#[reassociate] func f` grants to the lambda in
    // f's body, design principles 7.5). A named function is built on demand, possibly from a
    // call site, so it must not take the permissions of the place that built it.
    const camel::core::sem::PermissionMask inherited =
        name.empty() ? numericPermissions_ : camel::core::sem::kNoPermissions;
    NumericPermissionScope permissions(
        numericPermissions_,
        static_cast<camel::core::sem::PermissionMask>(inherited | bodyTags.permissions));
    // A headed block's body reads the module its head named, and reads it there and nowhere else
    // (design 15.1): the module is a name layer of the body, in force while the body is built.
    // It is read from the syntax tree beside this body's function node and pushed here rather than
    // at the callers, because a body inside a generic function is built when an instance asks for
    // it (`instantiateGeneric`), not where the block is written, and the layer is the body's either
    // way.
    const BlockHeadModuleScope headScope(
        blockHeadModules_,
        GCT::Tree::of(gct)->blockHeadModuleOf(gct));
    // The scope the body is written in, for what a block's handles may do (checkHandleScopes): a
    // block's own body, a function whose signature names a handle type, or -- for a lambda -- the
    // scope it is written in. A named function is built where a call asks for it, so it never takes
    // the scope of that place.
    HandleScope handleScope = HandleScope::Plain;
    if (const int blockKind = GCT::Tree::of(gct)->blockKindOf(gct); blockKind != 0) {
        handleScope = blockKind == 2 ? HandleScope::Edit : HandleScope::View;
    } else if (containsGraphHandle(funcType)) {
        handleScope = HandleScope::Helper;
    } else if (name.empty() && !handleScopeStack_.empty()) {
        handleScope = handleScopeStack_.back();
    }
    handleScopeStack_.push_back(handleScope);
    handleScopes_[graph.get()] = handleScope;
    struct HandleScopePop {
        std::vector<HandleScope> &stack;
        ~HandleScopePop() { stack.pop_back(); }
    } handleScopePop{handleScopeStack_};
    // The facts of the tags written before the function hold for the nodes of its body
    // (`on nodes`), for everything written in it.
    AttrScope attrs(currentAttrs_, camel::core::attr::unite(currentAttrs_, bodyTags.nodes));
    // The body and the place it is written in are kept for a `static` call of it: the call builds
    // this body again in its caller's graph (design principles 6.5).
    rememberStaticBody(graph, gct);
    // A function (or a lambda) written inside a `match type` arm has returns of its own.
    StaticBodyScope *outerStaticBody = std::exchange(activeStaticBody_, nullptr);
    const size_t outerStaticDepth    = std::exchange(staticDepth_, 0);
    // A nested function is a boundary for rest parameters too: `..ts` of an enclosing
    // expansion cannot be spread inside another graph.
    RestBody *outerRestBody        = std::exchange(activeRestBody_, nullptr);
    const size_t outerRestBindings = restBindings_.size();
    // The body EXEC is where the tags of the function are the body region's, not a block's.
    struct FunctionBodyScope {
        const GCT::Node *&slot;
        const GCT::Node *outer;
        FunctionBodyScope(const GCT::Node *&s, const GCT::Node *body) : slot(s), outer(s) {
            slot = body;
        }
        ~FunctionBodyScope() { slot = outer; }
    } bodyScope(functionBody_, gct->at(1));
    // A function or lambda written inside the body being built reads the body's compile-time
    // names by where it is written: the `n` of an enclosing `static for` round and the value of
    // an enclosing `constas` parameter are names of its body, and a name it declares itself
    // stands over them (the node and template scopes, and `declaredLocally`, do that). Whether
    // this body is written inside a body the builder is in is where its declaration stands
    // (`writtenInOpenBody`), not the entry it was reached by: a declaration built on demand
    // inside another body, an instance and a rest expansion are not written there, and start
    // from their own values.
    const bool writtenInBody = writtenInOpenBody(gct);
    struct OpenFunctionScope {
        std::vector<const GCT::Node *> &functions;
        OpenFunctionScope(std::vector<const GCT::Node *> &into, const GCT::Node *function)
            : functions(into) {
            functions.push_back(function);
        }
        ~OpenFunctionScope() { functions.pop_back(); }
    } openFunctionScope(openFunctions_, gct);
    auto outerStaticValues = staticValueScopes_;
    if (!writtenInBody) {
        staticValueScopes_.clear();
    }
    // The same rule for the `constas` values: a body written in the body being built reads the
    // enclosing values, and the values it was built with as an instance (its own `constas`
    // parameters, which stand over a name of an enclosing body) are read over them. A body the
    // builder reached from elsewhere starts from its own values only.
    ConstasValues outerConstas = std::move(constasBindings_);
    constasBindings_.clear();
    if (writtenInBody) {
        constasBindings_ = outerConstas;
    }
    if (bodyConstas != nullptr) {
        for (const auto &[constasName, constasValue] : *bodyConstas) {
            constasBindings_[constasName] = constasValue;
        }
    }
    struct ConstasBodyScope {
        ConstasValues &slot;
        ConstasValues outer;
        ~ConstasBodyScope() { slot = std::move(outer); }
    } constasBodyScope{constasBindings_, std::move(outerConstas)};
    bool pushedCaptureOrigins = false;
    try {
        registerGraphOrigin(context_, graph, gct, unitIndexOf(graph), "gir.func.graph");
        const auto withPorts = graph->view().withPorts();
        for (size_t i = 0; i < withPorts.size(); ++i) {
            node_handle_t port = graph->view().ref(withPorts[i]);
            insertNode(graph->nodePortName(port), port);
            if (i < funcType->withTypesCount() && funcType->withIsVarAt(i)) {
                bindVarParameter(port, funcType->withTypeAt(i));
            }
            if (recorder_) {
                recordDeclaration(graph->nodePortName(port), port, gct);
            }
        }
        const auto normPorts = graph->view().normPorts();
        for (size_t i = 0; i < normPorts.size(); ++i) {
            node_handle_t port = graph->view().ref(normPorts[i]);
            insertNode(graph->nodePortName(port), port);
            if (i < funcType->normTypesCount() && funcType->normIsVarAt(i)) {
                bindVarParameter(port, funcType->normTypeAt(i));
            }
            if (recorder_) {
                recordDeclaration(graph->nodePortName(port), port, gct);
            }
        }
        // A receiver's generic-function parameter carries a template, not a function: the value
        // the call gives it is the tuple of the template's bound `with` arguments, and the name
        // the body writes is bound to the template itself (the generic DREF the value came from),
        // with the tuple's members as the template's bound `with` arguments. The body's
        // applications of the name then take the ordinary generic call path: each one asks the
        // template's instance for the types of its own arguments, in the unit it is built in.
        if (genericValueParameters != nullptr && !genericValueParameters->empty()) {
            for (const GenericValueParameter &parameter : *genericValueParameters) {
                size_t index = funcType->argNamesCount();
                for (size_t i = 0; i < funcType->argNamesCount(); ++i) {
                    if (funcType->argNameAt(i) == parameter.name) {
                        index = i;
                        break;
                    }
                }
                if (index == funcType->argNamesCount()) {
                    continue;
                }
                const size_t withCount = funcType->withTypesCount();
                const bool inWith      = index < withCount;
                Type *tupleType =
                    inWith ? funcType->withTypeAt(index) : funcType->normTypeAt(index - withCount);
                const auto *tuple = tupleType != nullptr
                                        ? tt::as_ptr<camel::core::type::TupleType>(tupleType)
                                        : nullptr;
                if (tuple == nullptr || tuple->size() != parameter.boundWithNames.size()) {
                    continue;
                }
                // The runtime port of the parameter: the `constas` parameters are not ports.
                size_t portIndex = 0;
                if (inWith) {
                    for (size_t i = 0; i < index; ++i) {
                        if (!funcType->withIsConstasAt(i)) {
                            ++portIndex;
                        }
                    }
                } else {
                    for (size_t i = 0; i + withCount < index; ++i) {
                        if (!funcType->normIsConstasAt(i)) {
                            ++portIndex;
                        }
                    }
                }
                node_handle_t port = nullptr;
                if (inWith && portIndex < withPorts.size()) {
                    port = graph->view().ref(withPorts[portIndex]);
                } else if (!inWith && portIndex < normPorts.size()) {
                    port = graph->view().ref(normPorts[portIndex]);
                }
                if (port == nullptr) {
                    continue;
                }
                node_handle_t value = currGraph_->addDrefNode(
                    std::variant<graph_vec_ptr_t, oper_group_ptr_t, graph_ptr_t>{
                        std::make_shared<graph_set_t>()});
                genericDrefs_[value] = parameter.tmpl;
                registerNodeOrigin(context_, value, gct, "gir.dref.generic.value");
                std::vector<Argument> bound;
                bound.reserve(tuple->size());
                for (size_t i = 0; i < tuple->size(); ++i) {
                    node_handle_t member = memberReadNodeOf(port, tuple->typeAt(i), i, gct);
                    bound.push_back(
                        Argument{
                            member,
                            gct,
                            i < parameter.boundWithNames.size()
                                ? std::optional<std::string>(parameter.boundWithNames[i])
                                : std::nullopt});
                }
                boundWithArgs_[value]   = std::move(bound);
                boundWithOrigin_[value] = gct;
                rebindNode(parameter.name, value);
            }
        }
        // The checker reports a captured parameter at its declaration, while a port carries the
        // origin of the value the caller passes. Map each parameter port to its declaration so a
        // capture of it names the checker's place.
        {
            const auto originSlots = parameterCheckerOrigins(gct);
            std::unordered_map<node_handle_t, camel::source::origin_id_t> parameterOrigins;
            for (size_t i = 0; i < withPorts.size() && i < originSlots.size(); ++i) {
                if (originSlots[i] != camel::source::kInvalidOriginId) {
                    parameterOrigins[graph->view().ref(withPorts[i])] = originSlots[i];
                }
            }
            for (size_t i = 0; i < normPorts.size(); ++i) {
                const size_t slot = funcType->withTypesCount() + i;
                if (slot < originSlots.size() &&
                    originSlots[slot] != camel::source::kInvalidOriginId) {
                    parameterOrigins[graph->view().ref(normPorts[i])] = originSlots[slot];
                }
            }
            if (!parameterOrigins.empty()) {
                pushCaptureCheckerOrigins(std::move(parameterOrigins));
                pushedCaptureOrigins = true;
            }
        }
        // A lambda's rest parameter is a value in its body, not only a name for the parameters it
        // stands for: `(..xs) => forward(..xs)` reads a tuple whose members are `xs_0`, `xs_1`, ...
        // -- the parameters the expansion above made. `written` says which name and which position,
        // because the completed `funcType` holds the expanded parameters and no longer the one name
        // the body writes.
        //
        // The tuple is built only when the body names it (`graphNamesValue` above): a rest lambda
        // that never reads `xs` gets no node, and its graph is what it was before rest parameters
        // existed. The question is asked of the GCT the body already is, so what it looks for is
        // the NREF or DREF the reference became -- not the source name, which is also in the
        // parameter list -- and it does not enter a nested FUNC, whose names are not this body's.
        //
        // The condition under which this is wrong, and the one that would go red: the guard answers
        // "no" for every kind of node it does not look at, so a body that reaches `xs` through a
        // new kind -- a name reference that is neither NREF nor DREF -- loses the tuple silently.
        // What moves then is not the node count: the body's read of `xs` stops resolving, and the
        // red is `UnresolvedReference` in `rest_params.lambda_rest_as_a_value` (and in every other
        // case whose rest lambda reads its parameter), the same red the binding was added to
        // remove.
        if (written != nullptr) {
            if (const auto *unwritten = GCT::Tree::of(gct)->unwrittenParamsOf(gct)) {
                for (const auto &param : *unwritten) {
                    if (!param.rest) {
                        continue;
                    }
                    const std::string restName(argNameOrPosition(written, param.index));
                    if (!graphNamesValue(gct->at(1), restName)) {
                        break;
                    }
                    // `param.index` numbers the parameters as the lambda *wrote* them, and the
                    // completed signature is what the ports are read from: a `with` list the lambda
                    // took from the position (`completeLambdaSignature`) is in the second and not
                    // in the first, so the two are subtracted in their own terms.
                    const size_t writtenWith = written->withTypesCount();
                    const size_t firstNorm =
                        param.index >= writtenWith ? param.index - writtenWith : 0;
                    const auto normPorts = graph->view().normPorts();
                    std::vector<Type *> parts;
                    std::vector<node_handle_t> members;
                    for (size_t norm = firstNorm; norm < funcType->normTypesCount(); ++norm) {
                        if (norm >= normPorts.size()) {
                            break;
                        }
                        members.push_back(graph->view().ref(normPorts[norm]));
                        parts.push_back(funcType->normTypeAt(norm));
                    }
                    // The tuple is built by `fillStaticValues` rather than here, because a FILL
                    // reads the shape it fills through a `Norm` input and carries the members
                    // as `With` inputs (`builder_static.cpp`). Linking the members alone made a
                    // node with no ordinary input, and the scheduler refused it when the body
                    // read the pack as a value -- `(..xs) => xs.[0]` at run time:
                    //
                    //     Camel Invariant Violation: !normInputs.empty()
                    //     FILL node must have one source input.   (nodevm.cpp, NodeVMSchedPass)
                    //
                    // A tuple that is only ever spread (`(..xs) => forward(..xs)`) never
                    // reached the scheduler, which is why the case written for spreading was
                    // green while reading the same pack was not.
                    //
                    // A pack with no member gets the same node, with nothing to fill: the name is a
                    // value in the body like any other, and a spread of it expands to no argument.
                    // Binding it only when it had a member made the name undeclared instead, so
                    //
                    //     let zero: () => float = (...ys) => add3(1.0, 2.0, ...ys)
                    //
                    // was `UnresolvedReference: 'ys'` in a lambda while the same forwarding in a
                    // declaration (`func pad(...ys) = add3(1.0, ...ys)`, called as `pad()`) answers
                    // -- one construct with two answers, and only the lambda's a refusal. The base
                    // value of the empty tuple is a `Norm` input all the same, so the node is one
                    // the scheduler accepts: the `with` pack below builds the same tuple with no
                    // member today, and a body that spreads it (`f<..ws>(..xs)` with no `with`
                    // value past the ones the lambda wrote) has always run.
                    node_handle_t tuple = fillStaticValues(
                        TupleType::create(parts),
                        members,
                        gct,
                        "gir.lambda.rest.tuple");
                    insertNode(restName, tuple);
                    break;
                }
            }
        }
        // A pack among the `with` parameters that the lambda itself wrote (`<..ws> (..xs) => ...`)
        // is a value in its body for the same reason its rest parameter is: `ws` is the tuple of
        // the `with` parameters the position gave the value, and `f<..ws>(..xs)` spreads it into a
        // call of `f`. The pack is not in the unwritten list (that list is about parameter types),
        // so the name and the index come from the signature as it was written, and the members are
        // the `with` ports the completion expanded the pack into (`ws_0`, `ws_1`, ...).
        if (written != nullptr && name.empty() && written->hasWithRest()) {
            const size_t packIndex = written->withTypesCount() - 1;
            const std::string packName(argNameOrPosition(written, packIndex));
            if (graphNamesValue(gct->at(1), packName)) {
                const auto withPorts = graph->view().withPorts();
                std::vector<Type *> parts;
                std::vector<node_handle_t> members;
                for (size_t w = packIndex; w < funcType->withTypesCount() && w < withPorts.size();
                     ++w) {
                    members.push_back(graph->view().ref(withPorts[w]));
                    parts.push_back(funcType->withTypeAt(w));
                }
                // The same construction as the rest parameter above, and for the same reason: a
                // FILL reads the shape it fills through a `Norm` input, so a set of members linked
                // as `With` inputs alone is a node the scheduler refuses.
                node_handle_t tuple = fillStaticValues(
                    TupleType::create(parts),
                    members,
                    gct,
                    "gir.lambda.with.pack");
                insertNode(packName, tuple);
            }
        }
        bodyStates_[graph.get()] = BodyState::Open;
        // The defaults of the declaration's parameters, in the scope of its body: a
        // declaration at a module's top level was evaluated already, where it is written
        // (visitDeclNode), and an instance of a generic one takes its template's.
        evaluateDefaults(gct, funcType, graph.get(), true);
        // A parameter destructured as a tuple: the port is the tuple, and the names take its
        // elements (`((a, b)) => ...` binds as `let (a, b) = p` does). The parameter is one
        // value, so nothing about the call changes; only the names of the body do.
        if (const auto *tuples = GCT::Tree::of(gct)->tupleParamsOf(gct)) {
            for (const auto &tupleParam : *tuples) {
                const std::string paramName(argNameOrPosition(funcType, tupleParam.index));
                const bool isWith = tupleParam.index < funcType->withTypesCount();
                Type *paramType =
                    isWith ? funcType->withTypeAt(tupleParam.index)
                           : funcType->normTypeAt(tupleParam.index - funcType->withTypesCount());
                if (paramType->code() != TypeCode::Tuple ||
                    tt::as_ptr<TupleType>(paramType)->size() != tupleParam.names.size()) {
                    diags_->of(SemanticDiag::TupleUnpackingCountMismatch)
                        .atOrigin(gct->origin())
                        .commit();
                    throw BuildAbortException();
                }
                const auto *tuple = tt::as_ptr<TupleType>(paramType);
                const auto port   = nodeAt(paramName);
                GUARD(port.has_value(), "A tuple parameter has its port.");
                for (size_t i = 0; i < tupleParam.names.size(); ++i) {
                    node_handle_t access = memberReadNodeOf(*port, tuple->typeAt(i), i, gct);
                    registerNodeOrigin(context_, access, gct, "gir.tuple.param");
                    insertNode(tupleParam.names[i], access);
                    if (recorder_) {
                        recordDeclaration(tupleParam.names[i], access, gct);
                    }
                }
            }
        }
        if (!funcType->hasExitType()) {
            inferredExitGraphs().insert(unitGraphKeyOf(graph)); // the body sets it from now on
        }
        // The values of the instance's `constas` parameters: the body reads them as static
        // values, much as a `static for` reads its round's `n` (design principles 5.4). They
        // are not ports, so they are not names of the graph; the scope is the body's.
        if (!constasBindings_.empty()) {
            staticValueScopes_.emplace_back();
            for (const auto &[constasName, constasValue] : constasBindings_) {
                node_handle_t constant = graph->addStaticDataNode(constasValue.data);
                rememberConstant(constant, constasValue.data);
                registerNodeOrigin(context_, constant, gct, "gir.data.static.constas");
                staticValueScopes_.back().push_back(
                    {constasName, constasKeyOf(constasValue.data), constant});
            }
        }
        // A decorated block whose value nothing takes is a function whose value is dropped:
        // it returns nothing, and a `return` in it gives no value (visitExitNode). Not a sync
        // block: its statements run in order whatever is done with its value, as they do
        // when the block is written without decorators. A `try` block's value is kept even
        // when nothing takes it: the block's exit is where a fault becomes the failed form of
        // that value, so the body has to say what that value is -- a dropped one leaves the
        // exit nothing to box (see the exit type written after the body).
        const bool dropped =
            !isTryBody(gct) && droppedBodies_.contains(gct->at(1)) && !gct->at(1)->synced();
        if (dropped) {
            droppedGraphs().insert(unitGraphKeyOf(graph));
        }
        node_handle_t bodyResult = visitBodyNode(gct->at(1));
        // A body whose value was dropped declares none, so there is no declared type to hold its
        // nothing against: the origin is left out for it (see `setBodyResult`).
        setBodyResult(graph, dropped ? nullptr : bodyResult, dropped ? 0 : gct->at(1)->origin());
        // The tags written before the function are the placement of its body as a whole: a
        // consumer that asks the body region (region 0) finds them without walking the nodes
        // (docs/design/gpu/README.cn.md 2.2). Only the tags written on this declaration, not
        // those of the scope it is written in, which the nodes carry themselves.
        if (bodyTags.nodes != camel::core::attr::kNoAttrs) {
            graph->edit().setRegionAttrs(0, bodyTags.nodes);
        }
        // A body declared `: void` drops the value of its last statement.
        if (!inferredExitGraphs().contains(unitGraphKeyOf(graph)) &&
            isVoidGraphExitType(funcType->exitType())) {
            rejectDiscardedValue(bodyKeyOf(graph.get()));
        }
        bodyStates_[graph.get()] = BodyState::Built;
        registerBuiltBody(graph);
        // A function that wrote no clause about resources promises what its body reaches
        // (design principles 3.3, effects plan 5). What it reaches is measured here, while the
        // body is in hand, and written onto its own signature -- the open one, which no other
        // function shares and which every value of this function is made from, so that a value
        // passed to a position that asks for resources is judged against the same set the
        // declaration is. A measured set that names a class the clause language cannot write
        // (`anyOf`: the conservative reading of a call through a value that writes no clause) is
        // written too on an ordinary function: two such values whose classes or other resources
        // differ are different values, and the instances their callers make must not be shared.
        // A resource-generic template keeps its signature open: its resources are the variables
        // an instance fills, not this body's fixed reach. A lambda written in place is not an
        // ordinary function either: its signature is the one the position it stands in expects
        // (design principles 5.9), so a set naming a class of the clause's no word is not written
        // onto it -- the position's signature stays, and the lambda's reach joins the enclosing
        // body and the argument it is handed as.
        if (graph->funcType() != nullptr &&
            ((graph->funcType()->resources().mode ==
                  camel::core::sem::ResourceSignature::Mode::Generic &&
              // A declaration that writes the capability and nothing else (`f! spelling`) is the
              // one Generic signature that wrote a clause: it promises nothing about its resources,
              // so nothing is measured onto it, and it is not one of the bodies whose set is
              // inferred (design principles 9.5, and `checkInferredResources` reads exactly this).
              !graph->funcType()->resources().spelling) ||
             graph->funcType()->resources().onlySet)) {
            // Its signature carries an inferred set from here on: this is what the settled
            // measurement is written onto once every body has been measured. A measurement that
            // names a class the clause language cannot write (`anyOf`) is written too, except on a
            // resource-generic template, whose open type its instances fill.
            effects().inferredSignatures().insert(graph.get());
            // The body being measured is the one a recursive call inside it reaches: the value it
            // reads is the fixed point's current one -- bottom, this early -- so the call is a fact
            // about a cycle rather than an unknown resource (design principles 3.3: the reach of a
            // component is the least fixed point of its walk). Without the entry a pure recursive
            // function was measured as reaching an unnamed resource, and an EACH whose arm called
            // it fell to an ordered loop.
            camel::core::sem::ResourceSignature bottom;
            bottom.mode = camel::core::sem::ResourceSignature::Mode::Concrete;
            if (graph->funcType()->resources().onlySet) {
                bottom.onlySet       = true;
                bottom.onlySelectors = graph->funcType()->resources().onlySelectors;
            }
            effects().inProgressReachFor(*this)[graph.get()] = bottom;
            effects().measuredThroughOpenCallee()            = false;
            const runtime::ResourceOwner owner               = resourceOwner();
            const runtime::GraphFootprint measured = runtime::footprintOf(owner, graph->view());
            if (!effects().measuredThroughOpenCallee()) {
                // The measurement read no body of its own component, so it is settled: the entry
                // has nothing left to say and a caller reads the signature.
                effects().inProgressReachFor(*this).erase(graph.get());
            }
            if (!effects().measuredThroughOpenCallee() && !measured.usedOpenCallback &&
                (measured.anyOf.empty() ||
                 (!camel::core::type::hasOpenFunctionParameter(graph->funcType()) &&
                  !bodyWrittenInPlace(graph.get())))) {
                // As in the effect analysis's publish: a set that names a class the clause
                // language has no word for is written onto an ordinary function's signature all
                // the same: a caller reads the same set the declaration is judged against, and
                // two instances that reach different classes are different values. A lambda
                // written in place keeps the position's signature: its type is shared with the
                // value constructed there and with any other build of the same node (design
                // principles 5.9), so its reach joins the enclosing body and the argument it is
                // handed as instead.
                camel::core::sem::ResourceSignature published =
                    runtime::bodySignature(owner, graph->view());
                published.spelling                            = false;
                if (graph->funcType()->resources().onlySet) {
                    // `uses only` is a check, not a count: what the body reaches is what a caller
                    // counts, and the selectors stay beside it for the declaration check.
                    published.onlySet       = true;
                    published.onlySelectors = graph->funcType()->resources().onlySelectors;
                }
                graph->setResources(published);
            }
            effects().measuredThroughOpenCallee() = false;
        }
        // A repetition's delivered stream carries what its space, body and condition reach. It is
        // filled as soon as the repetition is built, so a consumer in the same body reads those
        // resources; this second walk catches what a recursive body or a later-settled callee left
        // open. It runs for every function, whatever its exit type, before the clause is checked.
        resolveRepetitionStreamResources(graph);
        // The value a function returns carries the resources its pull reaches: an open stream
        // return takes them from the returned stream parameter, call result, or producer node,
        // while the function's own resources stay what its body reaches.
        resolveOpenReturnStream(graph);
        // Any other open member of the returned type -- a callback in the return position, a
        // container of callbacks, a struct with a callback field -- takes its resources from the
        // value the body returns. A value whose own type is still open leaves it open.
        resolveOpenReturnMembers(graph);
        if (recorder_) {
            recorder_->functionBuilt(
                gct->origin(),
                name,
                graph->graphId(),
                unitIndexOf(graph),
                funcType);
        }
    } catch (const camel::core::mm::MemoryExhausted &e) {
        // Say which function was being compiled; the allocator does not know.
        bodyStates_[graph.get()] = BodyState::Built;
        activeStaticBody_        = outerStaticBody;
        staticDepth_             = outerStaticDepth;
        activeRestBody_          = outerRestBody;
        restBindings_.resize(outerRestBindings);
        staticValueScopes_ = outerStaticValues;
        if (pushedCaptureOrigins) {
            popCaptureCheckerOrigins();
        }
        leaveScope();
        throw e.during(
            std::format("compiling function '{}'", name.empty() ? graph->name() : name),
            gct->origin());
    } catch (...) {
        // The caller entered the scope of `graph`; an error leaves it on the way out.
        bodyStates_[graph.get()] = BodyState::Built;
        failedBodies_.insert(graph.get());
        activeStaticBody_ = outerStaticBody;
        staticDepth_      = outerStaticDepth;
        activeRestBody_   = outerRestBody;
        restBindings_.resize(outerRestBindings);
        staticValueScopes_ = outerStaticValues;
        if (pushedCaptureOrigins) {
            popCaptureCheckerOrigins();
        }
        leaveScope();
        throw;
    }
    activeStaticBody_ = outerStaticBody;
    staticDepth_      = outerStaticDepth;
    activeRestBody_   = outerRestBody;
    restBindings_.resize(outerRestBindings);
    staticValueScopes_ = outerStaticValues;
    if (pushedCaptureOrigins) {
        popCaptureCheckerOrigins();
    }
}

node_handle_t Builder::droppedValueAt(const GCT::node_ptr_t &last) {
    // A name in a position that drops its value is not used as a value: it produces no node at
    // all. A DREF is a compile-time marker the encoder refuses to find in a graph
    // (graph_encode, prepareGraph), so what stands where the dropped value stood is the null
    // constant -- what a void graph exits at anyway. This is the one place a dropped tail stops
    // being a name, and every position that drops its value comes here (visitExecNode).
    node_handle_t dropped = currGraph_->addStaticDataNode(Data::null());
    registerNodeOrigin(context_, dropped, last, "gir.data.dropped");
    return dropped;
}

node_handle_t Builder::visitExecNode(const GCT::node_ptr_t &gct, Type *tailExpected) {
    ENTER("EXEC");
    // The tags written before the block hold for the nodes written in it (`#kernel { ... }`,
    // design principles 6.2): they join the attributes in force where the block is written.
    const TagFacts blockTags = tagFactsOf(gct, camel::core::tag::Nodes);
    // The permissions of this scope (they include those of the enclosing ones) are in force
    // for everything built in it, arms and lambdas included. A permission written as a tag
    // (`#[contract] { ... }`) reaches the nodes through this one column.
    NumericPermissionScope permissions(
        numericPermissions_,
        static_cast<camel::core::sem::PermissionMask>(numericPermissions_ | blockTags.permissions));
    AttrScope attrs(currentAttrs_, camel::core::attr::unite(currentAttrs_, blockTags.nodes));
    // A tagged block is a Block region: the facts it carries are the region's, and the nodes
    // written in it are put in the region by the draft (addNode follows the insert region).
    // The region is an annotation only: it changes no order and reaches no scheduler.
    struct InsertRegionScope {
        runtime::GraphTransaction *transaction = nullptr;
        uint32_t outer                         = 0;
        ~InsertRegionScope() {
            if (transaction != nullptr) {
                transaction->edit().setInsertRegion(outer);
            }
        }
    } regionScope;
    regionScope.transaction = &currGraph_->transaction();
    regionScope.outer       = regionScope.transaction->edit().insertRegion();
    if (blockTags.nodes != camel::core::attr::kNoAttrs && gct != functionBody_) {
        const uint32_t block = regionScope.transaction->edit().addRegion(
            runtime::GCRegionKind::Block,
            regionScope.outer);
        regionScope.transaction->edit().setRegionAttrs(block, blockTags.nodes);
        regionScope.transaction->edit().setInsertRegion(block);
    }
    // An `atomic` block is a region of its own, nested in the one around it. The values its list
    // names are built before the region opens, so they are values of the place the block is written
    // in and the block can wait for them. What it locks is settled later (checkAtomicBlocks).
    if (gct->atomic()) {
        AtomicBlock atomic;
        atomic.graph = currGraph_;
        atomic.unit  = currentUnit();
        if (const auto *locks = GCT::Tree::of(gct)->atomicLocksOf(gct)) {
            atomic.written = *locks;
            for (const GCT::AtomicLock &lock : *locks) {
                atomic.values.push_back(
                    lock.value == nullptr ? node_handle_t{} : valueNodeOf(visit(lock.value)));
            }
        }
        atomic.region = regionScope.transaction->edit().addRegion(
            runtime::GCRegionKind::Atomic,
            regionScope.transaction->edit().insertRegion());
        if (context_ && context_->sourceContext()) {
            if (const auto origin = gct->origin(); origin != camel::source::kInvalidOriginId) {
                regionScope.transaction->edit().setRegionOrigin(
                    atomic.region,
                    static_cast<uint32_t>(origin));
            }
        }
        regionScope.transaction->edit().setInsertRegion(atomic.region);
        atomicBlocks_.push_back(std::move(atomic));
    }
    // The `using namespace` written in this block are in force in it (design principles 10.2).
    UsingScope usings(*this, GCT::Tree::of(gct)->usingsOf(gct));
    bool old                  = synced_;
    node_handle_t oldFuncNode = lastSyncedNode_;
    // A scope the lowering introduced (the operands of a composite literal, the names of a
    // declaration) is not a block: in a sync block it continues the chain, in written order,
    // like the arguments of a call statement. So does a sync block written inside a sync
    // block: its expressions are expressions of the enclosing block, in the same order.
    const bool operands =
        gct->operands() || (synced_ && gct->synced()) || (synced_ && gct == syncedBlockOverride_);
    if (!operands) {
        synced_         = gct->synced();
        lastSyncedNode_ = {};
    }
    // The block whose statements are built here: a block written inside a body is a block of its
    // own, and a `return` in it gives its value, not the function's (design principles 7.3).
    struct BlockScope {
        const GCT::Node *&slot;
        const GCT::Node *outer;
        BlockScope(const GCT::Node *&s, const GCT::Node *block) : slot(s), outer(s) {
            slot = block;
        }
        ~BlockScope() { slot = outer; }
    } blockScope(currentBlock_, gct);
    registerGenericTemplates(gct);
    node_handle_t res{};
    // A statement in error is skipped and the following ones are still checked, so that one
    // compilation reports every independent error of the block. The builder is put back as
    // it was before the statement (an error may leave from inside a nested scope), and when
    // the block is done it fails as a whole: a block with a missing statement has no value
    // an enclosing expression could use, and a function with a missing statement must not
    // be analysed further (its dropped effects, its result).
    struct StatementState {
        Builder &self;
        compile_graph_ptr_t graph;
        node_scope_ptr_t nodeScope;
        graph_scope_ptr_t graphScope;
        decorated_scope_ptr_t decoratedScope;
        template_scope_ptr_t templateScope;
        type_bindings_t bindings;
        size_t depth;
        bool synced, varied, declaresVariable, calleeAllowed;
        node_handle_t lastSynced;
        explicit StatementState(Builder &b)
            : self(b), graph(b.currGraph_), nodeScope(b.nodeScope_), graphScope(b.graphScope_),
              decoratedScope(b.decoratedScope_), templateScope(b.templateScope_),
              bindings(b.typeBindings_), depth(b.instantiationDepth_), synced(b.synced_),
              varied(b.varied_), declaresVariable(b.declaresVariable_),
              calleeAllowed(b.genericCalleeAllowed_), lastSynced(b.lastSyncedNode_) {}
        void restore() {
            self.currGraph_            = graph;
            self.nodeScope_            = nodeScope;
            self.graphScope_           = graphScope;
            self.decoratedScope_       = decoratedScope;
            self.templateScope_        = templateScope;
            self.typeBindings_         = std::move(bindings);
            self.instantiationDepth_   = depth;
            self.synced_               = synced;
            self.varied_               = varied;
            self.declaresVariable_     = declaresVariable;
            self.genericCalleeAllowed_ = calleeAllowed;
            self.lastSyncedNode_       = lastSynced;
        }
    };
    bool failed                     = false;
    const GCT::Node *outerStatement = unusedStatement_;
    // The statements of this block that a `fail` written in it leaves behind, by the entry they
    // belong to in statementsAfterFail_ (nothing when the block has met no `fail` yet, or the
    // entry the last one opened).
    std::optional<size_t> afterFailEntry;
    // Whether this block has met a `return` of its own. A `return` gives the value of the block it
    // is written in (design principles 7.3), so a statement written after it in this block is never
    // reached, and the block has nothing left for it to give.
    bool returned = false;
    // A block that is itself a statement whose value nothing takes drops the value of its last
    // statement too.
    const bool valueDropped =
        gct == unusedStatement_ || droppedBodies_.contains(gct) || droppedByPosition_.contains(gct);
    std::pair<GCT::node_ptr_t, node_handle_t> lastStatement{};
    // A function declaration is a statement but not a value (below): it leaves the block's value
    // where it was. A block whose value is a branch and which then declares a function is
    // therefore not a block that drops the branch -- the branch stands at the value of the block.
    const auto declarationAt = [&](size_t index) {
        const auto &node = gct->at(index);
        return node->type() == GCT::NodeKind::FUNC && !node->name().empty();
    };
    const auto hasValueAfter = [&](size_t index) {
        for (size_t j = index + 1; j < gct->size(); ++j) {
            if (!declarationAt(j)) {
                return true;
            }
        }
        return false;
    };
    for (size_t i = 0; i < gct->size(); i++) {
        StatementState before(*this);
        try {
            const auto &child = gct->at(i);
            // A statement written after the `return` of this block is never reached, and it is told
            // so once, at the first one: the `return` before it gives the block's value, and no
            // statement after it in the block has anything to add to that. Nothing after it is
            // built either -- the block's value is already written, and a second `return` reaching
            // the same exit is a graph no back end may be handed. A scope the lowering introduced
            // (`gct->operands()`) is not a block of statements and has none.
            if (returned && !gct->operands()) {
                diags_->of(SemanticDiag::StatementAfterReturn).atOrigin(child->origin()).commit();
                break;
            }
            // Every statement but the last is one whose value nothing takes, and the last one
            // too when the block's value is dropped. The scopes the lowering introduced
            // (operands of a literal, the names of a declaration) have no statements; a sync
            // block inside a sync block continues the chain but has statements of its own.
            const bool unused = !gct->operands() && (valueDropped || hasValueAfter(i));
            unusedStatement_  = unused ? child : nullptr;
            any result;
            // The body's value, in the position of the body (see visitBodyNode): the same
            // expected-type channel every other position uses, and checkValue converts a
            // literal or empty array there (design principles 5.1).
            // A function declaration is a statement, not a value: it leaves the block's value
            // as it was (an empty-named FUNC is a lambda written in place, and is a value).
            const bool declaration = declarationAt(i);
            // A statement that binds a name is not the value of the block even when it stands
            // last, when the position the block hands on takes no value: the initializer is in
            // the position of the name it binds, and the block's position does not reach inside
            // it -- the rule the branch below states for every statement, which the last
            // statement of a `=> void` body did not keep. Handing that position in made a
            // closure written as an argument of the initializer a body that drops its value
            // (that is what a position taking no value means, design principles 3.9), and the
            // unused-pure-value rule then refused the body's own expression:
            //     func f() => void { let total = xs->fold<func (acc: int, x: int) { acc + x }, 0>
            //     }
            // was UnusedPureResult at `acc + x`, while the same statement with the value read
            // afterwards, or with a typed sink, was not -- and the reduction's element function
            // is a function of the reduction, not a statement of this body.
            const bool bindsAName =
                child->type() == GCT::NodeKind::NREF || child->type() == GCT::NodeKind::VARI;
            const bool tailDropsValue =
                tailExpected != nullptr && isVoidGraphExitType(tailExpected);
            const bool tailPosition = tailExpected != nullptr && !gct->operands() &&
                                      i + 1 == gct->size() && !declaration &&
                                      !(bindsAName && tailDropsValue);
            if (tailPosition) {
                result = visitInPosition(child, tailExpected);
            } else if (!gct->operands()) {
                // A statement whose value nothing takes is in no position: the type the
                // block's value stands at does not reach inside it, or a `let` written before
                // the value of a `T?` arm would build its initializer in that `T?`. An
                // operand scope (`gct->operands()`) is in the position of the element or
                // field it builds, and keeps it.
                ExpectedValueScope statementScope(expectedValueType_, nullptr);
                result = visit(child);
            } else {
                // A child of an operand scope is built in the position of the element or field it
                // makes -- the literal's own type, not the type of the element each child is --
                // so it is visited with the position it has, without the reset the branch above
                // makes for a statement nothing takes the value of.
                result = visit(child);
            }
            unusedStatement_ = nullptr;
            // The last statement of the block is where the block ends: an effect there runs after
            // everything else the block wrote, and the ordering pass needs to know which node that
            // is rather than reading it off the node ids (`blockTailEffects_`).
            if (!gct->operands() && i + 1 == gct->size() && result.has_value() &&
                result.type() == typeid(node_handle_t)) {
                const node_handle_t tail = any_cast<node_handle_t>(result);
                if (tail != nullptr && isEffectNode(currGraph_.get(), tail)) {
                    effects().blockTailEffects()[nodeIdOf(tail)] =
                        nodeDraftOf(tail)->nodeRegion(nodeIdOf(tail));
                }
            }
            if (!gct->operands() && child->type() == GCT::NodeKind::EXIT &&
                child->exitType() == ExitType::Return) {
                returned = true;
            }
            if (result.has_value() && result.type() == typeid(StaticTuple)) {
                // A build-time tuple is the block's value only as a runtime tuple: a tail
                // comprehension materializes here, and an unused one is held to the same
                // unused-pure-value rule as before.
                result = valueNodeOf(result);
            }
            if (unused && result.has_value() && result.type() == typeid(node_handle_t)) {
                rejectUnusedPureResult(child, any_cast<node_handle_t>(result));
            }
            // A statement written after a `fail` in the same block (design principles 3.9):
            // the `fail` never returns, so where it is executed
            // nothing written after it in the block is reached. Recorded here and reported when
            // the body is complete, because whether the `fail` runs at all is a fact about the
            // whole body: a `fail` whose value nothing wants does not run, and the statements
            // after it are reached then (FailNotExecuted says so).
            if (!gct->operands() && result.has_value() && result.type() == typeid(node_handle_t)) {
                if (afterFailEntry.has_value()) {
                    statementsAfterFail_[*afterFailEntry].statements.push_back(child->origin());
                }
                node_handle_t built = any_cast<node_handle_t>(result);
                if (isFailCall(built)) {
                    afterFailEntry = statementsAfterFail_.size();
                    statementsAfterFail_.push_back({currGraph_, built, {}});
                }
            }
            if (result.has_value() && result.type() == typeid(node_handle_t)) {
                res = any_cast<node_handle_t>(result);
                if (!gct->operands() && i + 1 == gct->size()) {
                    lastStatement = {child, res};
                }
            } else if (
                result.type() == typeid(graph_ptr_t) && child->type() == GCT::NodeKind::FUNC &&
                child->name().empty()) {
                // A function literal is a value like any other expression, e.g. a branch arm.
                res = valueNodeOf(result);
            }
        } catch (const BuildAbortException &e) {
            before.restore();
            unusedStatement_ = nullptr;
            failed           = true;
            continue;
        }
    }
    unusedStatement_    = outerStatement;
    lastBlockStatement_ = lastStatement;
    if (failed) {
        throw BuildAbortException();
    }
    const bool nameAtTail =
        gct->size() > 0 && res != nullptr && isDrefNode(res) && sameGraph(res, currGraph_);
    // Whether the value this block ends with is one nothing takes: the tail of a body or an arm
    // declared `: void` (`acceptsAsResult`), a position that takes no value (the channel
    // visitInPosition hands the position down by, the one branchTakesNoValue asks a branch about),
    // and a block whose value is dropped where it stands (`{ len };` written as a statement of a
    // `sync` block, or of any block, and the body of a decorated block nothing takes). There is
    // one rule and it is about the position, not the shape: a position that drops a value does not
    // use a name, so every one of these is the same `dropped` here.
    const bool dropped = valueDropped ||
                         (tailExpected != nullptr && isVoidGraphExitType(tailExpected)) ||
                         (expectedValueType_ != nullptr && isVoidGraphExitType(expectedValueType_));
    // The value of a block is that of its last statement, and a name standing there is a value
    // only where a value is wanted -- a DREF is a compile-time marker and no node of the graph
    // (graph_encode, prepareGraph).
    if (nameAtTail && dropped) {
        // Nothing takes the value the block ends with, and dropping a name is not using it, so
        // nothing is asked of it: the null constant -- what a void graph exits at anyway -- stands
        // where it stood, and the sync chain reaches it as it reaches any other value. A `: void`
        // body's tail (`func g(): void { let step = len }`) left the stack as a live DREF here,
        // and was an internal error about a legal program; a name written last in a statement the
        // block drops (`{ len };`) was asked for a function value it does not have, and was a
        // report about a legal program. Both are positions that drop their value: same rule, same
        // function -- `droppedValueAt` is where a name stops being a node.
        res = droppedValueAt(gct->at(gct->size() - 1));
    } else if (nameAtTail) {
        // The value is wanted: a block that ends in the name of a function has that function's
        // value -- of a branch arm (`if c then inc else dec`), of a block, of a function body --
        // and a name that is no single function value is reported where it is used. Left a name,
        // it gave the block the type void. The name arrives here from the `let` written last as
        // well (`let step = len` binds the name, and the binding's value is the statement's), so
        // the last statement is not asked what kind it is.
        const auto &last = gct->at(gct->size() - 1);
        res              = namedValueOf(res, last->name(), last);
    }
    if (!operands) {
        // A sync block that is not part of an enclosing chain: whoever takes its value takes
        // it after the block's last expression (a `return` has already done this for the
        // graph's exit). Without this the chain of a block ending in a plain value was not
        // reachable from anything and the block's effects were dropped.
        if (synced_ && !returned && res != nullptr && sameGraph(res, currGraph_) &&
            valueNeedsSyncEdge(res, lastSyncedNode_)) {
            // A value a statement already handed on behind a GATE that waits on the chain's tail
            // is reached from the chain by that wait: it is the same pair, so the sync edge goes
            // on that GATE and no second one is made. A write whose value stands here (`x += 1`,
            // `x = x + 1` as the last statement) hands its value on behind such a GATE to make
            // the write run, and the same value named and handed on is reached behind one GATE;
            // the two are then one graph (design principles 2.1, 3.4).
            const bool waitsOnTail =
                nodeIsKind(res, runtime::GCNodeKind::Gate) &&
                std::ranges::find(syncInputsOf(res), nodeIdOf(lastSyncedNode_)) !=
                    syncInputsOf(res).end();
            if (waitsOnTail) {
                linkNodes(LinkType::Sync, lastSyncedNode_, res);
            } else {
                node_handle_t gate = currGraph_->addGateNode(nodeTypeOf(res));
                linkNodes(LinkType::Norm, res, gate);
                // The chain's tail reaches the block's value by a sync edge -- the block's value
                // node not being one this block alone owns (docs/design/effects/edges.cn.md 5.3)
                // -- with the control edge the kind names the same pair with beside it. The tail
                // may be the node the GATE reads, and the wait is then the only edge that reaches
                // the GATE at all, so this pair is written as it stands rather than dropped as
                // "already ordered".
                writeSyncStatement(lastSyncedNode_, gate);
                res = gate;
            }
        }
        synced_         = old;
        lastSyncedNode_ = oldFuncNode;
    }
    LEAVE("EXEC");
    return res;
}

} // namespace camel::compile::gir
