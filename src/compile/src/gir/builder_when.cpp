// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The applicability condition of a declaration (design principles 4.4).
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
 * written, as a call in its body would (design principles 10.2): the module's own generic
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
#include "camel/core/error/runtime.h"
#include "camel/core/operator.h"
#include "camel/core/operator_table.h"
#include "camel/core/rtdata/conv.h"
#include "camel/core/type/text.h"
#include "camel/core/type/tree.h"
#include "camel/core/type/typevar.h"
#include "camel/execute/executor.h"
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

using camel::core::module::ImportLayer;

using namespace camel::compile::const_eval;

using const_eval::ConstantEvaluator;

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
    const auto owner = program_->rootSubGraphOwners_.find(graph.get());
    return owner == program_->rootSubGraphOwners_.end() ? nullptr : owner->second;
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
        if (argument->type() != GCT::NodeKind::DATA) {
            return whenResultOf(
                WhenOutcome::NeedsWithValue,
                written,
                "the predicate is called with a value that is not a compile-time constant");
        }
        valueArguments.push_back(argument->data());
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
    // about the same type, and the second one is answered from here (design principles 5.5).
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
    try {
        ConditionContext body(*this, tmpl, nullptr);
        const data_ptr_t folded = ConstantEvaluator::runFunction(
            predicateBody,
            callBindings,
            valueArguments,
            {},
            nullptr,
            [this](
                const GCT::node_ptr_t &call,
                const GCT::node_ptr_t &nestedCallee,
                const std::vector<data_ptr_t> &arguments,
                const std::function<data_ptr_t(const GCT::node_ptr_t &)> &evalArg,
                const type_bindings_t &vars,
                size_t depth) {
                return evaluateCallInsideBody(call, nestedCallee, arguments, evalArg, vars, depth);
            },
            [this](const GCT::node_ptr_t &subject) { return staticLoopIntSequenceOf(subject); },
            0,
            operatorKernelInvoker());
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
    // principles 5.5), so a condition evaluates a call the same way a folded body's own calls are
    // evaluated -- an operator over constants, an ordinary function of this module or of one it
    // imports, or a predicate this condition reaches through one of them.
    // `evaluateCallInsideBody` refuses what is not a pure body over compile-time constants (a
    // `sync` function, a `var`, a body reading a name other than its parameters), which is what
    // keeps a condition that really reads a run-time value refused.
    const std::string shown = written.empty() ? callee->name() : written;
    std::vector<data_ptr_t> callArguments;
    for (size_t i = 1; i < node->size(); ++i) {
        const GCT::node_ptr_t &value = whenSoleValue(node->at(i));
        if (value == nullptr || value->type() != GCT::NodeKind::DATA || value->data() == nullptr) {
            return whenResultOf(
                WhenOutcome::NeedsWithValue,
                shown,
                "the call gives a value that is not a compile-time constant");
        }
        callArguments.push_back(value->data());
    }
    try {
        const data_ptr_t folded = evaluateCallInsideBody(
            node,
            callee,
            callArguments,
            [](const GCT::node_ptr_t &) -> data_ptr_t { return nullptr; },
            frame.bindings,
            0);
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

/// The operands of an operator whose values are static slots of the constants the build holds:
/// the argument view a kernel reads at run time, with the result layout the resolved signature
/// gives. The call has no `with` operands here; a signature that has any is refused before a
/// kernel is asked.
class StaticKernelArgs final : public ArgsView {
  public:
    StaticKernelArgs(std::vector<slot_t> slots, std::vector<Type *> types)
        : slots_(std::move(slots)), types_(std::move(types)) {}
    size_t size() const override { return slots_.size(); }
    slot_t slot(size_t index) const override { return slots_[index]; }
    void setSlot(size_t index, slot_t value) override { slots_[index] = value; }
    camel::core::type::TypeCode code(size_t index) const override { return types_[index]->code(); }
    Type *type(size_t index) const override { return types_[index]; }

  private:
    std::vector<slot_t> slots_;
    std::vector<Type *> types_;
};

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

Builder::FoldedCall Builder::foldConstantCall(
    const GCT::node_ptr_t &call, bool allowComposite,
    const std::function<data_ptr_t(const std::string &)> &dataResolver, bool lexicalScope,
    const std::function<data_ptr_t(const std::string &)> &argumentResolver) {
    FoldedCall result;
    if (call == nullptr || call->type() != GCT::NodeKind::LINK || call->size() == 0) {
        return result;
    }
    result.call = writtenCallName(call);
    // Only a callee that names a declaration is a candidate. A function value, an operator and a
    // name that resolves to several candidates keep the ordinary build, with its own checks.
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
    // Resolve the name cheaply before evaluating anything: a function value, an operator of a
    // module (`println`) or a name with no declaration is not a call this evaluation reads, and
    // its arguments must not be evaluated for nothing.
    const GCT::node_ptr_t &nameNode = head->type() == GCT::NodeKind::TAPP ? head->at(0) : head;
    const std::string name          = nameNode->name();
    const std::string plain         = plainName(name);
    const auto *operatorIdentity    = resolvedOperatorOf(call);
    if (operatorIdentity != nullptr) {
        if (!operatorIdentity->native) {
            return result;
        }
        bool foldable = false;
        for (size_t i = 1; i < call->size() && !foldable; ++i) {
            foldable = holdsCallCandidate(call->at(i));
        }
        if (!foldable) {
            return result;
        }
    } else if (!genericAt(name).has_value()) {
        const auto graphs = graphsAt(name);
        if (!graphs.has_value() || (*graphs)->empty()) {
            // A generic of the prelude or an ambient import is not in the module's own template
            // scope; the name layers are the one order that says where it is declared.
            WhenResult unresolved;
            const std::optional<generic_ref_t> named =
                whenPredicateNamed(name, nameNode, unresolved);
            bool found = named.has_value() && static_cast<bool>(named.value());
            if (!found) {
                if (const auto prelude = preludeEntity(name);
                    prelude.has_value() && !camel::compile::templatesOfEntity(*prelude).empty()) {
                    found = true;
                }
                if (!found && context_ != nullptr) {
                    if (const auto builtins = context_->importModule("")) {
                        if (const auto native = builtins->getNativeEntity(Reference(name));
                            native.has_value() &&
                            !camel::compile::templatesOfEntity(*native).empty()) {
                            found = true;
                        }
                    }
                }
            }
            if (!found && plain != "len") {
                return result;
            }
        }
    }
    // The arguments have to be compile-time constants themselves; this is what a call with a
    // parameter for an argument is refused for. They are written where the call stands, so a name
    // in one is answered by the caller's scope; the body's own free names are the declaring
    // module's top-level constants (`dataResolver`).
    const EvalDataResolver &argumentDataResolver =
        argumentResolver != nullptr ? argumentResolver : dataResolver;
    const auto evalArgument =
        [this, allowComposite, &argumentDataResolver](const GCT::node_ptr_t &expression) {
            return compileTimeExpression(expression, allowComposite, argumentDataResolver);
        };
    std::vector<data_ptr_t> arguments;
    try {
        for (size_t i = 1; i < call->size(); ++i) {
            arguments.push_back(evalArgument(call->at(i)));
        }
        result = evaluateCallAtBuildTime(
            call,
            call->at(0),
            arguments,
            evalArgument,
            typeBindings_,
            0,
            true,
            allowComposite,
            dataResolver,
            lexicalScope);
    } catch (const EvalFailure &failure) {
        // The refusal names the call, not the name inside it: the reason says what stands in
        // the way ("it reads 'n', which is not a compile-time constant").
        result.refusal = FoldRefusal::ArgumentNotConstant;
        result.reason  = failure.why;
        return result;
    }
    return result;
}

node_handle_t Builder::foldStaticCall(const GCT::node_ptr_t &call) {
    if (call == nullptr || call->type() != GCT::NodeKind::LINK || call->size() == 0) {
        return nullptr;
    }
    // Only a call of a declared function is settled here. A function value, an operator of a
    // module and a name with no declaration keep the ordinary build, which decides them: a
    // `static` call through a function value is a specialization (design principles 6.5), and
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
    // declaring module's top-level constants and nothing of the caller's (`foldRunBody` says so,
    // and the top-level constants are asked there, in that module).
    const EvalDataResolver argumentResolver = [this](const std::string &name) -> data_ptr_t {
        if (node_handle_t node = staticValueNodeNamed(name); node != nullptr) {
            if (data_ptr_t data = constantOfNode(node)) {
                return data;
            }
        }
        if (const auto node = nodeAt(name); node.has_value() && !nameIsSsa(name)) {
            if (data_ptr_t data = constantOfNode(*node)) {
                return data;
            }
        }
        return tagTopLevelConstant(name);
    };
    const EvalDataResolver declaringResolver = [this](const std::string &name) -> data_ptr_t {
        return tagTopLevelConstant(name);
    };
    // An argument the build does not know stays code: the known part may still be computed,
    // and the call itself is not a constant this evaluation can settle.
    for (size_t i = 1; i < call->size(); ++i) {
        bool known = false;
        try {
            known = compileTimeExpression(call->at(i), true, argumentResolver) != nullptr;
        } catch (const EvalFailure &) {
            known = false;
        }
        if (!known) {
            return nullptr;
        }
    }
    const FoldedCall folded =
        foldConstantCall(call, true, declaringResolver, true, argumentResolver);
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
        // The effects stay code; `static` does not execute accesses (design principles 6.5). The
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
        // principles 6.5). It is not a step that cannot be done.
        return nullptr;
    case FoldRefusal::ResultNotConstantKind:
    case FoldRefusal::TooDeep:
    case FoldRefusal::NotEvaluable:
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
        // (design principles 6.5).
        reportFoldRefusal(reported, call);
    }
    return nullptr;
}

node_handle_t Builder::foldKnownCallInStaticExpansion(const GCT::node_ptr_t &call, Type *expected) {
    (void)expected;
    // The body of a `static` call is built where the marked call stands, so the values the call
    // bound are values the build knows inside that body. Its pure computations over them are
    // known there too and are computed while the graph is built: the known part of the expansion
    // is what the one evaluator the build has computes (design principles 6.5).
    if (staticExpansionCall() == nullptr || call == nullptr ||
        call->type() != GCT::NodeKind::LINK || call->size() == 0) {
        return nullptr;
    }
    // Only a call of a declaration or of a built-in operator is a computation this evaluation
    // reads. A function value, a name that resolves to several declarations and a value-only name
    // keep the ordinary build.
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
    const GCT::node_ptr_t &nameNode = head->type() == GCT::NodeKind::TAPP ? head->at(0) : head;
    const std::string name          = nameNode->name();
    const auto *operatorIdentity    = resolvedOperatorOf(call);
    if (nodeAt(name).has_value() || staticValueNodeNamed(name) != nullptr) {
        // A local value, a parameter or a `constas` value of that name is what the call calls: a
        // function value the ordinary build resolves the call through, not the declaration the
        // name may also reach.
        return nullptr;
    }
    if (operatorIdentity != nullptr) {
        // The operator the program declared for its own types is code the ordinary build reads.
        if (!operatorIdentity->native) {
            return nullptr;
        }
    } else if (!genericAt(name).has_value()) {
        const auto graphs   = graphsAt(name);
        const bool declared = graphs.has_value() && !(*graphs)->empty();
        if (!declared && !importedEntity(Reference(name)).has_value()) {
            return nullptr;
        }
    }
    // An argument is written in the expanded body, so a name in it is a value the build may know
    // there: a parameter the call bound to a constant, a `let` the build knows, a top-level
    // constant of the module the body was declared in.
    const EvalDataResolver argumentResolver =
        [this](const std::string &argumentName) -> data_ptr_t {
        if (node_handle_t node = staticValueNodeNamed(argumentName); node != nullptr) {
            if (data_ptr_t data = constantOfNode(node)) {
                return data;
            }
        }
        if (const auto node = nodeAt(argumentName); node.has_value() && !nameIsSsa(argumentName)) {
            if (data_ptr_t data = constantOfNode(*node)) {
                return data;
            }
        }
        return tagTopLevelConstant(argumentName);
    };
    std::vector<data_ptr_t> arguments;
    try {
        for (size_t i = 1; i < call->size(); ++i) {
            data_ptr_t argument = compileTimeExpression(call->at(i), true, argumentResolver);
            if (argument == nullptr) {
                // The part the build does not know stays the code that computes it.
                return nullptr;
            }
            arguments.push_back(std::move(argument));
        }
    } catch (const EvalFailure &) {
        return nullptr;
    }
    const auto evalArgument = [this, &argumentResolver](const GCT::node_ptr_t &expression) {
        return compileTimeExpression(expression, true, argumentResolver);
    };
    const EvalDataResolver declaringResolver =
        [this](const std::string &declaredName) -> data_ptr_t {
        return tagTopLevelConstant(declaredName);
    };
    const FoldedCall folded = evaluateCallAtBuildTime(
        call,
        call->at(0),
        arguments,
        evalArgument,
        typeBindings_,
        0,
        true,
        true,
        declaringResolver,
        true);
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
        // expression and the reason (design principles 6.5). A computation inside a branch arm or
        // a loop body is left as code, as the one evaluator reads only the arm it takes: what the
        // build cannot tell is taken stays the run-time step it was written as.
        if (armStack_.empty()) {
            FoldedCall reported      = folded;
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
    // An argument the build does not know, an effect the call keeps, a value that is not a
    // constant kind, a callee the evaluation does not read: the code stays the code it was.
    return nullptr;
}

bool Builder::refuseFold(FoldedCall &result, FoldRefusal refusal, std::string reason) {
    result.refusal = refusal;
    result.reason  = std::move(reason);
    return false;
}

Builder::FoldedCall Builder::evaluateCallAtBuildTime(
    const GCT::node_ptr_t &call, GCT::node_ptr_t callee, const std::vector<data_ptr_t> &arguments,
    const std::function<data_ptr_t(const GCT::node_ptr_t &)> &evalArgument,
    const type_bindings_t &vars, size_t depth, bool buildFirst, bool allowComposite,
    const std::function<data_ptr_t(const std::string &)> &dataResolver, bool lexicalScope) {
    FoldedCall result;
    result.call = writtenCallName(call);
    if (depth >= kMaxFoldedCallDepth) {
        refuseFold(
            result,
            FoldRefusal::TooDeep,
            "the call nests more than " + std::to_string(kMaxFoldedCallDepth) +
                " calls deep; a recursion that has no base case for these constants has no value "
                "at build time");
        return result;
    }
    FoldRequest request;
    request.arguments      = &arguments;
    request.vars           = &vars;
    request.depth          = depth;
    request.buildFirst     = buildFirst;
    request.allowComposite = allowComposite;
    request.dataResolver   = &dataResolver;
    request.lexicalScope   = lexicalScope;
    request.identity       = resolvedOperatorOf(call);
    if (!foldNameCallee(callee, evalArgument, request, result)) {
        return result;
    }
    result.call = request.name;
    if (foldBuiltinOperator(request, result)) {
        return result;
    }

    FoldTarget target;
    auto templateFound = genericAt(request.name);
    // A generic predicate a body calls with its type arguments (`is_integer::<T>()`) is found the
    // way a condition finds one: among the module's own names, then what its imports bring by name
    // or through a prefix or an alias, then the prelude. The scope above holds only the first.
    if (!(templateFound.has_value() && static_cast<bool>(templateFound.value())) &&
        request.callee != nullptr) {
        // The one name walk is asked first, so a plain declaration or import above the prelude
        // still hides a generic of the same name. It is asked for every generic form the name
        // carries: a call folded into a value chooses among them (`map` has three), while a
        // condition's predicate is one. A plain name (no type application) reaches here too: an
        // inferred generic is written without `::<...>`.
        WhenResult unresolved;
        bool held                = false;
        const GCT::node_ptr_t at = request.typeApplied ? request.callee->at(0) : request.callee;
        if (const auto named = whenPredicateNamed(request.name, at, unresolved, true, &held);
            named.has_value() && static_cast<bool>(*named)) {
            templateFound = *named;
        } else if (!held) {
            // No layer above the prelude holds the name: its exports and the built-in module's
            // native generics are the last ones to try, all of their templates together.
            std::vector<generic_template_ptr_t> templates;
            const auto gather = [this, &templates](const camel::core::module::entity &entity) {
                for (const generic_template_ptr_t &tmpl : girTemplatesOfEntity(entity)) {
                    if (tmpl != nullptr && std::ranges::find(templates, tmpl) == templates.end()) {
                        templates.push_back(tmpl);
                    }
                }
            };
            if (const auto prelude = preludeEntity(request.name); prelude.has_value()) {
                gather(*prelude);
            }
            if (context_ != nullptr) {
                if (const auto builtins = context_->importModule("")) {
                    if (const auto native = builtins->getNativeEntity(Reference(request.name));
                        native.has_value()) {
                        gather(*native);
                    }
                }
            }
            if (!templates.empty()) {
                templateFound = generic_ref_t(std::make_shared<GenericGroup>(templates));
            }
        }
    }
    const bool generic = templateFound.has_value() && static_cast<bool>(templateFound.value());
    if (generic ? !foldTargetOfGeneric(templateFound.value(), request, target, result)
                : !foldTargetOfFunction(request, target, result)) {
        // The array length is a rule of the built-in operator group (`std:struct/len_arr`), not a
        // function with a body or a generic template: the target is the rule of the group the
        // ordinary call would choose, and only an array value whose shape is concrete is read.
        if (request.name == "len" && request.withArguments.empty() &&
            request.arguments != nullptr && request.arguments->size() == 1 && module_ != nullptr &&
            !nodeAt("len").has_value() && staticValueNodeNamed("len") == nullptr &&
            !module_->hasImportedRef("len", ImportLayer::Named)) {
            const auto prelude = preludeEntity("len");
            const auto set =
                prelude.has_value() ? builtinLayerNamed("len", *prelude) : std::nullopt;
            bool arrayLengthRule = false;
            if (set.has_value() && set->ops != nullptr) {
                for (const auto &[operatorUri, resolver] : set->ops->resolvers()) {
                    if (operatorUri == camel::core::uri::StructLenArr && resolver != nullptr) {
                        arrayLengthRule = true;
                        break;
                    }
                }
            }
            const data_ptr_t &argument = (*request.arguments)[0];
            if (arrayLengthRule && argument != nullptr) {
                const auto array = std::dynamic_pointer_cast<ArrayData>(argument);
                if (array != nullptr && array->resolved() && !array->isRankZero()) {
                    const auto *arrayType = asArrayType(array->type());
                    if (arrayType != nullptr && !arrayType->anyRank() &&
                        !arrayType->extents().empty()) {
                        const ExtentForm &first = arrayType->extents()[0];
                        int64_t length          = 0;
                        bool known              = true;
                        if (first.isConstant()) {
                            length = first.constant();
                        } else if (arrayType->rank() == 1) {
                            length = static_cast<int64_t>(array->raw().size());
                        } else {
                            known = false;
                        }
                        if (known) {
                            result.data    = std::make_shared<PrimaryData<int64_t>>(length);
                            result.refusal = FoldRefusal::None;
                            result.reason.clear();
                            return result;
                        }
                    }
                }
            }
        }
        return result;
    }
    if (foldKnownRangeRead(target, request, result)) {
        return result;
    }
    if (!foldCheckPurity(*target.signature, result)) {
        return result;
    }
    const FunctionType &signature = *target.signature;
    std::unordered_map<std::string, data_ptr_t> withValues;
    for (size_t i = 0; i < signature.withTypesCount() && i < request.withArguments.size(); ++i) {
        withValues[std::string(signature.argNameAt(i))] = request.withArguments[i];
    }
    if (!foldCheckCondition(target, withValues, result) ||
        !foldCheckResultType(target, result, request.allowComposite)) {
        return result;
    }
    if (foldKnownNativeRead(target, request, result)) {
        return result;
    }
    foldRunBody(target, request, result);
    return result;
}

bool Builder::foldNameCallee(
    GCT::node_ptr_t callee, const std::function<data_ptr_t(const GCT::node_ptr_t &)> &evalArgument,
    FoldRequest &request, FoldedCall &result) {
    // A `with` application gives its own arguments in front of the call.
    while (callee != nullptr && callee->type() == GCT::NodeKind::WITH) {
        for (size_t i = 1; i < callee->size(); ++i) {
            request.withArguments.push_back(evalArgument(callee->at(i)));
        }
        callee = callee->at(0);
    }
    request.typeApplied = callee != nullptr && callee->type() == GCT::NodeKind::TAPP;
    if (callee == nullptr || (callee->type() != GCT::NodeKind::DREF && !request.typeApplied)) {
        return refuseFold(
            result,
            FoldRefusal::NotAProgramCall,
            "the callee is an expression, not a name the compiler knows");
    }
    const GCT::node_ptr_t &nameNode = request.typeApplied ? callee->at(0) : callee;
    if (nameNode == nullptr || nameNode->type() != GCT::NodeKind::DREF) {
        return refuseFold(result, FoldRefusal::NotAProgramCall, "the callee names no function");
    }
    request.callee = callee;
    request.name   = nameNode->name();
    return true;
}

bool Builder::foldBuiltinOperator(const FoldRequest &request, FoldedCall &result) {
    // An operator over constants is the one the resolved rule names, computed by its runtime
    // kernel. A use that selected a program operator has no kernel to call here.
    const GCT::TypedTree::ResolvedOperator *identity = request.identity;
    if (identity == nullptr || !identity->native) {
        return false;
    }
    try {
        result.data = invokeOperatorKernel(*identity, *request.arguments);
    } catch (const EvalFailure &failure) {
        refuseFold(result, FoldRefusal::NotEvaluable, failure.why);
        return true;
    }
    if (result.data == nullptr || result.data->type() == nullptr ||
        !isConstantKind(result.data->type())) {
        refuseFold(
            result,
            FoldRefusal::ResultNotConstantKind,
            "its value is not a kind a compile-time constant has");
        return true;
    }
    result.refusal = FoldRefusal::None;
    return true;
}

data_ptr_t Builder::invokeOperatorKernel(
    const GCT::TypedTree::ResolvedOperator &identity, const std::vector<data_ptr_t> &arguments) {
    const auto refuse = [](std::string why) -> void {
        throw EvalFailure{EvalProblem::Construct, {}, std::move(why)};
    };
    if (!identity.native) {
        refuse("its operator is not a native operator");
    }
    if (identity.uri.empty() || identity.oper == camel::core::kNoOper) {
        refuse("its operator has no resolved kernel identity");
    }
    if (context_ == nullptr) {
        refuse("the build has no runtime context for its operator kernel");
    }
    const FunctionType *signature = identity.funcType;
    if (signature == nullptr || !signature->hasExitType()) {
        refuse("its operator has no resolved result type");
    }
    if (signature->withTypesCount() != 0) {
        refuse("its operator takes `with` values, which a constant operator call does not have");
    }
    if (signature->normTypesCount() != arguments.size()) {
        refuse("its operator does not take the arguments the call gives");
    }
    Type *resultType = signature->exitType();
    if (resultType == nullptr) {
        refuse("its operator has no resolved result type");
    }
    if (camel::core::OperatorTable::instance().effectOf(identity.oper) !=
        camel::core::sem::Effect::Pure) {
        refuse("its operator is not declared pure, so the build does not compute it");
    }
    const auto kernel = context_->execMgr().find(identity.uri);
    if (!kernel.has_value() || *kernel == nullptr) {
        refuse("its operator has no runtime kernel");
    }

    std::vector<slot_t> slots;
    std::vector<Type *> types;
    slots.reserve(arguments.size());
    types.reserve(arguments.size());
    // The static slots may name objects in the runtime space; root each while the kernel and the
    // result conversion can collect. The kernel's output follows the same rule before it is read.
    std::deque<camel::core::mm::RootHandle> rootedArguments;
    for (const data_ptr_t &argument : arguments) {
        if (argument == nullptr || argument->type() == nullptr) {
            refuse("one of its arguments is not a constant value");
        }
        Type *argumentType = argument->type();
        if (!argumentType->isPrimitive() && !argumentType->isGCTraced()) {
            refuse("one of its arguments is not a value the runtime kernel can read");
        }
        const slot_t slot =
            DraftGraphBuilder::makeStaticSlot(argument, camel::core::mm::autoSpace());
        slots.push_back(slot);
        types.push_back(argumentType);
        if (argumentType->isGCTraced() && slot != NullSlot) {
            auto *object = camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(slot);
            if (object != nullptr) {
                rootedArguments.emplace_back(
                    camel::core::mm::autoSpace(),
                    object,
                    argumentType,
                    "const_eval.operator.argument");
            }
        }
    }

    StaticKernelArgs with({}, {});
    StaticKernelArgs norm(std::move(slots), std::move(types));
    with.setResultType(resultType);
    norm.setResultType(resultType);
    setCallOperator(with, norm, identity.oper);

    slot_t result = NullSlot;
    try {
        result = (*kernel)(with, norm, *context_);
    } catch (const RuntimeFault &fault) {
        throw EvalFailure{
            EvalProblem::Construct,
            {},
            camel::core::error::runtimeDiagMessage(fault.diag(), fault.formatArgs())};
    } catch (const std::exception &failure) {
        throw EvalFailure{
            EvalProblem::Construct,
            {},
            "the operator's runtime kernel raised an error: " + std::string(failure.what())};
    } catch (...) {
        throw EvalFailure{
            EvalProblem::Construct,
            {},
            "the operator's runtime kernel raised an error"};
    }

    std::unique_ptr<camel::core::mm::RootHandle> rootedResult;
    if (resultType->isGCTraced() && result != NullSlot) {
        auto *object = camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(result);
        if (object != nullptr) {
            rootedResult = std::make_unique<camel::core::mm::RootHandle>(
                camel::core::mm::autoSpace(),
                object,
                resultType,
                "const_eval.operator.result");
            result = camel::core::rtdata::toSlot(rootedResult->get());
        }
    }
    data_ptr_t data = dataOfConstantSlot(result, resultType);
    if (data == nullptr) {
        throw EvalFailure{
            EvalProblem::ResultNotConstantKind,
            {},
            "the operator's result is not a kind a compile-time constant can hold"};
    }
    if (identity.negated) {
        if (resultType->code() != TypeCode::Bool) {
            throw EvalFailure{
                EvalProblem::Construct,
                {},
                "a negated operator's result is not a bool"};
        }
        bool value = false;
        if (!asBool(data, value)) {
            throw EvalFailure{
                EvalProblem::Construct,
                {},
                "a negated operator's result is not a bool"};
        }
        data = makeBool(!value);
    }
    return data;
}

std::function<data_ptr_t(const GCT::TypedTree::ResolvedOperator &, const std::vector<data_ptr_t> &)>
Builder::operatorKernelInvoker() {
    return [this](
               const GCT::TypedTree::ResolvedOperator &identity,
               const std::vector<data_ptr_t> &arguments) {
        return invokeOperatorKernel(identity, arguments);
    };
}

std::optional<Builder::FoldTarget> Builder::bindFoldTemplate(
    const generic_template_ptr_t &tmpl, const FoldRequest &request, bool checkTypes,
    std::string &why) {
    const std::vector<std::string> parameters = typeParameterNames(tmpl);
    FoldTarget target;
    target.bindings = tmpl->outerBindings;
    if (tmpl->funcType == nullptr || tmpl->funcType->hasRest()) {
        why = "its declaration has no fixed parameter list";
        return std::nullopt;
    }
    const std::vector<data_ptr_t> &arguments = *request.arguments;
    if (request.typeApplied) {
        if (request.callee->size() - 1 != parameters.size()) {
            why = "its type arguments do not match its type parameters";
            return std::nullopt;
        }
        for (size_t i = 0; i < parameters.size(); ++i) {
            Type *type = substituteTypeVars(request.callee->at(i + 1)->dataType(), *request.vars);
            if (type == nullptr || type->code() == TypeCode::TypeVar || containsTypeVar(type)) {
                why = "a type argument is not concrete in this body";
                return std::nullopt;
            }
            target.bindings.emplace_back(parameters[i], type);
        }
    } else {
        if (tmpl->funcType->withTypesCount() != request.withArguments.size() ||
            tmpl->funcType->normTypesCount() != arguments.size()) {
            why = "the call does not give its parameters";
            return std::nullopt;
        }
        // The type parameters are read from the arguments' types.
        const auto readFrom = [&](Type *declared, const data_ptr_t &argument) {
            if (argument == nullptr) {
                return false;
            }
            if (checkTypes) {
                return argumentFits(declared, argument->type(), target.bindings);
            }
            Type *pattern = substituteTypeVars(declared, target.bindings);
            return pattern != nullptr && unifyTypeVars(pattern, argument->type(), target.bindings);
        };
        for (size_t i = 0; i < request.withArguments.size(); ++i) {
            if (!readFrom(tmpl->funcType->withTypeAt(i), request.withArguments[i])) {
                why = "its type parameters cannot be read from this call";
                return std::nullopt;
            }
        }
        for (size_t i = 0; i < arguments.size(); ++i) {
            if (!readFrom(tmpl->funcType->normTypeAt(i), arguments[i])) {
                why = "its type parameters cannot be read from this call";
                return std::nullopt;
            }
        }
    }
    for (const std::string &parameter : parameters) {
        if (findTypeBinding(target.bindings, parameter) == nullptr) {
            why = "its type parameters cannot be read from this call";
            return std::nullopt;
        }
    }
    target.func      = tmpl->func;
    target.declaring = tmpl;
    target.signature = instantiateFunctionType(tmpl->funcType, target.bindings);
    if (target.signature->withTypesCount() != request.withArguments.size() ||
        target.signature->normTypesCount() != arguments.size()) {
        why = "the call does not give its parameters";
        return std::nullopt;
    }
    const std::string bodyKey = instanceKeyOf(tmpl, target.bindings, nullptr);
    if (const GCT::node_ptr_t checked =
            typedInstanceFunction(tmpl, target.signature, target.bindings, bodyKey, nullptr);
        checked != nullptr) {
        target.func = checked;
    }
    return target;
}

bool Builder::foldTargetOfGeneric(
    const generic_ref_t &named, const FoldRequest &request, FoldTarget &target,
    FoldedCall &result) {
    // A name with several declarations is chosen the way a call chooses: by the type arguments
    // it gives and by the arguments it passes, and when two fit, the call is not one this
    // evaluation reads (the ordinary build reports the ambiguity), never "the first".
    const GenericGroup &group = *named.group();
    std::vector<FoldTarget> fits;
    std::string firstWhy;
    for (const generic_template_ptr_t &candidate : group) {
        std::string why;
        if (auto bound = bindFoldTemplate(candidate, request, group.size() > 1, why)) {
            fits.push_back(std::move(*bound));
        } else if (firstWhy.empty()) {
            firstWhy = why;
        }
    }
    if (fits.empty()) {
        return refuseFold(
            result,
            FoldRefusal::NotAProgramCall,
            group.size() == 1 ? firstWhy
                              : "no declaration of that name fits this call (" + firstWhy + ")");
    }
    if (fits.size() > 1) {
        return refuseFold(
            result,
            FoldRefusal::NotAProgramCall,
            "several declarations of that name fit this call");
    }
    target = std::move(fits.front());
    return buildFoldInstance(target, request, result);
}

bool Builder::buildFoldInstance(
    const FoldTarget &target, const FoldRequest &request, FoldedCall &result) {
    // A native read has no body to build or walk: its value is computed from the value it is
    // given. Another body-less declaration is not a call this evaluation reads.
    if (target.func != nullptr && target.func->nativeDeclaration()) {
        if (!isKnownNativeRead(target.func)) {
            return refuseFold(
                result,
                FoldRefusal::NotAProgramCall,
                "it is a body-less declaration");
        }
        return true;
    }
    // Build the instance before reading its body: where a call becomes a constant, the instance
    // is still a graph of the program and its body keeps its own diagnostics. A `constas`
    // parameter is left to the ordinary build (the instance key carries the constant's extent,
    // which is not known here).
    bool hasConstas = false;
    for (size_t i = 0; i < target.signature->normTypesCount(); ++i) {
        hasConstas = hasConstas || target.signature->normIsConstasAt(i);
    }
    if (!request.buildFirst || hasConstas) {
        return true;
    }
    const size_t errorsBefore = diags_->count(camel::core::error::Severity::Error);
    try {
        (void)instantiateGeneric(target.declaring, target.bindings, {}, {}, request.callee);
    } catch (const BuildAbortException &) {
        throw; // a diagnostic has been committed: the whole build stops
    } catch (Diagnostic &diagnostic) {
        diags_->add(std::move(diagnostic));
        return refuseFold(result, FoldRefusal::NotAProgramCall, "its instance does not build");
    }
    if (diags_->count(camel::core::error::Severity::Error) > errorsBefore) {
        // The instance reported its own errors: it is not folded as if it were sound.
        return refuseFold(result, FoldRefusal::NotAProgramCall, "its instance does not build");
    }
    return true;
}

bool Builder::foldTargetOfFunction(
    const FoldRequest &request, FoldTarget &target, FoldedCall &result) {
    if (request.typeApplied) {
        return refuseFold(
            result,
            FoldRefusal::NotAProgramCall,
            "the name is not a generic declaration");
    }
    // A name of this module or one of its imports: a tag argument may call a function a library
    // exports (`#where(tiles::gpu(0))`), and the imported graph is the same function the
    // imported name denotes. The module's own declaration still hides an imported one of the
    // same name.
    compile_graph_ptr_t graph;
    bool found = false;
    if (const auto graphs = graphsAt(request.name); graphs.has_value()) {
        if ((*graphs)->size() != 1) {
            return refuseFold(
                result,
                FoldRefusal::NotAProgramCall,
                "more than one declaration of that name can be called here");
        }
        graph = (*graphs)->front();
        found = true;
    } else if (auto imported = importedEntity(Reference(request.name)); imported.has_value()) {
        using camel::core::module::detail::EntityAccess;
        if (EntityAccess::isGraphSet(*imported)) {
            const auto set = asCompileGraphSet(EntityAccess::graphSet(*imported));
            if (set != nullptr && set->size() == 1) {
                graph = set->front();
                found = true;
            } else if (set != nullptr && set->size() > 1) {
                return refuseFold(
                    result,
                    FoldRefusal::NotAProgramCall,
                    "more than one declaration of that name can be called here");
            }
        } else if (EntityAccess::isDecoratedGraph(*imported)) {
            return refuseFold(
                result,
                FoldRefusal::NotAProgramCall,
                "it is decorated, and a decoration is code the call runs");
        }
    } else if (const auto prelude = preludeEntity(request.name); prelude.has_value()) {
        // A prelude function the module does not declare or import itself: its exports are
        // ambient names, the last layer of the one name order (`preludeEntity`). A native
        // reader such as `range` has no graph of its own: its declaration is kept with the
        // module's native declarations, and the signature is the one it was written with.
        using camel::core::module::detail::EntityAccess;
        if (EntityAccess::isGraphSet(*prelude)) {
            const auto set = asCompileGraphSet(EntityAccess::graphSet(*prelude));
            if (set != nullptr && set->size() == 1) {
                graph = set->front();
                found = true;
            } else if (set != nullptr && set->size() > 1) {
                return refuseFold(
                    result,
                    FoldRefusal::NotAProgramCall,
                    "more than one declaration of that name can be called here");
            }
        } else if (EntityAccess::isDecoratedGraph(*prelude)) {
            return refuseFold(
                result,
                FoldRefusal::NotAProgramCall,
                "it is decorated, and a decoration is code the call runs");
        }
        if (!found && context_ != nullptr && context_->preludeModule() != nullptr) {
            const auto unit = program_->units_.find(context_->preludeModule().get());
            if (unit != program_->units_.end() && unit->second != nullptr) {
                const auto native    = unit->second->nativeOperatorDeclarations.find(request.name);
                const auto signature = unit->second->nativeOperatorSignatures.find(request.name);
                if (native != unit->second->nativeOperatorDeclarations.end() &&
                    native->second != nullptr &&
                    signature != unit->second->nativeOperatorSignatures.end() &&
                    signature->second != nullptr && signature->second->hasExitType() &&
                    isKnownNativeRead(native->second) &&
                    signature->second->withTypesCount() == request.withArguments.size() &&
                    signature->second->normTypesCount() == request.arguments->size()) {
                    target.func          = native->second;
                    target.signature     = signature->second;
                    target.declaringUnit = unit->second.get();
                    return true;
                }
            }
        }
    } else if (decoratedGraphAt(request.name).has_value()) {
        return refuseFold(
            result,
            FoldRefusal::NotAProgramCall,
            "it is decorated, and a decoration is code the call runs");
    }
    // A native function whose group joins the built-in module is not an exported value name of
    // the prelude (`operatorOnlyNames`), so the prelude row above does not hold it and a name
    // lookup says nothing is declared. The declaration is still the one the operator table names:
    // the call form identifies the operator, and the prelude's native declaration with that
    // identity is the kernel this evaluation reads. This is how `range` is reached where it is
    // called, not by asking whether a name exists somewhere.
    if (!found && context_ != nullptr && context_->preludeModule() != nullptr) {
        const size_t normCount = request.arguments != nullptr ? request.arguments->size() : 0;
        std::optional<std::string> identity =
            camel::core::OperatorTable::instance().uriOfCallForm(request.name, normCount);
        if (!identity.has_value()) {
            const std::string plain = plainName(request.name);
            if (plain != request.name) {
                identity = camel::core::OperatorTable::instance().uriOfCallForm(plain, normCount);
            }
        }
        if (identity.has_value()) {
            const auto unit = program_->units_.find(context_->preludeModule().get());
            if (unit != program_->units_.end() && unit->second != nullptr) {
                for (const auto &[declaredName, declaration] :
                     unit->second->nativeOperatorDeclarations) {
                    if (declaration == nullptr || !isKnownNativeRead(declaration)) {
                        continue;
                    }
                    const std::optional<std::string> declaredIdentity =
                        nativeOperatorUri(declaration);
                    if (!declaredIdentity.has_value() || *declaredIdentity != *identity) {
                        continue;
                    }
                    const auto signature =
                        unit->second->nativeOperatorSignatures.find(declaredName);
                    if (signature == unit->second->nativeOperatorSignatures.end() ||
                        signature->second == nullptr || !signature->second->hasExitType() ||
                        signature->second->withTypesCount() != request.withArguments.size() ||
                        signature->second->normTypesCount() != normCount) {
                        continue;
                    }
                    target.func          = declaration;
                    target.signature     = signature->second;
                    target.declaringUnit = unit->second.get();
                    return true;
                }
            }
        }
    }
    if (!found) {
        return refuseFold(
            result,
            FoldRefusal::NotAProgramCall,
            "no function of that name is declared here");
    }
    if (decoratedOf_.contains(graph.get())) {
        return refuseFold(
            result,
            FoldRefusal::NotAProgramCall,
            "it is decorated, and a decoration is code the call runs");
    }
    const auto declaration = program_->topLevelFunctions_.find(graph.get());
    if (declaration == program_->topLevelFunctions_.end() || declaration->second == nullptr) {
        return refuseFold(
            result,
            FoldRefusal::NotAProgramCall,
            "it has no body this evaluation can read");
    }
    target.func = declaration->second->gct;
    if (target.func == nullptr ||
        (target.func->nativeDeclaration() && !isKnownNativeRead(target.func)) ||
        (!target.func->nativeDeclaration() && target.func->size() < 2)) {
        return refuseFold(result, FoldRefusal::NotAProgramCall, "it is a body-less declaration");
    }
    target.signature = graph->funcType();
    if (target.signature == nullptr || !target.signature->hasExitType()) {
        return refuseFold(
            result,
            FoldRefusal::NotAProgramCall,
            "its signature has no result type yet");
    }
    if (target.signature->withTypesCount() != request.withArguments.size() ||
        target.signature->normTypesCount() != request.arguments->size()) {
        return refuseFold(
            result,
            FoldRefusal::NotAProgramCall,
            "the call does not give its parameters");
    }
    target.declaringUnit = unitOfFunction(graph);
    if (target.func->nativeDeclaration()) {
        return true;
    }
    if (!request.buildFirst) {
        return true;
    }
    // The body is built before it is read: a call that becomes a constant still leaves the
    // graph of the function it calls, and a body that does not build keeps its own diagnostics
    // instead of disappearing into a folded value -- and is not folded as if it were sound.
    if (brokenBodies_.contains(graph.get())) {
        return refuseFold(result, FoldRefusal::NotAProgramCall, "its body does not build");
    }
    const size_t errorsBefore = diags_->count(camel::core::error::Severity::Error);
    ensureFunctionBuilt(graph);
    if (diags_->count(camel::core::error::Severity::Error) > errorsBefore ||
        declaration->second->state == BuildState::Failed) {
        brokenBodies_.insert(graph.get());
        return refuseFold(result, FoldRefusal::NotAProgramCall, "its body does not build");
    }
    return true;
}

bool Builder::foldCheckPurity(const FunctionType &signature, FoldedCall &result) {
    // Purity: a `sync` function, a `var` parameter and a declared resource use are effects. A
    // declaration that says nothing (the default) is evaluated, and the evaluation refuses the
    // effectful constructs it meets (`println`, a `var`), so a body whose effects come from an
    // untaken branch is folded and one whose effects are on the path is not.
    const size_t withCount = signature.withTypesCount();
    for (size_t i = 0; i < withCount; ++i) {
        if (signature.withIsVarAt(i)) {
            return refuseFold(
                result,
                FoldRefusal::HasEffects,
                "its 'with' parameter '" + std::string(signature.argNameAt(i)) + "' is a 'var'");
        }
    }
    for (size_t i = 0; i < signature.normTypesCount(); ++i) {
        if (signature.normIsVarAt(i)) {
            return refuseFold(
                result,
                FoldRefusal::HasEffects,
                "its parameter '" + std::string(signature.argNameAt(withCount + i)) +
                    "' is a 'var'");
        }
    }
    const auto &resources = signature.resources();
    if (resources.mode == camel::core::sem::ResourceSignature::Mode::Concrete &&
        !resources.pure()) {
        std::vector<std::string_view> names;
        names.reserve(signature.argNamesCount());
        for (size_t i = 0; i < signature.argNamesCount(); ++i) {
            names.push_back(signature.argNameAt(i));
        }
        camel::core::sem::SignatureText text;
        text.argNames = names;
        return refuseFold(
            result,
            FoldRefusal::HasEffects,
            "it declares effects: " + camel::core::sem::toString(resources, text));
    }
    return true;
}

bool Builder::foldCheckCondition(
    const FoldTarget &target, const std::unordered_map<std::string, data_ptr_t> &withValues,
    FoldedCall &result) {
    if (target.func == nullptr) {
        return true;
    }
    const auto *when = GCT::Tree::of(target.func)->whenOf(target.func);
    if (when == nullptr) {
        return true;
    }
    // The condition is the declaration's: its names are read in the module that wrote it, not in
    // the module that calls it.
    const WhenResult condition = evaluateWhenCondition(
        when->condition,
        target.signature,
        target.bindings,
        withValues,
        target.declaring,
        target.declaringUnit);
    if (condition.holds()) {
        return true;
    }
    std::string reason = "the declaration's 'when' condition is not shown to hold here";
    if (!condition.detail.empty()) {
        reason += ": " + condition.detail;
    }
    return refuseFold(result, FoldRefusal::NotAProgramCall, std::move(reason));
}

bool Builder::foldCheckResultType(
    const FoldTarget &target, FoldedCall &result, bool allowComposite) {
    if (!target.signature->hasExitType() || target.signature->exitType() == nullptr) {
        return refuseFold(result, FoldRefusal::ResultNotConstantKind, "it has no result type");
    }
    Type *resultType = substituteTypeVars(target.signature->exitType(), target.bindings);
    if (resultType == nullptr ||
        !isConstantKind(resultType) && !(allowComposite && isCompositeConstantKind(resultType))) {
        return refuseFold(
            result,
            FoldRefusal::ResultNotConstantKind,
            "its result type is '" +
                (resultType != nullptr ? resultType->toString() : std::string("unknown")) +
                "', not a number, a bool or a string, or an array of them");
    }
    return true;
}

bool Builder::isKnownNativeRead(const GCT::node_ptr_t &func) {
    // A graph's body-less function is a FUNC node, while a native operator declaration kept in
    // `nativeOperatorDeclarations` is the DECL node the module was built from: both carry the
    // same `nativeDeclaration` mark and `from` identity, and this test is about that identity.
    if (func == nullptr || !func->nativeDeclaration()) {
        return false;
    }
    const std::optional<std::string> operatorUri = nativeOperatorUri(func);
    return operatorUri.has_value() && (*operatorUri == camel::core::uri::StructLenArr ||
                                       *operatorUri == camel::core::uri::StructRange ||
                                       *operatorUri == camel::core::uri::ToRange);
}

bool Builder::foldKnownRangeRead(
    const FoldTarget &target, const FoldRequest &request, FoldedCall &result) {
    if (target.func == nullptr || !target.func->nativeDeclaration()) {
        return false;
    }
    const std::optional<std::string> operatorUri = nativeOperatorUri(target.func);
    if (!operatorUri.has_value() || (*operatorUri != camel::core::uri::StructRange &&
                                     *operatorUri != camel::core::uri::ToRange)) {
        return false;
    }
    if (request.arguments == nullptr || request.arguments->size() != 3) {
        refuseFold(
            result,
            FoldRefusal::NotEvaluable,
            "a range value is made of a start, a stop and a step");
        return true;
    }
    int64_t values[3] = {0, 0, 0};
    for (size_t i = 0; i < 3; ++i) {
        const data_ptr_t &argument                  = (*request.arguments)[i];
        const std::optional<literal::Value> literal = literalOf(argument);
        const std::optional<int64_t> integer =
            literal.has_value() ? literal->asInt64() : std::nullopt;
        if (!integer.has_value()) {
            refuseFold(
                result,
                FoldRefusal::ArgumentNotConstant,
                "its start, stop and step must be integer constants");
            return true;
        }
        values[i] = *integer;
    }
    if (values[2] == 0) {
        refuseFold(
            result,
            FoldRefusal::NotEvaluable,
            "its step is 0; a range needs a step that moves");
        return true;
    }
    StructType *rangeType = nullptr;
    if (target.signature != nullptr && target.signature->hasExitType()) {
        Type *resultType = target.signature->exitType();
        if (resultType != nullptr && resultType->code() == TypeCode::Struct) {
            rangeType = tt::as_ptr<StructType>(resultType);
        }
    }
    if (rangeType == nullptr || rangeType->size() != 3) {
        refuseFold(
            result,
            FoldRefusal::NotEvaluable,
            "its result is not the Range record with three fields");
        return true;
    }
    StructDataFactory factory;
    factory.add(
        std::string(rangeType->fieldName(0)),
        std::make_shared<PrimaryData<int64_t>>(values[0]));
    factory.add(
        std::string(rangeType->fieldName(1)),
        std::make_shared<PrimaryData<int64_t>>(values[1]));
    factory.add(
        std::string(rangeType->fieldName(2)),
        std::make_shared<PrimaryData<int64_t>>(values[2]));
    const std::shared_ptr<StructData> range = factory.buildAs(rangeType);
    if (range == nullptr) {
        refuseFold(result, FoldRefusal::NotEvaluable, "its range value does not build");
        return true;
    }
    result.data    = range;
    result.refusal = FoldRefusal::None;
    result.reason.clear();
    return true;
}

bool Builder::foldKnownNativeRead(
    const FoldTarget &target, const FoldRequest &request, FoldedCall &result) {
    if (!isKnownNativeRead(target.func)) {
        return false;
    }
    // The length of an array: the first dimension the value and its type state. A length of a
    // value whose shape is not concrete is not a value the build can hand a compiled step.
    if (request.arguments == nullptr || request.arguments->size() != 1 ||
        (*request.arguments)[0] == nullptr) {
        refuseFold(result, FoldRefusal::NotEvaluable, "its length needs one array value");
        return true;
    }
    const auto array = std::dynamic_pointer_cast<ArrayData>((*request.arguments)[0]);
    if (array == nullptr || array->type() == nullptr || array->type()->code() != TypeCode::Array) {
        refuseFold(
            result,
            FoldRefusal::NotEvaluable,
            "its length is asked of a value that is not an array");
        return true;
    }
    if (!array->resolved() || array->isRankZero()) {
        refuseFold(
            result,
            FoldRefusal::ArgumentNotConstant,
            "its value is not a resolved array with a concrete shape");
        return true;
    }
    const auto *arrayType = asArrayType(array->type());
    if (arrayType == nullptr || arrayType->anyRank() || arrayType->extents().empty()) {
        refuseFold(
            result,
            FoldRefusal::ArgumentNotConstant,
            "its array has no length the build can read");
        return true;
    }
    int64_t length          = 0;
    const ExtentForm &first = arrayType->extents()[0];
    if (first.isConstant()) {
        length = first.constant();
    } else if (arrayType->rank() == 1) {
        length = static_cast<int64_t>(array->raw().size());
    } else {
        refuseFold(
            result,
            FoldRefusal::ArgumentNotConstant,
            "its array has no length the build can read");
        return true;
    }
    result.data    = std::make_shared<PrimaryData<int64_t>>(length);
    result.refusal = FoldRefusal::None;
    return true;
}

bool Builder::isKnownMapClosure(const FoldTarget &target, const FoldRequest &request) {
    if (target.func == nullptr || target.declaring == nullptr || target.signature == nullptr ||
        target.signature->withTypesCount() != 1 || target.signature->normTypesCount() != 1 ||
        request.withArguments.size() != 1 || request.arguments == nullptr ||
        request.arguments->size() != 1 || !target.signature->hasExitType() ||
        target.signature->exitType() == nullptr ||
        target.signature->exitType()->code() != TypeCode::Array) {
        return false;
    }
    if (std::dynamic_pointer_cast<ClosureData>(request.withArguments[0]) == nullptr) {
        return false;
    }
    // The map templates are prelude declarations. Asking the current name row would ask where
    // the call is being read, and a condition or a declaration built in the prelude itself has
    // no prelude row (the prelude is not its own import): the declaration's own identity says it
    // is the prelude's `map` wherever the evaluation stands.
    if (context_ == nullptr || context_->preludeModule() == nullptr ||
        target.declaring->module.get() != context_->preludeModule().get() ||
        target.declaring->name != "map") {
        return false;
    }
    Type *receiver = target.signature->normTypeAt(0);
    return receiver != nullptr &&
           (receiver->code() == TypeCode::Array || receiver->code() == TypeCode::Struct);
}

data_ptr_t Builder::evaluateMapClosure(const FoldTarget &target, const FoldRequest &request) {
    const auto closure        = std::dynamic_pointer_cast<ClosureData>(request.withArguments[0]);
    const data_ptr_t receiver = (*request.arguments)[0];
    Type *exitType = target.signature->hasExitType() ? target.signature->exitType() : nullptr;
    exitType       = substituteTypeVars(exitType, target.bindings);
    const ArrayType *resultType = exitType != nullptr ? asArrayType(exitType) : nullptr;
    Type *elementType           = resultType != nullptr ? resultType->elemType() : nullptr;
    if (closure == nullptr || receiver == nullptr || resultType == nullptr ||
        elementType == nullptr || elementType->code() == TypeCode::TypeVar) {
        throw EvalFailure{
            EvalProblem::Construct,
            "map",
            "its array of values has no concrete element type"};
    }
    ArrayDataFactory factory;
    factory.setElemType(elementType);
    const auto addMapped = [&](const data_ptr_t &mapped) {
        if (mapped == nullptr || mapped->type() == nullptr) {
            throw EvalFailure{
                EvalProblem::Construct,
                "map",
                "its closure gives no value for an element"};
        }
        if (elementType->equals(mapped->type())) {
            factory.add(mapped);
            return;
        }
        data_ptr_t converted = convertDataTo(mapped, elementType);
        if (converted == nullptr || converted->type() == nullptr ||
            !elementType->equals(converted->type())) {
            throw EvalFailure{
                EvalProblem::TypeNotConcrete,
                "map",
                "its closure gives '" + mapped->type()->toString() + "' for an element of '" +
                    elementType->toString() + "'"};
        }
        factory.add(converted);
    };
    const Type *receiverType = target.signature->normTypeAt(0);
    if (receiverType != nullptr && receiverType->code() == TypeCode::Array) {
        const auto array = std::dynamic_pointer_cast<ArrayData>(receiver);
        const ArrayType *arrayType =
            array != nullptr && array->type() != nullptr ? asArrayType(array->type()) : nullptr;
        if (array == nullptr || !array->resolved() || array->isRankZero() || arrayType == nullptr ||
            arrayType->anyRank() || arrayType->rank() != 1) {
            throw EvalFailure{
                EvalProblem::ArgumentNotConstant,
                "map",
                "its array must be a resolved one-dimensional value"};
        }
        for (const data_ptr_t &element : array->raw()) {
            addMapped(ConstantEvaluator::runClosure(closure, {element}));
        }
        // The built value states its one dimension: the length of the receiver it mapped, not
        // the open extent the declaration writes. A constant array is a value with a shape.
        const int64_t lengths[1] = {static_cast<int64_t>(array->raw().size())};
        factory.setExtents(lengths);
        return factory.build();
    }
    if (receiverType != nullptr && receiverType->code() == TypeCode::Struct) {
        const auto range            = std::dynamic_pointer_cast<StructData>(receiver);
        const StructType *rangeType = range != nullptr && range->type() != nullptr &&
                                              range->type()->code() == TypeCode::Struct
                                          ? tt::as_ptr<StructType>(range->type())
                                          : nullptr;
        if (range == nullptr || !range->resolved() || rangeType == nullptr ||
            rangeType->size() != 3) {
            throw EvalFailure{
                EvalProblem::ArgumentNotConstant,
                "map",
                "its receiver must be a resolved range value"};
        }
        int64_t ends[3] = {0, 0, 0};
        for (size_t i = 0; i < 3; ++i) {
            const data_ptr_t field = range->get(std::string(rangeType->fieldName(i)));
            const std::optional<literal::Value> literal = literalOf(field);
            const std::optional<int64_t> integer =
                literal.has_value() ? literal->asInt64() : std::nullopt;
            if (!integer.has_value()) {
                throw EvalFailure{
                    EvalProblem::ArgumentNotConstant,
                    "map",
                    "its range must have integer ends and step"};
            }
            ends[i] = *integer;
        }
        const int64_t start = ends[0];
        const int64_t stop  = ends[1];
        const int64_t step  = ends[2];
        if (step == 0) {
            throw EvalFailure{EvalProblem::Construct, "map", "its range has a step of 0"};
        }
        uint64_t stride = 0;
        uint64_t span   = 0;
        if (step > 0) {
            if (stop > start) {
                span   = static_cast<uint64_t>(stop) - static_cast<uint64_t>(start);
                stride = static_cast<uint64_t>(step);
            }
        } else if (start > stop) {
            span   = static_cast<uint64_t>(start) - static_cast<uint64_t>(stop);
            stride = static_cast<uint64_t>(-(step + 1)) + 1;
        }
        size_t count = 0;
        if (span > 0) {
            const uint64_t add = stride - 1;
            if (span > std::numeric_limits<uint64_t>::max() - add) {
                throw EvalFailure{
                    EvalProblem::Construct,
                    "map",
                    "its range names too many elements"};
            }
            const uint64_t rounds = (span + add) / stride;
            if (rounds > std::numeric_limits<size_t>::max()) {
                throw EvalFailure{
                    EvalProblem::Construct,
                    "map",
                    "its range names too many elements"};
            }
            count = static_cast<size_t>(rounds);
        }
        int64_t value = start;
        for (size_t at = 0; at < count; ++at) {
            data_ptr_t argument = std::make_shared<PrimaryData<int64_t>>(value);
            addMapped(ConstantEvaluator::runClosure(closure, {argument}));
            if (at + 1 < count) {
                if (step > 0) {
                    if (value > std::numeric_limits<int64_t>::max() - step) {
                        throw EvalFailure{
                            EvalProblem::Construct,
                            "map",
                            "its range leaves the integer values"};
                    }
                } else if (value < std::numeric_limits<int64_t>::min() - step) {
                    throw EvalFailure{
                        EvalProblem::Construct,
                        "map",
                        "its range leaves the integer values"};
                }
                value += step;
            }
        }
        // As for an array receiver, the mapped value states the length it has: the rounds the
        // range names, not the open extent the declaration writes.
        const int64_t lengths[1] = {static_cast<int64_t>(count)};
        factory.setExtents(lengths);
        return factory.build();
    }
    throw EvalFailure{
        EvalProblem::ArgumentNotConstant,
        "map",
        "its receiver is not an array or a range"};
}

void Builder::foldRunBody(
    const FoldTarget &target, const FoldRequest &request, FoldedCall &result) {
    // A generic fold target's checked body is consumed here: its node reads go through the
    // instance table's record for the instance's key.
    const std::string bodyKey = target.declaring != nullptr
                                    ? instanceKeyOf(target.declaring, target.bindings, nullptr)
                                    : std::string();
    InstanceReadScope instanceRead(*this, bodyKey);
    // A name the body reads is resolved only where the fold was given a resolver for it: it
    // would otherwise be looked up where the call is written, not where the body is (a local
    // of the caller can shadow a top-level value the callee uses), so the value read could be
    // the wrong one. A body that reads a name other than its parameters is not folded. A tag
    // argument's evaluation opts into the top-level constants `dataResolver` answers and into
    // a composite result, and a `static` call's into the top-level constants of the declaring
    // module; every other fold keeps the two off.
    const EvalDataResolver dataResolver =
        request.dataResolver != nullptr ? *request.dataResolver : EvalDataResolver{};
    const auto callResolver = [this,
                               &dataResolver,
                               allowComposite = request.allowComposite,
                               lexicalScope   = request.lexicalScope](
                                  const GCT::node_ptr_t &nestedCall,
                                  const GCT::node_ptr_t &nestedCallee,
                                  const std::vector<data_ptr_t> &nestedArguments,
                                  const std::function<data_ptr_t(const GCT::node_ptr_t &)> &eval,
                                  const type_bindings_t &nestedVars,
                                  size_t nestedDepth) {
        return evaluateCallInsideBody(
            nestedCall,
            nestedCallee,
            nestedArguments,
            eval,
            nestedVars,
            nestedDepth,
            allowComposite,
            dataResolver,
            lexicalScope);
    };
    // The names the body calls are the declaring module's, not the module the call is written
    // in: `has_ckpt_form` calls `is_numeric`, which calls `is_real` of its own module `types`.
    // A fold that resolves top-level names (`lexicalScope`) reads a plain function's names
    // there too; the other folds keep the caller's module for a plain body.
    struct DeclaringScope {
        Builder &self;
        camel::core::module::module_ptr_t module;
        template_scope_ptr_t templates;
        bool swapped = false;
        DeclaringScope(Builder &builder, const FoldTarget &target, bool lexicalScope)
            : self(builder) {
            camel::core::module::module_ptr_t wanted;
            template_scope_ptr_t wantedTemplates;
            if (target.declaring != nullptr) {
                wanted          = target.declaring->module;
                wantedTemplates = target.declaring->templateScope;
            } else if (lexicalScope && target.declaringUnit != nullptr) {
                wanted          = target.declaringUnit->module;
                wantedTemplates = target.declaringUnit->templateScope;
            }
            if (wanted != nullptr && wanted != builder.module_ && wantedTemplates != nullptr) {
                module    = std::exchange(builder.module_, wanted);
                templates = std::exchange(builder.templateScope_, wantedTemplates);
                swapped   = true;
            }
        }
        ~DeclaringScope() {
            if (swapped) {
                self.module_        = std::move(module);
                self.templateScope_ = std::move(templates);
            }
        }
    } declaringScope(*this, target, request.lexicalScope);
    const bool mapClosure = isKnownMapClosure(target, request);
    try {
        if (mapClosure) {
            result.data = evaluateMapClosure(target, request);
        } else {
            result.data = ConstantEvaluator::runFunction(
                target.func,
                target.bindings,
                *request.arguments,
                request.withArguments,
                dataResolver,
                callResolver,
                [this](const GCT::node_ptr_t &subject) { return staticLoopIntSequenceOf(subject); },
                request.depth + 1,
                operatorKernelInvoker());
        }
    } catch (const EvalFailure &failure) {
        // How the evaluator's problem is told to the caller of a fold.
        switch (failure.kind) {
        case EvalProblem::ArgumentNotConstant:
            result.refusal = FoldRefusal::ArgumentNotConstant;
            break;
        case EvalProblem::Effects:
            result.refusal = FoldRefusal::HasEffects;
            break;
        case EvalProblem::NameNotConstant:
            // In a fold that reads names in the declaring module's scope a name with no
            // constant is a value the build does not know; the other folds keep the older
            // reading, where such a body is one they leave to the ordinary build.
            result.refusal =
                request.lexicalScope ? FoldRefusal::ArgumentNotConstant : FoldRefusal::HasEffects;
            break;
        case EvalProblem::TooDeep:
            result.refusal = FoldRefusal::TooDeep;
            break;
        case EvalProblem::ResultNotConstantKind:
            result.refusal = FoldRefusal::ResultNotConstantKind;
            break;
        case EvalProblem::TypeNotConcrete:
        case EvalProblem::Construct:
            result.refusal = FoldRefusal::NotEvaluable;
            break;
        }
        result.call   = failure.call.empty() ? request.name : failure.call;
        result.reason = failure.why;
        return;
    }
    if (result.data == nullptr) {
        refuseFold(result, FoldRefusal::NotEvaluable, "its body produces no value");
        return;
    }
    // The value the call gives at run time has the call's declared result type: an array body
    // value enters that type (a fixed result takes the value's shape, an open one keeps the
    // value's own elements). A value that does not fit the declaration is a step the build
    // cannot do, not a value of another type.
    Type *declaredResult = nullptr;
    if (target.signature != nullptr && target.signature->hasExitType()) {
        declaredResult = substituteTypeVars(target.signature->exitType(), target.bindings);
    }
    if (declaredResult != nullptr && result.data->type() != nullptr &&
        (declaredResult->code() == TypeCode::Array ||
         result.data->type()->code() == TypeCode::Array) &&
        !declaredResult->equals(result.data->type())) {
        const auto *declaredArray = asArrayType(declaredResult);
        const auto *dataArray     = asArrayType(result.data->type());
        const auto arrayData      = std::dynamic_pointer_cast<ArrayData>(result.data);
        if (declaredArray == nullptr || dataArray == nullptr || arrayData == nullptr) {
            refuseFold(
                result,
                FoldRefusal::NotEvaluable,
                "its value of type '" + result.data->type()->toString() +
                    "' does not fit the declared result type '" + declaredResult->toString() + "'");
            return;
        }
        bool declaredFixed = !declaredArray->anyRank() && !declaredArray->extents().empty();
        for (const ExtentForm &extent : declaredArray->extents()) {
            declaredFixed = declaredFixed && extent.isConstant();
        }
        if (declaredFixed) {
            // A fixed result states the shape: the value keeps it when the extent and the
            // value's own elements say the same thing, and a value of another shape is not
            // this call's result.
            int64_t expectedNumel = 1;
            for (const ExtentForm &extent : declaredArray->extents()) {
                expectedNumel *= extent.constant();
            }
            bool dataFixed = !dataArray->anyRank() &&
                             dataArray->extents().size() == declaredArray->extents().size();
            for (const ExtentForm &extent : dataArray->extents()) {
                dataFixed = dataFixed && extent.isConstant();
            }
            bool shapeFits = dataFixed;
            if (dataFixed) {
                for (size_t i = 0; i < declaredArray->extents().size(); ++i) {
                    shapeFits = shapeFits && dataArray->extents()[i].constant() ==
                                                 declaredArray->extents()[i].constant();
                }
            } else if (
                dataArray->rank() != declaredArray->rank() ||
                static_cast<int64_t>(arrayData->raw().size()) != expectedNumel) {
                shapeFits = false;
            }
            data_ptr_t converted = shapeFits ? convertDataTo(result.data, declaredResult) : nullptr;
            if (converted == nullptr || converted->type() == nullptr ||
                !converted->type()->equals(declaredResult)) {
                refuseFold(
                    result,
                    FoldRefusal::NotEvaluable,
                    "its value of type '" + result.data->type()->toString() +
                        "' does not fit the declared result type '" + declaredResult->toString() +
                        "'");
                return;
            }
            result.data = converted;
        } else {
            // An open result type accepts the value with the concrete shape its elements
            // give it; converting to the open type here would erase that shape.
            if (!declaredResult->assignableFrom(result.data->type())) {
                refuseFold(
                    result,
                    FoldRefusal::NotEvaluable,
                    "its value of type '" + result.data->type()->toString() +
                        "' does not fit the declared result type '" + declaredResult->toString() +
                        "'");
                return;
            }
        }
    }
    if (result.data->type() == nullptr ||
        (!isConstantKind(result.data->type()) &&
         !(request.allowComposite && isCompositeConstantKind(result.data->type())))) {
        refuseFold(
            result,
            FoldRefusal::ResultNotConstantKind,
            "its value is not a kind a compile-time constant has");
        return;
    }
    if (result.data->type()->code() == TypeCode::Array && !isConstantArrayValue(result.data)) {
        refuseFold(
            result,
            FoldRefusal::ResultNotConstantKind,
            "its value is not a resolved array of compile-time constants with a concrete shape");
        return;
    }
    result.refusal = FoldRefusal::None;
}

data_ptr_t Builder::evaluateCallInsideBody(
    const GCT::node_ptr_t &call, const GCT::node_ptr_t &callee,
    const std::vector<data_ptr_t> &arguments,
    const std::function<data_ptr_t(const GCT::node_ptr_t &)> &evalArgument,
    const type_bindings_t &vars, size_t depth, bool allowComposite,
    const std::function<data_ptr_t(const std::string &)> &dataResolver, bool lexicalScope) {
    const FoldedCall folded = evaluateCallAtBuildTime(
        call,
        callee,
        arguments,
        evalArgument,
        vars,
        depth,
        false,
        allowComposite,
        dataResolver,
        lexicalScope);
    switch (folded.refusal) {
    case FoldRefusal::None:
        break;
    case FoldRefusal::NotAProgramCall:
        throw EvalFailure{
            EvalProblem::Construct,
            folded.call,
            "it calls '" + (folded.call.empty() ? std::string("an expression") : folded.call) +
                "', which this build-time evaluation cannot read" +
                (folded.reason.empty() ? std::string{} : ": " + folded.reason)};
    case FoldRefusal::ArgumentNotConstant:
        throw EvalFailure{EvalProblem::ArgumentNotConstant, folded.call, folded.reason};
    case FoldRefusal::HasEffects:
        throw EvalFailure{EvalProblem::Effects, folded.call, folded.reason};
    case FoldRefusal::TooDeep:
        throw EvalFailure{EvalProblem::TooDeep, folded.call, folded.reason};
    case FoldRefusal::ResultNotConstantKind:
        throw EvalFailure{EvalProblem::ResultNotConstantKind, folded.call, folded.reason};
    case FoldRefusal::NotEvaluable:
        throw EvalFailure{EvalProblem::Construct, folded.call, folded.reason};
    }
    if (folded.data == nullptr) {
        throw EvalFailure{
            EvalProblem::Construct,
            folded.call,
            "the call has no value at build time"};
    }
    return folded.data;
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
    const GCT::node_ptr_t &expression, bool allowComposite,
    const std::function<data_ptr_t(const std::string &)> &dataResolver) {
    if (expression == nullptr) {
        return nullptr;
    }
    const auto callResolver = [this, allowComposite, &dataResolver](
                                  const GCT::node_ptr_t &call,
                                  const GCT::node_ptr_t &callee,
                                  const std::vector<data_ptr_t> &arguments,
                                  const std::function<data_ptr_t(const GCT::node_ptr_t &)> &eval,
                                  const type_bindings_t &vars,
                                  size_t depth) {
        return evaluateCallInsideBody(
            call,
            callee,
            arguments,
            eval,
            vars,
            depth,
            allowComposite,
            dataResolver);
    };
    if (expression->type() == GCT::NodeKind::DATA) {
        const data_ptr_t data = expression->data();
        const auto composite  = std::dynamic_pointer_cast<CompositeData>(data);
        if (composite == nullptr) {
            return data;
        }
        const bool array = std::dynamic_pointer_cast<ArrayData>(data) != nullptr;
        if ((!array && composite->resolved()) ||
            (!composite->resolved() && dataResolver == nullptr)) {
            return data;
        }
        // A literal with computed elements is written where the call stands: the elements are
        // names the enclosing execution binds, or values the caller's resolver answers. A
        // resolved array is walked too: its open rank-one type has no extent, and its elements
        // are the length that gives the value its shape.
        return ConstantEvaluator::runExpression(
            expression,
            typeBindings_,
            dataResolver,
            callResolver,
            [this](const GCT::node_ptr_t &subject) { return staticLoopIntSequenceOf(subject); },
            0,
            operatorKernelInvoker());
    }
    return ConstantEvaluator::runExpression(
        expression,
        typeBindings_,
        dataResolver,
        callResolver,
        [this](const GCT::node_ptr_t &subject) { return staticLoopIntSequenceOf(subject); },
        0);
}

data_ptr_t Builder::tagArgumentConstant(const GCT::node_ptr_t &expression) {
    if (expression == nullptr) {
        return nullptr;
    }
    const auto dataResolver = [this](const std::string &name) { return tagTopLevelConstant(name); };
    try {
        return compileTimeExpression(expression, true, dataResolver);
    } catch (const EvalFailure &) {
        return nullptr;
    }
}

std::optional<int64_t> Builder::foldExtentCall(
    const GCT::node_ptr_t &call, const camel::core::type::ExtentValues &values) {
    if (call == nullptr) {
        return std::nullopt;
    }
    const auto callResolver = [this](
                                  const GCT::node_ptr_t &site,
                                  const GCT::node_ptr_t &callee,
                                  const std::vector<data_ptr_t> &arguments,
                                  const std::function<data_ptr_t(const GCT::node_ptr_t &)> &eval,
                                  const type_bindings_t &vars,
                                  size_t depth) {
        return evaluateCallInsideBody(site, callee, arguments, eval, vars, depth);
    };
    const auto dataResolver = [&values](const std::string &name) -> data_ptr_t {
        const auto at = values.find(name);
        if (at == values.end()) {
            return nullptr;
        }
        return std::make_shared<LongData>(at->second);
    };
    try {
        const data_ptr_t result = ConstantEvaluator::runExpression(
            call,
            typeBindings_,
            dataResolver,
            callResolver,
            [this](const GCT::node_ptr_t &subject) { return staticLoopIntSequenceOf(subject); },
            0,
            operatorKernelInvoker());
        if (const auto integer = std::dynamic_pointer_cast<LongData>(result)) {
            return integer->data();
        }
        if (const auto small = std::dynamic_pointer_cast<IntData>(result)) {
            return small->data();
        }
    } catch (const EvalFailure &) {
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
    case FoldRefusal::None:
    case FoldRefusal::NotAProgramCall:
        throw std::runtime_error("reportFoldRefusal is for a refusal");
        break;
    }
    throw BuildAbortException();
}

void Builder::reportWhenProblem(
    const WhenResult &result, const std::string &name, const GCT::node_ptr_t &origin) {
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
    case WhenOutcome::Fails:
    case WhenOutcome::Holds:
        throw std::runtime_error("reportWhenProblem is for a condition that does not hold");
        break;
    }
    throw BuildAbortException();
}

} // namespace camel::compile::gir
