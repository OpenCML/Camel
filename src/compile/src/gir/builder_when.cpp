// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The applicability condition of a declaration (design principles 6.4).
 *
 * `func f(...): T when p { ... }` is selected only where `p` holds. The condition is a
 * compile-time predicate over the declaration's type parameters and its `with` parameters; it
 * is evaluated when the declaration is instantiated or selected, never when it is parsed, and
 * a false condition makes the declaration inapplicable rather than erroneous. A condition the
 * compiler cannot answer is reported, never taken for `true`.
 *
 * The predicates are compile-time functions: any pure function of the library, answered when the
 * declaration is instantiated. A `match type` predicate (`is_numeric::<T>()`,
 * `has_field::<T>('w')`) is the common case: its body is Camel, and it is folded over the
 * constants the condition gives. The standard predicates are written in the standard library
 * this way, not answered by the compiler.
 *
 * A condition is written in a declaration, and it resolves names where that declaration is
 * written, as a call in its body would (design principles 14.2): the module's own generic
 * functions first, then the ones its imports bring by name, selectively or as a module prefix,
 * then the prelude. A predicate in another module therefore works exactly as a local one, and
 * the module a call in another module selects it from does not change what its condition means.
 */

#include "builder.h"
#include "builder_helpers.h"
#include "builder_support.h"
#include "camel/core/type/typecall.h"

#include "camel/compile/literal.h"
#include "camel/core/data/composite/array.h"
#include "camel/core/data/composite/composite.h"
#include "camel/core/data/composite/struct.h"
#include "camel/core/data/composite/tuple.h"
#include "camel/core/data/primary.h"
#include "camel/core/data/ref.h"
#include "camel/core/error/diagnostics/messages/semantic.h"
#include "camel/core/error/runtime.h"
#include "camel/core/operator.h"
#include "camel/core/operator_table.h"
#include "camel/core/rtdata/conv.h"
#include "camel/core/type/text.h"
#include "camel/core/type/tree.h"
#include "camel/core/type/typevar.h"
#include "camel/execute/executor.h"
#include "camel/execute/limits.h"
#include "const_eval.h"
#include "core/module/entity_internal.h"
#include "gct/const_value.h"

#include <algorithm>
#include <charconv>
#include <deque>
#include <format>
#include <functional>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <unordered_map>
#include <vector>

#define DEBUG_LEVEL -1

using namespace std;
using namespace camel::core::data;
using namespace camel::core::error;
using namespace camel::core::type;

namespace camel::compile::gir {

/// What a condition is read against: the declaration's signature, the bindings of its type
/// variables and the `with` values the call gave.
struct WhenFrame {
    FunctionType *signature;
    const camel::core::type::type_bindings_t &bindings;
    const std::unordered_map<std::string, data_ptr_t> &withValues;
};

using camel::core::module::ImportLayer;

using namespace camel::compile::const_eval;

using const_eval::ConstantEvaluator;

/// The graph builder's read-only view of the names and records it already holds for an
/// evaluation. The evaluator asks this view; the builder owns it for the evaluation's lifetime.
class Builder::EvalView final : public ConstEvalView {
  public:
    EvalView(Builder &builder, EvalNameSource names, const ExtentValues *extent)
        : builder_(builder), names_(names), extent_(extent) {}

    data_ptr_t valueNamed(const std::string &name) const override {
        switch (names_) {
        case EvalNameSource::None:
            return nullptr;
        case EvalNameSource::Declaring:
            return builder_.tagTopLevelConstant(name);
        case EvalNameSource::Caller: {
            if (node_handle_t node = builder_.staticValueNodeNamed(name); node != nullptr) {
                if (data_ptr_t data = builder_.constantOfNode(node)) {
                    return data;
                }
            }
            if (const auto node = builder_.nodeAt(name);
                node.has_value() && !builder_.nameIsSsa(name)) {
                if (data_ptr_t data = builder_.constantOfNode(*node)) {
                    return data;
                }
            }
            return builder_.tagTopLevelConstant(name);
        }
        case EvalNameSource::Extent: {
            if (extent_ == nullptr) {
                return nullptr;
            }
            const auto at = extent_->find(name);
            if (at == extent_->end()) {
                return nullptr;
            }
            return std::make_shared<LongData>(at->second);
        }
        case EvalNameSource::Key: {
            // The builder's key path reads the names its body already knows: a local binding,
            // a `static for` round (the `j` of `indices` is a node, the `n` of `fields` and the
            // field tags are a static value), a `constas` value, or a module constant. The
            // order is the one the builder's own name read uses: a local shadow hides a static
            // name; a static name with a node answers its node, and only a name with no node
            // answers its string.
            if (const auto node = builder_.nodeAt(name); node.has_value()) {
                if (!builder_.nameIsSsa(name)) {
                    if (data_ptr_t data = builder_.constantOfNode(*node)) {
                        return data;
                    }
                }
                return nullptr;
            }
            if (const auto value = builder_.staticValueNamed(name); value.has_value()) {
                if (node_handle_t node = builder_.staticValueNodeNamed(name); node != nullptr) {
                    if (data_ptr_t data = builder_.constantOfNode(node)) {
                        return data;
                    }
                }
                return std::make_shared<StringData>(*value);
            }
            if (const auto constant = builder_.constasBindings_.find(name);
                constant != builder_.constasBindings_.end() && constant->second.data != nullptr) {
                return constant->second.data;
            }
            return builder_.tagTopLevelConstant(name);
        }
        }
        return nullptr;
    }

    const GCT::TypedTree::TypedNode *recordOf(const GCT::node_ptr_t &node) const override {
        return builder_.typedRecordOf(node);
    }

    std::unique_ptr<ConstEvalInstanceScope> enterInstance(const std::string &key) const override {
        class Read final : public ConstEvalInstanceScope {
          public:
            Read(Builder &builder, const std::string &key) : scope(builder, key) {}
            InstanceReadScope scope;
        };
        return std::make_unique<Read>(builder_, key);
    }

  private:
    Builder &builder_;
    EvalNameSource names_;
    const ExtentValues *extent_;
};

ConstEvalScope Builder::scopeFor(EvalNameSource names, const ExtentValues *extent) {
    ConstEvalScope scope;
    scope.module = module_.get();
    scope.round  = existingGenerics() != nullptr ? &existingGenerics()->roundPath : nullptr;
    scope.view   = std::make_shared<EvalView>(*this, names, extent);
    // The one entry an evaluation asks for a body its record does not carry: a declaration the
    // module cache declared from facts is read from its unit's source here, on the evaluation's
    // own request. A selection with no body to fetch answers with the record as it stands.
    scope.checkedBodyFor = [this](const GCT::TypedTree::ResolutionRecord &resolution) {
        return evaluatedBodyOf(resolution);
    };
    return scope;
}

/// The condition is answered in the declaration's module, not in the module that selects it:
/// the names it may call are the ones that module can see. The builder's "where it is" is
/// saved and put back, so a condition evaluated while another module calls the declaration
/// still reads the declaration's own names, imports and `using namespace`.
class Builder::ConditionContext {
  public:
    ConditionContext(
        Builder &builder, const generic_template_ptr_t &declaring, const ModuleUnit *contextUnit)
        : self_(builder), module_(builder.module_), unitState_(builder.unitState_),
          nodeScope_(builder.nodeScope_), graphScope_(builder.graphScope_),
          decoratedScope_(builder.decoratedScope_), templateScope_(builder.templateScope_),
          namespacePath_(builder.namespacePath_), usingFrames_(builder.usingFrames_) {
        // What this condition's predicates instantiate answers the guard: it is detached, not a
        // graph the program holds, wherever the condition is read from.
        ++builder.conditionGuardDepth_;
        ModuleUnit *target = const_cast<ModuleUnit *>(contextUnit);
        if (target == nullptr && declaring != nullptr) {
            const auto found = builder.program_->units_.find(declaring->module.get());
            if (found != builder.program_->units_.end()) {
                target = found->second.get();
            }
        }
        // A non-generic declaration selected from its own module is evaluated where it already
        // is; nothing has to move.
        if (target == nullptr && declaring == nullptr) {
            return;
        }
        if (target == builder.currentUnit() && declaring == nullptr) {
            return;
        }
        if (target != nullptr) {
            self_.module_         = target->module;
            self_.unitState_      = &self_.unitStateOf(*target);
            self_.nodeScope_      = target->nodeScope;
            self_.graphScope_     = target->graphScope;
            self_.decoratedScope_ = target->decoratedScope;
            self_.templateScope_  = target->templateScope;
        } else {
            // Known only through its template (a module this builder did not declare, if any).
            self_.module_        = declaring->module;
            self_.unitState_     = nullptr;
            self_.templateScope_ = declaring->templateScope;
        }
        if (declaring != nullptr) {
            self_.namespacePath_ = declaring->namespacePath;
            self_.usingFrames_   = declaring->usingFrames;
        } else {
            self_.namespacePath_.clear();
            self_.usingFrames_.clear();
            if (target != nullptr && target->tree != nullptr && target->tree->root() != nullptr) {
                if (const auto *usings = target->tree->usingsOf(target->tree->root())) {
                    self_.usingFrames_.push_back(usings);
                }
            }
        }
        active_ = true;
    }

    ~ConditionContext() {
        --self_.conditionGuardDepth_;
        if (!active_) {
            return;
        }
        self_.module_         = module_;
        self_.unitState_      = unitState_;
        self_.nodeScope_      = nodeScope_;
        self_.graphScope_     = graphScope_;
        self_.decoratedScope_ = decoratedScope_;
        self_.templateScope_  = templateScope_;
        self_.namespacePath_  = std::move(namespacePath_);
        self_.usingFrames_    = std::move(usingFrames_);
    }

    ConditionContext(const ConditionContext &)            = delete;
    ConditionContext &operator=(const ConditionContext &) = delete;

  private:
    Builder &self_;
    camel::core::module::module_ptr_t module_;
    UnitState *unitState_;
    node_scope_ptr_t nodeScope_;
    graph_scope_ptr_t graphScope_;
    decorated_scope_ptr_t decoratedScope_;
    template_scope_ptr_t templateScope_;
    std::vector<std::string> namespacePath_;
    std::vector<const std::vector<Reference> *> usingFrames_;
    bool active_ = false;
};

auto Builder::unitOfFunction(const compile_graph_ptr_t &graph) const -> const ModuleUnit * {
    return ownerUnitOfGraph(graph.get());
}

bool Builder::whenPredicateAmbiguous(const std::string &written, WhenResult &problem) {
    if (module_ == nullptr) {
        return false;
    }
    using camel::core::module::detail::EntityAccess;
    const auto templateOf =
        [this](const camel::core::module::entity &ent) -> generic_template_ptr_t {
        if (!EntityAccess::isGenericTemplate(ent)) {
            return nullptr;
        }
        const std::vector<camel::compile::TemplatePtr> templates =
            camel::compile::templatesOfEntity(ent);
        return templates.empty() || templates.front() == nullptr
                   ? nullptr
                   : girTemplateOf(*templates.front());
    };
    for (const auto &[ref, imports] : module_->namesImportedMoreThanOnce()) {
        if (ref.toString() != written) {
            continue;
        }
        std::vector<generic_template_ptr_t> predicates;
        std::vector<std::string> modules;
        bool ordinary = false;
        for (const auto &import : imports) {
            const auto entity = program_->exports_->exportedEntity(*import.mod, import.remote);
            if (!entity.has_value()) {
                continue;
            }
            if (const generic_template_ptr_t tmpl = templateOf(*entity); tmpl != nullptr) {
                if (std::ranges::find(predicates, tmpl) == predicates.end()) {
                    predicates.push_back(tmpl);
                    modules.push_back(import.mod->name());
                }
            } else {
                ordinary = true;
            }
        }
        if (predicates.size() < 2 && !(predicates.size() == 1 && ordinary)) {
            continue;
        }
        problem.outcome = WhenOutcome::PredicateAmbiguous;
        problem.subject = written;
        std::string brought;
        for (size_t i = 0; i < modules.size(); ++i) {
            brought += (i == 0 ? "" : ", ") + std::format("'{}'", modules[i]);
        }
        if (ordinary) {
            brought += brought.empty() ? "an ordinary name" : " and an ordinary name";
        }
        problem.detail = brought;
        return true;
    }
    return false;
}

auto Builder::whenPredicateNamed(
    const std::string &written, const GCT::node_ptr_t &at, WhenResult &problem, bool allTemplates,
    bool *held) -> std::optional<generic_ref_t> {
    using camel::core::module::detail::EntityAccess;
    const auto templateOf =
        [this](const camel::core::module::entity &ent) -> generic_template_ptr_t {
        if (!EntityAccess::isGenericTemplate(ent)) {
            return nullptr;
        }
        const std::vector<camel::compile::TemplatePtr> templates =
            camel::compile::templatesOfEntity(ent);
        return templates.empty() || templates.front() == nullptr
                   ? nullptr
                   : girTemplateOf(*templates.front());
    };
    // A condition's predicate is one generic function of a name; a call folded into a value
    // chooses among every generic function the name carries (`map` has three). The walk below
    // is the one name order in both cases; only what a row hands back differs.
    const auto genericRefOf =
        [this, &templateOf, allTemplates](
            const camel::core::module::entity &ent) -> std::optional<generic_ref_t> {
        if (!EntityAccess::isGenericTemplate(ent)) {
            return std::nullopt;
        }
        if (!allTemplates) {
            const generic_template_ptr_t tmpl = templateOf(ent);
            return tmpl != nullptr ? std::optional<generic_ref_t>{generic_ref_t(tmpl)}
                                   : std::nullopt;
        }
        auto group = std::make_shared<GenericGroup>();
        for (const generic_template_ptr_t &tmpl : girTemplatesOfEntity(ent)) {
            if (tmpl != nullptr) {
                group->push_back(tmpl);
            }
        }
        if (group->empty()) {
            return std::nullopt;
        }
        return generic_ref_t(group);
    };
    // The rows of the one order in `name_layers.h`, asked in that table's order: a name a `when`
    // condition calls is read by the rule of precedence for names, and this file is not a second
    // list of it. A row that has the name stops the walk, and the row itself says why it cannot
    // answer with a generic function answered at compile time (out into `problem`).
    const auto answer = firstRowHolding<generic_ref_t>(
        rowsFrom(NameRow::Module),
        [&](NameRow row) -> RowAnswer<generic_ref_t> {
            switch (row) {
            case NameRow::Local:
                // The condition is written where its declaration is, and the local names there are
                // not compile-time names: the module's own names are the first row read.
                return RowAnswer<generic_ref_t>::absent();
            case NameRow::Module: {
                // The declaration's own module, from its innermost namespace out, its own name
                // allowed as a prefix.
                const std::string own = moduleLevelName(written);
                if (const auto tmpl = genericAt(own); tmpl.has_value()) {
                    return RowAnswer<generic_ref_t>::has(tmpl.value());
                }
                // The module declares the name itself, as something that is not a generic function:
                // the name is resolved, and the ordinary report says why a condition cannot call
                // it.
                if (const ModuleUnit *unit = currentModuleUnit();
                    unit != nullptr && declaredAtTopLevel(*unit, own)) {
                    return RowAnswer<generic_ref_t>::nothing();
                }
                return RowAnswer<generic_ref_t>::absent();
            }
            case NameRow::ImportedByName: {
                // What its imports bring by name, selectively (`import { p as q }`) or through a
                // module prefix (`import m`, `import m as x`; `m::p`, `x::p`).
                if (isOperatorName(written) ||
                    !module_->hasImportedRef(written, ImportLayer::Named)) {
                    return RowAnswer<generic_ref_t>::absent();
                }
                if (whenPredicateAmbiguous(written, problem)) {
                    return RowAnswer<generic_ref_t>::nothing();
                }
                const auto entity = importedEntity(written, ImportLayer::Named);
                if (!entity.has_value()) {
                    problem.outcome = WhenOutcome::NotCompileTime;
                    problem.subject = written;
                    problem.detail  = "the import brings no name of that spelling";
                    return RowAnswer<generic_ref_t>::nothing();
                }
                if (const auto ref = genericRefOf(*entity); ref.has_value()) {
                    return RowAnswer<generic_ref_t>::has(*ref);
                }
                problem.outcome = WhenOutcome::NotCompileTime;
                problem.subject = written;
                if (const auto source = module_->importedSource(written, ImportLayer::Named)) {
                    problem.detail = std::format(
                        "module '{}' brings it, and it is not a generic function answered at "
                        "compile time",
                        source->first->name());
                } else {
                    problem.detail = "it is not a generic function answered at compile time";
                }
                return RowAnswer<generic_ref_t>::nothing();
            }
            case NameRow::UsingNamespace: {
                // What a `using namespace` in force where the declaration is written brings.
                const auto match = throughUsing(written, at);
                if (!match.has_value()) {
                    return RowAnswer<generic_ref_t>::absent();
                }
                if (!match->ownName.empty()) {
                    if (const auto tmpl = genericAt(match->ownName); tmpl.has_value()) {
                        return RowAnswer<generic_ref_t>::has(tmpl.value());
                    }
                    problem.outcome = WhenOutcome::NotCompileTime;
                    problem.subject = written;
                    problem.detail  = "it is an ordinary function of this module";
                    return RowAnswer<generic_ref_t>::nothing();
                }
                if (!match->entity.has_value()) {
                    return RowAnswer<generic_ref_t>::nothing();
                }
                if (const auto ref = genericRefOf(*match->entity); ref.has_value()) {
                    return RowAnswer<generic_ref_t>::has(*ref);
                }
                problem.outcome = WhenOutcome::NotCompileTime;
                problem.subject = written;
                problem.detail =
                    "the imported name is not a generic function answered at compile time";
                return RowAnswer<generic_ref_t>::nothing();
            }
            case NameRow::EveryImport:
                // The read of every import binding at once (an operator's overloads, a name an
                // imported prefix reaches): not what a condition's name is read by.
                return RowAnswer<generic_ref_t>::absent();
            case NameRow::AmbientImport: {
                // The names the built-in module brings unasked: this is where the prelude's names
                // reach a condition, as they always have.
                if (!module_->hasImportedRef(written, ImportLayer::Ambient)) {
                    return RowAnswer<generic_ref_t>::absent();
                }
                const auto entity = importedEntity(written, ImportLayer::Ambient);
                if (!entity.has_value()) {
                    return RowAnswer<generic_ref_t>::nothing();
                }
                if (const auto ref = genericRefOf(*entity); ref.has_value()) {
                    return RowAnswer<generic_ref_t>::has(*ref);
                }
                problem.outcome = WhenOutcome::NotCompileTime;
                problem.subject = written;
                problem.detail = "the prelude brings it, and it is not a generic function answered "
                                 "at compile time";
                return RowAnswer<generic_ref_t>::nothing();
            }
            case NameRow::BlockHead: {
                // The body of a headed block reads the module its head names, and this row answers
                // from that module's exports alone, the innermost head first and only while the
                // body is being built -- the same row `names.cpp` answers for a value, asked here
                // for a predicate (design 4.4, 15.1). A block head cuts no scope around its body:
                // what its module does not export is left to the module's own names, the imports
                // and the prelude, which the rows above and below this one ask.
                if (program_->exports_ == nullptr) {
                    return RowAnswer<generic_ref_t>::absent();
                }
                for (auto head = blockHeadModules_.rbegin(); head != blockHeadModules_.rend();
                     ++head) {
                    if (*head == nullptr) {
                        continue;
                    }
                    const auto found =
                        program_->exports_->exportedEntity(**head, Reference(written));
                    if (!found.has_value() || found->isTag()) {
                        continue;
                    }
                    if (const auto ref = genericRefOf(*found); ref.has_value()) {
                        return RowAnswer<generic_ref_t>::has(*ref);
                    }
                    problem.outcome = WhenOutcome::NotCompileTime;
                    problem.subject = written;
                    problem.detail  = std::format(
                        "module '{}' brings it, and it is not a generic function answered at "
                        "compile time",
                        (*head)->name());
                    return RowAnswer<generic_ref_t>::nothing();
                }
                return RowAnswer<generic_ref_t>::absent();
            }
            case NameRow::Prelude:
                // The prelude's own export table: a condition reaches those names through the
                // ambient bindings above, which is the row this chain has always used.
                return RowAnswer<generic_ref_t>::absent();
            }
            return RowAnswer<generic_ref_t>::absent();
        });
    if (held != nullptr) {
        *held = answer.holds;
    }
    return answer.found;
}

std::string Builder::whenPredicateElsewhere(const std::string &written) const {
    const camel::core::module::Module *here = module_ != nullptr ? module_.get() : nullptr;
    for (const auto &[module, unit] : program_->units_) {
        if (module == here || unit == nullptr) {
            continue;
        }
        std::string candidate = written;
        if (const size_t separator = written.find("::"); separator != std::string::npos) {
            const std::string prefix = written.substr(0, separator);
            if (prefix != module->name()) {
                continue;
            }
            candidate = written.substr(separator + 2);
        }
        if (unit->templateScope->get(candidate).has_value()) {
            return module->name();
        }
    }
    return {};
}

namespace {

WhenResult whenResultOf(WhenOutcome outcome, std::string subject = {}, std::string detail = {}) {
    WhenResult result;
    result.outcome = outcome;
    result.subject = std::move(subject);
    result.detail  = std::move(detail);
    return result;
}

WhenResult whenFromBool(bool value) {
    return whenResultOf(value ? WhenOutcome::Holds : WhenOutcome::Fails);
}

/// Whether the condition came out true or false, as against a problem with it.
bool whenDecided(const WhenResult &result) { return result.holds() || result.fails(); }

/// The condition's arms are `EXEC` blocks; a compile-time expression has exactly one value.
GCT::node_ptr_t whenSoleValue(const GCT::node_ptr_t &node) {
    if (node == nullptr) {
        return nullptr;
    }
    if (node->type() == GCT::NodeKind::EXEC) {
        return node->size() == 1 ? node->at(0) : nullptr;
    }
    return node;
}

/// Whether a value of type `actual` can be passed to a parameter declared as `declared`, whose
/// type variables `bindings` solves (and learns from `actual`): choosing among overloads needs the
/// types to agree, not only the variables to be readable.
bool argumentFits(Type *declared, Type *actual, type_bindings_t &bindings) {
    Type *pattern = substituteTypeVars(declared, bindings);
    if (pattern == nullptr || actual == nullptr || !unifyTypeVars(pattern, actual, bindings)) {
        return false;
    }
    Type *solved = substituteTypeVars(declared, bindings);
    return solved != nullptr && (containsTypeVar(solved) || solved->assignableFrom(actual));
}

} // namespace

WhenResult Builder::evaluateWhenCondition(
    const GCT::node_ptr_t &condition, FunctionType *signature, const type_bindings_t &bindings,
    const std::unordered_map<std::string, data_ptr_t> &withValues,
    const generic_template_ptr_t &declaring, const ModuleUnit *contextUnit) {
    if (condition == nullptr) {
        return whenResultOf(WhenOutcome::NotEvaluable, {}, "the declaration has no condition");
    }
    // Where the declaration is written, not where the call that selects it is: the predicate
    // lookup below is the declaration's own.
    ConditionContext context(*this, declaring, contextUnit);
    const WhenFrame frame{signature, bindings, withValues};
    return whenOf(frame, whenSoleValue(condition));
}

WhenResult Builder::evaluateCaseGuard(
    const camel::core::type::TypeCaseGuard &guard, const type_bindings_t &bindings) {
    return evaluateGuardNode(
        static_cast<const GCT::Node *>(guard.condition),
        guard.context,
        bindings);
}

WhenResult Builder::evaluateGuardNode(
    const GCT::Node *condition, const void *moduleContext, const type_bindings_t &bindings) {
    if (condition == nullptr) {
        return whenResultOf(WhenOutcome::NotEvaluable, {}, "the case has no guard");
    }
    // A guard is read where its `match type` is written: the predicate it names is looked up in
    // that module, not in the one whose instance selects the case.
    const ModuleUnit *unit = nullptr;
    if (moduleContext != nullptr) {
        const auto *declared = static_cast<const camel::core::module::Module *>(moduleContext);
        const auto found     = program_->units_.find(declared);
        if (found == program_->units_.end()) {
            // A guard is identified by what it says, so a type interned by an earlier compile of
            // the same module can be met again with the tree of that compile behind it. The tree
            // is that build's, not this one's: the predicate is undecided here rather than read
            // through a pointer into a module this build does not hold.
            return whenResultOf(
                WhenOutcome::NotEvaluable,
                {},
                "the guard is read in a module this build does not hold");
        }
        unit = found->second.get();
    }
    ConditionContext context(*this, nullptr, unit);
    // A case guard has no declaration of its own, so it reads no `with` value and no signature:
    // everything it may ask about is in the type arguments of the instance and in the names the
    // case's pattern bound, and those are `bindings`. The one value it does read is the `constas`
    // value of the call whose result type is being computed (`resolveConstasValueApplications`):
    // the name a case writes is that parameter, and what it stands for is what the call bound.
    static const std::unordered_map<std::string, data_ptr_t> kNoValues;
    const WhenFrame frame{
        nullptr,
        bindings,
        guardValueBindings_.empty() ? kNoValues : guardValueBindings_};
    // The tree the case was built in owns the node; reading it never writes through it.
    return whenOf(frame, const_cast<GCT::Node *>(condition));
}

std::optional<bool> Builder::caseGuardAnswer(
    const std::shared_ptr<const camel::core::type::TypeCaseGuard> &guard, Type *subject,
    const type_bindings_t &bindings) const {
    (void)subject;
    if (guard == nullptr) {
        return std::nullopt;
    }
    // Reading a predicate runs Camel, which this builder does with its own state; the type layer
    // asks from inside type substitution, where the answer is the only thing it wants back. The
    // depth says the questions below this one are the build's, not the guard's (a predicate's own
    // instance may check a declaration condition of its own).
    Builder &self = const_cast<Builder &>(*this);
    ++self.guardAskDepth_;
    const WhenResult result = self.evaluateCaseGuard(*guard, bindings);
    --self.guardAskDepth_;
    if (result.holds() || result.fails()) {
        self.pendingCaseGuardProblem_.reset();
        return result.holds();
    }
    // A predicate that could not be settled is a defect of the case, and it is reported where the
    // type is used: remembering it keeps the later "no case selects the type" from becoming the
    // reason, which would point at the type instead of at the predicate.
    self.pendingCaseGuardProblem_ = result;
    return std::nullopt;
}

WhenResult Builder::whenOf(const WhenFrame &frame, const GCT::node_ptr_t &node) {
    if (node == nullptr) {
        return whenResultOf(WhenOutcome::NotEvaluable, {}, "the condition has no value here");
    }
    switch (node->type()) {
    case GCT::NodeKind::DATA: {
        bool value             = false;
        const data_ptr_t &data = node->data();
        if (data != nullptr && asBool(data, value)) {
            return whenFromBool(value);
        }
        return whenResultOf(
            WhenOutcome::NotBool,
            data != nullptr && data->type() != nullptr ? data->type()->toString()
                                                       : std::string("a value without a type"),
            "the condition is not a bool");
    }
    case GCT::NodeKind::EXEC:
        if (node->size() == 1) {
            return whenOf(frame, node->at(0));
        }
        return whenResultOf(
            WhenOutcome::NotEvaluable,
            {},
            "the condition is more than one expression");
    case GCT::NodeKind::NREF:
        return node->size() == 1 ? whenOf(frame, node->at(0)) : WhenResult{};
    case GCT::NodeKind::CAST:
        return whenOf(frame, node->at(0));
    case GCT::NodeKind::PICK:
        return whenOfBranch(frame, node);
    case GCT::NodeKind::LINK:
        return whenOfCall(frame, node);
    case GCT::NodeKind::DREF:
        return whenOfParameter(frame, node);
    case GCT::NodeKind::SPRD:
        return whenOfEvery(frame, node);
    default:
        return whenResultOf(
            WhenOutcome::NotEvaluable,
            {},
            "the condition is not computed at compile time");
    }
}

WhenResult Builder::whenOfEvery(const WhenFrame &frame, const GCT::node_ptr_t &node) {
    // The packs the frame binds: the variables a rest parameter typed `..xs: ..A` was bound to.
    std::vector<std::pair<std::string, size_t>> packs;
    for (const auto &[name, type] : frame.bindings) {
        if (camel::core::type::TypeCallType::isPack(type)) {
            packs.emplace_back(name, camel::core::type::TypeCallType::packMembers(type).size());
        }
    }
    if (packs.empty()) {
        if (frame.signature != nullptr && frame.signature->restPack() != nullptr) {
            // The pack is the types of the arguments a call gives the rest parameter: at the
            // declaration it is open, and only a call knows it.
            return whenResultOf(
                WhenOutcome::TypeNotConcrete,
                {},
                "the pack is bound by the arguments of a call");
        }
        return whenResultOf(
            WhenOutcome::NotEvaluable,
            {},
            "`...` in a condition expands a type pack, and the declaration binds none");
    }
    for (const auto &[name, length] : packs) {
        if (length != packs.front().second) {
            std::string detail;
            for (const auto &[other, count] : packs) {
                detail += (detail.empty() ? "" : ", ") + other + " has " + std::to_string(count) +
                          " member(s)";
            }
            return whenResultOf(
                WhenOutcome::NotEvaluable,
                {},
                "`...` expands packs of different lengths: " + detail);
        }
    }
    for (size_t i = 0; i < packs.front().second; ++i) {
        type_bindings_t each;
        for (const auto &[name, type] : frame.bindings) {
            each.emplace_back(
                name,
                camel::core::type::TypeCallType::isPack(type)
                    ? camel::core::type::TypeCallType::packMembers(type)[i]
                    : type);
        }
        const WhenFrame member{frame.signature, each, frame.withValues};
        const WhenResult result = whenOf(member, node->at(0));
        if (!result.holds()) {
            return result;
        }
    }
    return whenResultOf(WhenOutcome::Holds);
}

WhenResult Builder::whenOfBranch(const WhenFrame &frame, const GCT::node_ptr_t &node) {
    const GCT::node_ptr_t &test = node->at(0);
    const GCT::BranchKind kind  = node->branchKind();
    // The arm of a branch whose test came out as it did: `&&` goes on when the left holds, `||`
    // when it fails, a conditional takes the arm its test chose.
    const auto armValue = [&](const auto &wanted) -> std::optional<WhenResult> {
        for (size_t i = 1; i < node->size(); ++i) {
            const GCT::node_ptr_t &arm = node->at(i);
            if (arm->type() == GCT::NodeKind::CASE && wanted(arm) && arm->size() == 1) {
                return whenOf(frame, whenSoleValue(arm->at(0)));
            }
        }
        return std::nullopt;
    };
    if (kind == GCT::BranchKind::LogicalAnd || kind == GCT::BranchKind::LogicalOr) {
        const WhenResult left = whenOf(frame, test);
        if (!whenDecided(left)) {
            return left;
        }
        const bool decides = kind == GCT::BranchKind::LogicalOr ? left.holds() : left.fails();
        if (decides) {
            return left;
        }
        const auto right = armValue([&](const GCT::node_ptr_t &arm) {
            return kind == GCT::BranchKind::LogicalAnd ? arm->caseType() == GCT::CaseType::True
                                                       : arm->caseType() == GCT::CaseType::Else;
        });
        return right.value_or(whenResultOf(
            WhenOutcome::NotEvaluable,
            {},
            "the condition's second operand is not one expression"));
    }
    if (kind == GCT::BranchKind::Cond) {
        const WhenResult testResult = whenOf(frame, test);
        if (!whenDecided(testResult)) {
            return testResult;
        }
        const auto taken = armValue([&](const GCT::node_ptr_t &arm) {
            return testResult.holds() ? arm->caseType() == GCT::CaseType::True
                                      : arm->caseType() == GCT::CaseType::Else;
        });
        if (taken.has_value()) {
            return *taken;
        }
    }
    return whenResultOf(
        WhenOutcome::NotEvaluable,
        {},
        "the condition is not a compile-time bool expression");
}

WhenResult Builder::whenOfCall(const WhenFrame &frame, const GCT::node_ptr_t &node) {
    const GCT::node_ptr_t &callee = node->at(0);
    // `is_numeric::<T>()`: the type application is the callee; there are no runtime arguments.
    if (callee->type() == GCT::NodeKind::TAPP) {
        return whenOfPredicateCall(frame, node);
    }
    if (callee->type() == GCT::NodeKind::DREF) {
        return whenOfOperatorCall(frame, node);
    }
    return whenResultOf(
        WhenOutcome::NotEvaluable,
        {},
        "the condition calls something that is not a compile-time query");
}

generic_template_ptr_t Builder::pickPredicateOverload(
    const generic_ref_t &named, const std::vector<Type *> &typeArguments,
    const std::vector<data_ptr_t> &valueArguments, size_t &fitting) {
    const GenericGroup &group = *named.group();
    if (group.size() == 1) {
        fitting = 1;
        return group.front();
    }
    // A name with several declarations is chosen the way a call chooses: by the type arguments
    // it gives and by the values it passes, not by the order of the declarations.
    std::vector<generic_template_ptr_t> fits;
    for (const generic_template_ptr_t &candidate : group) {
        const std::vector<std::string> parameters = typeParameterNames(candidate);
        if (candidate->funcType == nullptr || parameters.size() != typeArguments.size() ||
            candidate->funcType->withTypesCount() != 0 ||
            candidate->funcType->normTypesCount() != valueArguments.size()) {
            continue;
        }
        type_bindings_t bindings = candidate->outerBindings;
        for (size_t i = 0; i < parameters.size(); ++i) {
            bindings.emplace_back(parameters[i], typeArguments[i]);
        }
        bool fit = true;
        for (size_t i = 0; fit && i < valueArguments.size(); ++i) {
            fit = valueArguments[i] != nullptr && argumentFits(
                                                      candidate->funcType->normTypeAt(i),
                                                      valueArguments[i]->type(),
                                                      bindings);
        }
        if (fit) {
            fits.push_back(candidate);
        }
    }
    fitting = fits.size();
    return fits.size() == 1 ? fits.front() : nullptr;
}

WhenResult Builder::whenOfPredicateCall(const WhenFrame &frame, const GCT::node_ptr_t &node) {
    const GCT::node_ptr_t &callee = node->at(0);
    // The depth tells the outermost call from the conditions a predicate's own instance reaches
    // while it is built: only the outermost one is the question a guard asked.
    struct CallDepth {
        int &depth;
        explicit CallDepth(int &value) : depth(value) { ++depth; }
        ~CallDepth() { --depth; }
    } callDepth(predicateCallDepth_);
    if (callee->size() < 2 || callee->at(0)->type() != GCT::NodeKind::DREF) {
        return whenResultOf(
            WhenOutcome::NotEvaluable,
            {},
            "a type application in a condition names no function");
    }
    const std::string written = callee->at(0)->name();
    // Every predicate is a function of the library, resolved where the declaration is written:
    // the module's own generic functions, then what its imports bring by name (selectively,
    // through a module prefix or an alias), then the prelude.
    WhenResult problem;
    const std::optional<generic_ref_t> resolved =
        whenPredicateNamed(written, callee->at(0), problem);
    if (!resolved.has_value() && problem.outcome != WhenOutcome::NotEvaluable) {
        return problem;
    }
    if (!resolved.has_value() || !*resolved) {
        // Not found by the declaration's own names: name the module that declares it without
        // being imported, rather than call the name unknown.
        const std::string elsewhere = whenPredicateElsewhere(written);
        if (!elsewhere.empty()) {
            return whenResultOf(WhenOutcome::NotImported, written, elsewhere);
        }
        return whenResultOf(
            WhenOutcome::NotEvaluable,
            written,
            "no compile-time function of that name is visible here; a condition calls a generic "
            "function of this module or of one it imports");
    }
    std::vector<Type *> typeArguments;
    for (size_t i = 1; i < callee->size(); ++i) {
        if (callee->at(i)->type() != GCT::NodeKind::TYPE) {
            return whenResultOf(
                WhenOutcome::NotEvaluable,
                {},
                "a type argument here is not a type");
        }
        typeArguments.push_back(substituteTypeVars(callee->at(i)->dataType(), frame.bindings));
    }
    for (Type *argument : typeArguments) {
        if (argument == nullptr || containsTypeVar(argument)) {
            return whenResultOf(
                WhenOutcome::TypeNotConcrete,
                written,
                argument != nullptr ? argument->toString() : std::string("?"));
        }
    }
    // A value argument has to be a constant; the instance's body may read it, and only a
    // constant is available while the declaration is being selected.
    std::vector<data_ptr_t> valueArguments;
    for (size_t i = 1; i < node->size(); ++i) {
        const GCT::node_ptr_t &argument = node->at(i);
        if (argument->type() == GCT::NodeKind::DATA && argument->data() != nullptr) {
            valueArguments.push_back(argument->data());
            continue;
        }
        // A value argument written as an expression is read by the one evaluator: a call inside it
        // folds here as it folds in a folded position, and a name or a call that is not a
        // compile-time constant is refused with the reason the fold reports.
        const ConstEvalRuntime runtime{context_.get()};
        const ConstEvalScope evalScope = scopeFor(EvalNameSource::None, nullptr);
        try {
            data_ptr_t value = ConstantEvaluator::runExpression(
                whenSoleValue(argument),
                frame.bindings,
                evalScope,
                0,
                &runtime);
            if (value == nullptr) {
                return whenResultOf(
                    WhenOutcome::NeedsWithValue,
                    written,
                    "the predicate is called with a value that is not a compile-time constant");
            }
            valueArguments.push_back(std::move(value));
        } catch (const EvalFailure &failure) {
            return whenResultOf(
                failure.kind == EvalProblem::TypeNotConcrete ? WhenOutcome::TypeNotConcrete
                                                             : WhenOutcome::NotEvaluable,
                written,
                failure.why);
        }
    }
    size_t fitting = 0;
    const generic_template_ptr_t tmpl =
        pickPredicateOverload(*resolved, typeArguments, valueArguments, fitting);
    if (tmpl == nullptr) {
        if (fitting == 0) {
            return whenResultOf(
                WhenOutcome::NotEvaluable,
                written,
                "no declaration of that name takes these type arguments and values");
        }
        return whenResultOf(
            WhenOutcome::PredicateAmbiguous,
            written,
            "several declarations of that name fit this call");
    }
    const std::vector<std::string> parameters = typeParameterNames(tmpl);
    if (typeArguments.size() != parameters.size()) {
        return whenResultOf(
            WhenOutcome::NotEvaluable,
            written,
            std::format(
                "the condition gives {} type argument(s) and the predicate declares {}",
                typeArguments.size(),
                parameters.size()));
    }
    type_bindings_t callBindings = tmpl->outerBindings;
    for (size_t i = 0; i < parameters.size(); ++i) {
        callBindings.emplace_back(parameters[i], typeArguments[i]);
    }
    // A predicate is a pure function of the types it is given, so its answer is remembered by that
    // pair: the guard of a `match type` case and the `when` of a declaration ask the same question
    // about the same type, and the second one is answered from here (design principles 7.5).
    // A call that passes values is not remembered -- its answer depends on them --
    // and an answer that could not be settled is not remembered either, since a later instance may
    // be the one that can settle it.
    std::string cacheKey;
    if (valueArguments.empty()) {
        cacheKey = std::to_string(reinterpret_cast<uintptr_t>(tmpl.get())) + ":";
        for (Type *argument : typeArguments) {
            cacheKey += argument->toString();
            cacheKey += ",";
        }
        // The question a guard asks is the outermost one: a condition the predicate's own body
        // reaches while its instance is built is the build's question, not the guard's.
        if (guardAskDepth_ == 1 && predicateCallDepth_ == 1) {
            ++guardAsks_;
            guardPairs_.emplace(cacheKey, true);
        }
        const auto found = predicateCache_.find(cacheKey);
        if (found != predicateCache_.end()) {
            ++predicateCacheHits_;
            if (guardAskDepth_ == 1 && predicateCallDepth_ == 1) {
                ++guardHits_;
            }
            return whenFromBool(found->second);
        }
    }
    ++predicateRuns_;
    if (guardAskDepth_ == 1 && predicateCallDepth_ == 1) {
        ++guardRuns_;
    }
    WhenResult answer =
        whenOfPredicateInstance(tmpl, callBindings, valueArguments, callee, written);
    if (!cacheKey.empty() && (answer.holds() || answer.fails())) {
        predicateCache_[cacheKey] = answer.holds();
    }
    return answer;
}

void Builder::logPredicateCounts() {
    if (guardAsks_ == 0) {
        return; // a program whose types ask no predicate says nothing
    }
    // A guard asks about (function, type arguments), and the answer is the same however many
    // cases ask it: `is_numeric::<int>` is read once, and the second function of the library that
    // guards on it is answered from the cache. The numbers say exactly that -- questions asked,
    // answers that needed a run, answers reused, and how many distinct pairs those were.
    CAMEL_LOG_INFO_S(
        "MatchTypeGuard",
        "[match type] {} guard question(s) about {} distinct (function, type arguments) pair(s), "
        "{} answered by running the predicate and {} from the cache",
        guardAsks_,
        guardPairs_.size(),
        guardRuns_,
        guardHits_);
}

WhenResult Builder::whenOfPredicateInstance(
    const generic_template_ptr_t &tmpl, const type_bindings_t &callBindings,
    const std::vector<data_ptr_t> &valueArguments, const GCT::node_ptr_t &callee,
    const std::string &written) {
    // The instance's graph answers when its result is a constant of the graph (the common case:
    // every arm of `match type` ends in `true` or `false`).
    compile_graph_ptr_t graph = instantiateGeneric(tmpl, callBindings, {}, {}, callee);
    if (graph == nullptr || graph->view().returnNode() == camel::runtime::kInvalidNodeRef) {
        return whenResultOf(
            WhenOutcome::NotEvaluable,
            written,
            "the predicate's instance has no result");
    }
    const data_ptr_t result = constantOfNode(graph->view().ref(graph->view().returnNode()));
    bool value              = false;
    if (result != nullptr && asBool(result, value)) {
        return whenFromBool(value);
    }
    // The instance's result is computed rather than written (`has_field` folds the field names
    // of T against the argument). The same GCT the graph came from is walked over the constants
    // the call gave; a body this evaluation cannot read says why, and the declaration stays
    // inapplicable rather than becoming false.
    //
    // The body is read where it is written, not where the declaration was selected: `is_numeric`
    // is declared in `types` and asks `is_integer`, which `types` also declares, while the
    // consumer that selected it need not have imported `is_integer` at all. `ConditionContext` is
    // the scope switch that makes the callee's names the ones that are looked up.
    const std::string bodyKey   = instanceKeyOf(tmpl, callBindings, nullptr);
    FunctionType *predicateType = instantiateFunctionType(tmpl->funcType, callBindings);
    const GCT::node_ptr_t predicateBody =
        typedInstanceFunction(tmpl, predicateType, callBindings, bodyKey, nullptr);
    // The predicate's checked body is consumed here: its node reads go through the instance
    // table's record for it.
    InstanceReadScope instanceRead(*this, bodyKey);
    const ConstEvalRuntime runtime{context_.get()};
    try {
        ConditionContext body(*this, tmpl, nullptr);
        ConstEvalScope evalScope = scopeFor(EvalNameSource::None, nullptr);
        // The predicate's instance body was checked in its own round context: rounds inside it
        // start from the body, not from the round the question is asked in.
        evalScope.round         = nullptr;
        const data_ptr_t folded = ConstantEvaluator::runFunction(
            predicateBody,
            callBindings,
            valueArguments,
            {},
            evalScope,
            0,
            &runtime);
        if (folded != nullptr && asBool(folded, value)) {
            return whenFromBool(value);
        }
    } catch (const EvalFailure &failure) {
        // A query on a type that is not known yet is that, not a body this evaluation cannot read.
        return whenResultOf(
            failure.kind == EvalProblem::TypeNotConcrete ? WhenOutcome::TypeNotConcrete
                                                         : WhenOutcome::NotEvaluable,
            written,
            failure.why);
    }
    return whenResultOf(
        WhenOutcome::NotEvaluable,
        written,
        "the predicate's result is not a compile-time constant; a condition can call a function "
        "only where its body reduces to one over the types");
}

WhenResult Builder::whenOfOperatorCall(const WhenFrame &frame, const GCT::node_ptr_t &node) {
    const GCT::node_ptr_t &callee = node->at(0);
    const std::string written     = callee->name();
    const std::string op          = plainName(written);
    const auto argument           = [&](size_t index) -> GCT::node_ptr_t {
        return node->size() > index + 1 ? whenSoleValue(node->at(index + 1)) : nullptr;
    };
    if (op == "__not__" && node->size() == 2) {
        WhenResult inner = whenOf(frame, argument(0));
        if (!whenDecided(inner)) {
            return inner;
        }
        return whenFromBool(inner.fails());
    }
    if ((op == "__and__" || op == "__or__") && node->size() == 3) {
        const WhenResult left  = whenOf(frame, argument(0));
        const WhenResult right = whenOf(frame, argument(1));
        if (!whenDecided(left)) {
            return left;
        }
        if (!whenDecided(right)) {
            return right;
        }
        return whenFromBool(
            op == "__and__" ? left.holds() && right.holds() : left.holds() || right.holds());
    }
    // A direct call of an imported ordinary function is a condition that cannot be answered: say
    // that, rather than that the name is not one of `!`, `&&`, `||`. A generic predicate written
    // without its type arguments is named as such.
    if (!isOperatorName(written)) {
        WhenResult problem;
        const std::optional<generic_ref_t> resolved = whenPredicateNamed(written, callee, problem);
        if (resolved.has_value()) {
            return whenResultOf(
                WhenOutcome::NotEvaluable,
                written,
                "a predicate is called with its type arguments, as '" + written + "::<...>(...)'");
        }
        if (problem.outcome != WhenOutcome::NotEvaluable) {
            return problem;
        }
    }
    // Any other call: a type function is an ordinary function that runs at compile time (design
    // principles 7.5), so a condition evaluates a call the same way a folded body's own calls are
    // evaluated -- an operator over constants, an ordinary function of this module or of one it
    // imports, or a predicate this condition reaches through one of them. The evaluator refuses
    // what is not a pure body over compile-time constants (a `sync` function, a `var`, a body
    // reading a name other than its parameters), which is what keeps a condition that really
    // reads a run-time value refused.
    const std::string shown = written.empty() ? callee->name() : written;
    // The operands are read by the same entry a folded position uses: a call inside one is answered
    // by its selected record, and a name or a call that is not a compile-time constant is refused
    // with the reason the fold reports. The operands are the expression as written, so a call
    // nested in the condition folds here as it folds in a `constas` argument and in an extent.
    const ConstEvalRuntime runtime{context_.get()};
    const ConstEvalScope evalScope = scopeFor(EvalNameSource::None, nullptr);
    try {
        const data_ptr_t folded =
            ConstantEvaluator::runExpression(node, frame.bindings, evalScope, 0, &runtime);
        bool value = false;
        if (folded != nullptr && asBool(folded, value)) {
            return whenFromBool(value);
        }
        return whenResultOf(WhenOutcome::NotBool, shown, "the call's value is not a bool");
    } catch (const EvalFailure &failure) {
        return whenResultOf(
            failure.kind == EvalProblem::TypeNotConcrete ? WhenOutcome::TypeNotConcrete
                                                         : WhenOutcome::NotEvaluable,
            shown,
            failure.why);
    }
}

WhenResult Builder::whenOfParameter(const WhenFrame &frame, const GCT::node_ptr_t &node) {
    const std::string plain = plainName(node->name());
    // A `with` parameter is in scope; its value is a compile-time constant only when the call
    // wrote one.
    if (node->name().find("::") == std::string::npos && frame.signature != nullptr) {
        const size_t withCount = frame.signature->withTypesCount();
        for (size_t i = 0; i < withCount; ++i) {
            if (plain != frame.signature->argNameAt(i)) {
                continue;
            }
            const auto found = frame.withValues.find(plain);
            if (found == frame.withValues.end()) {
                return whenResultOf(
                    WhenOutcome::NeedsWithValue,
                    plain,
                    "the call did not give a compile-time value for this 'with' parameter");
            }
            bool value = false;
            if (found->second != nullptr && asBool(found->second, value)) {
                return whenFromBool(value);
            }
            return whenResultOf(WhenOutcome::NotBool, plain, "the 'with' parameter is not a bool");
        }
    }
    // A name a declaration's result type waits for is not a `with` parameter of a declaration
    // being read: it is a compile-time value the call bound, and the case guard of a `match type`
    // that the result type writes reads it here (`evaluateGuardNode`, GuardValueScope).
    if (frame.signature == nullptr) {
        const auto found = frame.withValues.find(plain);
        if (found != frame.withValues.end()) {
            bool value = false;
            if (found->second != nullptr && asBool(found->second, value)) {
                return whenFromBool(value);
            }
            return whenResultOf(WhenOutcome::NotBool, plain, "the value is not a bool");
        }
    }
    return whenResultOf(
        WhenOutcome::UnknownName,
        node->name(),
        "a condition sees the declaration's type parameters and 'with' parameters, not its "
        "ordinary parameters or body");
}

namespace {

/// Whether an expression holds a call or a comprehension that could be a constant. Used to
/// leave an operator expression whose operands are ordinary values alone without evaluating it:
/// a runtime `a + b` must not cost a build-time attempt at every operator.
bool holdsCallCandidate(const GCT::node_ptr_t &node, size_t depth = 0) {
    if (node == nullptr || depth > 64) {
        return false;
    }
    switch (node->type()) {
    case GCT::NodeKind::LINK:
    case GCT::NodeKind::SACC:
    case GCT::NodeKind::SCOMP:
        return true;
    default:
        break;
    }
    for (size_t i = 0; i < node->size(); ++i) {
        if (holdsCallCandidate(node->at(i), depth + 1)) {
            return true;
        }
    }
    return false;
}

} // namespace

Builder::FoldRefusal Builder::refusalOf(const EvalFailure &failure, bool lexicalScope) {
    switch (failure.kind) {
    case EvalProblem::ArgumentNotConstant:
        return FoldRefusal::ArgumentNotConstant;
    case EvalProblem::Effects:
        return FoldRefusal::HasEffects;
    case EvalProblem::NameNotConstant:
        return lexicalScope ? FoldRefusal::ArgumentNotConstant : FoldRefusal::HasEffects;
    case EvalProblem::TooDeep:
        return FoldRefusal::TooDeep;
    case EvalProblem::ResultNotConstantKind:
        return FoldRefusal::ResultNotConstantKind;
    case EvalProblem::TypeNotConcrete:
    case EvalProblem::Construct:
        return FoldRefusal::NotEvaluable;
    case EvalProblem::TooManyRounds:
        return FoldRefusal::TooManyRounds;
    }
    return FoldRefusal::NotEvaluable;
}

Builder::FoldedCall Builder::foldConstantCall(
    const GCT::node_ptr_t &call, bool allowComposite, EvalNameSource dataNames, bool lexicalScope,
    EvalNameSource argumentNames, bool staticStep) {
    FoldedCall result;
    if (call == nullptr || call->type() != GCT::NodeKind::LINK || call->size() == 0) {
        return result;
    }
    result.call = writtenCallName(call);
    // Only a callee that names a declaration is a candidate. A function value, an operator of a
    // module and a name that resolves to several candidates keep the ordinary build, with its own
    // checks.
    GCT::node_ptr_t head = call->at(0);
    while (head != nullptr && head->type() == GCT::NodeKind::WITH) {
        head = head->at(0);
    }
    if (head == nullptr ||
        (head->type() != GCT::NodeKind::DREF && head->type() != GCT::NodeKind::TAPP)) {
        return result;
    }
    if (head->type() == GCT::NodeKind::TAPP &&
        (head->size() < 2 || head->at(0)->type() != GCT::NodeKind::DREF)) {
        return result;
    }
    // An operator of a module (`println`) is its transformation, not a constant call; an ordinary
    // expression of an operator leaves the operands the build does not know alone, and a marked
    // `static` step is computed when every argument is a constant. The kernel of a native operator
    // is run by the one evaluator, which reads which rule the use selected from the call's record.
    const auto *operatorIdentity = resolvedOperatorOf(call, sharedRoundPath());
    if (operatorIdentity != nullptr) {
        if (!operatorIdentity->native) {
            return result;
        }
        bool foldable = staticStep;
        for (size_t i = 1; i < call->size() && !foldable; ++i) {
            foldable = holdsCallCandidate(call->at(i));
        }
        if (!foldable) {
            return result;
        }
    }
    // The target is the selection the checker recorded for the call: this evaluation selects
    // nothing itself and runs the checked body the record names. A call the checker did not
    // record, or did not select, keeps the ordinary build.
    const GCT::TypedTree::TypedNode *record = typedRecordOf(call);
    if (record == nullptr || record->resolution == nullptr ||
        record->resolution->status != GCT::TypedTree::ResolutionRecord::Status::Selected) {
        return result;
    }
    // A native operator rule has its kernel named by the selection's identity, not by a selected
    // declaration node; every other selection has the declaration it selected.
    if ((operatorIdentity == nullptr || !operatorIdentity->native) &&
        record->resolution->selectedNode == nullptr) {
        return result;
    }
    // A declaration with no body written in Camel (a native read, a module operator) is not a
    // call this evaluation reads: the ordinary build resolves it. The one evaluator would call
    // a selection without a body a gap in the records. A declaration the module cache declared
    // from facts has its body read from the unit's source through the one entry the evaluation
    // asks, so the call runs like any other.
    if ((operatorIdentity == nullptr || !operatorIdentity->native) &&
        evaluatedBodyOf(*record->resolution) == nullptr) {
        return result;
    }
    const std::string name =
        head->type() == GCT::NodeKind::TAPP ? head->at(0)->name() : head->name();
    // The arguments have to be compile-time constants themselves; this is what a call with a
    // parameter for an argument is refused for. They are written where the call stands, so a name
    // in one is answered by the caller's scope; the body's own free names are the declaring
    // module's top-level constants (`dataNames`).
    const EvalNameSource argumentSource =
        argumentNames != EvalNameSource::None ? argumentNames : dataNames;
    const auto evalArgument =
        [this, allowComposite, argumentSource](const GCT::node_ptr_t &expression) {
            return compileTimeExpression(expression, allowComposite, argumentSource);
        };
    std::vector<data_ptr_t> arguments;
    std::vector<data_ptr_t> withArguments;
    try {
        for (size_t i = 1; i < call->size(); ++i) {
            arguments.push_back(evalArgument(call->at(i)));
        }
        for (GCT::node_ptr_t at = call->at(0); at != nullptr && at->type() == GCT::NodeKind::WITH;
             at                 = at->at(0)) {
            for (size_t i = 1; i < at->size(); ++i) {
                withArguments.push_back(evalArgument(at->at(i)));
            }
        }
    } catch (const EvalFailure &failure) {
        // The refusal names the call, not the name inside it: the reason says what stands in the
        // way ("it reads 'n', which is not a compile-time constant").
        result.refusal = FoldRefusal::ArgumentNotConstant;
        result.reason  = failure.why;
        return result;
    }
    // A body whose names are read in the module that wrote it (`lexicalScope`) is read in the
    // module its selected declaration was written in, not in the module the call stands in.
    struct DeclaringScope {
        Builder &self;
        camel::core::module::module_ptr_t module;
        template_scope_ptr_t templates;
        bool swapped = false;
        DeclaringScope(Builder &builder, const GCT::TypedTree::TypedNode *target, bool lexicalScope)
            : self(builder) {
            if (!lexicalScope || target == nullptr || target->resolution == nullptr ||
                target->resolution->selectedNode == nullptr) {
                return;
            }
            const GCT::Tree *tree =
                GCT::Tree::of(static_cast<const GCT::Node *>(target->resolution->selectedNode));
            if (tree == nullptr || builder.program_ == nullptr) {
                return;
            }
            const camel::core::module::Module *declaring = nullptr;
            for (const auto &[key, unit] : builder.program_->units_) {
                if (unit != nullptr && unit->tree == tree && unit->module != nullptr) {
                    declaring = unit->module.get();
                    break;
                }
            }
            // A body an evaluation read from the unit's source stands in a tree of its own: the
            // selected node there was written in the module whose fact function the tree holds, so
            // the names it reads are that module's as they are for a node of the unit's tree.
            if (declaring == nullptr) {
                if (const auto at = builder.program_->evaluationTreeModules_.find(tree);
                    at != builder.program_->evaluationTreeModules_.end()) {
                    declaring = at->second;
                }
            }
            if (declaring != nullptr && declaring != builder.module_.get()) {
                const auto found = builder.program_->units_.find(declaring);
                if (found != builder.program_->units_.end() && found->second != nullptr &&
                    found->second->templateScope != nullptr) {
                    module    = std::exchange(builder.module_, found->second->module);
                    templates = std::exchange(builder.templateScope_, found->second->templateScope);
                    swapped   = true;
                }
            }
        }
        ~DeclaringScope() {
            if (swapped) {
                self.module_        = std::move(module);
                self.templateScope_ = std::move(templates);
            }
        }
    } declaringScope(*this, record, lexicalScope);
    const ConstEvalRuntime runtime{context_.get()};
    ConstEvalScope evalScope = scopeFor(dataNames, nullptr);
    evalScope.allowComposite = allowComposite;
    try {
        result.data = camel::compile::const_eval::evaluateCall(
            call,
            name,
            record,
            arguments,
            withArguments,
            evalScope,
            sharedRoundPath(),
            typeBindings_,
            0,
            runtime,
            allowComposite);
    } catch (const EvalFailure &failure) {
        result.refusal = refusalOf(failure, lexicalScope);
        result.call    = failure.call.empty() ? name : failure.call;
        result.reason  = failure.why;
        result.rounds  = failure.rounds;
        result.limit   = failure.limit;
        return result;
    }
    if (result.data == nullptr) {
        result.refusal = FoldRefusal::NotEvaluable;
        result.reason  = "its body produces no value";
        return result;
    }
    result.refusal = FoldRefusal::None;
    result.reason.clear();
    return result;
}

node_handle_t Builder::foldStaticCall(const GCT::node_ptr_t &call) {
    if (call == nullptr || call->type() != GCT::NodeKind::LINK || call->size() == 0) {
        return nullptr;
    }
    // Only a call of a declared function is settled here. A function value, an operator of a
    // module and a name with no selected declaration keep the ordinary build, which decides them:
    // a `static` call through a function value is a specialization (design principles 9.7), and
    // a rule right side expands its own calls where the rule is applied.
    GCT::node_ptr_t head = call->at(0);
    while (head != nullptr && head->type() == GCT::NodeKind::WITH) {
        head = head->at(0);
    }
    if (head == nullptr ||
        (head->type() != GCT::NodeKind::DREF && head->type() != GCT::NodeKind::TAPP)) {
        return nullptr;
    }
    if (head->type() == GCT::NodeKind::TAPP &&
        (head->size() < 2 || head->at(0)->type() != GCT::NodeKind::DREF)) {
        return nullptr;
    }
    // An argument is written where the call stands, so a name in it is a value the build may know
    // there: a `constas` value or the round of a `static for`, a parameter of an expanded `static`
    // call the build answered with a constant, a local `let` the build knows, or a top-level
    // constant of the module. The body of the callee is another place: its free names are the
    // declaring module's top-level constants and nothing of the caller's, and the top-level
    // constants are asked there, in that module. An argument the build does not know stays code:
    // the call is not a constant this evaluation can settle and keeps its ordinary build.
    const FoldedCall folded =
        foldConstantCall(call, true, EvalNameSource::Declaring, true, EvalNameSource::Caller, true);
    if (folded.data != nullptr) {
        // The folded value is the value the call gives at run time: its declared result type,
        // its exact data. One DATA node holds it, as a literal folded in place does.
        node_handle_t constant = currGraph_->addStaticDataNode(folded.data);
        rememberConstant(constant, folded.data);
        registerNodeOrigin(context_, constant, call, "gir.static.call");
        return constant;
    }
    // A refusal names the call the program marked: the static call is the step, and the reason
    // says what its body needed or where the computation failed.
    FoldedCall reported      = folded;
    const std::string marked = writtenCallName(call);
    if (!marked.empty()) {
        reported.call = marked;
    }
    switch (folded.refusal) {
    case FoldRefusal::HasEffects:
        // The effects stay code; `static` does not execute accesses (design principles 9.7). The
        // call is expanded at the call site, where the effects are built as the code they are.
        return nullptr;
    case FoldRefusal::NotAProgramCall:
        // Not a call this evaluation reads: the ordinary build resolves it (a function value,
        // a body-less declaration, a name with several candidates). The call site expands a
        // function value, reports one the build cannot know, and keeps the ordinary call.
        return nullptr;
    case FoldRefusal::None:
        return nullptr;
    case FoldRefusal::ArgumentNotConstant:
        // Every argument was known, and the body still depends on a value the build does not
        // know: the call is expanded, and what the build does not know stays code (design
        // principles 9.7). It is not a step that cannot be done.
        return nullptr;
    case FoldRefusal::ResultNotConstantKind:
    case FoldRefusal::TooDeep:
    case FoldRefusal::NotEvaluable:
    case FoldRefusal::TooManyRounds:
        if (buildingRuleRightSide()) {
            // A rule's right side is settled where the rule is applied: the engine has the
            // values the match gave, and a `static` step of a pattern is not a step of the
            // pattern's own build (`StaticCallExpander`). Nothing is reported here; the call stays
            // the marked call the engine expands.
            return nullptr;
        }
        // Every argument was known, so the marked step is not one the build can leave for
        // later: a result kind a compile-time constant cannot hold, a computation that fails, a
        // recursion with no end, or a body the one evaluator cannot read is a compile-time error
        // (design principles 9.7).
        reportFoldRefusal(reported, call);
    }
    return nullptr;
}

node_handle_t Builder::foldKnownCallInStaticExpansion(const GCT::node_ptr_t &call, Type *expected) {
    (void)expected;
    // The body of a `static` call is built where the marked call stands, so the values the call
    // bound are values the build knows inside that body. Its pure computations over them are
    // known there too and are computed while the graph is built: the known part of the expansion
    // is what the one evaluator the build has computes (design principles 9.7).
    if (staticExpansionCall() == nullptr || call == nullptr ||
        call->type() != GCT::NodeKind::LINK || call->size() == 0) {
        return nullptr;
    }
    // An operator expression over known values is a computation of this evaluation as a marked
    // step is (`staticStep`); a call of a declaration is read through its selected record. A
    // function value and a name with no selected declaration keep the ordinary build.
    const FoldedCall folded =
        foldConstantCall(call, true, EvalNameSource::Declaring, true, EvalNameSource::Caller, true);
    if (folded.refusal == FoldRefusal::None && folded.data != nullptr) {
        // The known computation is the constant it computes: one DATA node, as a folded literal.
        node_handle_t constant = currGraph_->addStaticDataNode(folded.data);
        rememberConstant(constant, folded.data);
        registerNodeOrigin(context_, constant, call, "gir.static.call");
        return constant;
    }
    if (folded.refusal == FoldRefusal::NotEvaluable || folded.refusal == FoldRefusal::TooDeep) {
        // A computation whose inputs the build knows and whose value the build cannot produce is
        // the marked step that cannot be done: reported where the marked call stands, with the
        // expression and the reason (design principles 9.7). A computation inside a branch arm or
        // a loop body is left as code, as the one evaluator reads only the arm it takes: what the
        // build cannot tell is taken stays the run-time step it was written as.
        if (armStack_.empty()) {
            FoldedCall reported             = folded;
            const GCT::node_ptr_t expansion = staticExpansionCall();
            const std::string marked        = writtenCallName(expansion);
            if (!marked.empty()) {
                reported.call = marked;
            }
            const std::string step = sourceTextOf(call);
            if (!step.empty() && !folded.reason.empty()) {
                reported.reason =
                    "the build computes '" + step +
                    "' from the values the call binds, and the computation fails: " + folded.reason;
            }
            reportFoldRefusal(reported, expansion);
        }
        return nullptr;
    }
    if (folded.refusal == FoldRefusal::TooManyRounds) {
        // The known computation is beyond the one static rounds limit. This position may leave it
        // for run time -- the expansion's known part is not a step the build must do -- so it is
        // left as code without a diagnostic (design principles 9.8); a must-evaluate position
        // reports the limit through reportFoldRefusal.
        return nullptr;
    }
    // An argument the build does not know, an effect the call keeps, a value that is not a
    // constant kind, a callee the evaluation does not read: the code stays the code it was.
    return nullptr;
}

data_ptr_t Builder::constantValueOrNull(const GCT::node_ptr_t &expression) {
    // The same evaluation the folding entry points use, with a refusal answered as "no value":
    // a place that needs a constant decides for itself whether the refusal is worth a
    // diagnostic (the sequence of a `static loop` reports its own, by name).
    try {
        return compileTimeExpression(expression);
    } catch (const EvalFailure &) {
        return nullptr;
    }
}

data_ptr_t Builder::compileTimeExpression(
    const GCT::node_ptr_t &expression, bool allowComposite, EvalNameSource dataNames,
    const camel::core::type::ExtentValues *extent) {
    if (expression == nullptr) {
        return nullptr;
    }
    const ConstEvalRuntime runtime{context_.get()};
    ConstEvalScope evalScope = scopeFor(dataNames, extent);
    evalScope.allowComposite = allowComposite;
    if (expression->type() == GCT::NodeKind::DATA) {
        const data_ptr_t data = expression->data();
        const auto composite  = std::dynamic_pointer_cast<CompositeData>(data);
        if (composite == nullptr) {
            return data;
        }
        const bool array = std::dynamic_pointer_cast<ArrayData>(data) != nullptr;
        if ((!array && composite->resolved()) ||
            (!composite->resolved() && dataNames == EvalNameSource::None)) {
            return data;
        }
        // A literal with computed elements is written where the call stands: the elements are
        // names the enclosing execution binds, or values the stage's scope answers. A resolved
        // array is walked too: its open rank-one type has no extent, and its elements are the
        // length that gives the value its shape.
        return ConstantEvaluator::runExpression(expression, typeBindings_, evalScope, 0, &runtime);
    }
    return ConstantEvaluator::runExpression(expression, typeBindings_, evalScope, 0, &runtime);
}

data_ptr_t Builder::tagArgumentConstant(const GCT::node_ptr_t &expression) {
    if (expression == nullptr) {
        return nullptr;
    }
    try {
        return compileTimeExpression(expression, true, EvalNameSource::Declaring);
    } catch (const EvalFailure &) {
        return nullptr;
    }
}

std::optional<int64_t> Builder::foldExtentCall(
    const GCT::node_ptr_t &call, const camel::core::type::ExtentValues &values) {
    if (call == nullptr) {
        return std::nullopt;
    }
    const ConstEvalRuntime runtime{context_.get()};
    ConstEvalScope evalScope = scopeFor(EvalNameSource::Extent, &values);
    const auto integer       = [](const data_ptr_t &result) -> std::optional<int64_t> {
        if (const auto large = std::dynamic_pointer_cast<LongData>(result)) {
            return large->data();
        }
        if (const auto small = std::dynamic_pointer_cast<IntData>(result)) {
            return small->data();
        }
        return std::nullopt;
    };
    try {
        const data_ptr_t result =
            ConstantEvaluator::runExpression(call, typeBindings_, evalScope, 0, &runtime);
        if (const auto value = integer(result)) {
            return value;
        }
        // The call ran, and what it gives is not an integer: it is no dimension, and the
        // refusal says so where the extent is written.
        FoldedCall folded;
        folded.call = writtenCallName(call);
        folded.reason =
            result == nullptr ? "its body produces no value" : "its value is not an integer";
        folded.refusal =
            result == nullptr ? FoldRefusal::NotEvaluable : FoldRefusal::ResultNotConstantKind;
        reportFoldRefusal(folded, call);
    } catch (const EvalFailure &failure) {
        // A query on a type that is not solved yet is not a refusal: the shape is still open.
        if (failure.kind == EvalProblem::TypeNotConcrete) {
            return std::nullopt;
        }
        // A call an extent runs is a call in a place that needs a compile-time constant: its
        // refusal is reported where it is written, with the reason the one evaluator gave --
        // the same reason a constant position and a `when` condition give for it.
        FoldedCall folded;
        folded.refusal = refusalOf(failure, true);
        folded.call    = failure.call.empty() ? writtenCallName(call) : failure.call;
        folded.reason  = failure.why;
        reportFoldRefusal(folded, call);
    }
    return std::nullopt;
}

[[noreturn]] void
Builder::reportFoldRefusal(const FoldedCall &folded, const GCT::node_ptr_t &origin) {
    const auto at = origin != nullptr ? origin->origin() : camel::source::kInvalidOriginId;
    switch (folded.refusal) {
    case FoldRefusal::ArgumentNotConstant:
        diags_->of(SemanticDiag::FoldCallArgumentNotConstant)
            .atOrigin(at)
            .commit(folded.call, folded.reason);
        break;
    case FoldRefusal::HasEffects:
        diags_->of(SemanticDiag::FoldCallHasEffects)
            .atOrigin(at)
            .commit(folded.call, folded.reason);
        break;
    case FoldRefusal::TooDeep:
        diags_->of(SemanticDiag::FoldCallTooDeep).atOrigin(at).commit(folded.call, folded.reason);
        break;
    case FoldRefusal::ResultNotConstantKind:
        diags_->of(SemanticDiag::FoldCallResultNotConstant)
            .atOrigin(at)
            .commit(folded.call, folded.reason);
        break;
    case FoldRefusal::NotEvaluable:
        diags_->of(SemanticDiag::FoldCallNotEvaluable)
            .atOrigin(at)
            .commit(folded.call, folded.reason);
        break;
    case FoldRefusal::TooManyRounds:
        diags_->of(SemanticDiag::TooManyStaticRounds)
            .atOrigin(at)
            .commit(folded.rounds, folded.limit, camel::execute::kMaxStaticRoundsOption);
        break;
    case FoldRefusal::None:
    case FoldRefusal::NotAProgramCall:
        throw std::runtime_error("reportFoldRefusal is for a refusal");
        break;
    }
    throw BuildAbortException();
}

void Builder::reportWhenProblem(
    const WhenResult &result, const std::string &name, const GCT::node_ptr_t &origin) {
    reportWhenProblemAt(result, name, origin);
}

void Builder::reportWhenProblemAt(
    const WhenResult &result, const std::string &name, const GCT::Node *origin) {
    const auto at = origin != nullptr ? origin->origin() : camel::source::kInvalidOriginId;
    switch (result.outcome) {
    case WhenOutcome::NotBool:
        diags_->of(SemanticDiag::WhenConditionNotBool).atOrigin(at).commit(name, result.subject);
        break;
    case WhenOutcome::UnknownName:
        diags_->of(SemanticDiag::WhenUnknownName).atOrigin(at).commit(result.subject, name);
        break;
    case WhenOutcome::TypeNotConcrete:
        diags_->of(SemanticDiag::WhenTypeQueryNotConcrete)
            .atOrigin(at)
            .commit(result.subject, result.detail, name);
        break;
    case WhenOutcome::NeedsWithValue:
    case WhenOutcome::NotEvaluable:
        diags_->of(SemanticDiag::WhenConditionNotConstant).atOrigin(at).commit(name, result.detail);
        break;
    case WhenOutcome::NotImported:
        diags_->of(SemanticDiag::WhenPredicateNotImported)
            .atOrigin(at)
            .commit(name, result.subject, result.detail);
        break;
    case WhenOutcome::NotCompileTime:
        diags_->of(SemanticDiag::WhenPredicateNotCompileTime)
            .atOrigin(at)
            .commit(name, result.subject, result.detail);
        break;
    case WhenOutcome::PredicateAmbiguous:
        diags_->of(SemanticDiag::WhenPredicateAmbiguous)
            .atOrigin(at)
            .commit(name, result.subject, result.detail);
        break;
    case WhenOutcome::None:
    case WhenOutcome::Fails:
    case WhenOutcome::Holds:
        throw std::runtime_error("reportWhenProblem is for a condition that does not hold");
        break;
    }
    throw BuildAbortException();
}

} // namespace camel::compile::gir
