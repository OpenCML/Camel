// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The type-checking stage's coverage so far. It types the expressions whose type the construction
 * tree itself states -- a literal's own type, a cast's target, a lambda's written function type --
 * and the positions whose type it states: a cast or a declaration annotation (CAST.targetType), a
 * function body's declared exit type, and the positions control flow hands down -- a function
 * body's tail and its direct returns, the tail of a block or an arm, an `if` condition, a `case`
 * guard, the arms of a branch at the branch's position. It also types the names the name table
 * answers for: a `let`/`var` binding (its value's type, and the type a `var` holds), a name read
 * through a local scope or the module's own declarations or an import row, and the scopes in
 * which a name means one binding or another -- a function body's parameters and lets, a branch
 * arm, a loop's parts, an EACH's rounds, the head of a headed block.
 *
 * What a written name means is the name table's reading (compile/src/name_table.h), asked in the
 * one row order (compile/src/name_layers.h); the checker keeps the scope of the place it is
 * walking -- which name is bound there and with what type -- and never decides what a name
 * resolves to. A name this coverage cannot type -- a call, an operator, a generic or decorated
 * function, a name several declarations share, a `using namespace` in force, a native value the
 * stage has no type for, a `typeof` form, an inferred result -- is left unrecorded, and the graph
 * builder's answer stands for it.
 *
 * The records are the complete types of those nodes and the expectations those positions give;
 * they are kept in Tree::typed() under the tree's node numbers. Apart from the capture,
 * closure-write and tuple-unpacking diagnostics its rules state, the stage reports nothing new, and
 * every other type decision this coverage reads is still made by the graph builder on the same
 * written types: the records are what `Builder::expectedExitTypeHere`, `Builder::tailPositionType`
 * and the
 * expected-type channel give the same nodes, so a disagreement would show as a snapshot
 * difference rather than as a new diagnostic. It also types: a literal
 * that enters the type its position states (the same rule the graph builder converts it by,
 * gct/literal_entering.h), a member read (`t.0`, `p.name`), the tagged picks `??` / `!!` / `!`
 * (their right side's position and the branch's value), a plain write (`x = e`, `x.f = e`,
 * `x[i] = e`), and the local declaration each name use resolves to (its identity, kind and
 * whether it is writable). Calls, operators, generics, the `typeof` forms, loop state types,
 * compound and non-`var` writes, and the static expansion are not covered yet.
 */

#include "camel/compile/typecheck/type_checker.h"

#include "../const_eval.h"

#include "argument_positions.h"
#include "body_reader.h"
#include "camel/compile/block_position.h"
#include "camel/compile/draft_fields.h"
#include "camel/compile/gct/literal_entering.h"
#include "camel/compile/gct/stream_read.h"
#include "camel/compile/gct/typed_tree.h"
#include "camel/compile/gct/types.h"
#include "camel/compile/gct/value_type_functions.h"
#include "camel/compile/gir/ruleset_tag.h"
#include "camel/compile/template.h"
#include "camel/core/context/context.h"
#include "camel/core/data/composite/composite.h"
#include "camel/core/data/composite/struct.h"
#include "camel/core/data/primary.h"
#include "camel/core/data/ref.h"
#include "camel/core/error/diagnostics/messages/semantic.h"
#include "camel/core/module/module.h"
#include "camel/core/operator_names.h"
#include "camel/core/operator_table.h"
#include "camel/core/ref.h"
#include "camel/core/resource_semantics.h"
#include "camel/core/tags.h"
#include "camel/core/type/base.h"
#include "camel/core/type/collection.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/composite.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/stream.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/enum.h"
#include "camel/core/type/extent.h"
#include "camel/core/type/members.h"
#include "camel/core/type/native.h"
#include "camel/core/type/text.h"
#include "camel/core/type/tree.h"
#include "camel/core/type/typecall.h"
#include "camel/core/type/typevar.h"
#include "camel/execute/fault_isolation.h"
#include "camel/execute/limits.h"
#include "camel/utils/phase_timer.h"
#include "camel/utils/type.h"
#include "candidate_source.h"
#include "capture_analysis.h"
#include "capture_origin.h"
#include "checker_helpers.h"
#include "condition_oracle.h"
#include "const_oracle.h"
#include "effect_summary.h"
#include "enum_construction.h"
#include "field_tag_uses.h"
#include "field_tags.h"
#include "generic_function_value.h"
#include "generics.h"
#include "instance_request.h"
#include "instantiation.h"
#include "loop_types.h"
#include "name_lookup.h"
#include "name_table.h"
#include "overload.h"
#include "overload_binding.h"
#include "overload_resolver.h"
#include "report.h"
#include "rule_side.h"
#include "type_oracle.h"

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace camel::compile::typecheck {

using camel::core::error::SemanticDiag;
using camel::core::type::ArrayType;
using camel::core::type::TupleType;

using camel::core::type::EnumDecl;
using camel::core::type::EnumType;
using camel::core::type::EnumVariant;
using camel::core::type::StructType;
using camel::core::type::Type;
using camel::core::type::TypeCode;
using camel::core::type::TypeFunctionType;
using camel::core::type::VariantShape;

namespace loops = loop_types;

using namespace checker_helpers;

camel::core::type::Type *tagParameterType(
    const camel::core::module::Module &module, camel::core::tag::TagId id, size_t index) {
    if (module.context() == nullptr) {
        return nullptr;
    }
    const camel::core::tag::ParamType *resolved = module.context()->tagParamType(module, id, index);
    if (resolved == nullptr || resolved->kind != camel::core::tag::ParamTypeKind::Value) {
        return nullptr;
    }
    return resolved->type;
}

void collectFieldTagUse(
    const camel::core::module::Module &module, const gct::TagUse &use,
    std::vector<ResolvedFieldTag> &tags, std::unordered_set<std::string> &names,
    std::unordered_set<camel::core::tag::TagId> &seen) {
    const std::optional<camel::core::tag::TagId> id =
        camel::compile::gir::resolveTagUse(module, module.context()->programExports(), use.name);
    if (!id.has_value()) {
        return; // the graph builder reports the undeclared tag when it reads the facts
    }
    const camel::core::tag::Decl *decl = camel::core::tag::get(*id);
    if (decl == nullptr) {
        return;
    }
    if (decl->isGroup()) {
        if (!seen.insert(*id).second) {
            return;
        }
        for (const Reference &member : decl->aliases) {
            gct::TagUse memberUse = use;
            memberUse.name        = member.toString();
            collectFieldTagUse(module, memberUse, tags, names, seen);
        }
        return;
    }
    if ((decl->on & camel::core::tag::Field) == 0) {
        return; // the builder reports a tag written where it does not apply
    }
    std::vector<camel::compile::field_tags::Argument> arguments;
    camel::core::data::StructDataFactory argumentRecord;
    bool argumentsKnown = true;
    for (size_t i = 0; i < use.args.size(); ++i) {
        const std::string name = i < decl->params.size() ? decl->params[i].name : std::to_string(i);
        camel::core::type::Type *type = nullptr;
        if (i < decl->params.size()) {
            type = tagParameterType(module, *id, i);
        } else if (decl->variadic && !decl->params.empty()) {
            type = tagParameterType(module, *id, decl->params.size() - 1);
        } else if (decl->names) {
            type = camel::core::type::Type::String();
        }
        if (type == nullptr) {
            return; // a function or unresolved argument has no readable value here
        }
        arguments.push_back(camel::compile::field_tags::Argument{name, type});
        const gct::node_ptr_t argument = i < use.args.size() ? use.args[i] : nullptr;
        if (argument != nullptr && argument->type() == gct::NodeKind::DATA) {
            argumentRecord.add(name, argument->data());
        } else {
            argumentsKnown = false;
        }
    }
    camel::core::data::data_ptr_t tagValue;
    if (argumentsKnown) {
        camel::core::type::Type *argumentsType =
            camel::compile::field_tags::argumentsType(arguments);
        tagValue = argumentRecord.buildAs(tt::as_ptr<camel::core::type::StructType>(argumentsType));
        if (tagValue == nullptr) {
            tagValue = argumentRecord.build();
        }
    }
    // Two tags of one name would be one field of the record. The builder reports the
    // conflict when it reads the facts; the checker keeps the first for the type it binds.
    if (!names.insert(decl->ident).second) {
        return;
    }
    tags.push_back(
        ResolvedFieldTag{
            decl->name,
            camel::compile::field_tags::Tag{
                decl->ident,
                camel::compile::field_tags::argumentsType(arguments)},
            std::move(tagValue)});
}

std::string declaringModuleIdentityOf(const camel::compile::Template *tmpl) {
    return tmpl->module->context() != nullptr
               ? tmpl->module->context()->moduleIdentity(*tmpl->module)
               : tmpl->module->name();
}

struct TypeChecker::Impl {
    /// The checker's private overlay. A node of another tree (a body read on demand walks nodes
    /// of its own declaring tree) is kept under its owning tree and its node id there: node ids
    /// are each tree's own, so the pair is the key and two foreign trees cannot collide on one
    /// id. `covers` decides only whether a node goes to a unit's record table (keyed by id alone,
    /// because the table belongs to that one tree) or here; a foreign tree's node is never
    /// covered, so its records land under its own tree here.
    using OverlayMap = std::unordered_map<
        const gct::Tree *, std::unordered_map<gct::Tree::NodeId, gct::TypedTree::TypedNode>>;
    /// The checker's read-only view for a shared evaluation: the constants its bindings and
    /// `constas` frames hold, and the records in its tree and private overlay. A value the
    /// checker does not know is absent, never guessed.
    class CheckerConstView final : public camel::compile::const_eval::ConstEvalView {
      public:
        explicit CheckerConstView(const Impl *self) : self_(self) {}
        camel::core::data::data_ptr_t valueNamed(const std::string &name) const override {
            const Binding *binding = self_->lookupValueBinding(name);
            // A name bound to a `constas` parameter of a body the walk is in holds its compile-time
            // value. In an instance body the signature no longer binds that parameter, so this is
            // also the only binding the name has there.
            if (!self_->constasFrames_.empty()) {
                for (auto frame = self_->constasFrames_.rbegin();
                     frame != self_->constasFrames_.rend();
                     ++frame) {
                    const auto found = frame->values.find(name);
                    if (found == frame->values.end()) {
                        if (frame->barrier) {
                            break;
                        }
                        continue;
                    }
                    if (self_->localShadowed(name)) {
                        break;
                    }
                    if (binding != nullptr &&
                        (binding->record.kind != BindingRef::Kind::Parameter ||
                         binding->record.declaration != frame->function)) {
                        break;
                    }
                    return found->second;
                }
            }
            if (binding == nullptr) {
                return nullptr;
            }
            if (binding->constant.has_value() && binding->constant->known) {
                return binding->constant->value;
            }
            // A `let` bound once to an expression the checker can fold (`let first = (static
            // for ...).[0]`) holds that value for a key: it cannot be assigned another value,
            // and a `var` is not read this way.
            if (binding->record.kind == BindingRef::Kind::Local && scope != nullptr &&
                binding->record.declaration != nullptr) {
                const auto *nameNode = static_cast<const gct::Node *>(binding->record.declaration);
                if (nameNode->type() == gct::NodeKind::NREF && nameNode->size() > 0) {
                    const camel::compile::const_eval::ConstEvalRuntime runtime{
                        scope->module != nullptr ? scope->module->context().get() : nullptr};
                    try {
                        return camel::compile::const_eval::ConstantEvaluator::runExpression(
                            nameNode->at(0),
                            self_->typeBindings_,
                            *scope,
                            0,
                            &runtime);
                    } catch (const camel::compile::const_eval::EvalFailure &) {
                        return nullptr;
                    }
                }
            }
            return nullptr;
        }
        camel::core::data::data_ptr_t valueOf(const gct::node_ptr_t &node) const override {
            if (const auto constant = self_->forwardedConstantOf(node);
                constant.has_value() && constant->known) {
                return constant->value;
            }
            return nullptr;
        }
        const gct::TypedTree::TypedNode *recordOf(const gct::node_ptr_t &node) const override {
            return self_->findRecord(node);
        }

        /// The evaluation this view answers while it is in force, for a `let` whose initializer
        /// the checker folds on demand.
        const camel::compile::const_eval::ConstEvalScope *scope = nullptr;

      private:
        const Impl *self_;
    };
    /// The checker's read-only view for the shared sequence reader: a sequence's constant
    /// elements come from the same bindings and the same evaluator the static access key uses.
    class CheckerSequenceScope final : public camel::compile::const_eval::StaticSequenceScope {
      public:
        CheckerSequenceScope(Impl *self, const camel::compile::const_eval::ConstEvalScope *scope)
            : self_(self), scope_(scope) {}

        std::optional<literal::Value> literalOf(const GCT::node_ptr_t &expr) override {
            const camel::core::data::data_ptr_t value = constantValueOf(expr).value_or(nullptr);
            return camel::compile::const_eval::literalOf(value);
        }
        std::optional<camel::core::data::data_ptr_t>
        constantNamed(const std::string &name) override {
            if (scope_ == nullptr || scope_->view == nullptr) {
                return std::nullopt;
            }
            camel::core::data::data_ptr_t value = scope_->view->valueNamed(name);
            return value != nullptr ? std::optional<camel::core::data::data_ptr_t>(value)
                                    : std::nullopt;
        }
        std::optional<camel::core::data::data_ptr_t>
        constantValueOf(const GCT::node_ptr_t &expr) override {
            if (scope_ == nullptr || expr == nullptr) {
                return std::nullopt;
            }
            const camel::compile::const_eval::ConstEvalRuntime runtime{
                scope_->module != nullptr ? scope_->module->context().get() : nullptr};
            try {
                const camel::core::data::data_ptr_t value =
                    camel::compile::const_eval::ConstantEvaluator::runExpression(
                        expr,
                        self_->typeBindings_,
                        *scope_,
                        0,
                        &runtime);
                return value != nullptr ? std::optional<camel::core::data::data_ptr_t>(value)
                                        : std::nullopt;
            } catch (const camel::compile::const_eval::EvalFailure &) {
                return std::nullopt;
            }
        }
        Type *boundType(Type *type) override {
            return camel::core::type::substituteTypeVars(type, self_->typeBindings_);
        }
        Type *typeOfNode(const GCT::node_ptr_t &node) override {
            return self_->recordedTypeOf(node);
        }
        bool
        restTupleNamed(const std::string &, Type *&, std::vector<gir::node_handle_t> &) override {
            return false;
        }
        void onRangeStepZero(std::uint64_t, const GCT::node_ptr_t &) override {
            // The graph builder speaks this refusal where it builds the sequence. The checker
            // only reads the sequence for a round name; it leaves the report to that walk.
            throw camel::compile::const_eval::EvalFailure{
                camel::compile::const_eval::EvalProblem::Construct,
                {},
                "range step zero"};
        }
        void onUnknownCall(const GCT::node_ptr_t &) override {}

      private:
        Impl *self_;
        const camel::compile::const_eval::ConstEvalScope *scope_;
    };
    gct::Tree &tree;
    camel::core::error::diagnostics_ptr_t diagnostics;
    /// The module's own checker sink, outside every private body or instance guard: the
    /// `typeof` refusal is a type rule of the written form, so it is reported here even where
    /// the rest of a private walk's answer stays private.
    camel::core::error::diagnostics_ptr_t rootDiagnostics_;
    const camel::core::module::Module &module;
    const camel::compile::name::NameTable &names;
    gct::TypedTree *typed = nullptr;
    size_t resolverCandidates_ = 0;
    // The value types of the graph builder's temporary element names (`0`, `1`, ...): a computed
    // composite literal names its computed slots by those names, and its element types are read
    // from here when the literal is typed.
    std::unordered_map<std::string, Type *> temporaryRefTypes_;
    /// Where the resolver asks for the candidates a name's row does not spell as declarations.
    OverloadCandidateSource *candidates = nullptr;
    /// The operator candidates this check has read (`overload_resolver.h#OperatorCandidateSets`),
    /// handed to every operator site of a shape it already read and cleared with the check.
    OperatorCandidateSets operatorCandidateSets_;
    /// The operator identity each selected operator node recorded, for the condition oracle's
    /// identity reading. A node with no selection has no entry.
    std::unordered_map<const gct::Node *, gct::TypedTree::ResolvedOperator> operatorIdentities_;
    /// The type variables an instance binds or a static fold's `F` names, used where a written
    /// type is read (a generic body is checked only in an instance's context, never as written).
    camel::core::type::type_bindings_t typeBindings_;
    /// How many generic instance bodies enclose the current walk. A use inside one asks the
    /// argument types' declaring modules for their operator overloads (Builder's
    /// addDeclaringModuleOverloads does the same for the graph builder's operator lookup).
    int instanceDepth_ = 0;
    /// The program's generic instances: the checked copies of generic bodies live in its table,
    /// one record per canonical key (null for a checker built without the program's state).
    GenericsState *generics = nullptr;
    /// Whether an operator selection made while types stay in the private overlay is also put on
    /// the node's record in the tree. A generic instance copy and a static body have no types of
    /// their own in the tree, but the graph builder's take on the operator identity is the node's
    /// record; this is the one field those contexts write there.
    bool captureIdentitiesToTree_ = false;
    /// Capture analysis of the function bodies the normal walk reaches, including a generic
    /// instance body the checker walks at its own request and a rest/with-rest body expanded at a
    /// call. A body the checker leaves to the builder is walked when the builder's instance
    /// request carries the checker's capture walk (a guarded declaration, a nested template, a
    /// static expansion, a `constas` or open-rank body, a condition or a rule's trial body);
    /// those bodies report from the checker. A request for a rule binding or a native template
    /// stays private and leaves this untouched.
    CaptureAnalysis capture_;
    bool captureNormal_ = false;
    /// A rule side is walked for its captures only: its body nodes keep their tree records, so
    /// the type publishing a static body does for the builder is suppressed. A generic instance
    /// the walk requests starts its own copy and clears this while it walks that copy.
    bool captureOnly_ = false;
    /// Where capture diagnostics are reported when the body being walked checks into a private
    /// sink. A generic instance body the checker walks reports its captures to the declaring
    /// module's checker sink while the body's other diagnostics stay private for the builder's
    /// answer; outside such a walk this is null and the current sink is used.
    camel::core::error::diagnostics_ptr_t captureDiagnostics_;
    /// Whether the capture diagnostics of the body being walked reach the user. A generic
    /// instance body checked at the graph builder's request reports privately and never enters
    /// the coverage table, unless that request carries the checker's capture walk.
    bool capturePublic_ = true;

    /// Whether a body variable is placed in the body being walked: a rule's two sides and a
    /// `case func` arm's right side place them, and a lambda or function written in such a body
    /// keeps the place it was written in. A rule's `when` clause does not place them (the body
    /// variable is the function value there), and everywhere else the name is no body variable.
    bool placementAllowed_ = false;
    /// Whether the name being walked is the callee of a call: there the body variable is the
    /// function value, not a placement.
    bool placementCallee_ = false;
    /// The `case func` arms whose refusal the checker has stated: one written arm is one refusal
    /// however many copies of its generic body an instance walk reads.
    std::unordered_set<camel::source::origin_id_t> reportedFuncArms_;

    const camel::core::error::diagnostics_ptr_t &captureSinkPtr() const {
        return captureDiagnostics_ != nullptr ? captureDiagnostics_ : diagnostics;
    }
    camel::core::error::Diagnostics &captureSink() const { return *captureSinkPtr(); }

    static const gct::TypedTree::ResolvedOperator *
    operatorIdentityOf(void *context, const gct::Node *node) {
        auto *self = static_cast<Impl *>(context);
        if (self == nullptr || node == nullptr) {
            return nullptr;
        }
        const auto found = self->operatorIdentities_.find(node);
        return found == self->operatorIdentities_.end() ? nullptr : &found->second;
    }

    /// The types the checker supplies for a function whose body the graph builder would
    /// otherwise build to learn its exit type. A function's fact is keyed by its FUNC node; a body
    /// the normal pass walked is in `walkedBodies_`, while a body checked on demand is walked into
    /// the private overlay, never into the tree, and its records never reach the graph builder.
    struct FunctionFacts {
        /// Unknown: not checked yet. Checking: a body is being walked (a repeat request is a
        /// recursion hit). Checked: a usable exit type is cached (`exitType` non-null; `openExit`
        /// says the body's open exit is `T!`). Failed: checked, no usable type; a later request
        /// reads the cache as unknown rather than retrying or inventing a type.
        enum class State { Unknown, Checking, Checked, Failed };
        State state       = State::Unknown;
        Type *exitType    = nullptr;
        bool openExit     = false; // the cached exit is the inferred `T!` of a `try` body
        bool sawRecursion = false; // an unwritten exit met its own body on the stack
        bool inconclusive = false; // the body's records did not state one type
        bool failed       = false; // Failed: no usable type (see `inconclusive` and `sawRecursion`)
    };
    std::unordered_map<const gct::Node *, FunctionFacts> functionFacts_;
    std::unordered_set<const gct::Node *> walkedBodies_;
    /// The effects each function body reaches, read once from the checker's records through the
    /// overlay the other body reads use (`effect_summary.h`).
    EffectSummaries &effectSummaries() {
        if (effectSummaries_ == nullptr) {
            effectSummaries_ = std::make_unique<EffectSummaries>(
                &tree,
                [](void *context, const gct::Node *node) -> const gct::TypedTree::TypedNode * {
                    return static_cast<Impl *>(context)->findSelectionRecord(node);
                },
                this);
        }
        return *effectSummaries_;
    }
    std::unique_ptr<EffectSummaries> effectSummaries_;
    /// Whether this module marks a type it declares with `#ruleset`: the rules of such a module
    /// are one rule set whose sides answer the transform's value and its derivative, so their
    /// result types are not one type and are left to the transform that reads the set.
    bool moduleIsRuleSet_ = false;
    OverlayMap overlay_;
    size_t overlayDepth_       = 0;
    /// The `(node, placeholder)` pairs `TypeOfNotAValue` has reported for: one report per
    /// written `typeof`, however often its type is asked for.
    std::unordered_map<const gct::Node *, std::unordered_set<std::string>> typeofReported_;
    /// The static expansion rounds being walked, outermost first. A written `typeof` records its
    /// answer under this path, so the graph builder reads the answer for the round it is building.
    std::vector<gct::TypedTree::TypeOfRound> typeOfRounds_;
    /// How many static walks (`static loop`, `static for`, a static comprehension, and the body
    /// walked for a rest/with-rest call) are open: a `typeof` resolved inside one is recorded in
    /// `typeofRoundTypes`, not in the ordinary `typeofTypes`.
    size_t staticTypeWalk_ = 0;
    /// How many static-key refusals this checker has stated. A `typeof` over an operand whose
    /// resolution reported one of them, and a call whose checked body did, knows the refusal is
    /// already stated and leaves the graph builder to abort silently.
    size_t staticKeyRefusals_      = 0;
    bool staticKeyRefusalReported_ = false;
    /// How many value `match type` cases the walk is in that the concrete subject did not
    /// select. A static key refusal there is not reported: the builder never expands that arm.
    size_t typeMatchUnselected_ = 0;
    /// How many ordinary rule right sides the walk is in. A key one of them cannot settle is not
    /// refused here: a `static` step that cannot be done in a rule's right side voids that
    /// application of the rule, and the graph builder leaves the step as the rule's own refusal
    /// (principles 9.7; reference graph 3.5). A generic side is not walked at its declaration.
    size_t ruleRightSideWalk_ = 0;
    struct RuleRightSideWalkScope {
        Impl &self;
        explicit RuleRightSideWalkScope(Impl &owner) : self(owner) { ++self.ruleRightSideWalk_; }
        ~RuleRightSideWalkScope() { --self.ruleRightSideWalk_; }
    };
    /// While a static round asks for the type of a `typeof` operand again, its walk writes the
    /// current round's types over any older record: the operand's nodes can have one type in one
    /// round and another in the next.
    size_t forceOverlayWrites_ = 0;
    /// The namespace tag scopes whose block-level tag arguments this walk already read. A
    /// namespace block is not a tree node: its own tag uses live on the block's scope and the
    /// declarations inside it carry copies, so the block's arguments are read from the first
    /// declaration that inherits the scope.
    std::unordered_set<uint32_t> walkedTagScopes_;
    struct StaticTypeWalkScope {
        explicit StaticTypeWalkScope(Impl &owner) : self(owner) { ++self.staticTypeWalk_; }
        ~StaticTypeWalkScope() { --self.staticTypeWalk_; }
        Impl &self;
    };
    struct TypeOfRoundScope {
        TypeOfRoundScope(Impl &owner, const gct::Node *node, uint32_t index)
            : self(owner), round{node, index} {
            self.typeOfRounds_.push_back(round);
            if (self.generics != nullptr) {
                self.generics->roundPath.push_back(round);
            }
        }
        ~TypeOfRoundScope() {
            if (self.generics != nullptr) {
                self.generics->roundPath.pop_back();
            }
            self.typeOfRounds_.pop_back();
        }
        Impl &self;
        gct::TypedTree::TypeOfRound round;
    };
    /// An instance's own private records are keyed by the rounds of its body: a body checked on
    /// demand starts at its own root, not inside the round the calling walk or build stands in.
    /// The checker's stack and the program's shared path (`GenericsState::roundPath`, which the
    /// builder pushes too) are put aside for the check and put back after it.
    struct InstanceRoundPathScope {
        Impl &self;
        gct::TypedTree::TypeOfRoundPath outerRounds;
        gct::TypedTree::TypeOfRoundPath outerShared;
        explicit InstanceRoundPathScope(Impl &impl)
            : self(impl), outerRounds(impl.typeOfRounds_),
              outerShared(
                  impl.generics != nullptr ? impl.generics->roundPath
                                           : gct::TypedTree::TypeOfRoundPath{}) {
            impl.typeOfRounds_.clear();
            if (impl.generics != nullptr) {
                impl.generics->roundPath.clear();
            }
        }
        ~InstanceRoundPathScope() {
            if (self.generics != nullptr) {
                self.generics->roundPath = std::move(outerShared);
            }
            self.typeOfRounds_ = std::move(outerRounds);
        }
    };
    /// The unit whose body the walk is in: a generic instance's record while its copy is checked,
    /// or the unit record of a function body walked at its declaration. A private walk writes its
    /// records into the record on top; outside every unit they stay in the private overlay.
    std::vector<InstanceRecord *> recordFrames_;
    InstanceRecord *currentRecord() const {
        return recordFrames_.empty() ? nullptr : recordFrames_.back();
    }
    struct RecordFrame {
        Impl &self;
        RecordFrame(Impl &impl, InstanceRecord *record) : self(impl) {
            self.recordFrames_.push_back(record);
        }
        ~RecordFrame() { self.recordFrames_.pop_back(); }
    };
    /// The unit record of the plain function body rooted at `body` in this checker's tree.
    InstanceRecord *unitRecordOf(const gct::Node *body) {
        if (generics == nullptr || body == nullptr || gct::Tree::of(body) != &tree) {
            return nullptr;
        }
        const gct::Tree::NodeId id = tree.idOf(body);
        if (id == gct::Tree::kInvalidNodeId) {
            return nullptr;
        }
        return &generics->table.unit(&tree, id);
    }
    /// What a call or operator the checker found no overload for would report, kept until an
    /// expression written only in a `typeof` operand is the one asking: the ordinary walk leaves
    /// the refusal to the graph builder, while the operand walk reports it here.
    struct NoMatchingReport {
        std::string argumentTypes;
        std::string overloads;
    };
    std::unordered_map<const gct::Node *, NoMatchingReport> noMatchingReports_;
    std::unordered_set<const gct::Node *> reportedNoMatching_;
    size_t operandNoMatchingReports_ = 0;

    /// Where a node stands: the graph builder's expected-type channel (`expectedValueType_`), the
    /// block it is written in, and whether anything takes its value.
    struct Place {
        Type *expected      = nullptr; // the position the node stands at
        bool atFunctionBody = false;   // a `return` here gives the function's exit (currentBlock_)
        Type *declaredExit  = nullptr; // the function's declared exit type, when concrete
        bool dropped        = false;   // nothing takes the value (unusedStatement_ == the node)
        bool withCallee     = false;   // a WITH child of a LINK: the call's binding, not a value
        bool callArgument   = false;   // an argument of a call, whose position the call decides
        bool withArgument   = false;   // a bound `with` argument after a WITH's callee
    };

    /// A binding a local scope holds: its type and what declaration bound it.
    using BindingRef = gct::TypedTree::Binding;
    struct Binding {
        Type *type = nullptr;
        BindingRef record{};
        /// The compile-time value the name holds where the walk knows one, such as the position
        /// of the current `indices` round. A static access reads its key from it.
        std::optional<ConstValue> constant;
        /// A body variable of a rule's parameter table or a `case func` arm: the name the formal
        /// declares, placed in a side's or an arm's body where a value stands.
        bool bodyFormal = false;
        /// The entries the formal declares, in the order its function type states them.
        std::vector<std::string> entries;
    };

    /// One scope of the checker, mirroring the graph builder's four scope chains (node, graph,
    /// template, decorated): a function body, a branch arm, a loop's part, an EACH's round. A
    /// plain block does not make one. A name whose type this stage cannot state is kept with a
    /// null type: a lookup finds it and stops there, rather than falling through to a row the
    /// builder does not read under that name.
    struct Scope {
        std::unordered_map<std::string, Binding> values;
        std::unordered_map<std::string, Type *>
            functions;                             // null: a name the builder has, untyped here
        std::unordered_set<std::string> templates; // generics hoisted when the block opened
        /// Every named function/template node this scope declares under the name, in declaration
        /// order. The resolver reads these as the local row's candidates; the lookups above keep
        /// their own single-type answers.
        std::unordered_map<std::string, std::vector<const gct::Node *>> overloads;
        /// The declaration identity text of each local function or function group this scope
        /// declares, by name: the same-named declarations of one scope are one group and carry one
        /// text.
        std::unordered_map<std::string, std::string> localIdentities;
        /// Names a null test narrowed in this scope, so a `match` on the name sees the reopened
        /// `T?` the builder rebuilds. This is the checker's own scope state, not a record.
        std::unordered_set<std::string> narrowed;
        /// The null test that opened each narrowed view: the builder's narrowed copy stands at
        /// that test's subject, and a capture of the view is reported there.
        std::unordered_map<std::string, camel::source::origin_id_t> narrowOrigins;
    };
    std::vector<Scope> scopes_;
    /// Names narrowed at the module's top level, where there is no scope record.
    std::unordered_set<std::string> moduleNarrowed_;
    std::unordered_map<std::string, camel::source::origin_id_t> moduleNarrowOrigins_;
    /// The names the module's top level has bound so far: a top-level value statement's bindings,
    /// which the builder inserts in the module's root node scope (and a nested let inside a
    /// top-level expression block, which has no scope of its own either). A `var` binding is
    /// writable: a null test does not narrow it (`Builder::visitConditionPickNode`'s
    /// `mutableName`).
    std::unordered_map<std::string, Binding> moduleValues_;
    /// Names the builder holds in its root graph or template scope with no declaration record (a
    /// function or a generic declared in a top-level expression block), which a later body can
    /// resolve: the stage keeps a null type so a lookup under the name stops there.
    std::unordered_set<std::string> moduleShadows_;
    /// The FUNC nodes of a top-level expression block's functions, which the name table holds no
    /// declaration for; the resolver's module-row candidates.
    std::unordered_map<std::string, std::vector<const gct::Node *>> moduleShadowOverloads_;
    /// The identity text of every local function or function group, keyed by each FUNC node of
    /// the group: the module and the group's name, the chain of the named functions the
    /// declaration is written in, and which same-named local group of the innermost body it is.
    /// Computed when the declaration is registered, from the scope chain there; every use reads
    /// the text from the declaration's node and computes nothing.
    std::unordered_map<const gct::Node *, std::string> localDeclarationIdentities_;
    /// The identity text of each module shadow group (a function written in a top-level
    /// expression block), by name: all same-named shadows are one root-scope group.
    std::unordered_map<std::string, std::string> shadowDeclarationIdentities_;
    /// The `name[ordinal]` place each named function carries in the identity of the declarations
    /// written in its body, by its node: which same-named named function of its enclosing
    /// declaration it is.
    std::unordered_map<const gct::Node *, std::string> namedFunctionPlaces_;
    /// How many same-named named functions of one enclosing declaration one tree has given a place
    /// so far: (tree, enclosing named function or null, name) -> count. Per tree, so a checked
    /// copy of a body gives its declarations the places the declaration has.
    std::map<std::tuple<const gct::Tree *, const gct::Node *, std::string>, std::size_t>
        namedFunctionCounts_;
    /// How many same-named local declaration groups one body has registered: (tree, enclosing
    /// named function or null, name) -> count.
    std::map<std::tuple<const gct::Tree *, const gct::Node *, std::string>, std::size_t>
        localGroupCounts_;
    /// The declaration whose `when` condition is being walked, or null outside one. A condition is
    /// checked in the private overlay; its predicate calls keep their selections and result types
    /// there, and only the selections are published.
    const gct::Node *conditionOwner_ = nullptr;
    /// The module a condition being read for a call in another module was written in; null when
    /// the condition belongs to the module this checker is walking. A condition's predicate names
    /// are looked up where the declaration is written, not where the call that selects it is.
    const camel::core::module::Module *conditionModule_ = nullptr;
    /// Whether a condition walk is republishing its predicate and operator answers on the
    /// condition's tree so the shared evaluator reads the same record a builder would.
    bool publishConditionRecords_ = false;
    /// The heads of the headed function bodies being walked, innermost last.
    std::vector<std::shared_ptr<camel::core::module::Module>> headStack_;
    /// How many enclosing blocks (or the module) carry a `using namespace` in force.
    size_t usingDepth_ = 0;
    /// The `using namespace` lists in force, outermost first (`Builder::usingFrames_`): the names
    /// an opened namespace brings are looked up through them, relative to `namespacePath_`.
    std::vector<const std::vector<Reference> *> usingFrames_;
    /// The namespace path of the top-level declaration being walked (`Builder::namespacePath_`).
    std::vector<std::string> namespacePath_;
    /// Whether the node being walked initialises a `var` (`Builder::declaresVariable_`): its
    /// binding holds `variableHeldType`, the type its later writes enter their value as.
    bool declaresVariable_ = false;
    /// Walking the root's own children (the module top level): a function there is the table's.
    bool atRootLevel_ = true;

    /// A body, an arm or a loop part: the scope is entered and left around the walk.
    struct ScopeGuard {
        Impl &self;
        bool outerAtRoot;
        explicit ScopeGuard(Impl &impl) : self(impl), outerAtRoot(impl.atRootLevel_) {
            self.scopes_.emplace_back();
            self.atRootLevel_ = false;
        }
        ~ScopeGuard() {
            self.scopes_.pop_back();
            self.atRootLevel_ = outerAtRoot;
        }
    };

    /// A body the normal pass leaves to the builder: its types are worked out in the private
    /// overlay, no diagnostic it would raise is reported (the builder gives that body's answer),
    /// and the operator identities it selects are put on the tree's records as the one answer the
    /// builder reads there. Used for a generic instance copy and for the static forms the normal
    /// pass does not type.
    struct PrivateBodyGuard {
        Impl &self;
        camel::core::error::diagnostics_ptr_t outerDiagnostics;
        bool outerCapture;
        explicit PrivateBodyGuard(Impl &impl)
            : self(impl), outerDiagnostics(impl.diagnostics),
              outerCapture(impl.captureIdentitiesToTree_) {
            ++self.overlayDepth_;
            self.captureIdentitiesToTree_ = true;
            self.diagnostics              = std::make_shared<camel::core::error::Diagnostics>(
                self.module.name(),
                self.module.path());
        }
        ~PrivateBodyGuard() {
            self.diagnostics              = outerDiagnostics;
            self.captureIdentitiesToTree_ = outerCapture;
            --self.overlayDepth_;
        }
    };

    /// A generic instance's own body copy: the builder builds it as it builds any body, so the
    /// records the normal pass writes for the declaration's body are written for the copy too.
    /// The copy has its own node ids, so the declaration's tree records are not touched.
    ///
    /// A checker-triggered walk runs its capture analysis with the instance body as the lexical
    /// root (the caller that asked for the instance is not an enclosing body of the declaration)
    /// and reports capture diagnostics to the declaring module's checker sink. The body's other
    /// diagnostics stay private for the builder's answer, as in the lazy fallback; only the
    /// capture rules are in the checker sink while the remaining checks are still the builder's.
    /// A builder request for a language template -- a guarded declaration, a nested template, a
    /// static expansion, a `constas` or open-rank body, a condition or a rule's trial body --
    /// carries the checker's origin and takes the same mode. A request for a rule binding or a
    /// native template still checks a copy privately and discards what it says.
    struct InstanceGuard {
        Impl &self;
        camel::core::error::diagnostics_ptr_t outerDiagnostics;
        camel::core::error::diagnostics_ptr_t outerCaptureDiagnostics;
        int outerOverlay;
        int outerInstanceDepth;
        bool outerCapture;
        bool outerCaptureOnly;
        bool outerCapturePublic;
        std::optional<CaptureAnalysis::Isolation> isolation;
        InstanceGuard(Impl &impl, bool checker)
            : self(impl), outerDiagnostics(impl.diagnostics),
              outerCaptureDiagnostics(impl.captureDiagnostics_), outerOverlay(impl.overlayDepth_),
              outerInstanceDepth(impl.instanceDepth_), outerCapture(impl.captureIdentitiesToTree_),
              outerCaptureOnly(impl.captureOnly_), outerCapturePublic(impl.capturePublic_) {
            self.instanceDepth_           = outerInstanceDepth + 1;
            self.overlayDepth_            = 0;
            self.captureIdentitiesToTree_ = false;
            self.captureOnly_             = false;
            self.capturePublic_           = checker;
            self.diagnostics              = std::make_shared<camel::core::error::Diagnostics>(
                self.module.name(),
                self.module.path());
            if (checker) {
                isolation.emplace(self.capture_);
                self.captureDiagnostics_ =
                    outerCaptureDiagnostics != nullptr ? outerCaptureDiagnostics : outerDiagnostics;
            }
        }
        ~InstanceGuard() {
            isolation.reset();
            self.diagnostics              = outerDiagnostics;
            self.captureDiagnostics_      = outerCaptureDiagnostics;
            self.capturePublic_           = outerCapturePublic;
            self.captureIdentitiesToTree_ = outerCapture;
            self.captureOnly_             = outerCaptureOnly;
            self.overlayDepth_            = outerOverlay;
            self.instanceDepth_           = outerInstanceDepth;
        }
    };

    /// A body walked for its captures only, in the private overlay: a rule side read where the
    /// rule is declared even when its types are not settled. Its records stay in the private
    /// overlay, the tree keeps only the captured marks D5 writes, and its capture diagnostics go
    /// to the declaring module's checker sink. The walk shares the instance recursion guard and
    /// the capture analysis root rule: the body is the lexical root, not the caller. A
    /// rest/with-rest expansion is not such a body: it is an instance checked into its record and
    /// walked like any other instance (`InstanceGuard`).
    struct CaptureOnlyGuard {
        Impl &self;
        camel::core::error::diagnostics_ptr_t outerDiagnostics;
        camel::core::error::diagnostics_ptr_t outerCaptureDiagnostics;
        int outerOverlay;
        bool outerCapture;
        bool outerCaptureOnly;
        bool outerCapturePublic;
        OverlayMap savedOverlay;
        std::optional<CaptureAnalysis::Isolation> isolation;
        explicit CaptureOnlyGuard(Impl &impl)
            : self(impl), outerDiagnostics(impl.diagnostics),
              outerCaptureDiagnostics(impl.captureDiagnostics_), outerOverlay(impl.overlayDepth_),
              outerCapture(impl.captureIdentitiesToTree_), outerCaptureOnly(impl.captureOnly_),
              outerCapturePublic(impl.capturePublic_), savedOverlay(std::move(impl.overlay_)) {
            impl.overlay_.clear();
            self.overlayDepth_            = outerOverlay + 1;
            self.captureIdentitiesToTree_ = false;
            self.captureOnly_             = true;
            self.diagnostics              = std::make_shared<camel::core::error::Diagnostics>(
                self.module.name(),
                self.module.path());
            isolation.emplace(self.capture_);
            self.captureDiagnostics_ =
                outerCaptureDiagnostics != nullptr ? outerCaptureDiagnostics : outerDiagnostics;
        }
        ~CaptureOnlyGuard() {
            isolation.reset();
            self.diagnostics              = outerDiagnostics;
            self.captureDiagnostics_      = outerCaptureDiagnostics;
            self.capturePublic_           = outerCapturePublic;
            self.captureIdentitiesToTree_ = outerCapture;
            self.captureOnly_             = outerCaptureOnly;
            self.overlayDepth_            = outerOverlay;
            self.overlay_                 = std::move(savedOverlay);
        }
    };

    /// One function body of the walk. The owner stack always names the body being walked (so a
    /// body checked on demand does not look like the module's top level), while capture
    /// recording and the function count are on only for the normal walk. A body checked on demand
    /// inside a normal function restores the outer normal state after it.
    struct CaptureBodyGuard {
        Impl &self;
        bool outerNormal;
        const gct::Node *outerConditionOwner;
        CaptureBodyGuard(Impl &impl, bool normal, const gct::Node *function)
            : self(impl), outerNormal(impl.captureNormal_),
              outerConditionOwner(impl.conditionOwner_) {
            self.captureNormal_ = normal;
            // A function body is its own scope: a call inside it is never a predicate use of a
            // `when` condition that happens to be walked while this instance is requested. The
            // body's calls are ordinary calls and leave ordinary resolution records, so an
            // evaluation that enters the body through the instance table finds them.
            self.conditionOwner_ = nullptr;
            self.capture_.pushFunction(function, normal);
        }
        ~CaptureBodyGuard() {
            self.capture_.popFunction();
            self.captureNormal_ = outerNormal;
            self.conditionOwner_ = outerConditionOwner;
        }
    };

    /// The place a function body gives the names a body variable is placed at: a rule's two
    /// sides place them, a rule's `when` clause and every ordinary body do not. A body written in
    /// a placing body (a lambda, a nested function) keeps that place.
    struct PlacementScopeGuard {
        Impl &self;
        bool outerAllowed;
        bool outerCallee;
        PlacementScopeGuard(Impl &impl, bool allowed)
            : self(impl), outerAllowed(impl.placementAllowed_), outerCallee(impl.placementCallee_) {
            self.placementAllowed_ = allowed;
            self.placementCallee_  = false;
        }
        ~PlacementScopeGuard() {
            self.placementAllowed_ = outerAllowed;
            self.placementCallee_  = outerCallee;
        }
    };

    /// One type variable a walk binds (`F` in a static fold, or every binding of an instance).
    struct TypeBindingGuard {
        Impl &self;
        bool pushed = false;
        TypeBindingGuard(Impl &impl, const std::string &name, Type *type) : self(impl) {
            if (!name.empty() && type != nullptr) {
                self.typeBindings_.emplace(self.typeBindings_.begin(), name, type);
                pushed = true;
            }
        }
        ~TypeBindingGuard() {
            if (pushed) {
                self.typeBindings_.erase(self.typeBindings_.begin());
            }
        }
    };

    /// A block that is not the module's root: what its entry hoists is hoisted, and the top level
    /// is not where its statements stand.
    struct RootGuard {
        Impl &self;
        bool outer;
        explicit RootGuard(Impl &impl) : self(impl), outer(impl.atRootLevel_) {
            self.atRootLevel_ = false;
        }
        ~RootGuard() { self.atRootLevel_ = outer; }
    };

    /// A `using namespace` the block carries is in force for the block and everything inside it.
    struct UsingGuard {
        Impl &self;
        bool pushed = false;
        UsingGuard(Impl &impl, const gct::node_ptr_t &node) : self(impl) {
            const auto *usings = impl.tree.usingsOf(node);
            pushed             = usings != nullptr && !usings->empty();
            if (pushed) {
                ++self.usingDepth_;
                self.usingFrames_.push_back(usings);
            }
        }
        ~UsingGuard() {
            if (pushed) {
                --self.usingDepth_;
                self.usingFrames_.pop_back();
            }
        }
    };

    static bool sameUsingFrame(const std::vector<Reference> &a, const std::vector<Reference> &b) {
        if (a.size() != b.size()) {
            return false;
        }
        for (size_t i = 0; i < a.size(); ++i) {
            if (a[i].toString() != b[i].toString()) {
                return false;
            }
        }
        return true;
    }

    /// A function body's `using` scope: the namespaces its declaration's blocks opened
    /// (`Tree::usingsOf` on the function, as `Builder::buildDeclaration` reads). A frame
    /// already in force is not read twice.
    struct FunctionUsingGuard {
        Impl &self;
        bool pushed = false;
        FunctionUsingGuard(Impl &impl, const std::vector<Reference> *frame) : self(impl) {
            if (frame == nullptr || frame->empty()) {
                return;
            }
            for (const std::vector<Reference> *have : self.usingFrames_) {
                if (have == frame || (have != nullptr && self.sameUsingFrame(*have, *frame))) {
                    return;
                }
            }
            ++self.usingDepth_;
            self.usingFrames_.push_back(frame);
            pushed = true;
        }
        ~FunctionUsingGuard() {
            if (pushed) {
                --self.usingDepth_;
                self.usingFrames_.pop_back();
            }
        }
    };

    /// The namespace path of the declaration a body is checked under.
    struct NamespacePathGuard {
        Impl &self;
        std::vector<std::string> outer;
        explicit NamespacePathGuard(Impl &impl) : self(impl), outer(impl.namespacePath_) {}
        ~NamespacePathGuard() { self.namespacePath_ = std::move(outer); }
    };

    Impl(
        gct::Tree &treeIn, camel::core::error::diagnostics_ptr_t diagnosticsIn,
        const camel::core::module::Module &moduleIn, const camel::compile::name::NameTable &namesIn,
        OverloadCandidateSource *candidatesIn, GenericsState *genericsIn)
        : tree(treeIn), diagnostics(std::move(diagnosticsIn)), rootDiagnostics_(diagnostics),
          module(moduleIn), names(namesIn), typed(&treeIn.typed()), candidates(candidatesIn),
          generics(genericsIn) {
        if (generics != nullptr) {
            capture_.setCoverage(&generics->captureCoverage);
        }
    }

    /// Where a node's record goes: the current tree's table in the normal pass, the current
    /// unit's records (see RecordTable) for a private walk under a record frame, and the private
    /// overlay for a node a body check on demand walks outside every unit. A node that already
    /// has a record in its owning tree is never written again by an overlay walk: the tree's
    /// record wins and the overlay fills only nodes the tree has no record for. A node of another
    /// tree is never written in that tree at all.
    gct::TypedTree::TypedNode *writableRecord(const gct::Node *node) {
        if (node == nullptr) {
            return nullptr;
        }
        gct::Tree *owner = gct::Tree::of(node);
        if (owner == nullptr) {
            return nullptr;
        }
        const gct::Tree::NodeId id = owner->idOf(node);
        if (id == gct::Tree::kInvalidNodeId) {
            return nullptr;
        }
        if (overlayDepth_ > 0) {
            const gct::TypedTree::TypedNode *existing =
                owner == &tree ? typed->find(id) : owner->typed().find(id);
            // A tree record the overlay itself wrote (the operator identities an instance body
            // carries to the graph builder) has no type yet. The overlay still owns the types and
            // expectations of the body it walks: a node identity was captured for is not also a
            // node the normal pass typed.
            if (existing != nullptr && existing->type != nullptr && forceOverlayWrites_ == 0) {
                return nullptr;
            }
            if (InstanceRecord *record = currentRecord();
                record != nullptr && record->covers(owner, id)) {
                // Only a node of the unit the record is for is kept in its table: a body read on
                // demand walks nodes of another tree, whose node ids are that tree's own, and
                // those stay in the overlay below rather than collide with the unit's node id.
                auto &byPath = record->records[typeOfRounds_];
                auto slot    = byPath.find(id);
                if (slot == byPath.end()) {
                    slot = byPath.emplace(id, gct::TypedTree::TypedNode{}).first;
                }
                // A capture-only walk looks at a body for its captures: where the same key
                // already has a formal record (written by the walk the builder reads), it leaves
                // that record alone.
                if (captureOnly_ && slot->second.type != nullptr) {
                    return nullptr;
                }
                return &slot->second;
            }
            return &overlay_[owner][id];
        }
        if (owner != &tree) {
            return nullptr;
        }
        return &typed->entry(id);
    }

    /// A node's record, read from the current unit's records for the round being walked, then
    /// the private overlay, then its owning tree (a body the normal pass walked). Never writes.
    const gct::TypedTree::TypedNode *findRecord(const gct::Node *node) const {
        if (node == nullptr) {
            return nullptr;
        }
        const gct::Tree *owner = gct::Tree::of(node);
        if (owner == nullptr) {
            return nullptr;
        }
        const gct::Tree::NodeId id = owner->idOf(node);
        if (id == gct::Tree::kInvalidNodeId) {
            return nullptr;
        }
        if (const InstanceRecord *record = currentRecord();
            record != nullptr && record->covers(owner, id)) {
            // The table keys records by the node id of the unit's own tree (see writableRecord).
            if (const auto round = record->records.find(typeOfRounds_);
                round != record->records.end()) {
                if (const auto found = round->second.find(id); found != round->second.end()) {
                    return &found->second;
                }
            }
        }
        const auto found = overlay_.find(owner);
        if (found != overlay_.end()) {
            const auto record = found->second.find(id);
            if (record != found->second.end()) {
                return &record->second;
            }
        }
        if (owner == &tree) {
            if (const gct::TypedTree::TypedNode *record = typed->find(id); record != nullptr) {
                return record;
            }
        } else if (
            const gct::TypedTree::TypedNode *record = owner->typed().find(id); record != nullptr) {
            return record;
        }
        return nullptr;
    }

    /// The record that carries a selection for `node`, whichever of the checker's tables holds
    /// it: a body checked on demand can leave its type in the private overlay while the normal
    /// pass's selection stays on the tree's record, and the other order leaves the selection in
    /// the unit's records. The resolver's body reader needs the record with the chosen signature
    /// (or the open native candidate it records), not a type-only record that shadows it.
    const gct::TypedTree::TypedNode *findSelectionRecord(const gct::Node *node) const {
        if (node == nullptr) {
            return nullptr;
        }
        const gct::Tree *owner = gct::Tree::of(node);
        if (owner == nullptr) {
            return nullptr;
        }
        const gct::Tree::NodeId id = owner->idOf(node);
        if (id == gct::Tree::kInvalidNodeId) {
            return nullptr;
        }
        const auto chosen = [](const gct::TypedTree::TypedNode *record) {
            return record != nullptr &&
                   (record->selected.signature != nullptr ||
                    (record->resolution != nullptr && record->resolution->openNative.has_value()));
        };
        if (const InstanceRecord *record = currentRecord();
            record != nullptr && record->covers(owner, id)) {
            if (const auto round = record->records.find(typeOfRounds_);
                round != record->records.end()) {
                if (const auto found = round->second.find(id);
                    found != round->second.end() && chosen(&found->second)) {
                    return &found->second;
                }
            }
        }
        if (const auto found = overlay_.find(owner); found != overlay_.end()) {
            const auto record = found->second.find(id);
            if (record != found->second.end() && chosen(&record->second)) {
                return &record->second;
            }
        }
        if (owner == &tree) {
            if (const gct::TypedTree::TypedNode *record = typed->find(id); chosen(record)) {
                return record;
            }
        } else if (
            const gct::TypedTree::TypedNode *record = owner->typed().find(id); chosen(record)) {
            return record;
        }
        return findRecord(node);
    }

    void recordType(const gct::Node *node, Type *type) {
        if (node == nullptr || type == nullptr) {
            return;
        }
        gct::TypedTree::TypedNode *record = writableRecord(node);
        if (record == nullptr) {
            return;
        }
        record->type = type;
    }

    /// A type the graph builder reads outside the private overlay. A static loop's sequence is
    /// the one expression whose type decides how the fold is unrolled; the rest of the fold stays
    /// private, so only that type is written where the builder looks. A type the normal pass (or
    /// an instance walk) already wrote is kept.
    void publishType(const gct::node_ptr_t &node, Type *type) {
        if (captureOnly_ || node == nullptr || type == nullptr) {
            return;
        }
        gct::Tree *owner = gct::Tree::of(node);
        if (owner == nullptr) {
            return;
        }
        const gct::Tree::NodeId id = owner->idOf(node);
        if (id == gct::Tree::kInvalidNodeId) {
            return;
        }
        gct::TypedTree::TypedNode *record = owner->typed().find(id);
        if (record == nullptr) {
            record = &owner->typed().entry(id);
        }
        if (record->type == nullptr) {
            record->type = type;
        }
    }

    /// The key a static access settled, written where the graph builder reads it. A static form's
    /// body is a private overlay, but the builder reads the access from the tree's records: the
    /// key (or the fact that the checker refused it and reported once) goes to the owning tree.
    void publishStaticAccessKey(
        const gct::node_ptr_t &node, const std::optional<std::string> &key, bool refused) {
        if (node == nullptr) {
            return;
        }
        gct::Tree *owner = gct::Tree::of(node);
        if (owner == nullptr) {
            return;
        }
        const gct::Tree::NodeId id = owner->idOf(node);
        if (id == gct::Tree::kInvalidNodeId) {
            return;
        }
        gct::TypedTree::TypedNode *record = owner->typed().find(id);
        if (record == nullptr) {
            record = &owner->typed().entry(id);
        }
        if (!typeOfRounds_.empty()) {
            record->staticAccessRoundKeys[typeOfRounds_] = refused ? std::nullopt : key;
            return;
        }
        if (key.has_value()) {
            record->staticAccessKey = *key;
        }
        if (refused) {
            record->staticAccessKeyRefused = true;
        }
    }

    /// The fold refusal a static key written as a call met. The checker ran the one evaluation and
    /// the graph builder reports the call's own `FoldCall*` diagnostic at the access, so the call
    /// name and reason travel with the refusal.
    void publishStaticAccessFoldRefusal(
        const gct::node_ptr_t &node, gct::TypedTree::TypedNode::StaticKeyFoldRefusal refusal,
        std::string call, std::string reason) {
        if (node == nullptr) {
            return;
        }
        gct::Tree *owner = gct::Tree::of(node);
        if (owner == nullptr) {
            return;
        }
        const gct::Tree::NodeId id = owner->idOf(node);
        if (id == gct::Tree::kInvalidNodeId) {
            return;
        }
        gct::TypedTree::TypedNode *record = owner->typed().find(id);
        if (record == nullptr) {
            record = &owner->typed().entry(id);
        }
        record->staticAccessFoldRefusal = refusal;
        record->staticAccessFoldCall    = std::move(call);
        record->staticAccessFoldReason  = std::move(reason);
    }

    void recordExpected(const gct::node_ptr_t &node, Type *expected) {
        if (node == nullptr || expected == nullptr) {
            return;
        }
        gct::TypedTree::TypedNode *record = writableRecord(node);
        if (record == nullptr) {
            return;
        }
        if (record->argumentExpected == gct::TypedTree::TypedNode::ArgumentExpected::Stated) {
            // The call's own record states this argument's position; an older reader of the
            // selected signature must not put a variable bound from the argument into it.
            return;
        }
        record->expected = expected;
    }

    /// Write the position a call records for one of its arguments: the declaration's position
    /// when it states one, and an explicit none when it does not, so a later reader never takes
    /// an older position for this argument's own. The general position `expected` is left as it
    /// was for a none record; only the call-argument cell says none.
    void recordArgumentExpectation(const gct::node_ptr_t &node, Type *expected) {
        gct::TypedTree::TypedNode *record = writableRecord(node);
        if (record == nullptr) {
            return;
        }
        if (expected == nullptr) {
            record->argumentExpected = gct::TypedTree::TypedNode::ArgumentExpected::None;
            return;
        }
        record->expected         = expected;
        record->argumentExpected = gct::TypedTree::TypedNode::ArgumentExpected::Stated;
    }

    Type *recordedTypeOf(const gct::node_ptr_t &node) const {
        const gct::TypedTree::TypedNode *record = findRecord(node);
        return record == nullptr ? nullptr : record->type;
    }

    /// The type a position gave a node before that node recorded an answer of its own: a call at
    /// a declaration's position takes the parameter's type while its own candidates are still
    /// open (`blockArgumentPositions`), and the call around it reads that position as the
    /// argument's type, as the builder builds the argument there.
    Type *recordedExpectedOf(const gct::node_ptr_t &node) const {
        const gct::TypedTree::TypedNode *record = findRecord(node);
        return record == nullptr ? nullptr : record->expected;
    }

    /// The choices the overload resolver records: the declaration it selected, and whether a
    /// generic candidate still waits on an instance. Both go through the same routing as types:
    /// a body checked on demand keeps its answer in the overlay.
    void recordSelected(const gct::node_ptr_t &node, gct::TypedTree::SelectedDecl selected) {
        if (captureIdentitiesToTree_ && !captureOnly_ &&
            (selected.kind == gct::TypedTree::SelectedDecl::Kind::Operator ||
             selected.kind == gct::TypedTree::SelectedDecl::Kind::Rule)) {
            const gct::TypedTree::ResolvedOperator &identity = selected.resolvedOperator;
            const bool isOperator = identity.group != nullptr || identity.declaration != nullptr ||
                                    identity.ruleEntity != nullptr || identity.funcType != nullptr;
            if (isOperator && gct::Tree::of(node) == &tree) {
                const gct::Tree::NodeId id = tree.idOf(node);
                if (id != gct::Tree::kInvalidNodeId) {
                    tree.typed().entry(id).selected.resolvedOperator = identity;
                }
            }
        }
        if (gct::TypedTree::TypedNode *record = writableRecord(node); record != nullptr) {
            record->selected = selected;
        }
    }

    /// A null test the compiler reads out of a comparison with `null`: `x == null` is the tag
    /// test of the value, not a comparison of two values (design principles 3.8), and `x != null`
    /// the negation of that test. The record names the tag test and the side the written operator
    /// negates it on; the graph builder builds the test from the record and chooses no comparison
    /// of its own. A value whose type is never null is still the tag test here: the builder gives
    /// its fixed answer and the warning.
    void recordNullTest(const gct::node_ptr_t &node, bool negated) {
        gct::TypedTree::SelectedDecl selected;
        selected.kind                     = gct::TypedTree::SelectedDecl::Kind::Rule;
        selected.resolvedOperator.uri     = std::string(camel::core::uri::TagIsNull);
        selected.resolvedOperator.oper    = camel::core::oper::TagIsNull;
        selected.resolvedOperator.negated = negated;
        recordSelected(node, selected);
        auto facts            = std::make_shared<gct::TypedTree::ResolutionRecord>();
        facts->status         = gct::TypedTree::ResolutionRecord::Status::Selected;
        facts->candidateCount = 1;
        if (gct::TypedTree::TypedNode *record = writableRecord(node); record != nullptr) {
            record->resolution    = facts;
            gct::Tree *recordTree = gct::Tree::of(node);
            if (overlayDepth_ > 0 && (captureIdentitiesToTree_ || publishConditionRecords_) &&
                recordTree != nullptr && (recordTree == &tree || publishConditionRecords_)) {
                gct::TypedTree &target = recordTree == &tree ? *typed : recordTree->typed();
                gct::TypedTree::TypedNode &published = target.entry(recordTree->idOf(node));
                published.resolution                 = facts;
                published.selected                   = record->selected;
            }
        }
        recordType(node, Type::Bool());
    }

    /// D5: a use that captures its declaration marks the declaration's binding entry. The normal
    /// walk writes the tree record; a rest/with-rest body walk keeps its types in the private
    /// overlay, so it also marks the original node's tree record (the copy a GIR lazy fallback
    /// would make is not the declaration's own node and gets no tree mark). The return says the
    /// tree record was marked; the rest capture probe counts that write and its use origin.
    bool markCaptured(const gct::node_ptr_t &node) {
        if (gct::TypedTree::TypedNode *record = writableRecord(node); record != nullptr) {
            record->binding.captured = true;
        }
        if (captureDiagnostics_ == nullptr && overlayDepth_ > 0) {
            return false;
        }
        gct::Tree *owner = gct::Tree::of(node);
        if (owner == nullptr || owner != &tree) {
            return false;
        }
        const gct::Tree::NodeId id = owner->idOf(node);
        if (id == gct::Tree::kInvalidNodeId) {
            return false;
        }
        tree.typed().entry(id).binding.captured = true;
        return true;
    }

    void recordPending(const gct::Node *node, bool pending) {
        if (gct::TypedTree::TypedNode *record = writableRecord(node); record != nullptr) {
            record->pending = pending;
        }
    }

    /// Whether a use's local binding waits on a generic call whose result is not settled yet.
    bool bindingWaitsOnResult(const Binding &binding) const {
        if (binding.record.kind != BindingRef::Kind::Local &&
            binding.record.kind != BindingRef::Kind::Variable) {
            return false;
        }
        const auto *declared = static_cast<const gct::Node *>(binding.record.declaration);
        if (declared == nullptr) {
            return false;
        }
        gct::node_ptr_t declaration             = const_cast<gct::Node *>(declared);
        const gct::TypedTree::TypedNode *record = findRecord(declaration);
        return record != nullptr && record->pending;
    }

    void recordLoopFacts(const gct::node_ptr_t &node, gct::TypedTree::LoopFacts facts) {
        gct::TypedTree::TypedNode *record = writableRecord(node);
        if (record == nullptr) {
            return;
        }
        record->loop = std::move(facts);
    }

    void recordEachFacts(const gct::node_ptr_t &node, gct::TypedTree::EachFacts facts) {
        gct::TypedTree::TypedNode *record = writableRecord(node);
        if (record == nullptr) {
            return;
        }
        record->each = std::move(facts);
    }

    /// Where the type checker has walked the point the old GIR reports at, reports a
    /// destructuring's count mismatch there. The old GIR keeps its report until S4; a checker
    /// error prevents GIR construction, so the two never report the same run.
    void recordUnpackFacts(const gct::node_ptr_t &node, bool report) {
        if (writableRecord(node) == nullptr) {
            return;
        }
        if (report && overlayDepth_ == 0) {
            diagnostics->of(SemanticDiag::TupleUnpackingCountMismatch)
                .atOrigin(node->origin())
                .commit();
        }
    }

    void recordNarrowingFacts(const gct::node_ptr_t &node, gct::TypedTree::NarrowingFacts facts) {
        gct::TypedTree::TypedNode *record = writableRecord(node);
        if (record == nullptr) {
            return;
        }
        record->narrowing = std::move(facts);
    }

    /// Add a named function/template node to a row's candidate list once, keeping declaration
    /// order.
    void addOverloadNode(std::vector<const gct::Node *> &nodes, const gct::Node *node) const {
        if (node == nullptr || std::find(nodes.begin(), nodes.end(), node) != nodes.end()) {
            return;
        }
        nodes.push_back(node);
    }

    /// The local row a call/value/TAPP use starts from: the innermost local scope that holds the
    /// name, with the function or template nodes that scope declares under it. A local value
    /// binding stops the row with no candidates, as `lookupLocal` does.
    RowView rowForName(const std::string &written, std::vector<const gct::Node *> &local) const {
        RowView row;
        // A condition read for a call from another module resolves its predicate where the
        // condition is written, so only that module's own table and import rows answer. The
        // checking module's local scopes and headed bodies are not names of the condition.
        const camel::core::module::Module *lookupModule =
            conditionModule_ != nullptr ? conditionModule_ : &module;
        const bool foreign = lookupModule != &module;
        if (!foreign && localValueBinding(written) != nullptr) {
            row.held = true;
            return row;
        }
        if (!foreign) {
            for (auto it = scopes_.rbegin(); it != scopes_.rend(); ++it) {
                if (it->templates.contains(written) || it->functions.contains(written)) {
                    row.held = true;
                    if (const auto found = it->overloads.find(written);
                        found != it->overloads.end()) {
                        local = found->second;
                    }
                    return row;
                }
            }
        }

        const std::string preludeName = moduleLevelName(written);
        row.own                       = true;
        if (!foreign) {
            if (moduleValues_.contains(preludeName)) {
                row.held = true;
                row.own  = false;
                return row;
            }
            if (const auto shadows = moduleShadowOverloads_.find(preludeName);
                shadows != moduleShadowOverloads_.end()) {
                row.held = true;
                row.own  = false;
                local    = shadows->second;
                return row;
            }
            if (moduleShadows_.contains(preludeName)) {
                row.held = true;
                row.own  = false;
                return row;
            }
        }
        const name::ModuleNames *table = names.find(lookupModule);
        if (table != nullptr) {
            if (table->values.contains(preludeName) || table->passes.contains(preludeName)) {
                row.held = true;
                row.own  = false;
                return row;
            }
            if (table->operators.contains(preludeName)) {
                // The module's own body-less declarations -- the prelude's native functions among
                // them -- are operator rules, not declaration rows. The name is held by this
                // module, and its native candidates are asked of the module's own layer
                // (`OverloadCandidates::nameCandidates`, the own layer): they are not in the
                // declaration list a row is started from.
                row.held      = true;
                row.ownNative = true;
                return row;
            }
            declarationsUnder(*table, preludeName, row.declarations);
            if (!row.declarations.empty()) {
                row.held = true;
                return row;
            }
            if (table->decoratedNames.contains(preludeName)) {
                row.held = true;
                row.own  = false;
                return row;
            }
        }
        if (const auto own = lookupModule->getNativeEntity(Reference(preludeName));
            own.has_value()) {
            row.held = true;
            return row;
        }
        row.own = false;

        if (!foreign) {
            if (const auto *head = headExportingEntity(names, headStack_, written);
                head != nullptr) {
                row.held                           = true;
                const name::ModuleNames *headTable = names.find(head);
                if (headTable == nullptr) {
                    return row;
                }
                // The head's own operator declarations are not in its declaration list
                // (`exportedDeclarations` holds the value declarations); their group is read from
                // the head module itself, as the caller's own layer reads the caller's groups.
                row.owner = head;
                for (const name::Declaration *declaration :
                     headTable->exportedDeclarations(written)) {
                    if (declaration != nullptr) {
                        row.declarations.push_back(declaration);
                    }
                }
                return row;
            }
        }

        ImportRowAnswer usingAnswer;
        const bool usingInForce = !foreign && usingDepth_ > 0;
        if (usingInForce) {
            usingAnswer.answered = true;
            usingAnswer.held     = true;
            bool usingImported   = false;
            bool usingBuiltin    = false;
            if (!usingNamespaceRow(
                    names,
                    module,
                    usingFrames_,
                    namespacePath_,
                    written,
                    usingAnswer.declarations,
                    &usingImported,
                    &usingBuiltin)) {
                usingAnswer.opened = true;
            } else {
                usingAnswer.imported = usingImported;
                usingAnswer.builtin  = usingBuiltin;
            }
        }
        const ImportRowAnswer answer = importRowAnswer(
            names,
            *lookupModule,
            written,
            preludeName,
            usingInForce ? &usingAnswer : nullptr);
        if (!answer.answered) {
            return row;
        }
        row.held         = true;
        row.builtin      = answer.builtin;
        row.imported     = answer.imported;
        row.opened       = answer.opened;
        row.declarations = answer.declarations;
        return row;
    }

    // ---- Use-site resolution and the records it writes -------------------------------------

    struct TypeOracleAdapter final : TypeOracle {
        Impl &self;
        explicit TypeOracleAdapter(Impl &impl) : self(impl) {}
        Type *typeOfExpression(
            const gct::Node *expression, const Candidate * = nullptr,
            const ConstantBindings * = nullptr) override {
            const gct::node_ptr_t node = const_cast<gct::Node *>(expression);
            return self.typeOfExpression(node);
        }
        Type *resolveType(
            Type *type, const gct::Node *writtenAt, const Candidate * = nullptr,
            const ConstantBindings * = nullptr) override {
            return self.resolveTypeOf(type, writtenAt);
        }
    };

    // ---- Type-layer conditions for generic calls -------------------------------------------
    //
    // A generic overload's `when` may call a type predicate (`is_int::<T>()`,
    // `is_array::<T[]>()`, `is_numeric::<T>()`). The literal oracle reads constants and the
    // built-in logical connectives only and leaves such a call Unknown; a generic call whose
    // condition is a predicate was therefore recorded Undecided and its choice left to the graph
    // builder. The predicate is a pure function of its type arguments, so the checker reads it
    // here: the condition is walked again under the call's type bindings, its predicate calls
    // resolve to concrete instances with checked bodies, and the shared compile-time evaluator
    // reads those records. This is asked for an ordinary call or an explicit type application.
    // An operator site walks and answers its condition the same way, so a build-time evaluation
    // reads the same records and an operator only one candidate fits is selected here; the
    // condition of an operator the program declares keeps the literal layer's answer, and where an
    // answer leaves several or none, the site keeps the literal layer's reading and the graph
    // builder's operator selection decides and reports, as it always did (resolveSite).
    // A condition that needs a runtime value or a form the evaluator refuses stays Unknown.

    struct TypeConditionOracle final : ConditionOracle {
        Impl &self;
        // True for an operator use site: an answer that leaves several or none does not decide
        // the operator, the builder's operator selection does (resolveSite).
        bool operatorSite = false;
        gct::TypedTree::ResolutionRecord::ConditionProblem problem_;
        explicit TypeConditionOracle(Impl &impl) : self(impl) {}

        bool
        takeConditionProblem(gct::TypedTree::ResolutionRecord::ConditionProblem &problem) override {
            if (problem_.outcome == gct::WhenOutcome::None) {
                return false;
            }
            problem = problem_;
            return true;
        }

        /// Whether a condition problem on this candidate is the declaration's to report: only a
        /// fixed (non-generic) declaration whose condition the checker read is answered here; a
        /// generic declaration's condition is read again at its instance.
        static bool reportsConditionProblem(const Candidate *candidate) {
            return candidate != nullptr && candidate->when != nullptr && !candidate->isGeneric();
        }

        /// The declaration name a condition report is worded by.
        static std::string conditionDeclaration(const Candidate *candidate) {
            if (candidate == nullptr) {
                return {};
            }
            if (candidate->node != nullptr && !candidate->node->name().empty()) {
                return candidate->node->name();
            }
            return candidate->declaration != nullptr ? candidate->declaration->name : std::string();
        }

        void setProblem(
            gct::WhenOutcome outcome, const std::string &subject, const std::string &detail,
            const gct::Node *condition, const Candidate *candidate) {
            problem_.outcome     = outcome;
            problem_.declaration = conditionDeclaration(candidate);
            problem_.subject     = subject;
            problem_.detail      = detail;
            problem_.condition   = condition;
        }

        /// A condition that is a written constant or a name: the builder's own reading of the
        /// leaf (`Builder::whenOf`): a bool literal decides, any other value is not a bool, a
        /// `with` parameter takes the call's compile-time value or is missing, and every other
        /// name is outside the condition's scope. True when the leaf answered or its problem was
        /// recorded; false when the leaf is one the evaluator below reads as a constant.
        bool conditionLeaf(
            const gct::Node *node, const Candidate *candidate, const ConstantBindings *known,
            OracleAnswer &answer) {
            if (node == nullptr || !reportsConditionProblem(candidate)) {
                return false;
            }
            if (node->type() == gct::NodeKind::DATA) {
                bool value = false;
                if (node->data() != nullptr &&
                    camel::compile::const_eval::asBool(node->data(), value)) {
                    answer = value ? OracleAnswer::Holds : OracleAnswer::Fails;
                    return true;
                }
                const std::string shown = node->data() != nullptr && node->data()->type() != nullptr
                                              ? node->data()->type()->toString()
                                              : std::string("a value without a type");
                setProblem(
                    gct::WhenOutcome::NotBool,
                    shown,
                    "the condition is not a bool",
                    node,
                    candidate);
                answer = OracleAnswer::Unknown;
                return true;
            }
            if (node->type() != gct::NodeKind::DREF) {
                return false;
            }
            const std::string name        = node->name();
            const FunctionType *signature = candidate->signature;
            if (signature != nullptr && name.find("::") == std::string::npos) {
                const size_t withCount = signature->withTypesCount();
                for (size_t i = 0; i < withCount; ++i) {
                    if (name != signature->argNameAt(i)) {
                        continue;
                    }
                    if (known != nullptr) {
                        for (const auto &[knownName, value] : known->values) {
                            if (knownName != name || !value.known || value.value == nullptr) {
                                continue;
                            }
                            bool holds = false;
                            if (camel::compile::const_eval::asBool(value.value, holds)) {
                                answer = holds ? OracleAnswer::Holds : OracleAnswer::Fails;
                                return true;
                            }
                            setProblem(
                                gct::WhenOutcome::NotBool,
                                name,
                                "the 'with' parameter is not a bool",
                                node,
                                candidate);
                            answer = OracleAnswer::Unknown;
                            return true;
                        }
                    }
                    setProblem(
                        gct::WhenOutcome::NeedsWithValue,
                        name,
                        "the call did not give a compile-time value for this 'with' parameter",
                        node,
                        candidate);
                    answer = OracleAnswer::Unknown;
                    return true;
                }
            }
            if (known != nullptr &&
                std::any_of(known->values.begin(), known->values.end(), [&](const auto &entry) {
                    return entry.first == name && entry.second.known &&
                           entry.second.value != nullptr;
                })) {
                // A constant the call fixed (a `constas` argument): the evaluator below reads it.
                return false;
            }
            setProblem(
                gct::WhenOutcome::UnknownName,
                name,
                "a condition sees the declaration's type parameters and 'with' parameters, not "
                "its ordinary parameters or body",
                node,
                candidate);
            answer = OracleAnswer::Unknown;
            return true;
        }

        OracleAnswer condition(
            const gct::Node *condition, const Candidate *candidate = nullptr,
            const ConstantBindings *known = nullptr) override {
            problem_              = {};
            const gct::Node *leaf = condition;
            while (leaf != nullptr) {
                if (leaf->type() == gct::NodeKind::EXEC && leaf->size() == 1) {
                    leaf = leaf->at(0);
                } else if (leaf->type() == gct::NodeKind::CAST) {
                    leaf = leaf->at(0);
                } else if (leaf->type() == gct::NodeKind::NREF && leaf->size() == 1) {
                    leaf = leaf->at(0);
                } else {
                    break;
                }
            }
            OracleAnswer leafAnswer = OracleAnswer::Unknown;
            if (conditionLeaf(leaf, candidate, known, leafAnswer)) {
                return leafAnswer;
            }
            const OracleAnswer literal =
                literalCondition(condition, candidate, known, &Impl::operatorIdentityOf, &self);
            if (literal != OracleAnswer::Unknown) {
                return literal;
            }
            if (operatorSite && candidate != nullptr && !candidate->native &&
                candidate->form != Candidate::Form::OperatorRule) {
                // The operator's condition is answered here for a built-in or module rule only --
                // the group rule, or the module's native declaration (`println`, `is_empty`,
                // `max_kernel`): that answer names the kernel a build-time evaluation runs. An
                // operator the program declares carries its own condition, and that condition's
                // reading, like its choice, stays the graph builder's operator selection.
                return OracleAnswer::Unknown;
            }
            const camel::core::module::Module *scope =
                candidate != nullptr && candidate->module != nullptr ? candidate->module
                                                                     : &self.module;
            const camel::core::type::type_bindings_t bindings =
                known != nullptr ? known->types : camel::core::type::type_bindings_t{};
            const gct::node_ptr_t conditionNode = const_cast<gct::Node *>(condition);
            const gct::Tree *conditionTree      = gct::Tree::of(condition);
            // The condition was walked once where its declaration is written, with its type
            // parameters open. Read it again with this call's type bindings so a predicate call
            // in it resolves at the types the call fixed: the checker then records the predicate
            // and checks its body as it would for any selected call, and the shared evaluator
            // reads that record instead of a second predicate table.
            {
                std::vector<std::pair<std::string, Type *>> pushed;
                for (const auto &[name, type] : bindings) {
                    if (name.empty() || type == nullptr) {
                        continue;
                    }
                    self.typeBindings_.emplace(self.typeBindings_.begin(), name, type);
                    pushed.emplace_back(name, type);
                }
                const gct::Node *outerOwner                             = self.conditionOwner_;
                const std::vector<std::string> outerNamespace           = self.namespacePath_;
                const camel::core::module::Module *outerConditionModule = self.conditionModule_;
                if (candidate != nullptr && candidate->node != nullptr) {
                    self.conditionOwner_ = candidate->node;
                    if (candidate->module == &self.module) {
                        const gct::node_ptr_t owner = const_cast<gct::Node *>(candidate->node);
                        self.namespacePath_         = self.namespacesOf(owner);
                    }
                } else {
                    self.conditionOwner_ = condition;
                }
                self.conditionModule_         = scope != nullptr ? scope : &self.module;
                self.publishConditionRecords_ = true;
                ++self.overlayDepth_;
                // The condition was already typed when its module was checked, so the overlay
                // refuses to write its records unless a refresh is asked for. This walk is that
                // refresh: it republishes the answers the shared evaluator reads on the tree.
                ++self.forceOverlayWrites_;
                {
                    ScopeGuard scopeGuard(self);
                    self.walk(conditionNode, Place{});
                }
                --self.forceOverlayWrites_;
                --self.overlayDepth_;
                self.publishConditionRecords_ = false;
                self.conditionModule_         = outerConditionModule;
                self.namespacePath_           = outerNamespace;
                self.conditionOwner_          = outerOwner;
                for (size_t i = 0; i < pushed.size(); ++i) {
                    for (auto it = self.typeBindings_.begin(); it != self.typeBindings_.end();
                         ++it) {
                        if (it->first == pushed[i].first && it->second == pushed[i].second) {
                            self.typeBindings_.erase(it);
                            break;
                        }
                    }
                }
            }
            if (conditionTree == nullptr) {
                return OracleAnswer::Unknown;
            }
            camel::compile::const_eval::ConstEvalScope evalScope;
            evalScope.module  = scope;
            evalScope.round   = self.generics != nullptr ? &self.generics->roundPath : nullptr;
            evalScope.tree    = conditionTree;
            evalScope.records = &conditionTree->typed();
            auto view         = std::make_shared<CheckerConstView>(&self);
            view->scope       = &evalScope;
            evalScope.view    = view;
            const camel::compile::const_eval::ConstEvalRuntime runtime{
                scope != nullptr && scope->context() != nullptr ? scope->context().get() : nullptr};
            // The built-in logical connectives are the condition's own structure: the oracle
            // folds them by name instead of evaluating the operator the walk selected, because
            // their operands are conditions (predicate calls) the shared evaluator reads one at
            // a time. A predicate call itself is evaluated from the records the walk above
            // published.
            std::function<OracleAnswer(const gct::Node *)> evaluateNode;
            evaluateNode = [&](const gct::Node *node) -> OracleAnswer {
                if (node == nullptr) {
                    return OracleAnswer::Unknown;
                }
                const gct::Node *expr = node;
                while (expr->type() == gct::NodeKind::EXEC && expr->size() == 1) {
                    expr = expr->at(0);
                }
                const OracleAnswer literal =
                    literalCondition(expr, candidate, known, &Impl::operatorIdentityOf, &self);
                if (literal != OracleAnswer::Unknown) {
                    return literal;
                }
                OracleAnswer nestedAnswer = OracleAnswer::Unknown;
                if (conditionLeaf(expr, candidate, known, nestedAnswer)) {
                    return nestedAnswer;
                }
                const auto sole = [](const gct::Node *value) -> const gct::Node * {
                    if (value != nullptr && value->type() == gct::NodeKind::EXEC) {
                        return value->size() == 1 ? value->at(0) : nullptr;
                    }
                    return value;
                };
                if (expr->type() == gct::NodeKind::PICK) {
                    const gct::BranchKind kind = expr->branchKind();
                    if (kind == gct::BranchKind::LogicalAnd || kind == gct::BranchKind::LogicalOr) {
                        const bool conjunction  = kind == gct::BranchKind::LogicalAnd;
                        const OracleAnswer left = expr->size() > 0 ? evaluateNode(sole(expr->at(0)))
                                                                   : OracleAnswer::Unknown;
                        if (left == OracleAnswer::Unknown) {
                            return OracleAnswer::Unknown;
                        }
                        if (conjunction ? left == OracleAnswer::Fails
                                        : left == OracleAnswer::Holds) {
                            return left;
                        }
                        const gct::CaseType wanted =
                            conjunction ? gct::CaseType::True : gct::CaseType::Else;
                        for (size_t i = 1; i < expr->size(); ++i) {
                            const gct::node_ptr_t &arm = expr->at(i);
                            if (arm != nullptr && arm->type() == gct::NodeKind::CASE &&
                                arm->size() == 1 && arm->caseType() == wanted) {
                                return evaluateNode(sole(arm->at(0)));
                            }
                        }
                        return OracleAnswer::Unknown;
                    }
                }
                if (expr->type() == gct::NodeKind::LINK) {
                    // The connective is the rule overload resolution selected (the type layer's
                    // interned URI), the same identity test `literalCondition` above and the
                    // condition oracle make; the written name decides nothing here. A program
                    // overload or an unresolved operator is left to the graph builder.
                    const gct::TypedTree::ResolvedOperator *identity =
                        Impl::operatorIdentityOf(&self, expr);
                    if (identity != nullptr && identity->native && !identity->negated) {
                        if (identity->uri == camel::core::uri::Not && expr->size() == 2) {
                            const OracleAnswer inner = evaluateNode(sole(expr->at(1)));
                            if (inner == OracleAnswer::Unknown) {
                                return OracleAnswer::Unknown;
                            }
                            return inner == OracleAnswer::Holds ? OracleAnswer::Fails
                                                                : OracleAnswer::Holds;
                        }
                        if ((identity->uri == camel::core::uri::And ||
                             identity->uri == camel::core::uri::Or) &&
                            expr->size() == 3) {
                            const bool conjunction  = identity->uri == camel::core::uri::And;
                            const OracleAnswer left = evaluateNode(sole(expr->at(1)));
                            if (left == OracleAnswer::Unknown) {
                                return OracleAnswer::Unknown;
                            }
                            if (conjunction ? left == OracleAnswer::Fails
                                            : left == OracleAnswer::Holds) {
                                return left;
                            }
                            return evaluateNode(sole(expr->at(2)));
                        }
                    }
                }
                try {
                    const gct::node_ptr_t expression = const_cast<gct::Node *>(expr);
                    const camel::core::data::data_ptr_t value =
                        camel::compile::const_eval::ConstantEvaluator::runExpression(
                            expression,
                            bindings,
                            evalScope,
                            0,
                            &runtime);
                    bool holds = false;
                    if (value != nullptr && camel::compile::const_eval::asBool(value, holds)) {
                        return holds ? OracleAnswer::Holds : OracleAnswer::Fails;
                    }
                    return OracleAnswer::Unknown;
                } catch (const camel::compile::const_eval::EvalFailure &failure) {
                    if (reportsConditionProblem(candidate) &&
                        (failure.kind == camel::compile::const_eval::EvalProblem::Effects ||
                         failure.kind ==
                             camel::compile::const_eval::EvalProblem::ArgumentNotConstant)) {
                        setProblem(
                            gct::WhenOutcome::NotEvaluable,
                            {},
                            failure.why,
                            conditionNode,
                            candidate);
                    }
                    return OracleAnswer::Unknown;
                }
            };
            return evaluateNode(conditionNode);
        }
    };
    Type *exitTypeForCandidate(const Candidate &candidate) {
        if (candidate.declaration != nullptr) {
            const gct::Node *func = candidate.declaration->definition;
            if (func != nullptr) {
                if (Type *exit = exitTypeOfFunction(func); exit != nullptr) {
                    return exit;
                }
            }
        }
        if (candidate.node != nullptr && candidate.node->type() == gct::NodeKind::FUNC) {
            if (Type *exit = exitTypeOfFunction(candidate.node); exit != nullptr) {
                return exit;
            }
        }
        if (candidate.signature != nullptr && candidate.signature->hasExitType() &&
            isConcrete(const_cast<Type *>(candidate.signature->exitType()))) {
            return const_cast<Type *>(candidate.signature->exitType());
        }
        return nullptr;
    }

    /// The explicit types a TAPP node writes: positional TYPE children, with a written name
    /// (`A = int`) making the use named and therefore undecided at this stage.
    void fillExplicitTypes(const gct::node_ptr_t &tapp, TypeArgView &out) const {
        if (tapp == nullptr) {
            return;
        }
        if (tapp->size() > 0 && tapp->at(0) != nullptr &&
            tapp->at(0)->type() == gct::NodeKind::TAPP) {
            fillExplicitTypes(tapp->at(0), out);
        }
        for (size_t i = 1; i < tapp->size(); ++i) {
            const gct::node_ptr_t &child = tapp->at(i);
            if (child == nullptr) {
                continue;
            }
            if (child->type() == gct::NodeKind::DATA && i + 1 < tapp->size()) {
                out.named = true;
                ++i;
                continue;
            }
            if (child->type() == gct::NodeKind::TYPE) {
                out.types.push_back(child->dataType());
                out.writtenAt.push_back(child);
            } else {
                out.named = true;
            }
        }
    }

    /// The compile-time values a body being checked holds for its `constas` parameters: the frames
    /// of the bodies the walk is in, innermost last. A body written inside another body reads the
    /// enclosing body's values by where it is written (statements.cn.md:42): a lambda or a named
    /// inner function names the enclosing `constas` parameter, and only a declaration it writes
    /// itself of the same name stands over it. A body reached from elsewhere -- checked on
    /// demand, an instance, a rest expansion -- is not written in any body the walk is in: its
    /// frame is a barrier, and the frames outside it are its caller's names, not its own.
    struct ConstasFrame {
        const gct::Node *function = nullptr;
        std::map<std::string, camel::core::data::data_ptr_t> values;
        /// The body is written outside the bodies the walk is in: the search outward stops at
        /// this frame. Its own values still answer here, and for the bodies written in it.
        bool barrier = false;
    };
    std::vector<ConstasFrame> constasFrames_;

    /// The frame of the body a walk is in, for as long as the body is walked
    /// (`walkFunctionBody`): a report that unwinds the walk takes the frame with it.
    struct ConstasFrameGuard {
        std::vector<ConstasFrame> &frames;
        ConstasFrameGuard(std::vector<ConstasFrame> &into, ConstasFrame frame) : frames(into) {
            frames.push_back(std::move(frame));
        }
        ~ConstasFrameGuard() { frames.pop_back(); }
    };

    /// Whether the declaration of `func` is written in one of the bodies the walk is in: the
    /// enclosing functions the GCT builder recorded (`gct::Tree::enclosingFunctionOf`), matched
    /// with the functions of the frames. The one judgment the graph builder makes too
    /// (`Builder::writtenInOpenBody`), so both read the compile-time names a body sees by where
    /// it is written; the entry the walk reached it by does not decide it.
    bool writtenInWalkedBody(const gct::Node *func) const {
        if (func == nullptr || constasFrames_.empty()) {
            return false;
        }
        const gct::Tree *tree      = gct::Tree::of(func);
        const gct::Node *enclosing = tree != nullptr ? tree->enclosingFunctionOf(func) : nullptr;
        if (enclosing == nullptr) {
            return false;
        }
        for (const ConstasFrame &frame : constasFrames_) {
            if (frame.function == enclosing) {
                return true;
            }
            // An instance copy stands for the declaration it was made from: a frame walking the
            // copy of a body is a frame in the body that declaration is written in. The record of
            // the copy names the template, and the template names the declaration it copied.
            if (frame.function == nullptr || generics == nullptr) {
                continue;
            }
            const gct::Tree *frameTree = gct::Tree::of(frame.function);
            if (frameTree == nullptr) {
                continue;
            }
            const InstanceRecord *record =
                generics->table.findByBody(frameTree, frameTree->idOf(frame.function));
            if (record != nullptr && record->body == frame.function && record->tmpl != nullptr &&
                record->tmpl->func == enclosing) {
                return true;
            }
        }
        return false;
    }

    /// The compile-time value a `constas` parameter of an enclosing body holds under `written`,
    /// when no declaration of the body the walk is in stands over the name.
    std::optional<ConstValue> forwardedConstantOfName(const std::string &written) const {
        if (constasFrames_.empty()) {
            return std::nullopt;
        }
        const std::string name = moduleLevelName(written);
        const Binding *binding = lookupValueBinding(name);
        // From the innermost body out: the first body with the name decides, and a body the walk
        // reached from elsewhere stops the search at its frame. A parameter of an outer body is a
        // name an inner body reads by where it is written; a body that shares the name with a
        // declaration of its own, or with a binding it wrote over it, is answered by that
        // declaration and not by the value.
        for (auto frame = constasFrames_.rbegin(); frame != constasFrames_.rend(); ++frame) {
            const auto found = frame->values.find(name);
            if (found == frame->values.end()) {
                if (frame->barrier) {
                    return std::nullopt;
                }
                continue;
            }
            // A local template or function of the name is what the name means in this body, even
            // where the enclosing body's parameter has a value here.
            if (localShadowed(name)) {
                return std::nullopt;
            }
            // An instance's signature has no `constas` parameter (its value is in the instance key,
            // not in a value the body is handed), so the body has no binding for the name: a
            // binding the body wrote over it, or a parameter of another function, is not the value.
            // A parameter binding is the frame's own only when it names that function.
            if (binding != nullptr && (binding->record.kind != BindingRef::Kind::Parameter ||
                                       binding->record.declaration != frame->function)) {
                return std::nullopt;
            }
            ConstValue value;
            value.known = true;
            value.value = found->second;
            return value;
        }
        return std::nullopt;
    }

    /// The compile-time value a `constas` parameter of an enclosing body holds, when `node` reads
    /// that parameter by name and no declaration of the body the walk is in stands over the name.
    std::optional<ConstValue> forwardedConstantOf(const gct::Node *node) const {
        if (node == nullptr || node->type() != gct::NodeKind::DREF) {
            return std::nullopt;
        }
        return forwardedConstantOfName(node->name());
    }

    /// The data a name the body reads holds for a literal array's elements: a `constas`
    /// parameter's value, or a value binding the walk knows as a constant (a local or module
    /// `let`). The builder fills a written array with the same value, so the checked elements
    /// read it here.
    camel::core::data::data_ptr_t constantDataOfName(const std::string &written) const {
        if (const auto forwarded = forwardedConstantOfName(written);
            forwarded.has_value() && forwarded->known) {
            return forwarded->value;
        }
        if (const Binding *binding = lookupValueBinding(moduleLevelName(written));
            binding != nullptr && binding->constant.has_value() && binding->constant->known) {
            return binding->constant->value;
        }
        return nullptr;
    }

    ArgView
    argumentView(const gct::node_ptr_t &child, const std::optional<std::string> &name) const {
        ArgView arg;
        arg.node = child;
        if (child == nullptr) {
            arg.missing = true;
            return arg;
        }
        // An operand block around a literal (`[sh[0], ks[0], oh, ow]`) hands on the value at
        // its end, and that value carries the literal's elements: the block has no type or
        // constant of its own, while the array it computes has both its type and the positions
        // its computed elements leave open.
        gct::node_ptr_t literalSource = child;
        if (child->type() == gct::NodeKind::EXEC && child->operands()) {
            while (literalSource != nullptr && literalSource->type() == gct::NodeKind::EXEC &&
                   literalSource->operands() && literalSource->size() > 0) {
                literalSource = literalSource->back();
            }
        }
        arg.type = recordedTypeOf(child);
        if (arg.type != nullptr) {
            // A call whose declaration leaves its exit open states no result type of its own:
            // the concrete type recorded on it is the one its checked body's direct return
            // states, which for a `match type`/`static for` body can read a parameter binding
            // (`P = Model`) while the value is the tree that match built. Fitting the enclosing
            // call from that type binds its variables from a false concrete type (`tree_unzip`
            // gets `R = Model` for a tree of triples). The argument is open to the fit.
            const gct::TypedTree::TypedNode *record = findRecord(child);
            const gct::TypedTree::ResolutionRecord *resolution =
                record != nullptr ? record->resolution.get() : nullptr;
            const camel::core::type::FunctionType *signature =
                record != nullptr ? record->selected.signature : nullptr;
            if (resolution != nullptr && signature != nullptr && !signature->hasExitType() &&
                (resolution->status == gct::TypedTree::ResolutionRecord::Status::Selected ||
                 resolution->status == gct::TypedTree::ResolutionRecord::Status::Undecided)) {
                arg.type = nullptr;
            }
        }
        if (arg.type != nullptr && !isConcrete(arg.type) && !typeBindings_.empty()) {
            // A use inside an instance reads the type the template walk recorded under the
            // instance's bindings: the argument is the concrete type the call is made at.
            if (Type *bound = camel::core::type::substituteTypeVars(arg.type, typeBindings_);
                bound != nullptr) {
                arg.type = bound;
            }
        }
        if (arg.type == nullptr) {
            // A cast to a type written with a type variable keeps no concrete record (the builder
            // reads the written target to tell a literal converted to `T` from a concrete cast);
            // where the cast stands as an argument, its target under the instance's bindings is
            // the type the argument has.
            if (Type *cast = resolvedCastTypeOf(child); cast != nullptr) {
                arg.type = cast;
            }
        }
        if (arg.type == nullptr && literalSource != child && literalSource != nullptr) {
            // An operand block (`[i]` with a computed element) hands on its last child, and the
            // block itself records no type: the value node is where the type the call matches is.
            arg.type = recordedTypeOf(literalSource);
        }
        if (arg.type == nullptr && child->type() == gct::NodeKind::LINK) {
            // A call the declaration's position fixes (blockArgumentPositions) records no type
            // of its own while its candidates are still open; the position is then the type the
            // enclosing call matches, the same position the builder builds the argument under.
            if (Type *position = recordedExpectedOf(child);
                position != nullptr && isConcrete(position)) {
                arg.type = position;
            }
        }
        arg.name = name;
        if (arg.type != nullptr && arg.type->code() == TypeCode::Function &&
            child->type() == gct::NodeKind::DREF) {
            arg.defaults = argumentDeclarationDefaults(child->name());
        }
        arg.left = child->type() == gct::NodeKind::SPRD;
        ConstValue value;
        if (literalConstant(literalSource, value)) {
            if (literalSource == child) {
                arg.literalData = true;
                arg.value       = value;
            } else if (value.value != nullptr && value.value->type()->code() == TypeCode::Array) {
                // A literal with computed elements is not a constant, but its array value says
                // which positions are written constants and which the expression fills: the
                // rule's inference reads the length and the constant positions as statics.
                arg.value.value = value.value;
            }
        } else if (auto forwarded = forwardedConstantOf(child); forwarded.has_value()) {
            // A `constas` parameter the body passes on by name: the value the instance key or the
            // call gave it, with no DATA node of its own. The name is not a value binding of the
            // body (the instance signature drops the `constas` parameter), so the type the value
            // carries stands for the argument's.
            arg.value = *forwarded;
            if (arg.type == nullptr && forwarded->value != nullptr) {
                arg.type = forwarded->value->type();
            }
        } else if (child->type() == gct::NodeKind::DREF) {
            // A `let` bound to a literal is the constant the graph builder sees as this
            // argument's static data; a rule whose type follows a constant scalar operand reads
            // it as one. The binding stands for the name in this body, so a parameter or a
            // written-over binding of the same name carries no constant.
            const std::string name = moduleLevelName(child->name());
            if (const Binding *binding = lookupValueBinding(name);
                binding != nullptr && binding->constant.has_value() && binding->constant->known) {
                arg.value = *binding->constant;
            }
        }
        return arg;
    }

    /// A call's ordinary arguments as the matcher reads them. A rest spread `...ts` whose
    /// operand is a known tuple forwards that tuple's elements: the call receives each element as
    /// an ordinary argument, the same expansion the builder makes when it builds the call. A
    /// spread the checker cannot lay out stays one left argument for the builder.
    void appendArgumentViews(
        std::vector<ArgView> &args, const gct::node_ptr_t &child,
        const std::optional<std::string> &name) {
        if (child != nullptr && child->type() == gct::NodeKind::SPRD) {
            Type *pack = nullptr;
            if (child->size() > 0) {
                const gct::node_ptr_t &operand = child->at(0);
                if (operand != nullptr) {
                    if (operand->type() == gct::NodeKind::DREF) {
                        pack = lookupValueType(moduleLevelName(operand->name()));
                    }
                    if (pack == nullptr) {
                        pack = recordedTypeOf(operand);
                    }
                    if (pack == nullptr) {
                        pack = nodeValueType(operand);
                    }
                }
            }
            if (pack != nullptr && pack->code() == TypeCode::Tuple) {
                const auto *tuple = tt::as_ptr<camel::core::type::TupleType>(pack);
                for (size_t i = 0; i < tuple->size(); ++i) {
                    ArgView element;
                    element.node = child;
                    element.type = tuple->typeAt(i);
                    args.push_back(std::move(element));
                }
                return;
            }
        }
        args.push_back(argumentView(child, name));
    }

    Resolution resolveSite(const UseSite &site) {
        TypeOracleAdapter typeOracle(*this);
        LiteralConditionOracle literalConditionOracle(&Impl::operatorIdentityOf, this);
        TypeConditionOracle conditionOracle(*this);
        // A call written with an operator group's name (`len(xs)`, `encode(v)`, a program overload
        // of `range`) is an operator use site: its candidates' conditions are walked and answered
        // here so a build-time evaluation finds the records the shared evaluator reads and an
        // operator only one candidate fits is recorded as selected. A condition of an operator the
        // program declares keeps the literal layer's answer, and an answer that leaves several
        // candidates or none does not choose the operator: the site keeps the literal layer's
        // reading of the conditions (the build below) and the builder's operator selection
        // decides, as before.
        conditionOracle.operatorSite  = site.kind == UseSiteKind::Operator || site.operatorSite;
        const bool typeLayerCondition = site.kind == UseSiteKind::Call ||
                                        site.kind == UseSiteKind::ExplicitTypeApplication ||
                                        site.kind == UseSiteKind::Operator;
        WalkConstOracle constOracle(
            [this](const gct::Node *node) { return forwardedConstantOf(node); });
        ResolveEnv env;
        env.user       = &module;
        env.tree       = &tree;
        env.names      = &names;
        env.candidates = candidates;
        env.conditions = typeLayerCondition
                             ? static_cast<ConditionOracle *>(&conditionOracle)
                             : static_cast<ConditionOracle *>(&literalConditionOracle);
        env.constants  = &constOracle;
        env.types      = &typeOracle;
        env.exitTypeOf = [](void *context, const Candidate &candidate) -> Type * {
            return static_cast<Impl *>(context)->exitTypeForCandidate(candidate);
        };
        env.exitContext = this;
        env.templateOf  = [](void *context,
                             const gct::Node *function) -> const camel::compile::Template  *{
            auto *self = static_cast<Impl *>(context);
            if (function == nullptr) {
                return nullptr;
            }
            const camel::compile::name::ModuleNames *moduleNames = self->names.find(&self->module);
            if (moduleNames == nullptr) {
                return nullptr;
            }
            for (const camel::compile::TemplatePtr &tmpl : moduleNames->templates) {
                if (tmpl != nullptr && tmpl->func == function) {
                    return tmpl.get();
                }
            }
            return nullptr;
        };
        env.templateContext = this;
        env.recordOf        = [](void *context,
                                 const gct::Node *node) -> const gct::TypedTree::TypedNode        *{
            return static_cast<Impl *>(context)->findSelectionRecord(node);
        };
        env.recordContext = this;
        env.constantOfName = [](void *context,
                                const std::string &name) -> camel::core::data::data_ptr_t {
            return static_cast<Impl *>(context)->constantDataOfName(name);
        };
        env.constantContext = this;
        env.computedLiteralAtPosition =
            [](void *context, const gct::Node *literal, Type *expected) -> bool {
            return static_cast<Impl *>(context)->computedLiteralAtPosition(literal, expected);
        };
        env.computedLiteralContext = this;
        env.declaringModules       = instanceDepth_ > 0;
        env.operatorSets     = &operatorCandidateSets_;
        Resolution resolution = resolveOverload(site, env);
        if (conditionOracle.operatorSite &&
            (resolution.status == Resolution::Status::Ambiguous ||
             resolution.status == Resolution::Status::NoMatch ||
             resolution.status == Resolution::Status::UnmetCondition)) {
            // The condition answers singled out no operator candidate or several. An operator's
            // choice and its refusal are the builder's: the literal layer's answers are all the
            // checker records for the site, so the builder's operator selection runs exactly as
            // it did when the conditions were not answered here.
            env.conditions = static_cast<ConditionOracle *>(&literalConditionOracle);
            resolution     = resolveOverload(site, env);
        }
        fillCallFacts(site, env, resolution);
        return resolution;
    }

    /// The report the graph builder would give for this call or operator, kept on the checker so
    /// an expression written only in a `typeof` operand can report the refusal itself.
    void rememberNoMatching(
        const gct::node_ptr_t &node, const UseSite &site, const Resolution &resolution) {
        if (node == nullptr || noMatchingReports_.contains(node)) {
            return;
        }
        const auto types = [](const std::vector<ArgView> &args) {
            std::string text;
            for (size_t i = 0; i < args.size(); ++i) {
                if (i != 0) {
                    text += ", ";
                }
                Type *type = args[i].type;
                text += type != nullptr ? type->toString() : std::string("?");
            }
            return text;
        };
        NoMatchingReport report;
        report.argumentTypes = "<" + types(site.withArgs) + "> (" + types(site.normArgs) + ")";
        if (site.kind == UseSiteKind::Operator) {
            if (const char *symbol = camel::core::operatorSymbolOf(site.name)) {
                report.argumentTypes += "; operator '";
                report.argumentTypes += symbol;
                report.argumentTypes += "' is not defined for these operand types";
            }
        }
        report.overloads = "\n    ";
        for (const Candidate &candidate : resolution.candidates) {
            std::string label = candidate.ruleUri;
            if (label.empty() && candidate.declaration != nullptr) {
                label = candidate.declaration->name;
            } else if (
                label.empty() && candidate.node != nullptr &&
                (candidate.node->type() == gct::NodeKind::DECL ||
                 candidate.node->type() == gct::NodeKind::FUNC ||
                 candidate.node->type() == gct::NodeKind::NREF ||
                 candidate.node->type() == gct::NodeKind::DREF)) {
                label = candidate.node->name();
            }
            if (!candidate.moduleName.empty() && !label.empty()) {
                label = candidate.moduleName + "::" + label;
            }
            if (candidate.signature == nullptr) {
                continue;
            }
            if (!label.empty()) {
                report.overloads += label + ": ";
            }
            report.overloads += candidate.signature->toString() + "\n    ";
        }
        report.overloads += "\n";
        noMatchingReports_.emplace(node, std::move(report));
    }

    /// Write the constants the checker folded for one call and its arguments. The graph builder
    /// reads them from these records instead of folding the written expressions again; a call in
    /// the private overlay publishes them to its tree as the builder reads the tree's record.
    void recordCallFacts(
        const gct::node_ptr_t &node, const UseSite &site, const Resolution &resolution) {
        const auto hasValue = [](const camel::core::type::StaticArg &arg) {
            return arg.value.has_value() || arg.elements.has_value();
        };
        const auto publish = [&](const gct::node_ptr_t &at) {
            if (overlayDepth_ <= 0 || at == nullptr) {
                return;
            }
            gct::Tree *factTree = gct::Tree::of(at);
            if (factTree == nullptr || factTree->idOf(at) == gct::Tree::kInvalidNodeId) {
                return;
            }
            gct::TypedTree::TypedNode &published = factTree->typed().entry(factTree->idOf(at));
            if (gct::TypedTree::TypedNode *record = writableRecord(at); record != nullptr) {
                published.staticArg    = record->staticArg;
                published.ruleSetValue = record->ruleSetValue;
            }
        };
        if (resolution.staticArg.has_value() && hasValue(*resolution.staticArg)) {
            if (gct::TypedTree::TypedNode *record = writableRecord(node); record != nullptr) {
                record->staticArg = resolution.staticArg;
                publish(node);
            }
        }
        const auto recordArguments = [&](const std::vector<ArgView> &args,
                                         const std::vector<camel::core::type::StaticArg> &statics) {
            for (size_t i = 0; i < args.size() && i < statics.size(); ++i) {
                if (!hasValue(statics[i])) {
                    continue;
                }
                if (gct::TypedTree::TypedNode *record = writableRecord(args[i].node);
                    record != nullptr) {
                    record->staticArg = statics[i];
                    publish(args[i].node);
                }
            }
        };
        recordArguments(site.normArgs, resolution.normStatics);
        recordArguments(site.withArgs, resolution.withStatics);
        for (size_t i = 0; i < site.withArgs.size() && i < resolution.withRuleSets.size(); ++i) {
            if (!resolution.withRuleSets[i].has_value()) {
                continue;
            }
            if (gct::TypedTree::TypedNode *record = writableRecord(site.withArgs[i].node);
                record != nullptr) {
                record->ruleSetValue = *resolution.withRuleSets[i];
                publish(site.withArgs[i].node);
            }
        }
    }

    void recordResolution(
        const gct::node_ptr_t &node, const UseSite &site, const Resolution &resolution) {
        const UseSiteKind kind = site.kind;
        resolverCandidates_ += resolution.candidates.size();
        if (const Candidate *candidate = resolution.selectedCandidate(); candidate != nullptr) {
            gct::TypedTree::SelectedDecl selected;
            const auto identity = [&]() -> const void * {
                if (candidate->nativeRule != nullptr) {
                    return candidate->nativeRule;
                }
                if (candidate->declaration != nullptr) {
                    return candidate->declaration;
                }
                return candidate->node;
            };
            switch (candidate->form) {
            case Candidate::Form::CamelFunction:
            case Candidate::Form::NativeFunction:
                selected.kind        = gct::TypedTree::SelectedDecl::Kind::Function;
                selected.declaration = identity();
                break;
            case Candidate::Form::CamelGeneric:
            case Candidate::Form::NativeGeneric:
                selected.kind        = gct::TypedTree::SelectedDecl::Kind::Template;
                selected.declaration = identity();
                break;
            case Candidate::Form::OperatorRule:
                selected.kind = gct::TypedTree::SelectedDecl::Kind::Rule;
                selected.declaration =
                    candidate->nativeRule != nullptr ? candidate->nativeRule : identity();
                break;
            case Candidate::Form::OperatorGroup:
                selected.kind        = gct::TypedTree::SelectedDecl::Kind::Operator;
                selected.declaration = candidate->operGroup != nullptr
                                           ? static_cast<const void *>(candidate->operGroup)
                                           : identity();
                break;
            }
            if (candidate->localValue && kind == UseSiteKind::Call) {
                // The one function a function-typed local value carries, read for a call: no
                // declaration stands under the written name, the selected function is the record's
                // signature and the value's own node is the record's selectedNode. A value use of
                // the same binding names a function value and keeps the function kind.
                selected.kind        = gct::TypedTree::SelectedDecl::Kind::CallValue;
                selected.declaration = nullptr;
            }
            // A call that reaches an operator group by its name (`print`, `slice`, `len`) keeps
            // the group identity the graph builder and the shared evaluator read (the selected
            // rule, its kernel, the null test); the site's kind says it is an ordinary call.
            if (kind == UseSiteKind::Operator || site.operatorSite) {
                selected.resolvedOperator = resolution.resolvedOperator;
            }
            selected.signature             = resolution.selectedSignature;
            selected.graphSignature        = resolution.graphSignature;
            selected.graphSignatureRefused = candidate->form == Candidate::Form::NativeGeneric &&
                                             resolution.graphSignature == nullptr;
            selected.nativeUri             = candidate->nativeUri;
            recordSelected(node, selected);
            recordPending(node, resolution.pending);
        } else if (resolution.pending) {
            recordPending(node, true);
        }
        if (resolution.status == Resolution::Status::NoMatch &&
            (kind == UseSiteKind::Call || kind == UseSiteKind::Operator ||
             kind == UseSiteKind::Predicate || kind == UseSiteKind::ExplicitTypeApplication)) {
            rememberNoMatching(node, site, resolution);
        }
        // A selected call records the result type this stage can state, a condition's predicate
        // call included: its selection and result type stay in the private overlay (the tree
        // publishes only the selection), so an operator written over the predicate's answer
        // (`!is_array::<T>()`) fits against the type the predicate states.
        if (resolution.resultType != nullptr) {
            Type *stated = resolution.resultType;
            if (!isConcrete(stated)) {
                // A result written through a type function (`Vjp<F>`, `ValueAndGradient<F>`) or a
                // `typeof` resolved here: the type the builder reads is the one that function
                // gives, not the application still written in the declaration.
                if (Type *resolved = resolveTypeOf(stated, node); resolved != nullptr) {
                    stated = resolved;
                }
            }
            recordType(node, stated);
        }
        // The resolution's shape, beside the selected declaration and signature: the graph
        // builder reads the status, ambiguity/unmet wording, stage, literal adaptation and the
        // generic instance's bindings from this record instead of resolving the site again.
        if (kind != UseSiteKind::Predicate || publishConditionRecords_) {
            auto facts = std::make_shared<gct::TypedTree::ResolutionRecord>();
            // The parameter slots the selected declaration's written defaults filled for this
            // call: the record states the selected declaration and each default's value and
            // source (the declaration's written default), so the graph builder fills the call
            // from the record and never looks a default up by name or URI.
            facts->filledDefaults = resolution.filledDefaults;
            // A value position the declaration cannot fill: the parameter without a default and
            // the declaration it belongs to, so the graph builder reports it from this record.
            facts->refusedFill = resolution.refusedFill;
            facts->conditionProblem = resolution.conditionProblem;
            // A call the fit left open still records its native candidates' implementation URI and
            // signature when those candidates agree on one URI: the body reader reads the
            // operator's facts from this record instead of fitting the call again. The candidate
            // whose written signature takes the call's `with` count is the one recorded; where the
            // candidates leave no such choice the call stays unread.
            if (resolution.status == Resolution::Status::Undecided) {
                std::string openUri;
                bool ambiguous = false;
                std::vector<const FunctionType *> natives;
                for (const Candidate &candidate : resolution.candidates) {
                    if (candidate.nativeUri.empty()) {
                        continue;
                    }
                    if (openUri.empty()) {
                        openUri = candidate.nativeUri;
                    } else if (openUri != candidate.nativeUri) {
                        ambiguous = true;
                    }
                    natives.push_back(candidate.signature);
                }
                if (!openUri.empty() && !ambiguous) {
                    const FunctionType *chosen = nullptr;
                    size_t matching            = 0;
                    for (const FunctionType *native : natives) {
                        if (native != nullptr &&
                            static_cast<size_t>(native->withTypesCount()) == site.withArgs.size()) {
                            chosen = native;
                            ++matching;
                        }
                    }
                    if (matching == 1) {
                        facts->openNative =
                            gct::TypedTree::ResolutionRecord::OpenNative{openUri, chosen};
                    }
                }
            }
            switch (resolution.status) {
            case Resolution::Status::NoMatch:
                facts->status = gct::TypedTree::ResolutionRecord::Status::NoMatch;
                break;
            case Resolution::Status::Selected:
                facts->status = gct::TypedTree::ResolutionRecord::Status::Selected;
                break;
            case Resolution::Status::Ambiguous:
                facts->status = gct::TypedTree::ResolutionRecord::Status::Ambiguous;
                break;
            case Resolution::Status::UnmetCondition:
                facts->status = gct::TypedTree::ResolutionRecord::Status::UnmetCondition;
                break;
            case Resolution::Status::Undecided:
                facts->status = gct::TypedTree::ResolutionRecord::Status::Undecided;
                break;
            case Resolution::Status::ConditionError:
                facts->status = gct::TypedTree::ResolutionRecord::Status::ConditionError;
                break;
            }
            facts->candidateCount = static_cast<std::uint32_t>(resolution.candidates.size());
            facts->initialAdapted      = resolution.initialAdapted;
            facts->literalRetryAdapted = resolution.literalRetryAdapted;
            facts->operatorProgram     = resolution.operatorProgram;
            // A compound write is the `a = a op b` assignment: the plain operator's value has to
            // fit the place the write rebinds. The target's type is the one the fit read the
            // place with (the type a `var` holds), so the answer is the checker's; the record
            // carries it and the graph builder does not compare the types again.
            if (site.compoundWrite && resolution.status == Resolution::Status::Selected &&
                !site.normArgs.empty() && site.normArgs[0].type != nullptr &&
                resolution.resultType != nullptr) {
                facts->compoundResultFitsTarget =
                    site.normArgs[0].type->assignableFrom(resolution.resultType);
            }
            facts->ambiguity           = resolution.ambiguity;
            facts->unmetConditions     = resolution.unmetConditions;
            facts->bindings            = resolution.instanceBindings;
            facts->typeBindings        = resolution.typeBindings;
            if (const Candidate *selectedCandidate = resolution.selectedCandidate();
                selectedCandidate != nullptr) {
                facts->selectedNode            = selectedCandidate->node;
                facts->selectedTemplate        = selectedCandidate->templateDecl;
                facts->selectedSourceSignature = selectedCandidate->signature;
                // The selected declaration's stable identity: the module that declares it and its
                // ordinal in that module's name table. A declaration the table does not hold (a
                // local function's node, a native declaration read from a built-in's fallback)
                // keeps the node and the signature above as its identity.
                if (const camel::compile::name::Declaration *declaration =
                        selectedCandidate->declaration;
                    declaration != nullptr && declaration->module != nullptr) {
                    if (const camel::compile::name::ModuleNames *declared =
                            names.find(declaration->module);
                        declared != nullptr &&
                        declaration->ordinal < declared->declarations.size() &&
                        declared->declarations[declaration->ordinal].get() == declaration) {
                        facts->selectedModule             = declaration->module;
                        facts->selectedDeclarationOrdinal = declaration->ordinal;
                    }
                }
                if (selectedCandidate->form == Candidate::Form::CamelFunction) {
                    facts->checkedBody =
                        selectedCandidate->declaration != nullptr
                            ? selectedCandidate->declaration->definition
                            : (selectedCandidate->node != nullptr &&
                                       selectedCandidate->node->type() == gct::NodeKind::FUNC
                                   ? selectedCandidate->node
                                   : nullptr);
                } else if (
                    selectedCandidate->form == Candidate::Form::CamelGeneric &&
                    selectedCandidate->templateDecl != nullptr &&
                    isResourceGenericTemplate(*selectedCandidate->templateDecl)) {
                    // A resource-generic template has no type parameters: its declaration's body
                    // is the one body every instance is checked from, so a build-time call can
                    // read it. The builder still instantiates the call for the resources its
                    // arguments carry; this record only names the body a shared evaluator runs.
                    facts->checkedBody = selectedCandidate->declaration != nullptr
                                             ? selectedCandidate->declaration->definition
                                             : selectedCandidate->node;
                }
            }
            // The same node is walked once per round of a static loop and each round's answer
            // replaces the site's record: the answer of each round stays on the record by its
            // round path (the bindings the round checked with and the copy it selected), so a
            // reader in a round finds that round's answer and a reader outside the round path
            // finds the last round's in `bindings` and `checkedBody`.
            if (!typeOfRounds_.empty()) {
                facts->rounds[typeOfRounds_] = gct::TypedTree::ResolutionRecord::RoundAnswer{
                    resolution.instanceBindings,
                    facts->checkedBody};
            }
            if (gct::TypedTree::TypedNode *record = writableRecord(node); record != nullptr) {
                gct::Tree *recordTree = gct::Tree::of(node);
                const auto keepRounds = [&](const gct::TypedTree::ResolutionRecord &older) {
                    for (const auto &[path, answer] : older.rounds) {
                        auto [kept, inserted] = facts->rounds.try_emplace(path, answer);
                        if (!inserted && kept->second.checkedBody == nullptr &&
                            sameTypeBindings(kept->second.bindings, answer.bindings)) {
                            kept->second.checkedBody          = answer.checkedBody;
                            kept->second.copyBindings         = answer.copyBindings;
                            kept->second.copyGenericOverrides = answer.copyGenericOverrides;
                            kept->second.copyKey              = answer.copyKey;
                            kept->second.copyType             = answer.copyType;
                        }
                    }
                };
                if (record->resolution != nullptr) {
                    keepRounds(*record->resolution);
                }
                if (recordTree != nullptr) {
                    const gct::TypedTree &target =
                        recordTree == &tree ? *typed : recordTree->typed();
                    const gct::TypedTree::TypedNode *published =
                        target.find(recordTree->idOf(node));
                    if (published != nullptr && published->resolution != nullptr &&
                        published->resolution != facts) {
                        keepRounds(*published->resolution);
                    }
                }
                record->resolution = facts;
                // A call inside an instance copy, or inside a static form the normal pass leaves
                // to the builder, is checked in the private overlay. The graph builder reads the
                // call's resolution and selected declaration from the tree record, as it does
                // for every call the normal pass checked; publish that answer there without
                // publishing the body's types, which stay the builder's own reading. A call
                // written with an operator group's name is a call the builder builds from this
                // record as well (its native rule or program body, and the operator identity a
                // build-time evaluation reads); predicates are not builder decisions.
                const bool builderCall = kind == UseSiteKind::Call ||
                                         kind == UseSiteKind::ExplicitTypeApplication ||
                                         kind == UseSiteKind::Operator;
                const bool conditionAnswer =
                    publishConditionRecords_ && kind == UseSiteKind::Predicate;
                if (overlayDepth_ > 0 && (captureIdentitiesToTree_ || publishConditionRecords_) &&
                    (builderCall || conditionAnswer) && recordTree != nullptr &&
                    (recordTree == &tree || publishConditionRecords_)) {
                    gct::TypedTree &target = recordTree == &tree ? *typed : recordTree->typed();
                    gct::TypedTree::TypedNode &published = target.entry(recordTree->idOf(node));
                    published.resolution                 = facts;
                    published.selected                   = record->selected;
                }
            }
        }
        if ((kind == UseSiteKind::Operator || site.operatorSite) &&
            resolution.selectedCandidate() != nullptr) {
            operatorIdentities_[node] = resolution.resolvedOperator;
        }
        recordCallFacts(node, site, resolution);
    }

    /// A rest/with-rest call selected by the resolver: one call expansion is one instance -- the
    /// declaration body under the concrete argument types -- so the checker asks the instance
    /// table for its checked copy, the same copy the builder builds inline at the call; the key
    /// carries the expanded argument type table. The body's captures are reported here and its
    /// other diagnostics stay private for the builder's answer. Ordinary and generic
    /// rest, with-rest (the `with` pack), simple `with` arguments and literal `constas` are
    /// covered; pending results, guards, pipes, nested templates, resources, non-literal `constas`
    /// and failed completions are left to the builder with their skip reason.
    void requestRestAtUse(
        const UseSite &site, const Resolution &resolution, const Candidate &candidate,
        const camel::compile::Template *tmpl,
        const camel::core::type::type_bindings_t &resolvedBindings,
        const std::vector<std::pair<std::string, camel::core::type::Type *>> &genericOverrides) {
        if (!restRequestEligible(site, resolution, candidate, tmpl, tree)) {
            return;
        }
        const camel::core::type::FunctionType *signature = tmpl->funcType;
        const BindingPlan plan = planBinding(site, resolution.candidates);
        BoundArguments bound;
        if (!completeForCandidate(plan, site, candidate, bound, false)) {
            return;
        }
        const RestPacks packs = restPacksOf(signature, bound.withArgs, bound.normArgs);
        if (bound.withArgs.size() < packs.fixedWith ||
            bound.normArgs.size() < packs.fixedOrdinary) {
            return;
        }
        std::map<std::string, camel::core::data::data_ptr_t> constas;
        camel::core::type::ExtentValues extents;
        if (!restConstasValues(signature, bound.normArgs, constas, extents)) {
            return;
        }
        const camel::core::type::type_bindings_t fullBindings = resolvedBindings;
        camel::core::type::FunctionType *instanceType =
            camel::core::type::instantiateFunctionType(tmpl->funcType, fullBindings, &extents);
        if (instanceType == nullptr) {
            return;
        }
        instanceType = withConcreteGenericValueParameters(instanceType, genericOverrides);
        // A declaration that writes no result type (`tree_map`'s match over its shape) states it
        // by its body at the call: the walk below reads it from the body the call expands, and
        // the result is recorded on the call once the walk is done. A result the declaration
        // does write but the instance still leaves open is not guessed here.
        const RestExit exit = restExitOf(resolution.resultType, instanceType, signature);
        if (exit.type == nullptr && !exit.fromBody) {
            return;
        }
        camel::core::type::OpenFunctionType *synthetic = restCallSignature(
            signature,
            fullBindings,
            extents,
            packs.withTypes,
            packs.restTypes,
            constas,
            exit.type);
        if (synthetic == nullptr) {
            return;
        }
        const std::vector<std::string> expandedArgs = expandedArgumentTypes(packs.expanded());
        gct::Tree *owner             = gct::Tree::of(tmpl->func);
        gct::TypedBodySource *source = owner != nullptr ? owner->typedBodySource() : nullptr;
        if (source == nullptr) {
            return;
        }
        const std::string declaringModule = declaringModuleIdentityOf(tmpl);
        // The expansion is the instance the builder builds: the same key, the expanded argument
        // type table included, so both sides find the one checked copy.
        const InstanceKey instanceKey = instanceKeyAtUse(
            declaringModule,
            tmpl,
            fullBindings,
            constas,
            generics != nullptr ? &generics->table : nullptr,
            constasFrames_,
            &expandedArgs);
        // The guard names the declaration, its overload and the call's expanded signature: the
        // instance type is the call's concrete type, so it is the identity text, where two
        // modules' same-named types are two signatures.
        const std::string guardKey = restGuardKeyOf(declaringModule, tmpl, instanceType);
        if (!canWalkInstance(guardKey, tmpl)) {
            return;
        }
        // The checker's own request: the capture walk runs with the instance body as its lexical
        // root and sends its capture diagnostics to the declaring module's sink.
        if (requestCheckedInstance(tmpl, guardKey, source, [&](gct::TypedBodySource *bodySource) {
                return bodySource->restFunction(
                    tmpl->func,
                    synthetic,
                    fullBindings,
                    instanceKey.text,
                    &constas,
                    site.node);
            }) == nullptr) {
            return;
        }
        // A declaration that writes no result type states it by its body: the record the
        // expansion was checked into carries it, and the call records it here.
        const InstanceRecord *record =
            generics != nullptr ? generics->table.find(instanceKey.text) : nullptr;
        Type *inferredExit = exit.fromBody && record != nullptr ? record->resultType : nullptr;
        if (inferredExit != nullptr) {
            recordType(site.node, inferredExit);
            recordPending(site.node, false);
        }
    }

    /// The compile-time callable a `with` parameter of a call receives: a generic template (or a
    /// group of generic overloads) or an overload group, whose name the graph builder expands at
    /// each call inside the declaration's body instead of passing as a value. `identity` is the
    /// declaration identity text the instance key carries; `boundTypes` are the types of the
    /// `with` arguments its value binds (the parameter's type in the instance is their tuple).
    struct CallableWithArg {
        std::string identity;
        std::vector<camel::core::type::Type *> boundTypes;
    };

    /// The module identity text a declaration's name is written in.
    std::string declarationModuleIdentity() const {
        return module.context() != nullptr ? module.context()->moduleIdentity(module)
                                           : module.name();
    }

    /// The nearest named function `node` is written in. A lambda carries no name and claims
    /// nothing, so the walk goes out through it; null outside every named function (the module's
    /// top level). Read from the tree's own map, never by scanning nodes.
    const gct::Node *enclosingNamedFunctionOf(const gct::Node *node) const {
        const gct::Tree *owner = node != nullptr ? gct::Tree::of(node) : nullptr;
        if (owner == nullptr) {
            return nullptr;
        }
        for (const gct::Node *func = owner->enclosingFunctionOf(node); func != nullptr;
             func                  = owner->enclosingFunctionOf(func)) {
            if (!func->name().empty()) {
                return func;
            }
        }
        return nullptr;
    }

    /// The place a named function carries in the identity of every declaration written in its
    /// body: its name and which same-named named function its enclosing declaration holds it is
    /// (`helper[2]`), in registration order. Read once from the node and kept, so every use, and
    /// every later walk of the same node, reads the same place.
    std::string namedFunctionPlaceOf(const gct::Node *func) {
        if (func == nullptr) {
            return {};
        }
        if (const auto known = namedFunctionPlaces_.find(func);
            known != namedFunctionPlaces_.end()) {
            return known->second;
        }
        const gct::Tree *owner    = gct::Tree::of(func);
        const gct::Node *parent   = enclosingNamedFunctionOf(func);
        const std::string &name   = func->name();
        const std::size_t ordinal = ++namedFunctionCounts_[{owner, parent, name}];
        const std::string place   = name + "[" + std::to_string(ordinal) + "]";
        namedFunctionPlaces_.emplace(func, place);
        return place;
    }

    /// The chain of the named functions a declaration is written in, each its `name[ordinal]`
    /// place, outermost first (`first[1].inner[2]`); `@` outside every named function (a module
    /// top level).
    std::string enclosingDeclarationChain(const gct::Node *declaration) {
        std::string chain;
        const gct::Tree *owner = declaration != nullptr ? gct::Tree::of(declaration) : nullptr;
        for (const gct::Node *func = owner != nullptr ? owner->enclosingFunctionOf(declaration)
                                                      : nullptr;
             func != nullptr;
             func = owner->enclosingFunctionOf(func)) {
            if (func->name().empty()) {
                continue; // a lambda carries no name and claims nothing
            }
            const std::string one = namedFunctionPlaceOf(func);
            chain                 = chain.empty() ? one : one + "." + chain;
        }
        return chain.empty() ? "@" : chain;
    }

    /// The identity text a local function or function group declaration carries: the module's and
    /// the group's name (`module::bump`) and the declaration's own place -- the chain of the named
    /// functions it is written in and which same-named local group of the innermost body it is, in
    /// declaration order. Two groups of one name in one body are two declarations, whatever block
    /// of the body each is written in; a group's place moves with neither the process nor the
    /// source's earlier lines.
    std::string computeDeclarationIdentity(const gct::Node *declaration) {
        const std::string &name   = declaration->name();
        const gct::Node *body     = enclosingNamedFunctionOf(declaration);
        const std::size_t ordinal = ++localGroupCounts_[{gct::Tree::of(declaration), body, name}];
        return camel::compile::callableIdentityText(declarationModuleIdentity(), name) + "#" +
               enclosingDeclarationChain(declaration) + "." + std::to_string(ordinal);
    }

    /// Registers a local function or function group declaration in the scope that declares it and
    /// returns the identity text its uses carry. `scope` is the scope the name is declared in, or
    /// null for a module shadow (a function written in a top-level expression block, which the
    /// builder holds in its root scope: all same-named shadows are one group). The first
    /// declaration of a group computes the text from the scope chain it is written in; the other
    /// nodes of the group, and every later walk of the same node, read it from the declaration.
    const std::string &registerLocalDeclaration(const gct::Node *declaration, Scope *scope) {
        if (declaration == nullptr || declaration->name().empty()) {
            static const std::string none;
            return none;
        }
        if (const auto known = localDeclarationIdentities_.find(declaration);
            known != localDeclarationIdentities_.end()) {
            return known->second;
        }
        const std::string &name = declaration->name();
        std::string identity;
        if (scope != nullptr) {
            if (const auto group = scope->localIdentities.find(name);
                group != scope->localIdentities.end()) {
                identity = group->second;
            }
        } else if (
            const auto shadow = shadowDeclarationIdentities_.find(name);
            shadow != shadowDeclarationIdentities_.end()) {
            identity = shadow->second;
        }
        if (identity.empty()) {
            identity = computeDeclarationIdentity(declaration);
        }
        if (scope != nullptr) {
            scope->localIdentities.emplace(name, identity);
        } else {
            shadowDeclarationIdentities_.emplace(name, identity);
        }
        return localDeclarationIdentities_.emplace(declaration, std::move(identity)).first->second;
    }

    /// The identity text of the local function or function group a name lookup resolved: the text
    /// its declaration was registered with, read from the declaration's node. A node no walk
    /// registered in this tree (a declaration the checker reads without its walk having run) is
    /// given its text here, once.
    const std::string &localGroupIdentityOf(const std::vector<const gct::Node *> &local) {
        for (const gct::Node *one : local) {
            if (one == nullptr) {
                continue;
            }
            if (const auto known = localDeclarationIdentities_.find(one);
                known != localDeclarationIdentities_.end()) {
                return known->second;
            }
        }
        const gct::Node *declaration = local.empty() ? nullptr : local.back();
        if (declaration == nullptr) {
            static const std::string none;
            return none;
        }
        const std::string identity = computeDeclarationIdentity(declaration);
        return localDeclarationIdentities_.emplace(declaration, identity).first->second;
    }

    /// Writes the declaration identity a compile-time callable `with` argument names on the
    /// argument's record: the text the graph builder reads for the expansion's key and hidden
    /// binding instead of computing an identity of its own. A private walk (a static form's arm,
    /// a condition, an instance copy) keeps its records in the private overlay or a unit record,
    /// while the builder reads the tree's record for a node it builds there; the text is
    /// published on the tree as the other answers the builder reads from such a walk are.
    void recordCallableIdentity(const gct::node_ptr_t &argument, const std::string &identity) {
        if (argument == nullptr || identity.empty()) {
            return;
        }
        if (gct::TypedTree::TypedNode *record = writableRecord(argument)) {
            record->callableIdentity = identity;
        }
        gct::Tree *owner = gct::Tree::of(argument);
        if (overlayDepth_ > 0 && (captureIdentitiesToTree_ || publishConditionRecords_) &&
            owner != nullptr && (owner == &tree || publishConditionRecords_)) {
            const gct::Tree::NodeId id = owner->idOf(argument);
            if (id != gct::Tree::kInvalidNodeId) {
                gct::TypedTree &target            = owner == &tree ? *typed : owner->typed();
                target.entry(id).callableIdentity = identity;
            }
        }
    }

    /// Records the callable-name identity of a receiver-typed argument the receiver block cannot
    /// read as a generic function value: a generic template's or an overload group's text, or a
    /// local group's own declaration text. An ordinary value records nothing.
    void recordCallableNameText(const gct::node_ptr_t &argument) {
        if (argument == nullptr) {
            return;
        }
        std::string identity;
        std::vector<camel::core::type::Type *> boundTypes;
        if (callableWithArgument(argument, identity, boundTypes)) {
            recordCallableIdentity(argument, identity);
        }
    }

    /// The declaration identity a callable `with` argument names: a generic template's module
    /// identity and qualified name, an overload group's module identity and group name, or a local
    /// function or function group's own declaration identity (the text its declaration was
    /// registered with, read from the declaration). A parameter of the body being checked whose
    /// declaration identity the enclosing call bound (`$template:f`) names the same declaration,
    /// and its identity is the binding's text (so a callable name passed down through instances
    /// keeps one identity at every call). The text is written on the argument's record for the
    /// graph builder. Returns false for an ordinary value: a function value's type binds the
    /// parameter like any other argument.
    bool callableWithArgument(
        const gct::node_ptr_t &argument, std::string &identity,
        std::vector<camel::core::type::Type *> &boundTypes,
        std::vector<const name::Declaration *> *groupDeclarations = nullptr,
        std::vector<const gct::Node *> *localGroup                = nullptr) {
        gct::node_ptr_t base = argument;
        std::vector<gct::node_ptr_t> boundArgs;
        for (int depth = 0; depth < 8 && base != nullptr; ++depth) {
            if (base->type() != gct::NodeKind::WITH || base->size() == 0) {
                break;
            }
            for (size_t k = 1; k < base->size(); ++k) {
                boundArgs.push_back(base->at(k));
            }
            base = base->at(0);
        }
        if (base == nullptr || base->type() != gct::NodeKind::DREF) {
            return false;
        }
        const std::string written = base->name();
        if (const Type *hidden = camel::core::type::findTypeBinding(
                typeBindings_,
                passedTemplateBindingName(written));
            hidden != nullptr) {
            identity   = hidden->toString();
            Type *held = lookupValueType(written);
            if (held != nullptr && held->code() == TypeCode::Tuple) {
                const auto *tuple = static_cast<const camel::core::type::TupleType *>(held);
                for (size_t i = 0; i < tuple->size(); ++i) {
                    boundTypes.push_back(tuple->typeAt(i));
                }
            }
            recordCallableIdentity(argument, identity);
            return true;
        }
        if (!boundArgs.empty()) {
            return false; // a value bound to `with` arguments is a function value
        }
        if (conditionModule_ == nullptr && localValueBinding(written) != nullptr) {
            return false; // a parameter or value of the body shadows the name
        }
        const camel::core::module::Module *lookupModule =
            conditionModule_ != nullptr ? conditionModule_ : &module;
        const std::string lookupModuleIdentity =
            lookupModule->context() != nullptr
                ? lookupModule->context()->moduleIdentity(*lookupModule)
                : lookupModule->name();
        std::vector<const gct::Node *> local;
        const RowView row = rowForName(written, local);
        if (!row.held) {
            return false;
        }
        if (!local.empty()) {
            if (local.size() == 1) {
                const gct::Node *one = local.front();
                Type *declared       = one != nullptr && one->size() > 0 && one->at(0) != nullptr
                                           ? one->at(0)->dataType()
                                           : nullptr;
                const bool generic   = functionIsTemplateShape(one, gct::Tree::of(one), declared);
                if (!generic) {
                    return false; // one ordinary function: a function value
                }
            }
            // A group written inside a body is that body's declaration, not the module's: its
            // identity is the text the declaration was registered with when the body declared it,
            // read from the declaration's node (two bodies' groups of one name are two
            // declarations, two uses of one group are one). The builder reads the same text from
            // this argument's record.
            identity = localGroupIdentityOf(local);
            recordCallableIdentity(argument, identity);
            if (conditionModule_ != nullptr) {
                return false; // a condition's call is left for the builder; its text is recorded
            }
            if (localGroup != nullptr) {
                *localGroup = local;
            }
            return true;
        }
        if (row.ownNative || row.opened || row.owner != nullptr) {
            return false;
        }
        size_t generic  = 0;
        size_t ordinary = 0;
        size_t other    = 0;
        std::string genericName;
        std::string genericModuleIdentity;
        for (const name::Declaration *declaration : row.declarations) {
            if (declaration == nullptr) {
                continue;
            }
            if (declaration->kind == NameKind::Generic && declaration->templateDecl != nullptr) {
                ++generic;
                if (generic == 1) {
                    genericName = declaration->templateDecl->qualifiedName;
                    genericModuleIdentity =
                        declaration->module != nullptr
                            ? (declaration->module->context() != nullptr
                                   ? declaration->module->context()->moduleIdentity(
                                         *declaration->module)
                                   : declaration->module->name())
                            : lookupModuleIdentity;
                }
            } else if (declaration->kind == NameKind::Function) {
                ++ordinary;
            } else {
                ++other;
            }
        }
        if (generic != 0 && ordinary == 0 && other == 0) {
            identity = camel::compile::callableIdentityText(genericModuleIdentity, genericName);
            recordCallableIdentity(argument, identity);
            return conditionModule_ == nullptr;
        }
        if (generic == 0 && other == 0 && ordinary > 1) {
            identity = camel::compile::callableIdentityText(lookupModuleIdentity, written);
            recordCallableIdentity(argument, identity);
            if (conditionModule_ != nullptr) {
                return false; // a condition's call is left for the builder; its text is recorded
            }
            if (groupDeclarations != nullptr) {
                *groupDeclarations = row.declarations;
            }
            return true;
        }
        return false;
    }

    /// The checker's side of an instance: for a selected, fully bound generic function call,
    /// compute the same key the builder will use and check the instance body here. Anything
    /// outside the narrow coverage -- `with` or rest parameters, a non-literal `constas`, a
    /// `when` guard, a template declared inside another instance, a nested or repeated instance
    /// walk, a static expansion, a condition or a rule's trial body -- is left for the builder,
    /// and the skip counts why. Those forms are not guessed here: the builder requests the
    /// instance once it decides the instance exists, and that request carries the checker's
    /// capture walk.
    /// A stream parameter is covered: the instance's concrete argument type states it, and the
    /// capture rule reads that stream type like any other.
    ///
    void requestInstanceAtUse(const UseSite &site, const Resolution &resolution) {
        if (site.kind != UseSiteKind::Call && site.kind != UseSiteKind::Value &&
            site.kind != UseSiteKind::ExplicitTypeApplication &&
            site.kind != UseSiteKind::Operator && site.kind != UseSiteKind::Predicate) {
            return;
        }
        const Candidate *candidate = resolution.selectedCandidate();
        if (candidate == nullptr) {
            return;
        }
        if (candidate->templateDecl == nullptr) {
            return;
        }
        const camel::compile::Template *tmpl = candidate->templateDecl;
        if (camel::compile::isResourceGenericTemplate(*tmpl)) {
            // The checker checks the declaration's body once; the graph builder builds the
            // per-resource instances, and the concrete callback's resources are not part of the
            // type-checked instance.
            return;
        }
        const bool restCall =
            candidate->restParams || candidate->withRest || hasRestShape(tmpl->funcType);
        camel::core::type::type_bindings_t fullBindings = resolution.instanceBindings;
        // Where each written `with` argument of the call is bound in the declaration.
        std::vector<int> withPosition;
        if (tmpl->funcType != nullptr) {
            withPosition = withArgumentPositions(site, tmpl->funcType);
        }
        // A rest call whose fixed `with` parameter receives a compile-time callable name: the
        // callable has no value type of its own in the caller, so the parameter's type variable
        // is left open by the resolution; the instance takes the declaration's identity and the
        // tuple of the callable's bound `with` argument types instead. An ordinary call leaves
        // this form to the graph builder exactly as before.
        std::vector<CallableWithArg> callableArgs;
        std::vector<std::string> callableBoundVars;
        const std::vector<std::string> typeVarNames = templateTypeVariableNames(*candidate, tmpl);
        if (restCall && tmpl->funcType != nullptr) {
            const camel::core::type::FunctionType *declared = tmpl->funcType;
            const size_t declaredWith                       = declared->withTypesCount();
            callableArgs.resize(declaredWith);
            for (size_t k = 0; k < site.withArgs.size(); ++k) {
                const int at = k < withPosition.size() ? withPosition[k] : -1;
                if (at < 0 || static_cast<size_t>(at) >= declaredWith) {
                    continue;
                }
                Type *resolved =
                    camel::core::type::substituteTypeVars(declared->withTypeAt(at), fullBindings);
                if (resolved != nullptr && resolved->code() == TypeCode::TypeFunc &&
                    static_cast<TypeFunctionType *>(resolved)->functionValue()) {
                    continue; // a generic function value: the receiver block below reads it
                }
                CallableWithArg found;
                std::vector<const name::Declaration *> groupDeclarations;
                std::vector<const gct::Node *> localGroup;
                if (!callableWithArgument(
                        site.withArgs[k].node,
                        found.identity,
                        found.boundTypes,
                        &groupDeclarations,
                        &localGroup)) {
                    continue;
                }
                if (!groupDeclarations.empty()) {
                    if (generics != nullptr) {
                        generics->callableGroups[found.identity] = std::move(groupDeclarations);
                    }
                }
                if (!localGroup.empty()) {
                    if (generics != nullptr) {
                        generics->callableLocalGroups[found.identity] = std::move(localGroup);
                    }
                }
                std::vector<std::string> patternVars;
                camel::compile::gct::collectTypeVarsWithoutPlaceholders(
                    declared->withTypeAt(at),
                    patternVars);
                for (const std::string &var : patternVars) {
                    if (std::find(typeVarNames.begin(), typeVarNames.end(), var) !=
                            typeVarNames.end() &&
                        std::find(callableBoundVars.begin(), callableBoundVars.end(), var) ==
                            callableBoundVars.end()) {
                        callableBoundVars.push_back(var);
                    }
                }
                callableArgs[at] = std::move(found);
            }
        }
        if (resolution.pending) {
            bool boundFromExpected = false;
            if (!restCall && site.expected != nullptr && isConcrete(site.expected) &&
                tmpl->funcType != nullptr && tmpl->funcType->hasExitType()) {
                camel::core::type::Type *resultPattern = tmpl->funcType->exitType();
                if (resultPattern != nullptr &&
                    camel::core::type::bindTypeVars(resultPattern, site.expected, fullBindings)) {
                    boundFromExpected = true;
                }
            }
            if (!boundFromExpected) {
                // The arguments have bound every type parameter; only the result type is still
                // open. The instance can be checked now and its exit type recorded at the call.
                bool allBound = true;
                for (size_t index = 0; index < resolution.typeBindings.size(); ++index) {
                    Type *bound = resolution.typeBindings[index];
                    if (!isConcrete(bound)) {
                        // A callable `with` parameter's type variable stays open in the
                        // resolution: the instance binds it to the callable's tuple below.
                        if (!callableBoundVars.empty() && index < typeVarNames.size() &&
                            std::find(
                                callableBoundVars.begin(),
                                callableBoundVars.end(),
                                typeVarNames[index]) != callableBoundVars.end()) {
                            continue;
                        }
                        allBound = false;
                        break;
                    }
                }
                if (!allBound) {
                    return;
                }
            }
        }
        // A template declared inside an instance carries the bindings in force where it was
        // written: an inner instance is still concrete when its own type variables are fixed
        // and its enclosing instance's bindings are already known.
        for (const auto &[name, bound] : tmpl->outerBindings) {
            if (bound != nullptr &&
                camel::core::type::findTypeBinding(fullBindings, name) == nullptr) {
                fullBindings.emplace_back(name, bound);
            }
        }
        // A receiver parameter whose type is itself a generic function type (`p: Pass`): the
        // value the call gives it is a generic function value (a template, with its `with`
        // arguments bound). Its concrete type in this instance is the tuple of the template's
        // bound `with` argument types, and the hidden binding carries the template's identity (its
        // qualified name, the `with` parameters its value binds, and the module it is declared
        // in). The graph builder computes the same tuple and the same identity from the same value
        // and the same declaration, and writes the same hidden binding, so the checked copy and
        // the graph are one instance under one key. No function type is guessed: when the
        // argument does not say which template it is (a local or a name already bound under a
        // generic function type), the checker leaves the instance to the graph builder, which
        // builds it on demand.
        std::vector<std::pair<std::string, camel::core::type::Type *>> genericParameterOverrides;
        if (tmpl->funcType != nullptr) {
            const camel::core::type::FunctionType *declared = tmpl->funcType;
            const size_t declaredWith                       = declared->withTypesCount();
            for (size_t i = 0; i < declaredWith + declared->normTypesCount(); ++i) {
                camel::core::type::Type *declaredType =
                    i < declaredWith ? declared->withTypeAt(i)
                                     : declared->normTypeAt(i - declaredWith);
                camel::core::type::Type *resolved =
                    camel::core::type::substituteTypeVars(declaredType, fullBindings);
                if (resolved == nullptr || resolved->code() != TypeCode::TypeFunc ||
                    !static_cast<TypeFunctionType *>(resolved)->functionValue()) {
                    continue;
                }
                const std::string name(declared->argNameAt(i));
                if (name.empty()) {
                    continue;
                }
                const gct::node_ptr_t *argument = nullptr;
                if (i < declaredWith) {
                    for (size_t k = 0; k < site.withArgs.size(); ++k) {
                        if (withPosition[k] == static_cast<int>(i)) {
                            argument = &site.withArgs[k].node;
                            break;
                        }
                    }
                } else if (
                    i - declaredWith < site.normArgs.size() &&
                    !site.normArgs[i - declaredWith].missing) {
                    argument = &site.normArgs[i - declaredWith].node;
                }
                if (argument != nullptr) {
                    // A name this block cannot read as a generic function value (an overload group,
                    // or a value the builder builds) still names the declaration the builder's
                    // expansion reads; record its callable-name identity now, and overwrite it
                    // with the generic function value's text when the block below resolves one.
                    recordCallableNameText(*argument);
                }
                // Unwrap the value: the template name, and the `with` arguments bound to it.
                gct::node_ptr_t base = argument != nullptr ? *argument : nullptr;
                std::vector<std::pair<std::optional<std::string>, gct::node_ptr_t>> bound;
                for (int depth = 0; depth < 8 && base != nullptr; ++depth) {
                    if (base->type() != gct::NodeKind::WITH || base->size() == 0) {
                        break;
                    }
                    const gct::Tree *withTree = gct::Tree::of(base);
                    const auto *names =
                        withTree != nullptr ? withTree->argumentNamesOf(base) : nullptr;
                    for (size_t k = 1; k < base->size(); ++k) {
                        std::optional<std::string> written;
                        if (names != nullptr && k - 1 < names->size()) {
                            written = (*names)[k - 1];
                        }
                        bound.emplace_back(written, base->at(k));
                    }
                    base = base->at(0);
                }
                const gct::TypedTree::TypedNode *baseRecord =
                    base != nullptr ? findRecord(base) : nullptr;
                const auto *passedTemplate =
                    baseRecord != nullptr && baseRecord->resolution != nullptr
                        ? static_cast<const camel::compile::Template *>(
                              baseRecord->resolution->selectedTemplate)
                        : nullptr;
                if (passedTemplate == nullptr || passedTemplate->funcType == nullptr ||
                    passedTemplate->funcType->hasWithRest()) {
                    return;
                }
                const camel::core::type::FunctionType *passedSignature = passedTemplate->funcType;
                const size_t passedWith = passedSignature->withTypesCount();
                if (bound.size() > passedWith) {
                    return;
                }
                // Which `with` parameters of the passed template its value binds, in declaration
                // order (the same normalization the graph builder makes).
                std::vector<size_t> position(bound.size(), passedWith);
                std::vector<bool> filled(passedWith, false);
                for (size_t k = 0; k < bound.size(); ++k) {
                    size_t at = passedWith;
                    if (bound[k].first.has_value()) {
                        for (size_t j = 0; j < passedWith; ++j) {
                            if (passedSignature->argNameAt(j) == *bound[k].first) {
                                at = j;
                                break;
                            }
                        }
                    } else {
                        for (size_t j = 0; j < passedWith; ++j) {
                            if (!filled[j]) {
                                at = j;
                                break;
                            }
                        }
                    }
                    if (at == passedWith || filled[at]) {
                        return;
                    }
                    filled[at]  = true;
                    position[k] = at;
                }
                std::vector<std::string> boundNames;
                std::vector<camel::core::type::Type *> boundTypes;
                for (size_t j = 0; j < passedWith; ++j) {
                    if (!filled[j]) {
                        continue;
                    }
                    if (passedSignature->withIsConstasAt(j)) {
                        return;
                    }
                    size_t which = 0;
                    for (; which < bound.size(); ++which) {
                        if (position[which] == j) {
                            break;
                        }
                    }
                    camel::core::type::Type *boundType = camel::core::type::substituteTypeVars(
                        passedSignature->withTypeAt(j),
                        passedTemplate->outerBindings);
                    if (boundType == nullptr || !isConcrete(boundType)) {
                        return;
                    }
                    boundNames.emplace_back(passedSignature->argNameAt(j));
                    boundTypes.push_back(boundType);
                }
                const camel::core::module::Module *passedModule = passedTemplate->module;
                const std::string passedModuleIdentity =
                    passedModule != nullptr
                        ? (passedModule->context() != nullptr
                               ? passedModule->context()->moduleIdentity(*passedModule)
                               : passedModule->name())
                        : std::string();
                const std::string identityText = passedTemplateIdentityText(
                    passedModuleIdentity,
                    passedTemplate->qualifiedName,
                    boundNames);
                const std::string hiddenName = passedTemplateBindingName(name);
                std::string boundIdentity    = identityText;
                if (const Type *existing =
                        camel::core::type::findTypeBinding(fullBindings, hiddenName);
                    existing != nullptr) {
                    boundIdentity = existing->toString();
                } else {
                    fullBindings.emplace_back(hiddenName, passedTemplateIdentityType(identityText));
                }
                recordCallableIdentity(*argument, boundIdentity);
                camel::core::type::Type *tupleType = passedTemplateParameterType(boundTypes);
                genericParameterOverrides.emplace_back(name, tupleType);
            }
        }
        // A rest call's fixed `with` parameter that receives a callable name takes the tuple of
        // the callable's bound `with` argument types (the type its body sees at every call site),
        // and the declaration's identity enters a hidden binding (`$template:<parameter>`): the
        // instance key carries both, so two same-signature declarations (`twice`, `thrice`) key
        // two instances and one declaration keys one. The graph builder binds the same tuple and
        // writes the same hidden binding.
        for (size_t at = 0; at < callableArgs.size(); ++at) {
            if (callableArgs[at].identity.empty()) {
                continue;
            }
            const std::string name(tmpl->funcType->argNameAt(at));
            if (name.empty()) {
                continue;
            }
            camel::core::type::Type *tupleType =
                passedTemplateParameterType(callableArgs[at].boundTypes);
            std::vector<std::string> patternVars;
            camel::compile::gct::collectTypeVarsWithoutPlaceholders(
                tmpl->funcType->withTypeAt(at),
                patternVars);
            for (const std::string &var : patternVars) {
                if (std::find(typeVarNames.begin(), typeVarNames.end(), var) ==
                        typeVarNames.end() ||
                    camel::core::type::findTypeBinding(fullBindings, var) != nullptr) {
                    continue;
                }
                insertTypeBindingInDeclarationOrder(fullBindings, tmpl->funcType, var, tupleType);
            }
            if (camel::core::type::findTypeBinding(fullBindings, passedTemplateBindingName(name)) ==
                nullptr) {
                fullBindings.emplace_back(
                    passedTemplateBindingName(name),
                    passedTemplateIdentityType(callableArgs[at].identity));
            }
        }
        // A literal rule set the call writes as a `with` argument decides the types the
        // declaration writes with it (`Match<rules>`): the instance's key, its concrete type and
        // the copy the checker checks are made at that value, exactly as the graph builder's
        // dependent-signature walk binds it. A set the call holds in a variable states no value
        // here and binds nothing; the declaration's `Match<...>` then stays the open clause it
        // wrote, as before.
        if (tmpl->funcType != nullptr) {
            for (size_t at = 0; at < tmpl->funcType->withTypesCount(); ++at) {
                for (size_t k = 0; k < site.withArgs.size() && k < resolution.withRuleSets.size();
                     ++k) {
                    if (k >= withPosition.size() || withPosition[k] != static_cast<int>(at) ||
                        !resolution.withRuleSets[k].has_value()) {
                        continue;
                    }
                    const std::string name(tmpl->funcType->argNameAt(at));
                    if (name.empty()) {
                        break;
                    }
                    const camel::core::type::TypeValue &value = *resolution.withRuleSets[k];
                    camel::core::type::Type *matchType =
                        gct::findMatchType(value, module.context().get());
                    if (matchType == nullptr) {
                        break;
                    }
                    if (camel::core::type::findTypeBinding(fullBindings, "$value:" + name) ==
                        nullptr) {
                        fullBindings.emplace_back("$value:" + name, matchType);
                        fullBindings.emplace_back(
                            "$valuekey:" + name,
                            camel::core::type::TypeVarType::create(
                                "$valuekey:" + name + ":" + value.staticKind + ":" +
                                    value.staticKey,
                                false));
                    }
                    break;
                }
            }
        }
        if (resolution.status != Resolution::Status::Selected) {
            return;
        }
        // A rest/with-rest call is expanded by the builder from the declaration's own body, with
        // no instance copy of its own: its body is walked at the call, where the pack's shape is
        // known. A declaration with no type parameters takes this path too.
        if (restCall) {
            requestRestAtUse(
                site,
                resolution,
                *candidate,
                tmpl,
                fullBindings,
                genericParameterOverrides);
            return;
        }
        if (!resolution.instanceGeneric) {
            return;
        }
        if (site.node == nullptr) {
            return;
        }
        if (!instanceCandidateCheckable(*candidate, tmpl)) {
            return;
        }
        const camel::core::type::FunctionType *signature = tmpl->funcType;
        if (hasRestShape(signature) || hasRestShape(candidate->signature) ||
            bindsInstanceResources(resolution.instanceBindings)) {
            return;
        }
        std::map<std::string, camel::core::data::data_ptr_t> constas;
        camel::core::type::ExtentValues extents;
        for (const uint16_t index : signature->constasIndices()) {
            const std::string name(signature->argNameAt(index));
            const auto found = resolution.instanceConstas.find(name);
            if (name.empty() || found == resolution.instanceConstas.end() || !found->second.known ||
                found->second.value == nullptr) {
                return;
            }
            noteConstasValue(name, found->second.value, constas, extents);
        }
        camel::core::type::FunctionType *instanceType =
            camel::core::type::instantiateFunctionType(tmpl->funcType, fullBindings, &extents);
        // The receiver's generic-function parameter is the tuple of the passed template's bound
        // `with` argument types in this instance; the body applies the template, and the graph
        // builder calls the same helper on the same declared signature, so the checked copy and
        // the graph see one signature for one instance.
        instanceType = withConcreteGenericValueParameters(instanceType, genericParameterOverrides);
        if (!parametersAreConcrete(instanceType)) {
            return;
        }
        if (generics == nullptr) {
            return;
        }
        const std::string declaringModule = declaringModuleIdentityOf(tmpl);
        // A template written inside a body is told apart by its declaration node and by the
        // instance whose body it is written in. A module's top-level template carries neither
        // field.
        const InstanceKey key = instanceKeyAtUse(
            declaringModule,
            tmpl,
            fullBindings,
            constas,
            generics != nullptr ? &generics->table : nullptr,
            constasFrames_);
        if (key.text.empty()) {
            return;
        }
        gct::Tree *owner             = gct::Tree::of(tmpl->func);
        gct::TypedBodySource *source = owner != nullptr ? owner->typedBodySource() : nullptr;
        if (source == nullptr) {
            return;
        }
        if (!canWalkInstance(key.text, tmpl)) {

            return;
        }
        InstanceTable &table           = generics->table;
        const InstanceRecord &existing = table.request(key, tmpl);
        if (existing.key.text != key.text || existing.key.typeArgs != key.typeArgs ||
            existing.key.constArgs != key.constArgs) {
            return;
        }
        if (existing.state == InstanceRecord::State::Failed ||
            existing.state == InstanceRecord::State::Checking ||
            (existing.state == InstanceRecord::State::Checked && existing.body == nullptr)) {
            return;
        }
        const size_t keyRefusalsBefore = staticKeyRefusals_;
        const size_t captureBefore     = captureSink().count();
        const gct::node_ptr_t checked =
            requestCheckedInstance(tmpl, key.text, source, [&](gct::TypedBodySource *bodySource) {
                return bodySource
                    ->instanceFunction(tmpl->func, instanceType, fullBindings, key.text, &constas);
            });
        if (site.node != nullptr && captureSink().count() > captureBefore) {
            const std::string label = instanceDiagnosticLabel(tmpl, key, fullBindings, constas);
            captureSink().addRelatedToErrorsFrom(
                captureBefore,
                camel::core::error::DiagLabel{
                    camel::core::error::SourceRange{site.node->origin()},
                    label,
                    ""},
                3);
        }
        if (site.node != nullptr && staticKeyRefusals_ != keyRefusalsBefore) {
            if (gct::TypedTree::TypedNode *record = writableRecord(site.node)) {
                record->staticAccessKeyRefused = true;
            }
        }
        // The selection's facts are the checker's answer for a later stage: the key, its concrete
        // type, the compile-time values of this instance and of the enclosing bodies, and the
        // checked body. A shared evaluator that reaches a call reads these from the record
        // instead of computing a key or asking the builder's tables.
        if (site.node != nullptr && checked != nullptr) {
            if (gct::TypedTree::TypedNode *record = writableRecord(site.node);
                record != nullptr && record->resolution != nullptr) {
                record->resolution->instanceKey  = key.text;
                record->resolution->instanceType = instanceType;
                record->resolution->constas      = constas;
                record->resolution->checkedBody  = checked;
                // The copy's identity: the whole bindings the walk bound and the tuples the
                // receiver parameters' generic function values take. The builder instantiates
                // this copy at these values; it does not bind the declaration again and compare.
                record->resolution->copyBindings         = fullBindings;
                record->resolution->copyGenericOverrides = genericParameterOverrides;
                // The round the walk is in gets the copy its bindings selected: a body walked
                // once per round on the same node selects its own instance each round, and an
                // evaluation of a round runs the copy that round's answer names.
                if (!typeOfRounds_.empty()) {
                    auto &answer = record->resolution->rounds[typeOfRounds_];
                    if (answer.bindings.empty()) {
                        answer.bindings = resolution.instanceBindings;
                    }
                    answer.checkedBody          = checked;
                    answer.copyBindings         = fullBindings;
                    answer.copyGenericOverrides = genericParameterOverrides;
                    answer.copyKey              = key.text;
                    answer.copyType             = instanceType;
                }
                for (const ConstasFrame &frame : constasFrames_) {
                    for (const auto &[name, value] : frame.values) {
                        if (value != nullptr) {
                            record->resolution->enclosingConstas[name] = value;
                        }
                    }
                }
            }
        }
        // The instance settled the result from its concrete type and its checked copy: record it
        // on the call so the rest of this walk -- a binding's type, a `typeof` of the call or of
        // the name bound to it -- reads one answer instead of inferring one.
        if (site.kind == UseSiteKind::Call || site.kind == UseSiteKind::Operator) {
            const InstanceRecord *settled = table.find(key.text);
            if (settled != nullptr && settled->state == InstanceRecord::State::Checked &&
                settled->body != nullptr && settled->resultType != nullptr &&
                isConcrete(settled->resultType)) {
                recordType(site.node, settled->resultType);
                recordPending(site.node, false);
            }
        }
    }

    // ---- The exit type of a function whose body is not built yet ----------------------------

    /// The exit type a function body states when its written signature leaves the exit open: the
    /// type of a body that is one expression; for a block, its direct returns, or its tail value
    /// when no direct return is written. All of them must be concrete and the same type; `void`
    /// for a block with no value. Anything unreadable or differing leaves the type unknown (and
    /// `inconclusive` true): no placeholder type is ever invented.
    void inferExitType(
        const gct::Node *func, Type *&exitType, bool &inconclusive, bool &openExit,
        bool dropsBodyValue) {
        exitType     = nullptr;
        inconclusive = false;
        openExit     = false;
        if (func == nullptr || func->size() < 2 || func->at(1) == nullptr) {
            return;
        }
        const gct::Tree *owner      = gct::Tree::of(func);
        const bool tryBlock         = owner != nullptr && owner->isTryBlock(func);
        const gct::node_ptr_t &body = func->at(1);
        if (body->type() != gct::NodeKind::EXEC) {
            if (dropsBodyValue) {
                exitType = Type::Void();
            } else if (Type *type = recordedTypeOf(body); isConcrete(type)) {
                exitType = type;
            }
            if (tryBlock && exitType != nullptr) {
                if (dropsBodyValue || takesNoValue(exitType)) {
                    exitType     = nullptr;
                    inconclusive = true;
                    return;
                }
                exitType = tryBlockExitType(exitType);
                if (exitType == nullptr) {
                    inconclusive = true;
                    return;
                }
                openExit = true;
            }
            return;
        }
        Type *chosen    = nullptr;
        bool saw        = false;
        bool mismatch   = false;
        bool unreadable = false;
        const auto add  = [&](Type *type) {
            if (type == nullptr || !isConcrete(type)) {
                unreadable = true;
                return;
            }
            if (!saw) {
                chosen = type;
                saw    = true;
                return;
            }
            if (chosen != type && !chosen->equals(type)) {
                mismatch = true;
            }
        };
        bool returned = false;
        Type *tail    = nullptr;
        bool tailSeen = false;
        for (size_t i = 0; i < body->size(); ++i) {
            const gct::node_ptr_t &statement = body->at(i);
            if (statement == nullptr) {
                continue;
            }
            if (isLocalFunctionDeclaration(statement)) {
                continue; // a function declaration is a statement, not a value
            }
            if (statement->type() == gct::NodeKind::EXIT &&
                statement->exitType() == ExitType::Return) {
                // A function body's direct `return` gives the body's value; nothing after it is
                // reached. A value statement before it is a statement whose value is dropped.
                add(dropsBodyValue || statement->size() == 0 ? Type::Void()
                                                             : recordedTypeOf(statement->at(0)));
                returned = true;
                break;
            }
            tail     = recordedTypeOf(statement);
            tailSeen = true;
        }
        if (returned) {
            // Only the direct returns state the exit type.
        } else if (tailSeen && tail != nullptr) {
            add(dropsBodyValue ? Type::Void() : tail);
        } else if (!tailSeen) {
            add(Type::Void()); // an empty block, or one of declarations only
        } else {
            Type *blockType = recordedTypeOf(body);
            if (blockType != nullptr) {
                add(blockType);
            } else {
                unreadable = true;
            }
        }
        if (mismatch || unreadable || !saw) {
            inconclusive = true;
            return;
        }
        exitType = chosen;
        if (tryBlock) {
            if (dropsBodyValue || takesNoValue(exitType)) {
                exitType     = nullptr;
                inconclusive = true;
                return;
            }
            exitType = tryBlockExitType(exitType);
            if (exitType == nullptr) {
                inconclusive = true;
                return;
            }
            openExit = true;
        }
    }

    /// Write one function's fact at the one place all three routes count it: the normal walk, an
    /// on-demand body check and a cross-tree read. `facts` counts every record; `inferred` counts a
    /// usable exit type (a written one or one inferred from the body, `openExit` included);
    /// `inconclusive` counts a record with no usable type.
    void storeFunctionFacts(
        const gct::Node *func, Type *exitType, bool openExit, bool sawRecursion,
        bool inconclusive) {
        auto &facts = functionFacts_[func];
        facts.state =
            exitType != nullptr ? FunctionFacts::State::Checked : FunctionFacts::State::Failed;
        facts.exitType     = exitType;
        facts.openExit     = exitType != nullptr && openExit;
        facts.sawRecursion = sawRecursion;
        facts.inconclusive = exitType == nullptr || inconclusive;
        facts.failed       = exitType == nullptr;
    }

    /// The parameter and `with` defaults are expressions of the declaration: read where the
    /// declaration is, with its parameters in force (their declared types are what each default's
    /// position expects), the way the graph builder evaluates them at the declaration. A default
    /// whose call the declaration never instantiates is walked here too: the builder
    /// const-evaluates the default and reads the record the checker left for the calls in it.
    void
    walkParameterDefaults(const gct::node_ptr_t &node, camel::core::type::FunctionType *funcType) {
        if (node == nullptr || funcType == nullptr) {
            return;
        }
        const gct::Tree *treeOfNode = gct::Tree::of(node);
        const auto *defaults =
            treeOfNode != nullptr ? treeOfNode->parameterDefaultsOf(node) : nullptr;
        if (defaults == nullptr || (defaults->with.empty() && defaults->norm.empty())) {
            return;
        }
        ScopeGuard scope(*this);
        bindParameters(funcType, node);
        bindTupleParameters(node, funcType);
        const auto walkList = [&](const std::vector<gct::Tree::ParameterDefault> &list,
                                  bool isWith) {
            const size_t count = isWith ? funcType->withTypesCount() : funcType->normTypesCount();
            for (size_t i = 0; i < list.size() && i < count; ++i) {
                const gct::Tree::ParameterDefault &written = list[i];
                if (written.expr == nullptr) {
                    continue;
                }
                Type *paramType = isWith ? funcType->withTypeAt(i) : funcType->normTypeAt(i);
                walk(written.expr, Place{paramType, false, nullptr, false});
            }
        };
        walkList(defaults->with, true);
        walkList(defaults->norm, false);
    }

    /// Marks the bindings of the body formals a rule side's signature declares: a body variable
    /// written in the side's body is placed there with the entries the declaration wrote. The
    /// parser writes the formals on the FUNC; the signature already binds each as its parameter.
    void markBodyFormals(const gct::Node *func) {
        const std::vector<gct::Tree::BodyFormal> *formals = tree.bodyFormalsOf(func);
        if (formals == nullptr) {
            return;
        }
        for (const gct::Tree::BodyFormal &formal : *formals) {
            if (formal.name.empty()) {
                continue;
            }
            for (auto scope = scopes_.rbegin(); scope != scopes_.rend(); ++scope) {
                const auto found = scope->values.find(formal.name);
                if (found == scope->values.end()) {
                    continue;
                }
                found->second.bodyFormal = true;
                found->second.entries    = formal.entries;
                break;
            }
        }
    }

    /// A function body as the normal walk checks it (a scope of its own, its parameters bound,
    /// its block a function body). Shared by the normal walk and by a body checked on demand.
    /// The body's frame is pushed here. Whether the body is written inside one of the bodies the
    /// walk is in (`writtenInWalkedBody`) decides whether its frame lets the search go out to
    /// the enclosing values: a body written in a body that is open reads the enclosing bodies'
    /// `constas` values by where it is written, and a body the walk reaches from elsewhere
    /// (checked on demand, an instance, a rest expansion) stops the search at its frame.
    void walkFunctionBody(
        const gct::Node *node, camel::core::type::FunctionType *funcType, Type *declaredExit,
        bool dropsBodyValue, bool withDecorators, const gct::node_ptr_t &functionRecord = nullptr,
        bool normal                                                         = false,
        const std::map<std::string, camel::core::data::data_ptr_t> *constas = nullptr,
        const std::vector<std::pair<std::string, Type *>> *packBindings     = nullptr) {
        // The body is a scope of its own: its parameters and its lets are names of the body, not
        // of the place the function is written in. A headed block's head module answers for the
        // names its body reads (`Builder::buildFuncBody`).
        ScopeGuard scope(*this);
        const FunctionUsingGuard functionUsings(*this, tree.usingsOf(node));
        CaptureBodyGuard captureBody(*this, normal, node);
        const gct::RuleSide side = node->ruleSide();
        const PlacementScopeGuard placement(
            *this,
            side == gct::RuleSide::Left || side == gct::RuleSide::Right ||
                (side == gct::RuleSide::None && placementAllowed_));
        ConstasFrame bodyFrame{node, {}, !writtenInWalkedBody(node)};
        if (constas != nullptr) {
            bodyFrame.values = *constas;
        }
        ConstasFrameGuard constasFrame(constasFrames_, std::move(bodyFrame));
        bindParameters(funcType, node);
        bindTupleParameters(functionRecord, funcType);
        markBodyFormals(node);
        if (packBindings != nullptr) {
            // A lambda's rest pack, read as a value in the body: the tuple of the parameters the
            // position's function type gave it from its own index on. The graph builder builds
            // the pack as that tuple; here the name is bound to its type so the body can be
            // walked like any body that reads its parameter.
            for (const auto &[name, type] : *packBindings) {
                if (name.empty() || type == nullptr) {
                    continue;
                }
                bindParameter(name, type, false, node, node->origin());
            }
        }
        const std::shared_ptr<camel::core::module::Module> head = tree.blockHeadModuleOf(node);
        if (head != nullptr) {
            headStack_.push_back(head);
        }
        const gct::node_ptr_t &body = node->at(1);
        if (body != nullptr) {
            if (body->type() == gct::NodeKind::EXEC) {
                walkExec(body, Place{nullptr, true, declaredExit, dropsBodyValue}, declaredExit);
            } else {
                if (declaredExit != nullptr) {
                    recordExpected(body, declaredExit);
                }
                walk(body, Place{declaredExit, false, nullptr, false});
            }
        }
        if (head != nullptr) {
            headStack_.pop_back();
        }
        if (withDecorators) {
            // Whatever the function node carries after its type and body (its decorators, when it
            // has any) is walked for the leaves in it, in no declared position.
            // The decorators are applications of the decorator to the function (`@d f` is
            // `let f = d(f)`, design principles 9.1): the builder makes that call from the
            // written annotation, so the choice is made here, on the annotation the program
            // wrote, like the choice of any call.
            Type *decoratedType = funcType;
            if (funcType != nullptr && !funcType->hasExitType() && node->size() > 1 &&
                node->at(1) != nullptr) {
                // A block or lambda that writes no exit is the function its body completes to:
                // the type the graph builder gives its raw graph before the decorators see it.
                if (Type *bodyType = valueTypeOf(node->at(1)); bodyType != nullptr) {
                    if (FunctionType *withExit = functionTypeWithExit(funcType, bodyType)) {
                        decoratedType = withExit;
                    }
                }
            }
            for (size_t i = 2; i < node->size(); ++i) {
                if (node->at(i) != nullptr && node->at(i)->type() == gct::NodeKind::ANNO) {
                    walkDecoratorAnno(node, node->at(i), decoratedType);
                } else {
                    walk(node->at(i), Place{});
                }
            }
        }
    }

    /// The decorators a function writes are applied to the function's value when the graph
    /// builder builds its raw graph: a call of the decorator with the function, which no call
    /// node of the program stands for. The written annotation is where the writer chose that
    /// call, so it is resolved here -- the decorator expression is walked for its own leaves,
    /// and the application `decorator(function)` is resolved like any call and recorded on the
    /// annotation. The graph builder reads that record for the call it makes
    /// (`Builder::applyDecoratorAnno`), as it reads a written call's.
    void walkDecoratorAnno(const gct::Node *func, const gct::node_ptr_t &anno, Type *funcType) {
        if (func == nullptr || anno == nullptr || anno->size() != 1 || anno->at(0) == nullptr) {
            return;
        }
        const gct::node_ptr_t &decorator = anno->at(0);
        walk(decorator, Place{});
        if (funcType == nullptr) {
            return;
        }
        gct::node_ptr_t target      = decorator;
        const gct::node_ptr_t *tapp = nullptr;
        if (target->type() == gct::NodeKind::WITH) {
            // A decorator written with arguments of its own is not a name this walk can apply as
            // written; its expression is walked above and the builder answers the call.
            return;
        }
        if (target->type() == gct::NodeKind::TAPP) {
            tapp   = &target;
            target = target->at(0);
        }
        if (target == nullptr || target->type() != gct::NodeKind::DREF) {
            return;
        }
        const std::string &name = target->name();
        if (name.empty() || name.starts_with(camel::core::kBuiltinPrefix) ||
            tree.typeArgsOf(target) != nullptr) {
            return;
        }
        UseSite site;
        site.kind      = UseSiteKind::Call;
        site.node      = anno;
        site.callee    = decorator;
        site.name      = name;
        site.tree      = &tree;
        site.row       = rowForName(name, site.localCandidates);
        site.whenOwner = conditionOwner_;
        if (tapp != nullptr) {
            fillExplicitTypes(*tapp, site.explicitTypes);
        }
        ArgView argument;
        // The function the annotation is applied to is a node of the tree, read here as the
        // argument the application passes it: the view is of the node the walk already holds
        // (`walkFunctionBody` receives it const, as it reads it).
        argument.node = const_cast<gct::Node *>(func);
        argument.type = funcType;
        site.normArgs.push_back(std::move(argument));
        Resolution resolution = resolveSite(site);
        recordResolution(anno, site, resolution);
    }

    /// A body the normal pass has not reached yet, checked on demand into the private overlay.
    /// No declaration is bound (the body check is the callee's own scope, not a statement of the
    /// caller's block), no diagnostic is raised and no graph is built.
    void checkFunctionBody(const gct::Node *func) {
        // Only a named function's body is checked here: an unnamed lambda's dropped value is a
        // position its caller writes and this private check has no caller position to read, so
        // the normal walk keeps that case.
        if (func == nullptr || func->type() != gct::NodeKind::FUNC || func->name().empty()) {
            return;
        }
        if (func->nativeDeclaration() || func->size() < 2 || func->ruleBinding()) {
            return;
        }
        Type *declared = func->at(0) != nullptr ? func->at(0)->dataType() : nullptr;
        auto *funcType = camel::core::type::asFunctionType(declared);
        if (!functionSignatureStatedHere(funcType, declared, gct::Tree::of(func), func)) {
            return;
        }
        Type *declaredExit = funcType->hasExitType() && isConcrete(funcType->exitType())
                                 ? funcType->exitType()
                                 : nullptr;
        NamespacePathGuard namespaceGuard(*this);
        const gct::node_ptr_t owner = const_cast<gct::Node *>(func);
        if (const std::vector<std::string> declaredNamespace = namespacesOf(owner);
            !declaredNamespace.empty()) {
            namespacePath_ = declaredNamespace;
        }
        walkFunctionBody(func, funcType, declaredExit, false, false);
    }

    /// The declaration template of a function node: the module's name table names the module's
    /// top-level templates; a template written inside a body is in the program's template store
    /// once the graph builder registers it.
    const camel::compile::Template *templateOfFunction(const gct::Node *func) const {
        if (func == nullptr) {
            return nullptr;
        }
        if (const camel::compile::name::ModuleNames *moduleNames = names.find(&module);
            moduleNames != nullptr) {
            for (const camel::compile::TemplatePtr &tmpl : moduleNames->templates) {
                if (tmpl != nullptr && tmpl->func == func) {
                    return tmpl.get();
                }
            }
        }
        return generics != nullptr && generics->templates != nullptr
                   ? generics->templates->find(func)
                   : nullptr;
    }

    /// The checked copy of a generic function body in one instance's context. The copy is made
    /// in the same tree and checked with that instance's concrete function type and type bindings;
    /// the records the normal pass writes are written for the copy's own node ids, and the copy is
    /// kept in the program's instance table, one record per canonical key. The record names the
    /// copy, its tree and its node-id range, and the graph builder's read points read the copy's
    /// records through the table's accessor.
    ///
    /// The checker's request runs the capture analysis with the instance body as the lexical root
    /// and sends its capture diagnostics to the declaring module's checker sink; the body's other
    /// diagnostics stay private for the builder's answer. A builder request for a language
    /// template carries the checker's origin and takes the same mode; a request for a rule
    /// binding or a native template still checks a copy privately and discards what it says.
    /// A rest/with-rest declaration body expanded at a call shares that capture root and sink; its
    /// copy is the instance, and its records are keyed by the call's round. `call` is the call
    /// node the expansion stands for: the body is walked under that round (not from a fresh round
    /// path), so the builder reads the records at the same round it builds the expansion in.
    gct::node_ptr_t restFunction(
        const gct::Node *func, Type *instanceType,
        const camel::core::type::type_bindings_t &bindings, const std::string &key,
        const std::map<std::string, camel::core::data::data_ptr_t> *constas,
        const gct::Node *call) {
        return instanceFunction(func, instanceType, bindings, key, constas, nullptr, call);
    }

    gct::node_ptr_t instanceFunction(
        const gct::Node *func, Type *instanceType,
        const camel::core::type::type_bindings_t &bindings, const std::string &key,
        const std::map<std::string, camel::core::data::data_ptr_t> *constas,
        const std::map<std::string, camel::core::data::data_ptr_t> *enclosingConstas,
        const gct::Node *roundCall = nullptr) {
        if (func == nullptr || func->type() != gct::NodeKind::FUNC || key.empty() ||
            gct::Tree::of(func) != &tree) {
            return nullptr;
        }
        const InstanceRequestOrigin origin = currentInstanceRequestOrigin();
        const bool restBody                = roundCall != nullptr;
        const camel::compile::Template *tmpl = templateOfFunction(func);
        InstanceTable *table = generics != nullptr ? &generics->table : nullptr;
        InstanceRecord scratch;
        InstanceRecord *record = &scratch;
        if (table != nullptr) {
            record = &table->request(InstanceKey{key, {}, {}}, tmpl);
            if (record->state == InstanceRecord::State::Checked && record->body != nullptr) {
                table->noteCacheHit();

                return record->body;
            }
        } else {

            scratch.key.text = key;
            scratch.tmpl     = tmpl;
        }
        auto *funcType = camel::core::type::asFunctionType(instanceType);
        if (funcType == nullptr) {
            return nullptr;
        }
        gct::node_ptr_t copy = tree.clone(func);
        if (copy == nullptr) {
            return nullptr;
        }
        if (table != nullptr) {
            table->noteClone();
        }
        // The copy is made from its root down, so its nodes take the node ids the tree had free
        // when the clone started, in one range.
        const gct::Tree::NodeId copyBegin = tree.idOf(copy);
        const gct::Tree::NodeId copyEnd   = static_cast<gct::Tree::NodeId>(tree.nodeCount());
        // The copy's range is the record's place in its tree: stated before the walk, so a record
        // the walk keeps private is kept for a node of this copy, and a body the walk reads on
        // demand in another tree cannot land in this table under an id the copy also has.
        record->bodyTree     = &tree;
        record->bodyBegin    = copyBegin;
        record->bodyEnd      = copyEnd;
        record->tmpl         = tmpl;
        record->bindings     = bindings;
        record->instanceType = funcType;
        record->state        = InstanceRecord::State::Checking;
        record->resultType   = nullptr;
        record->failure.clear();
        const bool checkerTriggered = origin == InstanceRequestOrigin::Checker;
        InstanceGuard guard(*this, checkerTriggered);
        // The body of an instance carries the rounds inside it, not the round of the request that
        // asked for it: its private records are read the same way when the builder builds it.
        // A rest call's expansion is built inline in the caller's body, so its body is walked
        // under the call's round on the caller's round path instead, and its types are read at
        // the call-site types the walk binds.
        std::optional<InstanceRoundPathScope> roundPaths;
        std::optional<TypeOfRoundScope> restRound;
        std::optional<StaticTypeWalkScope> restStaticWalk;
        if (restBody) {
            restRound.emplace(*this, roundCall, 0);
            restStaticWalk.emplace(*this);
        } else {
            roundPaths.emplace(*this);
        }
        // The private records this check writes are the record's own, and a re-check starts them
        // from empty; the copy's ordinary records keep going to the tree.
        record->records.clear();
        std::optional<RecordFrame> recordFrame;
        if (table != nullptr) {
            recordFrame.emplace(*this, record);
        }
        const auto outerBindings = typeBindings_;
        try {
            typeBindings_      = bindings;
            // A body checked on demand is checked outside the walk of the body it is written in:
            // the frames of that walk are gone. The request names the compile-time values of the
            // declaration's enclosing body, and a barrier frame for that body puts them in force
            // for this body alone. The values are read by where the body is written, and the
            // walk outward stops at the body they belong to; the instance's own parameters are
            // pushed over them by its frame.
            std::optional<ConstasFrameGuard> enclosingFrame;
            if (enclosingConstas != nullptr && !checkerTriggered) {
                if (const gct::Node *enclosing =
                        gct::Tree::of(copy) != nullptr
                            ? gct::Tree::of(copy)->enclosingFunctionOf(copy)
                            : nullptr;
                    enclosing != nullptr) {
                    enclosingFrame.emplace(
                        constasFrames_,
                        ConstasFrame{enclosing, *enclosingConstas, true});
                }
            }
            Type *declaredExit = funcType->hasExitType() && isConcrete(funcType->exitType())
                                     ? funcType->exitType()
                                     : nullptr;
            if (funcType->hasExitType()) {
                // A result type may wait for a compile-time parameter (`Pick<T, const flag>`) or
                // name a parameter (`=> Tangent<Pair<P, typeof(q)>>`). The values this instance
                // binds, then the instance's parameters on the checked copy, settle it here so
                // the checked record carries the answer the call and the builder read.
                Type *exitType = funcType->exitType();
                std::map<std::string, camel::core::type::TypeValue> constasValues;
                if (constas != nullptr && !constas->empty()) {
                    for (const auto &[name, data] : *constas) {
                        if (data == nullptr) {
                            continue;
                        }
                        if (auto flag =
                                std::dynamic_pointer_cast<camel::core::data::PrimaryData<bool>>(
                                    data)) {
                            constasValues[name] =
                                camel::core::type::TypeValue::ofBool(flag->data());
                        } else if (
                            auto integer =
                                std::dynamic_pointer_cast<camel::core::data::PrimaryData<int64_t>>(
                                    data)) {
                            constasValues[name] =
                                camel::core::type::TypeValue::ofInt(integer->data());
                        } else if (
                            auto integer =
                                std::dynamic_pointer_cast<camel::core::data::PrimaryData<int32_t>>(
                                    data)) {
                            constasValues[name] =
                                camel::core::type::TypeValue::ofInt(integer->data());
                        }
                    }
                }
                std::optional<ConstasGuardScope> guardScope;
                if (!constasValues.empty()) {
                    guardScope.emplace(constasValues);
                    if (Type *substituted = camel::core::type::substituteTypeValues(
                            exitType,
                            constasValues,
                            true,
                            nullptr,
                            module.context().get());
                        substituted != nullptr) {
                        exitType = substituted;
                    }
                }
                if (exitType != nullptr && !isConcrete(exitType)) {
                    ScopeGuard resultScope(*this);
                    // A `typeof` in the exit type may name a `constas` parameter (`typeof(t.[k])`).
                    // The instance's values are in force while the signature is settled, as they
                    // are for the body.
                    std::optional<ConstasFrameGuard> signatureConstas;
                    if (constas != nullptr) {
                        signatureConstas.emplace(
                            constasFrames_,
                            ConstasFrame{copy, *constas, true});
                    }
                    bindParameters(funcType, copy);
                    bindTupleParameters(copy, funcType);
                    Type *resolvedExit = resolveTypeOf(exitType, copy);
                    if (resolvedExit != nullptr && isConcrete(resolvedExit)) {
                        exitType = resolvedExit;
                    }
                }
                if (exitType != nullptr && isConcrete(exitType)) {
                    declaredExit = exitType;
                }
            }
            record->resultType = declaredExit;
            // The packs this instance's signature expands into named parameters: a rule side's
            // template parameter written `...P` became one parameter per member of `P` when the
            // instance's signature was rebuilt at its type bindings, and the body reads the
            // parameter's name as the tuple of those members, as a lambda reads its completed
            // pack. The members and where they begin are read from the declaration's signature
            // with the instance's bindings applied, over the ordinary parameters (the `constas`
            // parameters of `with` values are not ports). A pack of no members (a call with no
            // argument for it) is the empty tuple here and binds the name too. A condition takes
            // its pack as the array of the nodes of the run (`Node[]`, not an expand) and does not
            // come through this path.
            std::vector<gct::TypedTree::LambdaPack> packs;
            std::vector<std::pair<std::string, Type *>> packBindings;
            if (tmpl != nullptr && tmpl->funcType != nullptr) {
                const camel::core::type::FunctionType *declared = tmpl->funcType;
                size_t port                                     = 0;
                const bool hasNames = declared->hasArgNames() &&
                                      declared->argNamesCount() ==
                                          declared->withTypesCount() + declared->normTypesCount();
                for (size_t i = 0; i < declared->normTypesCount(); ++i) {
                    if (declared->normIsConstasAt(i)) {
                        continue;
                    }
                    Type *paramType = declared->normTypeAt(i);
                    if (!camel::core::type::TypeCallType::isExpand(paramType)) {
                        ++port;
                        continue;
                    }
                    Type *expanded = camel::core::type::substituteTypeVars(paramType, bindings);
                    std::vector<Type *> members;
                    if (expanded != nullptr && expanded->code() == TypeCode::Tuple) {
                        auto *tuple = static_cast<TupleType *>(expanded);
                        members.reserve(tuple->size());
                        for (size_t k = 0; k < tuple->size(); ++k) {
                            members.push_back(tuple->typeAt(k));
                        }
                    }
                    if (hasNames) {
                        const std::string name(declared->argNameAt(declared->withTypesCount() + i));
                        gct::TypedTree::LambdaPack pack;
                        pack.name    = name;
                        pack.members = members;
                        pack.inWith  = false;
                        pack.first   = port;
                        packs.push_back(std::move(pack));
                        packBindings.emplace_back(name, TupleType::create(members));
                    }
                    port += members.size();
                }
            }
            if (!packs.empty()) {
                if (gct::TypedTree::TypedNode *typed = writableRecord(copy); typed != nullptr) {
                    typed->packs = std::move(packs);
                }
            }
            walkFunctionBody(
                copy,
                funcType,
                declaredExit,
                false,
                false,
                copy,
                checkerTriggered,
                constas,
                &packBindings);
            // A signature that leaves its result open states it by the checked body: the selected
            // arm of a value `match type`, or the body's direct return. An open or differing body
            // leaves the result unknown here rather than guessing one.
            if (declaredExit == nullptr && !funcType->hasExitType()) {
                Type *inferred    = nullptr;
                bool inconclusive = false;
                bool openExit     = false;
                inferExitType(copy, inferred, inconclusive, openExit, false);
                if (!inconclusive && isConcrete(inferred)) {
                    declaredExit = inferred;
                }
            }
            record->resultType = declaredExit;
        } catch (...) {
            typeBindings_ = outerBindings;
            record->state = InstanceRecord::State::Failed;
            if (table != nullptr) {
                table->noteFailed();
            }
            throw;
        }
        typeBindings_ = outerBindings;
        if (table != nullptr) {
            table->noteChecked();
        }
        record->body   = copy;
        record->bodyId = copyBegin;
        record->state  = InstanceRecord::State::Checked;
        return copy;
    }

    /// The exit type of a function, supplying the type the graph builder would otherwise build a
    /// body for. A concrete written exit answers directly; otherwise the body's own records
    /// answer when it was walked, and a body not yet walked is checked into the overlay first.
    /// No graph is built, no builder is called, and no body the normal pass walked is rewritten.
    Type *exitTypeOfFunction(const gct::Node *func) {
        // The on-demand route serves named functions; an unnamed lambda is reached through the
        // normal walk that knows the position whose value it drops, never through this cache.
        if (func == nullptr || func->type() != gct::NodeKind::FUNC || func->name().empty()) {
            return nullptr;
        }
        Type *declared =
            func->size() > 0 && func->at(0) != nullptr ? func->at(0)->dataType() : nullptr;
        auto *funcType = camel::core::type::asFunctionType(declared);
        // The same shapes the normal walk and the on-demand body check leave out: a rest,
        // `constas`, `with`-rest or headed generic body is not read here, and no fact is written
        // or counted for it.
        if (!functionSignatureStatedHere(funcType, declared, gct::Tree::of(func), func)) {
            return nullptr;
        }
        if (func->nativeDeclaration() || func->size() < 2 || func->ruleBinding()) {
            return nullptr;
        }
        if (funcType->hasExitType() && isConcrete(funcType->exitType())) {
            return funcType->exitType();
        }
        if (const auto found = functionFacts_.find(func); found != functionFacts_.end()) {
            if (found->second.state == FunctionFacts::State::Checking) {
                // The unwritten exit of every body on the stack is part of this cycle: none of
                // them may cache a type read before the cycle closed.
                for (auto &entry : functionFacts_) {
                    if (entry.second.state == FunctionFacts::State::Checking) {
                        entry.second.sawRecursion = true;
                    }
                }
                return nullptr;
            }
            if (found->second.state == FunctionFacts::State::Checked ||
                found->second.state == FunctionFacts::State::Failed) {
                return found->second.exitType;
            }
        }
        gct::Tree *owner = gct::Tree::of(func);
        if (owner == nullptr) {
            return nullptr;
        }
        if (owner != &tree) {
            // Another module's own pass has already walked its ordinary bodies: its records are
            // all this stage reads there. A body it left unread is not walked here, because the
            // tree's metadata (usings, case guards) belongs to that module's tree, not this one.
            if (owner->typed().size() == 0) {
                return nullptr;
            }
            Type *exitType    = nullptr;
            bool inconclusive = false;
            bool openExit     = false;
            inferExitType(func, exitType, inconclusive, openExit, false);
            if (inconclusive) {
                exitType = nullptr;
                openExit = false;
            }
            storeFunctionFacts(func, exitType, openExit, false, inconclusive);
            return exitType;
        }
        auto &started        = functionFacts_[func];
        started.state        = FunctionFacts::State::Checking;
        started.sawRecursion = false;
        if (!walkedBodies_.contains(func)) {
            ++overlayDepth_;
            checkFunctionBody(func);
            --overlayDepth_;
        }
        Type *exitType    = nullptr;
        bool inconclusive = false;
        bool openExit     = false;
        inferExitType(func, exitType, inconclusive, openExit, false);
        const bool sawRecursion = functionFacts_[func].sawRecursion;
        if (sawRecursion) {
            exitType     = nullptr;
            openExit     = false;
            inconclusive = true;
        } else if (inconclusive) {
            exitType = nullptr;
            openExit = false;
        }
        storeFunctionFacts(func, exitType, openExit, sawRecursion, inconclusive);
        return exitType;
    }

    /// The type of an expression a written type asks about (`typeof e`). A recorded type answers
    /// first; an expression of the current tree the normal pass has not recorded is walked into
    /// the overlay. An operand of another tree is never walked here.
    ///
    /// The record that answers must be the current unit's. A node the unit does not cover is a
    /// node of another body -- the declaration an instance copy was made from, or an earlier
    /// instance of it -- and its record was written while that body was walked: the operand is
    /// asked in the bindings of the body the `typeof` is written in, so it is walked again here
    /// instead of answering from the other body's value.
    Type *typeOfExpression(const gct::node_ptr_t &expression, bool refresh = false) {
        if (expression == nullptr) {
            return nullptr;
        }
        const gct::Tree *owner = gct::Tree::of(expression);
        if (owner == nullptr) {
            return nullptr;
        }
        const InstanceRecord *unit = currentRecord();
        const bool ownRecord = unit == nullptr || unit->covers(owner, owner->idOf(expression));
        if ((!refresh || staticTypeWalk_ == 0) && ownRecord) {
            if (Type *known = recordedTypeOf(expression); isConcrete(known)) {
                return known;
            }
        }
        if (owner == &tree && !ownRecord) {
            // A private walk of another body's node leaves its answer in the overlay; this body
            // does not read it, and a walk that settles nothing here must not fall back on it.
            if (const auto found = overlay_.find(owner); found != overlay_.end()) {
                found->second.erase(owner->idOf(expression));
            }
        }
        if (owner != &tree || owner->idOf(expression) == gct::Tree::kInvalidNodeId) {
            return nullptr;
        }
        ++overlayDepth_;
        if (refresh) {
            ++forceOverlayWrites_;
        }
        try {
            ScopeGuard scope(*this);
            walk(expression, Place{});
        } catch (...) {
            if (refresh) {
                --forceOverlayWrites_;
            }
            --overlayDepth_;
            throw;
        }
        if (refresh) {
            --forceOverlayWrites_;
        }
        --overlayDepth_;
        Type *type = recordedTypeOf(expression);
        if (isConcrete(type)) {
            return type;
        }
        return nullptr;
    }

    /// The record a written `typeof` answers on: the node the type was written at.
    void recordTypeOfOperand(const gct::Node *writtenAt, const std::string &name, Type *resolved) {
        if (writtenAt == nullptr || resolved == nullptr) {
            return;
        }
        if (gct::TypedTree::TypedNode *record = writableRecord(const_cast<gct::Node *>(writtenAt));
            record != nullptr) {
            record->typeofTypes[name] = resolved;
        }
    }

    /// The record of a written `typeof` inside a static expansion, on the node the type was
    /// written at, under the round path it was written in. It goes into the tree's own record even
    /// in a private overlay: the graph builder builds that very node and reads the answer by the
    /// same path. Static round records never overwrite the ordinary one, and the ordinary one is
    /// never read while a round record exists.
    void recordTypeOfRound(const gct::Node *writtenAt, const std::string &name, Type *resolved) {
        if (writtenAt == nullptr || resolved == nullptr) {
            return;
        }
        gct::Tree *owner = gct::Tree::of(writtenAt);
        if (owner == nullptr) {
            return;
        }
        const gct::Tree::NodeId id = owner->idOf(writtenAt);
        if (id == gct::Tree::kInvalidNodeId) {
            return;
        }
        owner->typed().entry(id).typeofRoundTypes[name][typeOfRounds_] = resolved;
    }

    /// Says why a written `typeof` has no operand type yet, on the node the type was written at:
    /// the graph builder reads it to decide whether its old inference may still answer.
    void recordTypeOfFallback(
        const gct::Node *writtenAt, const std::string &name,
        gct::TypedTree::TypedNode::TypeOfFallback reason) {
        if (writtenAt == nullptr || reason == gct::TypedTree::TypedNode::TypeOfFallback::None) {
            return;
        }
        gct::Tree *owner = gct::Tree::of(writtenAt);
        if (owner == nullptr) {
            return;
        }
        const gct::Tree::NodeId id = owner->idOf(writtenAt);
        if (id == gct::Tree::kInvalidNodeId) {
            return;
        }
        owner->typed().entry(id).typeofFallbacks[name] = reason;
    }

    /// Report `TypeOfNotAValue` once for a written `typeof` at its operand's source position.
    /// The message and source text are the graph builder's, so the stage that answers the type
    /// is the one that reports it. The module's own sink is used even in a private instance,
    /// static or rest walk: this refusal is the rule's one answer, and it must not vanish there.
    void reportTypeOfNotAValue(
        const gct::Node *writtenAt, const std::string &name, const gct::node_ptr_t &operand,
        const char *why) {
        if (operand == nullptr) {
            return;
        }
        if (writtenAt != nullptr && !typeofReported_[writtenAt].insert(name).second) {
            return;
        }
        const auto *context =
            module.context() != nullptr ? module.context()->sourceContext().get() : nullptr;
        rootDiagnostics_->of(SemanticDiag::TypeOfNotAValue)
            .atOrigin(operand->origin())
            .commit(gct::sourceTextOf(context, operand), why);
    }

    /// The concrete target of a cast written with a type variable under the instance's bindings.
    /// The cast node keeps the written target as its record (the builder reads it to tell a
    /// literal converted to a type variable from a concrete cast), so an argument read resolves
    /// the target the way `walkCast` does.
    Type *resolvedCastTypeOf(const gct::node_ptr_t &node) const {
        if (node == nullptr || node->type() != gct::NodeKind::CAST) {
            return nullptr;
        }
        Type *written = node->targetType();
        if (written == nullptr) {
            return nullptr;
        }
        if (isConcrete(written)) {
            return written;
        }
        if (!typeBindings_.empty()) {
            if (Type *bound = camel::core::type::substituteTypeVars(written, typeBindings_);
                bound != nullptr && isConcrete(bound)) {
                return bound;
            }
        }
        return nullptr;
    }

    /// `type` with a `typeof` placeholder resolved from its operand's type and a pure type-level
    /// application evaluated; null when a part cannot be stated.
    Type *resolveTypeOf(Type *type, const gct::Node *writtenAt) {
        if (type == nullptr) {
            return nullptr;
        }
        if (!typeBindings_.empty()) {
            Type *bound = camel::core::type::substituteTypeVars(type, typeBindings_);
            if (bound != nullptr) {
                type = bound;
            }
        }
        if (isConcrete(type)) {
            return type;
        }
        if (gct::hasTypeOfPlaceholder(type)) {
            // A placeholder anywhere in the type (a type function's argument, a match subject,
            // an array/tuple/function member) resolves from its operand's type: the operand is
            // typed on demand when it is in this tree and not yet walked. A placeholder whose
            // operand has no concrete type leaves the whole type undecided.
            const gct::Tree *owner = writtenAt != nullptr ? gct::Tree::of(writtenAt) : &tree;
            if (owner == nullptr) {
                owner = &tree;
            }
            std::vector<std::string> names;
            camel::core::type::collectTypeVars(type, names);
            camel::core::type::type_bindings_t bindings;
            for (const std::string &name : names) {
                if (!name.starts_with(gct::kTypeOfPlaceholderPrefix)) {
                    continue;
                }
                const gct::node_ptr_t operand = owner->typeOfOperandOf(name);
                if (operand == nullptr) {
                    return nullptr;
                }
                const size_t reportsBefore = operandNoMatchingReports_;
                const size_t refusalsBefore = staticKeyRefusals_;
                Type *resolved             = typeOfExpression(operand, true);
                if (resolved == nullptr) {
                    // The operand has no type. When this walk reported a call or operator with no
                    // matching overload, the builder is told that the refusal is already stated
                    // and must not infer a type for the operand; every other missing type is the
                    // builder's internal error naming the `typeof`. Only a written `typeof` reports
                    // the refusal here: the type oracle asks for the type of other expressions too
                    // while overloads are still being chosen.
                    if (const auto found = noMatchingReports_.find(operand);
                        found != noMatchingReports_.end() &&
                        reportedNoMatching_.insert(operand).second) {
                        reportNoMatchingFunction(
                            *rootDiagnostics_,
                            operand->origin(),
                            found->second.argumentTypes,
                            found->second.overloads);
                        ++operandNoMatchingReports_;
                    }
                    using Fallback        = gct::TypedTree::TypedNode::TypeOfFallback;
                    const bool reported   = operandNoMatchingReports_ != reportsBefore ||
                                            reportedNoMatching_.contains(operand);
                    bool staticKeyRefused = staticKeyRefusals_ != refusalsBefore;
                    if (!staticKeyRefused && operand != nullptr) {
                        const gct::TypedTree::TypedNode *record = findRecord(operand);
                        staticKeyRefused = record != nullptr && record->staticAccessKeyRefused;
                    }
                    if (reported || staticKeyRefused) {
                        // The refusal is already stated by this checker: no overload reported for
                        // the operand, or the static key it needs was reported as not constant.
                        // The graph builder aborts silently; it does not infer a type.
                        recordTypeOfFallback(writtenAt, name, Fallback::ReportedNoMatching);
                    }
                    return nullptr;
                }
                if (!isConcrete(resolved)) {
                    return nullptr;
                }
                if (resolved->code() == TypeCode::Void) {
                    reportTypeOfNotAValue(writtenAt, name, operand, "void");
                    return nullptr;
                }
                bindings.emplace_back(name, resolved);
                if (staticTypeWalk_ > 0) {
                    recordTypeOfRound(writtenAt, name, resolved);
                } else if (overlayDepth_ == 0) {
                    recordTypeOfOperand(writtenAt, name, resolved);
                }
            }
            if (bindings.empty()) {
                return nullptr;
            }
            Type *substituted = camel::core::type::substituteTypeVars(type, bindings);
            if (substituted == nullptr || gct::hasTypeOfPlaceholder(substituted)) {
                return nullptr;
            }
            return evaluateTypeLayer(substituted);
        }
        return evaluateTypeLayer(type);
    }

    /// A name the checker holds in a local scope (`Builder::nodeAt`, `genericAt`, `graphsAt`):
    /// the whole node-scope chain first, then the whole template chain, then the whole graph
    /// chain -- a name of an inner function is looked at after a value of an enclosing one. Returns
    /// whether the name is held; `type` is null when the stage cannot state its type.
    bool lookupLocal(const std::string &name, Type *&type) const {
        if (const Binding *binding = localValueBinding(name); binding != nullptr) {
            type = binding->type;
            return true;
        }
        if (localShadowed(name)) {
            type = nullptr;
            return true;
        }
        return false;
    }

    /// The innermost value binding of `name` in the local node-scope chain alone.
    const Binding *localValueBinding(const std::string &name) const {
        for (auto it = scopes_.rbegin(); it != scopes_.rend(); ++it) {
            if (auto value = it->values.find(name); value != it->values.end()) {
                return &value->second;
            }
        }
        return nullptr;
    }

    /// Whether a local template or function of `name` shadows an outer value: `lookupLocal` stops
    /// at either with no type, the way the builder's name answer stops at it.
    bool localShadowed(const std::string &name) const {
        for (auto it = scopes_.rbegin(); it != scopes_.rend(); ++it) {
            if (it->templates.contains(name)) {
                return true;
            }
        }
        for (auto it = scopes_.rbegin(); it != scopes_.rend(); ++it) {
            if (it->functions.contains(name)) {
                return true;
            }
        }
        return false;
    }

    /// The binding a name written in `written` resolves to, when it is a local declaration: the
    /// local value chain first (a local template or function of the name stops the lookup with no
    /// binding), then the module's top-level values under the module-level name.
    const Binding *lookupValueBinding(const std::string &written) const {
        if (const Binding *local = localValueBinding(written); local != nullptr) {
            return local;
        }
        if (localShadowed(written)) {
            return nullptr;
        }
        return lookupValueBindingUnder(moduleLevelName(written));
    }

    /// The module's top-level value binding of `preludeName` (`moduleLevelName`'s result): the
    /// half of `lookupValueBinding` a read that already resolved the name asks.
    const Binding *lookupValueBindingUnder(const std::string &preludeName) const {
        if (auto it = moduleValues_.find(preludeName); it != moduleValues_.end()) {
            return &it->second;
        }
        return nullptr;
    }

    /// Whether this walk feeds the capture analysis. Function bodies only when walked normally;
    /// the module's own top level records its values so a function body can find their owner.
    bool recordsCapture() const {
        return captureNormal_ || (capture_.currentFunction() == nullptr && overlayDepth_ == 0);
    }

    /// Whether a CAST stands for the value it converts: an annotation that asks for no conversion
    /// (the same type, or a stream annotation that only omits the terminal), a function-type
    /// cast, a `never` value, or a rank-zero array. The graph builder returns the operand node for
    /// these and makes a node at the cast's origin otherwise; the capture origin follows that.
    bool castIsIdentity(const gct::node_ptr_t &node) const {
        if (node == nullptr || node->type() != gct::NodeKind::CAST || node->size() == 0) {
            return false;
        }
        const gct::node_ptr_t &operand = node->at(0);
        if (operand == nullptr) {
            return false;
        }
        Type *target = recordedTypeOf(node);
        if (target == nullptr) {
            target = node->targetType();
        }
        Type *source = recordedTypeOf(operand);
        if (target == nullptr || source == nullptr) {
            return false;
        }
        if (source->code() == TypeCode::Never || target->code() == TypeCode::Function) {
            return true;
        }
        if (target->code() == TypeCode::Array) {
            const auto *array = tt::as_ptr<ArrayType>(target);
            if (array != nullptr) {
                Type *rankZero = array->rankZeroType();
                if (rankZero != nullptr && rankZero->assignableFrom(source)) {
                    return true;
                }
            }
        }
        if (node->annotation()) {
            if (target->equals(source)) {
                return true;
            }
            const auto *targetStream = camel::core::type::asStreamType(target);
            const auto *sourceStream = camel::core::type::asStreamType(source);
            if (targetStream != nullptr && sourceStream != nullptr &&
                targetStream->terminalType() == nullptr) {
                return true;
            }
        }
        return false;
    }

    /// The value origin of a written value: a `let`/`var` current value, a parameter port, a
    /// match case's projection, an unpack member read, or the node itself. A name alias follows
    /// the value the declaration currently stands for rather than the use's own origin.
    camel::source::origin_id_t originOfValue(const gct::node_ptr_t &node) const {
        if (node == nullptr) {
            return camel::source::kInvalidOriginId;
        }
        gct::node_ptr_t current = node;
        while (current != nullptr && current->type() == gct::NodeKind::CAST &&
               castIsIdentity(current)) {
            current = current->size() > 0 ? current->at(0) : nullptr;
        }
        if (current == nullptr) {
            return camel::source::kInvalidOriginId;
        }
        if (current->type() == gct::NodeKind::LINK) {
            // A call's GCT node is located at its argument list; the value the old builder makes
            // for the call is located at the whole call expression.
            return callExpressionOrigin(module, current);
        }
        if (current->type() == gct::NodeKind::DREF) {
            const std::string name = moduleLevelName(current->name());
            if (const Binding *binding = lookupValueBinding(name); binding != nullptr) {
                if (const CaptureBindingInfo *info =
                        capture_.find(binding->record.declaration, name);
                    info != nullptr) {
                    return info->origin;
                }
            }
        }
        return current->origin();
    }

    /// The type the written value node carries in the old graph builder's capture read: a name
    /// alias follows the value its declaration currently stands for, as `originOfValue` does; a
    /// call or any other value keeps its own recorded type. A narrowed use is not followed here:
    /// the captured value keeps the type it was made with.
    Type *captureValueType(const gct::node_ptr_t &node) {
        if (node == nullptr) {
            return nullptr;
        }
        gct::node_ptr_t current = node;
        while (current != nullptr && current->type() == gct::NodeKind::CAST &&
               castIsIdentity(current)) {
            current = current->size() > 0 ? current->at(0) : nullptr;
        }
        if (current == nullptr) {
            return nullptr;
        }
        if (current->type() == gct::NodeKind::DREF) {
            const std::string name = moduleLevelName(current->name());
            if (const Binding *binding = lookupValueBinding(name); binding != nullptr) {
                if (const CaptureBindingInfo *info =
                        capture_.find(binding->record.declaration, name);
                    info != nullptr && info->type != nullptr) {
                    return info->type;
                }
                return binding->type;
            }
        }
        if (Type *type = recordedTypeOf(current); type != nullptr) {
            return type;
        }
        return tree.nativeValueTypeOf(current);
    }

    /// A binding the walk reads (`Builder::insertNode` / `getSsaValue`): a name the builder
    /// declares in the scope it stands in. At the module's top level the name is the root node
    /// scope's; a null type keeps a shadow a lookup stops at.
    void bindValue(const std::string &name, const Binding &binding) {
        if (name.empty() || name == gct::kDiscardName) {
            return;
        }
        if (scopes_.empty()) {
            moduleValues_[name] = binding;
            return;
        }
        scopes_.back().values[name] = binding;
    }

    /// A parameter of a function body: it resolves to the function that declares it. Its value
    /// origin is the body port the graph builder makes (`parameterPortOrigins`).
    void bindParameter(
        std::string_view name, Type *type, bool isVar, const gct::Node *declaration,
        camel::source::origin_id_t origin) {
        Binding binding;
        binding.type   = isConcrete(type) ? type : nullptr;
        binding.record = bindingRecord(BindingRef::Kind::Parameter, declaration, isVar);
        bindValue(std::string(name), binding);
        if (recordsCapture()) {
            capture_.declare(
                binding.record.declaration,
                std::string(name),
                binding.record.writable,
                binding.type,
                origin);
        }
    }

    /// The names a tuple parameter destructures into: each is a parameter of the body and reads
    /// its component of the parameter's tuple. The old GIR reports a count mismatch at the
    /// function (builder.cpp#Builder::buildFuncBody); this is that report point moved to the
    /// checker's walk. A
    /// parameter type that is not a tuple or not the count the names need leaves the names with
    /// no type, not with a guess; no report is made from a private overlay walk.
    void
    bindTupleParameters(const gct::node_ptr_t &func, camel::core::type::FunctionType *funcType) {
        if (func == nullptr || funcType == nullptr) {
            return;
        }
        const auto *tuples = gct::Tree::of(func)->tupleParamsOf(func);
        if (tuples == nullptr) {
            return;
        }
        // The old GIR's component read is registered at the function's gct origin
        // (`gir.tuple.param`), not at the parameter port or the component's own source: a
        // capture of a tuple parameter name reports at the unpacking function node. The
        // parameter origins still answer count mismatches, which stand at the parameter.
        const std::vector<camel::source::origin_id_t> origins = parameterOrigins(module, func);
        const camel::source::origin_id_t unpackOrigin =
            func->origin() != camel::source::kInvalidOriginId ? func->origin()
                                                              : camel::source::kInvalidOriginId;
        for (const gct::Tree::TupleParamBinding &tupleParam : *tuples) {
            const camel::source::origin_id_t origin = tupleParam.index < origins.size()
                                                          ? origins[tupleParam.index]
                                                          : camel::source::kInvalidOriginId;
            const camel::source::origin_id_t captureOrigin =
                unpackOrigin != camel::source::kInvalidOriginId ? unpackOrigin : origin;
            const size_t withCount = funcType->withTypesCount();
            Type *paramType        = nullptr;
            if (tupleParam.index < withCount) {
                paramType = funcType->withTypeAt(tupleParam.index);
            } else if (tupleParam.index - withCount < funcType->normTypesCount()) {
                paramType = funcType->normTypeAt(tupleParam.index - withCount);
            }
            if (paramType == nullptr || !isConcrete(paramType)) {
                continue;
            }
            const bool isTuple     = paramType->code() == TypeCode::Tuple;
            const size_t tupleSize = isTuple ? tt::as_ptr<TupleType>(paramType)->size() : 0;
            const bool mismatch    = !isTuple || tupleSize != tupleParam.names.size();
            // A lambda's function type stands `void` at a parameter whose type it left out until
            // its position fills it: `func ((a, b))` starts with one such parameter, not a tuple.
            // The parameter is one value once the position has completed it, and a mismatch is
            // reported then. Reading the unfilled slot as the parameter's type would report every
            // correct lambda as a mismatch; the old GIR reports a real mismatch once the position
            // has completed it. The names are still recorded, with no target type guessed for
            // them.
            const auto *unwritten = gct::Tree::of(func)->unwrittenParamsOf(func);
            const bool deferredLambda =
                func->name().empty() && !isTuple && unwritten != nullptr &&
                std::ranges::any_of(*unwritten, [&](const gct::Tree::UnwrittenParam &param) {
                    return param.index == tupleParam.index;
                });
            if (deferredLambda) {
                for (const std::string &name : tupleParam.names) {
                    if (name.empty() || name == gct::kDiscardName) {
                        continue;
                    }
                    Binding binding;
                    binding.record = bindingRecord(BindingRef::Kind::Parameter, func, false);
                    bindValue(name, binding);
                    if (recordsCapture()) {
                        capture_.declare(
                            binding.record.declaration,
                            name,
                            binding.record.writable,
                            binding.type,
                            captureOrigin);
                    }
                }
                continue;
            }
            recordUnpackFacts(func, mismatch);
            for (size_t i = 0; i < tupleParam.names.size(); ++i) {
                const std::string &name = tupleParam.names[i];
                if (name.empty() || name == gct::kDiscardName) {
                    continue;
                }
                Binding binding;
                binding.type   = isTuple && i < tupleSize
                                     ? tt::as_ptr<TupleType>(paramType)->typeAt(i)
                                     : nullptr;
                binding.record = bindingRecord(BindingRef::Kind::Parameter, func, false);
                bindValue(name, binding);
                if (recordsCapture()) {
                    capture_.declare(
                        binding.record.declaration,
                        name,
                        binding.record.writable,
                        binding.type,
                        captureOrigin);
                }
            }
        }
    }

    /// The binding a name use resolved to is written on the use's record. Nothing is written when
    /// the name resolved to no local declaration.
    void recordBinding(const gct::node_ptr_t &node, const BindingRef &binding) {
        if (node == nullptr || binding.kind == BindingRef::Kind::None) {
            return;
        }
        if (gct::TypedTree::TypedNode *record = writableRecord(node); record != nullptr) {
            record->binding = binding;
        }
    }

    /// Whether the builder's node scope holds `name` as a `var` (`Builder`'s `ssa_.find`):
    /// only a value binding can be a `var`, and the innermost value binding of the name decides
    /// -- the node-scope chain alone, then the module's top-level scope below it.
    bool lookupVar(const std::string &name) const {
        if (const Binding *local = localValueBinding(name); local != nullptr) {
            return local->record.writable;
        }
        if (auto it = moduleValues_.find(name); it != moduleValues_.end()) {
            return it->second.record.writable;
        }
        return false;
    }

    /// A function declaration's name where it is written (`Builder::visitFuncNode` /
    /// `enterScope`): a nested function is a name of its enclosing scope from its declaration on;
    /// a function inside a top-level expression block is in the builder's root graph scope without
    /// a declaration record, so it becomes a module shadow; a top-level function is the table's.
    void bindFunctionDeclaration(const gct::node_ptr_t &node) {
        const std::string &name = node->name();
        if (name.empty()) {
            return; // a lambda binds no name
        }
        if (scopes_.empty()) {
            if (!atRootLevel_) {
                moduleShadows_.insert(name);
                if (!node->nativeDeclaration() && !node->ruleBinding()) {
                    addOverloadNode(moduleShadowOverloads_[name], node);
                    registerLocalDeclaration(node, nullptr);
                }
            }
            return;
        }
        Type *declared    = node->size() > 0 && node->at(0) != nullptr
                                ? resolveTypeOf(node->at(0)->dataType(), node->at(0))
                                : nullptr;
        auto *funcType    = camel::core::type::asFunctionType(declared);
        const bool shadow =
            node->nativeDeclaration() || node->ruleBinding() || node->size() < 2 ||
            node->size() > 2 ||
            !functionSignatureStatedHere(funcType, declared, gct::Tree::of(node), node) ||
            !funcType->hasExitType() || !isConcrete(funcType->exitType());
        scopes_.back().functions[name] = shadow ? nullptr : declared;
        if (!node->nativeDeclaration() && !node->ruleBinding()) {
            addOverloadNode(scopes_.back().overloads[name], node);
            // The declaration's identity text is fixed here, where the body declares it, from
            // the scope chain of the declaration; uses read it from the node.
            registerLocalDeclaration(node, &scopes_.back());
        }
    }

    /// The facts of a named body the normal walk has not reached yet. One entry point: the
    /// checker checks the body into its private overlay here and reads the exit it states, the
    /// same facts a call's result reads. A body already being checked is not entered again.
    void ensureFunctionFacts(const gct::Node *func) {
        if (func == nullptr || func->type() != gct::NodeKind::FUNC || func->name().empty() ||
            func->nativeDeclaration() || func->size() < 2 || func->ruleBinding() ||
            gct::Tree::of(func) != &tree) {
            return;
        }
        if (walkedBodies_.contains(func)) {
            return;
        }
        if (const auto found = functionFacts_.find(func);
            found != functionFacts_.end() && found->second.state != FunctionFacts::State::Unknown) {
            return;
        }
        auto &started        = functionFacts_[func];
        started.state        = FunctionFacts::State::Checking;
        started.sawRecursion = false;
        ++overlayDepth_;
        checkFunctionBody(func);
        --overlayDepth_;
        Type *exitType    = nullptr;
        bool inconclusive = false;
        bool openExit     = false;
        inferExitType(func, exitType, inconclusive, openExit, false);
        const bool sawRecursion = functionFacts_[func].sawRecursion;
        if (sawRecursion || inconclusive) {
            exitType = nullptr;
            openExit = false;
        }
        storeFunctionFacts(func, exitType, openExit, sawRecursion, inconclusive);
    }

    /// The function value a named function states at a production site: its declared signature
    /// with the open resource clause its checked body fixes. A body not checked yet is checked on
    /// demand; a value the body cannot state stays open.
    Type *functionValueWithEffect(const gct::Node *func, Type *signature) {
        if (func == nullptr || signature == nullptr) {
            return signature;
        }
        auto *fn = camel::core::type::asFunctionType(signature);
        if (fn == nullptr || func->type() != gct::NodeKind::FUNC || func->size() < 2 ||
            func->nativeDeclaration() || func->ruleBinding() || gct::Tree::of(func) != &tree) {
            return signature;
        }
        ensureFunctionFacts(func);
        if (const auto facts = functionFacts_.find(func);
            facts != functionFacts_.end() &&
            facts->second.state == FunctionFacts::State::Checking) {
            return signature;
        }
        Type *value = signature;
        if (fn->resources().mode == sem::ResourceSignature::Mode::Generic) {
            const EffectSummary effect = effectSummaries().of(func);
            if (effect.complete && !effect.writes &&
                effect.resources.mode == sem::ResourceSignature::Mode::Concrete &&
                effect.resources.anyOf.empty()) {
                if (FunctionType *closed = functionTypeWithResources(fn, effect.resources)) {
                    value = closed;
                }
            }
        }
        return value;
    }

    /// The type of a name the module's own declarations answer for, when the table names it and
    /// the row's value is a single declaration this stage can type: a value its walk typed, or a
    /// plain function whose written signature and result type are concrete. A generic, a decorated
    /// function, a pass, a `when` conditional, a body-less operator group, a name several
    /// declarations share and a native entity other than an operator group or a value are not
    /// value names this stage can state.
    Type *typeOfDeclaration(const name::Declaration &decl) const {
        if (decl.module == nullptr || decl.when != nullptr || decl.pass || decl.operatorGroup) {
            return nullptr;
        }
        if (decl.kind != camel::compile::NameKind::Value &&
            decl.kind != camel::compile::NameKind::Function) {
            return nullptr;
        }
        const name::ModuleNames *declaring = names.find(decl.module);
        if (declaring == nullptr) {
            return nullptr;
        }
        if (decl.kind == camel::compile::NameKind::Function) {
            if (declaring->decoratedNames.contains(decl.name)) {
                return nullptr;
            }
            Type *signature = const_cast<camel::core::type::FunctionType *>(decl.signature);
            auto *funcType  = camel::core::type::asFunctionType(signature);
            const gct::Node *bindingFunction = ruleBindingFunctionOf(decl.node);
            if (funcType == nullptr || !isConcrete(signature) || !funcType->hasExitType() ||
                !isConcrete(funcType->exitType()) || funcType->hasRest() ||
                funcType->hasConstas() || funcType->hasWithRest()) {
                return nullptr;
            }
            // A rule binding read as a value is what `ruleBindingValueType` states: the rule
            // its defaulted `with` parameters leave, the same type the resolver records.
            if (Type *ruleValue = ruleBindingValueType(bindingFunction, funcType);
                ruleValue != nullptr) {
                return ruleValue;
            }
            return signature;
        }
        // A value: the type the declaration's own tree recorded where its name is bound. A tree
        // another module declared writes no typed record this stage can read (the record lives in
        // the tree that typed it), so the declaration node's own facts state the type there: the
        // type a native value declares and the type a cell the declaration writes.
        if (declaring->tree == nullptr || decl.node == nullptr) {
            return nullptr;
        }
        const gct::node_ptr_t binding = findBindingNode(decl.node, decl.name);
        if (binding == nullptr) {
            return nullptr;
        }
        Type *type = recordedTypeOf(binding);
        if (isConcrete(type)) {
            return type;
        }
        if (Type *native = declaring->tree->nativeValueTypeOf(binding); isConcrete(native)) {
            return native;
        }
        for (size_t i = 0; i < binding->size(); ++i) {
            const gct::node_ptr_t &child = binding->at(i);
            if (child == nullptr) {
                continue;
            }
            if (child->type() == gct::NodeKind::TYPE) {
                if (Type *written = child->dataType(); isConcrete(written)) {
                    return written;
                }
            }
            if (child->type() == gct::NodeKind::CAST) {
                if (Type *written = child->targetType(); isConcrete(written)) {
                    return written;
                }
            }
            if (child->type() == gct::NodeKind::DATA && child->data() != nullptr) {
                if (Type *written = child->data()->type(); isConcrete(written)) {
                    return written;
                }
            }
        }
        return nullptr;
    }

    /// The node a top-level value statement binds `name` at (`collectTopLevelBoundNames`'s
    /// shapes): the NREF of a `let`, the NREF a VARI wraps, or the NREF a block's `let` is.
    gct::node_ptr_t
    findBindingNode(const gct::node_ptr_t &statement, const std::string &name) const {
        if (statement == nullptr) {
            return nullptr;
        }
        if (statement->type() == gct::NodeKind::NREF) {
            return statement->name() == name ? statement : nullptr;
        }
        if (statement->type() == gct::NodeKind::VARI) {
            for (size_t i = 0; i < statement->size(); ++i) {
                if (gct::node_ptr_t found = findBindingNode(statement->at(i), name);
                    found != nullptr) {
                    return found;
                }
            }
            return nullptr;
        }
        if (statement->type() == gct::NodeKind::EXEC) {
            for (size_t i = 0; i < statement->size(); ++i) {
                const gct::node_ptr_t &child = statement->at(i);
                if (child != nullptr && child->type() == gct::NodeKind::NREF &&
                    child->name() == name) {
                    return child;
                }
            }
        }
        return nullptr;
    }

    /// What a row's value declarations stand for whenever the row names exactly one declaration
    /// this stage can type: any several (an overload set, a name held by more than one source) and
    /// any declaration whose type cannot be stated leave the name unrecorded.
    Type *typeFromDeclarations(const std::vector<const name::Declaration *> &declarations) const {
        if (declarations.size() != 1 || declarations.front() == nullptr) {
            return nullptr;
        }
        return typeOfDeclaration(*declarations.front());
    }

    /// The name the module row is asked under (`Builder::moduleLevelName`): a name a local scope
    /// declares is read as written; else the candidate the namespace chain from the innermost
    /// namespace out names, and the written name when none is declared at the top level.
    std::string moduleLevelName(const std::string &written) const {
        Type *ignored = nullptr;
        if (lookupLocal(written, ignored)) {
            return written;
        }
        return moduleLevelNameOutsideLocal(written);
    }

    /// The module-level name of a name no local scope holds: the candidate the namespace chain
    /// from the innermost namespace out names, and the written name when none is declared at the
    /// top level. `moduleLevelName` asks the local scopes first; a read that has asked them asks
    /// this half only.
    std::string moduleLevelNameOutsideLocal(const std::string &written) const {
        return moduleLevelNameOf(module, namespacePath_, written, names);
    }

    /// The namespace path of a top-level declaration (`Builder::namespacesOf`).
    std::vector<std::string> namespacesOf(const gct::node_ptr_t &node) const {
        return namespacePathOf(tree.namespaceOf(node), node);
    }

    /// Whether the module's own declarations answer for `preludeName` (`moduleLevelName`'s
    /// result) before the import rows are read: values, the module's operator group and native
    /// operator group or value, templates, decorated functions, plain functions, passes. Returns
    /// true when the builder's module step answers (with `type` null when this stage cannot state
    /// the answer); false when the rows are still to be read. The order is `resolveValueName`'s:
    /// `nodeAt`, `mergedOverloads`, `genericAt`, `graphsAt`, `decoratedGraphAt`, `ownNativeEntity`.
    bool
    moduleRowAnswer(const std::string &preludeName, const std::string &written, Type *&type) const {
        const name::ModuleNames *table = names.find(&module);
        if (table == nullptr) {
            type = nullptr;
            return hasNativeValueOrGroup(preludeName) ||
                   (written != preludeName && hasNativeValueOrGroup(written));
        }
        if (auto it = table->values.find(preludeName); it != table->values.end()) {
            type = typeFromDeclarations(it->second);
            return true;
        }
        if (table->operators.contains(preludeName)) {
            const auto &group = table->operators.at(preludeName);
            type              = group.size() == 1 && group.front() != nullptr
                                    ? operatorValueType(*group.front(), names)
                                    : nullptr;
            return true;
        }
        if (hasNativeValueOrGroup(preludeName) ||
            (written != preludeName && hasNativeValueOrGroup(written))) {
            type = nullptr;
            return true;
        }
        if (table->generics.contains(preludeName)) {
            type = nullptr;
            return true;
        }
        if (table->decoratedNames.contains(preludeName)) {
            type = nullptr;
            return true;
        }
        if (auto it = table->functions.find(preludeName); it != table->functions.end()) {
            type = typeFromDeclarations(it->second);
            return true;
        }
        if (table->passes.contains(preludeName)) {
            type = nullptr;
            return true;
        }
        return false;
    }

    /// Whether the module's own native entities answer for `name` as a value name: an operator
    /// group or a value (`Builder::ownNativeEntity`, Form::Native). A native function or other
    /// entity is not one (the builder reads the rows for it).
    bool hasNativeValueOrGroup(const std::string &name) const {
        const std::optional<camel::core::module::entity> own =
            module.getNativeEntity(Reference(name));
        return own.has_value() && (own->isOperGroup() || own->isValue());
    }

    /// The type a name read in the current place stands for, when this coverage can state it --
    /// local scope, module's own names, then the import rows in `nameRows`' order (the block head,
    /// a name imported by name, a `using namespace` in force, every import's answer, the names an
    /// import brings unasked, the prelude). Null leaves the read unrecorded.
    Type *lookupValueType(const std::string &written) const {
        Type *local = nullptr;
        if (lookupLocal(written, local)) {
            return local;
        }
        return lookupValueTypeUnder(written, moduleLevelName(written));
    }

    /// The half of `lookupValueType` for a name no local scope holds: the module's own values and
    /// rows, then the block heads and the import rows. `preludeName` is the name the rows answer
    /// under (`moduleLevelName`), resolved once by a read that asks both halves.
    Type *lookupValueTypeUnder(const std::string &written, const std::string &preludeName) const {
        if (auto it = moduleValues_.find(preludeName); it != moduleValues_.end()) {
            return it->second.type;
        }
        if (moduleShadows_.contains(preludeName)) {
            return nullptr;
        }
        Type *moduleType = nullptr;
        if (moduleRowAnswer(preludeName, written, moduleType)) {
            return moduleType;
        }
        /// The BlockHead row (`resolveValueName`'s BlockHead case): the innermost head whose
        /// module exports the name as a value answers; a head that exports a tag does not.
        if (const auto *head = headExportingEntity(names, headStack_, written); head != nullptr) {
            const name::ModuleNames *headTable = names.find(head);
            if (headTable == nullptr) {
                return nullptr; // a C++ head module: its entity has no declaration to type
            }
            return typeFromDeclarations(headTable->exportedDeclarations(written));
        }
        ImportRowAnswer usingAnswer;
        const bool usingInForce = usingDepth_ > 0;
        if (usingInForce) {
            // A `using namespace` in force opens names this stage does not read yet: the builder
            // may take one from this module or an import, so the lookup stops here.
            usingAnswer.answered = true;
            usingAnswer.held     = true;
            usingAnswer.opened   = true;
        }
        const ImportRowAnswer answer = importRowAnswer(
            names,
            module,
            written,
            preludeName,
            usingInForce ? &usingAnswer : nullptr);
        if (!answer.answered) {
            return nullptr;
        }
        return answer.entity ? typeFromDeclarations(answer.declarations) : nullptr;
    }

    /// The answers one value name read needs, resolved once: the module-level name the rows are
    /// asked under (`moduleLevelName`), the type the name states (`lookupValueType`) and the
    /// binding it names (`lookupValueBinding`). A name a local scope holds is answered from the
    /// scope alone; an outer name's module-level name, type and module value binding are asked
    /// once and handed to the walk, so a read does not look the same name up three times.
    struct ValueName {
        std::string preludeName;
        Type *type             = nullptr;
        const Binding *binding = nullptr;
    };

    /// Resolve one value name once: the local value binding, else a local shadow (the name is held
    /// with no type), else the module-level name with the type and the binding under it.
    ValueName resolveValueName(const std::string &written) const {
        ValueName out;
        if (const Binding *local = localValueBinding(written)) {
            out.preludeName = written;
            out.type        = local->type;
            out.binding     = local;
            return out;
        }
        if (localShadowed(written)) {
            out.preludeName = written;
            return out;
        }
        out.preludeName = moduleLevelNameOutsideLocal(written);
        out.type        = lookupValueTypeUnder(written, out.preludeName);
        out.binding     = lookupValueBindingUnder(out.preludeName);
        return out;
    }

    /// The innermost block head whose module answers `name` as an entity: the name layer a headed
    /// block's body reads the name from (the BlockHead row of `rowForName`). Null when the body
    /// is in no headed block or no head answers the name.
    const camel::core::module::Module *headModuleAnswering(const std::string &name) const {
        if (conditionModule_ != nullptr && conditionModule_ != &module) {
            return nullptr;
        }
        return headExportingEntity(names, headStack_, name);
    }

    /// The value type of a name a module layer holds as an entity without a value declaration: a
    /// native function the importing module lists as an operator group (`map<nodes>`), or such a
    /// name read in a headed block's body from the head module. Its declaration is in the
    /// declaring module, so the value declaration row is empty; the candidate source reads the
    /// entity (and the written declaration) the layer brings. A native function is both a rule of
    /// the exporting module's group and a written declaration, and the two paths need not state
    /// the same type: the group's rule is the layer's reading of the name, while the declaration
    /// is what the name was written as. The declaration states the type a value use has, so when
    /// the name has a written declaration only the declarations count as candidates. Only one
    /// written function signature counts; a group of different overloads has no single value type.
    /// A rule whose declaration states no type leaves the name unrecorded.
    Type *importedValueType(const std::string &written) {
        if (candidates == nullptr) {
            return nullptr;
        }
        std::vector<const gct::Node *> local;
        const RowView row = rowForName(written, local);
        if (!row.held || row.builtin || row.own || row.ownNative || !row.declarations.empty()) {
            return nullptr;
        }
        // The row is a module layer holding the name as an entity without a value declaration:
        // the module's import row (`map<nodes>` over an imported native function), or -- for a
        // body a block head made a reader of the head module's names -- the head module's own
        // name layer. The candidates are those of the layer that holds the name.
        std::vector<Candidate> found;
        if (row.imported) {
            found = candidates->nameCandidates(module, written, true, false);
        } else {
            const camel::core::module::Module *head = headModuleAnswering(written);
            if (head == nullptr) {
                return nullptr;
            }
            found = candidates->nameCandidates(*head, written, false, false);
        }
        bool hasWrittenDeclaration = false;
        for (const Candidate &candidate : found) {
            if (candidate.form == Candidate::Form::NativeFunction) {
                hasWrittenDeclaration = true;
                break;
            }
        }
        Type *value = nullptr;
        std::string seen;
        for (const Candidate &candidate : found) {
            if (hasWrittenDeclaration && candidate.form != Candidate::Form::NativeFunction) {
                continue;
            }
            if (candidate.signature == nullptr || candidate.isGeneric()) {
                continue;
            }
            Type *signature = const_cast<camel::core::type::FunctionType *>(candidate.signature);
            if (!typeStageStated(signature)) {
                continue;
            }
            const std::string text = signature->toString();
            if (!seen.empty() && seen != text) {
                return nullptr;
            }
            seen  = text;
            value = signature;
        }
        return value;
    }

    /// The value type of the module's own top-level function a name reads as a value (`let g =
    /// twice`): a name read outside a call takes the function value the declaration's written
    /// signature states, the way `typeOfDeclaration` states it for an imported declaration.
    /// A name the module's tree declares more than once, or with a declaration this stage cannot
    /// state (a generic, a native or a rule binding, an open or rest-taking signature), answers
    /// null.
    Type *ownFunctionValueType(const std::string &written) {
        const gct::node_ptr_t root = tree.root();
        if (root == nullptr) {
            return nullptr;
        }
        const std::string name = moduleLevelName(written);
        // A rule binding's value is the `Rule` the name stands for (`ruleBindingValueType`), not
        // a function value, so the name answers null here. The mark is the binding function's
        // own: the declaration record of the same name is a DECL, which never carries it, so the
        // function node is what the root is scanned for. Asking a DECL for the mark asserted in a
        // debug build (`Node::check`).
        for (size_t i = 0; i < root->size(); ++i) {
            const gct::node_ptr_t &child = root->at(i);
            if (child != nullptr && child->type() == gct::NodeKind::FUNC && child->ruleBinding() &&
                child->name() == name) {
                return nullptr;
            }
        }
        size_t count = 0;
        Type *value  = nullptr;
        for (size_t i = 0; i < root->size(); ++i) {
            const gct::node_ptr_t &child = root->at(i);
            if (child == nullptr || child->type() != gct::NodeKind::DECL || !child->isFunc() ||
                child->name() != name) {
                continue;
            }
            if (child->size() != 1 || child->at(0) == nullptr ||
                child->at(0)->type() != gct::NodeKind::TYPE || child->nativeDeclaration()) {
                return nullptr;
            }
            Type *declared = child->at(0)->dataType();
            auto *funcType = camel::core::type::asFunctionType(declared);
            if (!functionSignatureStatedHere(funcType, declared, &tree, child) ||
                !funcType->hasExitType() || !isConcrete(funcType->exitType()) ||
                tree.whenOf(child) != nullptr) {
                return nullptr;
            }
            ++count;
            value = declared;
        }
        return count == 1 ? value : nullptr;
    }

    /// The value type of a rule's generated side function (`name__lhs`, `name__rhs`, the condition
    /// of a rule with a guard): the parser writes these as top-level FUNC nodes, not DECL nodes,
    /// and the maker call refers to them before their bodies are walked. Their written signatures
    /// are the functions the maker's sides stand for; a generic side or a with-parameter side is
    /// left to the instance that binds its type variables, and answers null here.
    Type *ruleSideFunctionValueType(const std::string &written) {
        const gct::node_ptr_t root = tree.root();
        if (root == nullptr) {
            return nullptr;
        }
        const std::string name = lastSegmentOf(written);
        size_t count           = 0;
        Type *value            = nullptr;
        for (size_t i = 0; i < root->size(); ++i) {
            const gct::node_ptr_t &child = root->at(i);
            if (child == nullptr || child->type() != gct::NodeKind::FUNC ||
                child->ruleSide() == gct::RuleSide::None || lastSegmentOf(child->name()) != name) {
                continue;
            }
            if (child->size() < 1 || child->at(0) == nullptr ||
                child->at(0)->type() != gct::NodeKind::TYPE) {
                return nullptr;
            }
            Type *declared = child->at(0)->dataType();
            auto *funcType = camel::core::type::asFunctionType(declared);
            if (!functionSignatureStatedHere(funcType, declared, &tree, child)) {
                return nullptr;
            }
            ++count;
            value = declared;
        }
        return count == 1 ? value : nullptr;
    }

    /// The value type of a generic function written as a value (`let f = id`, an element of
    /// `[id, keep]`, the partial application `f<w>`): the template's signature under its type
    /// parameters, with its `when` text, the type the graph builder states for the same name
    /// (`Builder::genericFunctionTypeOf`). `boundWith` drops the `with` parameters the value's
    /// partial application has bound.
    Type *
    genericFunctionValueTypeOf(const camel::compile::Template *tmpl, size_t boundWith = 0) const {
        if (tmpl == nullptr || tmpl->funcType == nullptr) {
            return nullptr;
        }
        std::vector<std::string> names = tmpl->headParams;
        std::vector<std::string> fromSignature;
        gct::collectTypeVarsWithoutPlaceholders(tmpl->funcType, fromSignature);
        for (const std::string &name : fromSignature) {
            if (std::find(names.begin(), names.end(), name) == names.end()) {
                names.push_back(name);
            }
        }
        const std::string when = tmpl->when != nullptr ? tmpl->when->text : std::string();
        return TypeFunctionType::create(
            "",
            names,
            camel::compile::functionTypeAfterBoundWith(tmpl->funcType, boundWith),
            {},
            false,
            true,
            when);
    }

    /// The parameter defaults of the one declaration a bare function name stands for, read from
    /// the name row: a function name written at a function-typed position is the declaration's
    /// value of that type when its trailing parameters have defaults (expressions 6.1), and the
    /// call fit reads them from the argument to accept the position as written.
    const gct::Tree::ParameterDefaults *argumentDeclarationDefaults(const std::string &name) const {
        std::vector<const gct::Node *> local;
        const RowView row = rowForName(name, local);
        if (local.size() == 1 && local.front() != nullptr &&
            local.front()->type() == gct::NodeKind::FUNC) {
            return tree.parameterDefaultsOf(local.front());
        }
        if (local.empty() && row.declarations.size() == 1) {
            const name::Declaration *declaration = row.declarations.front();
            return declaration != nullptr ? declaration->defaults : nullptr;
        }
        return nullptr;
    }

    /// The value type a bare name states where it is read as a value: a local or top-level
    /// function's written signature, a rule binding's value type, and a generic function's
    /// template type (`let f = id`, `[id, keep]`). The value binding table holds parameters and
    /// `let`s; a name of the rows is read here. A name with several candidates, or a declaration
    /// this stage cannot state, answers null. `genericTemplateValue` is false where the name is a
    /// compile-time callable `with` argument: such a name has no value type of its own in the
    /// caller (the call's resolution names the declaration it stands for instead).
    Type *bareNameValueType(const std::string &name, bool genericTemplateValue = true) {
        std::vector<const gct::Node *> local;
        const RowView row = rowForName(name, local);
        if (local.size() == 1) {
            const gct::Node *func = local.front();
            if (func != nullptr && func->type() == gct::NodeKind::FUNC && func->size() > 0 &&
                func->at(0) != nullptr) {
                Type *signature = func->at(0)->dataType();
                if (isConcrete(signature)) {
                    if (Type *ruleValue = ruleBindingValueType(
                            func,
                            camel::core::type::asFunctionType(signature));
                        ruleValue != nullptr) {
                        return ruleValue;
                    }
                    return functionValueWithEffect(func, signature);
                }
            }
            return nullptr;
        }
        if (local.empty() && row.declarations.size() == 1) {
            const name::Declaration *declaration = row.declarations.front();
            if (declaration != nullptr) {
                if (Type *declared = typeOfDeclaration(*declaration); declared != nullptr) {
                    const gct::Node *func =
                        declaration->definition != nullptr
                            ? static_cast<const gct::Node *>(declaration->definition)
                            : static_cast<const gct::Node *>(declaration->node);
                    return functionValueWithEffect(func, declared);
                }
                if (const camel::compile::Template *tmpl = declaration->templateDecl;
                    tmpl != nullptr) {
                    return genericTemplateValue ? genericFunctionValueTypeOf(tmpl) : nullptr;
                }
            }
            return nullptr;
        }
        if (local.empty() && row.declarations.empty() && lookupValueBinding(name) == nullptr) {
            // A top-level rule binding is a function node the rows do not hold as a value
            // declaration; the rule its defaulted `with` parameters leave is its value
            // (`ruleBindingValueType`), the type the resolver records for the name.
            const gct::node_ptr_t root       = tree.root();
            const std::string qualified      = moduleLevelName(name);
            size_t count                     = 0;
            const gct::Node *bindingFunction = nullptr;
            Type *signature                  = nullptr;
            for (size_t i = 0; root != nullptr && i < root->size(); ++i) {
                const gct::node_ptr_t &child = root->at(i);
                if (child == nullptr || child->type() != gct::NodeKind::FUNC ||
                    !child->ruleBinding() || child->name() != qualified) {
                    continue;
                }
                ++count;
                bindingFunction = child;
                signature = child->size() > 0 && child->at(0) != nullptr ? child->at(0)->dataType()
                                                                         : nullptr;
            }
            if (count == 1) {
                if (Type *ruleValue = ruleBindingValueType(
                        bindingFunction,
                        camel::core::type::asFunctionType(signature));
                    ruleValue != nullptr) {
                    return ruleValue;
                }
                if (signature != nullptr && isConcrete(signature)) {
                    return signature;
                }
            }
        }
        return nullptr;
    }

    /// The recorded type a computed element's name stands for: the graph builder's temporary
    /// element name or the program's own value binding.
    Type *referenceValueType(const std::string &name) {
        // A function value whose result is not written yet (`(x: int) => <null>`) is not a type a
        // composite literal can state: the position it enters completes its result, as the graph
        // builder does. Leave it untyped here, like any other open element.
        const auto concreteValue = [](Type *type) -> Type * {
            const auto *function =
                type != nullptr ? camel::core::type::asFunctionType(type) : nullptr;
            if (function != nullptr &&
                (!function->hasExitType() || function->exitType() == nullptr)) {
                return nullptr;
            }
            return type;
        };
        if (const auto found = temporaryRefTypes_.find(name); found != temporaryRefTypes_.end()) {
            return concreteValue(found->second);
        }
        if (const Binding *binding = lookupValueBinding(name); binding != nullptr) {
            return concreteValue(binding->type);
        }
        // A bare function name in a composite literal is a value of its function type. The
        // value binding table holds parameters and `let`s; a top-level or imported function is a
        // declaration the name rows hold, so read its signature there. More than one candidate
        // is an overload choice this stage cannot make without a position; leave it untyped.
        return concreteValue(bareNameValueType(name));
    }

    Type *nodeValueType(const gct::node_ptr_t &node) {
        if (node == nullptr) {
            return nullptr;
        }
        if (Type *type = recordedTypeOf(node); type != nullptr) {
            return type;
        }
        walk(node, Place{});
        return recordedTypeOf(node);
    }

    bool literalElementEnters(
        const std::vector<gct::Tree::LiteralElement> *written, size_t item,
        const gct::data_ptr_t &raw, Type *element) {
        if (element == nullptr) {
            return false;
        }
        if (written != nullptr && item < written->size() && (*written)[item].value.has_value() &&
            camel::compile::literal::kindEnters(*(*written)[item].value, element)) {
            return true;
        }
        if (raw != nullptr && raw->type() != nullptr) {
            return element->assignableFrom(raw->type()) ||
                   camel::core::type::entersImplicitly(element, raw->type());
        }
        return false;
    }

    /// The element type of a computed array literal whose elements were written out, when it can
    /// be stated from the recorded element types. A spread's elements stand in the same array.
    bool computedArrayEntersExpected(
        const gct::node_ptr_t &node, const gct::data_ptr_t &data, Type *valueType, Type *expected) {
        if (expected == nullptr || !isConcrete(expected) || expected->code() != TypeCode::Array ||
            valueType == nullptr || valueType->code() != TypeCode::Array) {
            return false;
        }
        const auto *expectedArray = static_cast<const camel::core::type::ArrayType *>(expected);
        // A stated extent is a shape the value must have; the open one-dimension `T[]` states no
        // length. A rank or a fixed extent is left to the stage that builds the value.
        if (expectedArray->anyRank() || !expectedArray->extents().empty()) {
            return false;
        }
        Type *element = expectedArray->elemType();
        if (element == nullptr) {
            return false;
        }
        const auto array    = std::dynamic_pointer_cast<camel::core::data::ArrayData>(data);
        const auto composed = std::dynamic_pointer_cast<camel::core::data::CompositeData>(data);
        if (array == nullptr || composed == nullptr) {
            return false;
        }
        const auto *written = gct::Tree::of(node)->literalElementsOf(data);
        std::unordered_map<size_t, std::string> refAt;
        for (size_t h = 0; h < composed->holes().size() && h < composed->refs().size(); ++h) {
            refAt[composed->holes()[h]] = std::string(composed->refs()[h]);
        }
        for (size_t i = 0; i < array->raw().size(); ++i) {
            if (const auto ref = refAt.find(i); ref != refAt.end()) {
                Type *item = referenceValueType(ref->second);
                if (item == nullptr || (!element->assignableFrom(item) &&
                                        !camel::core::type::entersImplicitly(element, item))) {
                    return false;
                }
                continue;
            }
            if (!literalElementEnters(written, i, array->raw()[i], element)) {
                return false;
            }
        }
        return true;
    }

    /// Whether one written element of a computed composite stands in the type a position gives
    /// it. A nested resolved literal is checked by the shared composite rule; a scalar or a
    /// computed name is checked as the element it is.
    bool valueEntersCompositeSlot(
        const gct::node_ptr_t &origin, const gct::data_ptr_t &value,
        const std::vector<gct::Tree::LiteralElement> *written, size_t slot, Type *expected) {
        if (value == nullptr || value->type() == nullptr || expected == nullptr) {
            return false;
        }
        if (camel::core::type::isComposite(value->type()->code())) {
            if (gct::compositeEntersIn(value, expected, origin)) {
                return true;
            }
        }
        return literalElementEnters(written, slot, value, expected);
    }

    /// Whether a composite literal with computed elements can take the position's type: the
    /// array, tuple or struct has the position's shape, each computed element is of the type the
    /// position gives its slot, and each written element enters. This is the type side of
    /// `Builder::compositeWithHolesInType`; the value conversion and the diagnostics stay there.
    bool computedCompositeEntersExpected(
        const gct::node_ptr_t &node, const gct::data_ptr_t &data, Type *expected) {
        if (expected == nullptr || !isConcrete(expected) || data == nullptr ||
            data->type() == nullptr || expected->code() != data->type()->code()) {
            return false;
        }
        const auto composed = std::dynamic_pointer_cast<camel::core::data::CompositeData>(data);
        if (composed == nullptr) {
            return false;
        }
        const auto *written = gct::Tree::of(node)->literalElementsOf(data);
        std::vector<Type *> refTypes;
        refTypes.reserve(composed->refs().size());
        for (const std::string &ref : composed->refs()) {
            refTypes.push_back(referenceValueType(ref));
        }
        if (expected->code() == TypeCode::Array) {
            auto *arrayType   = static_cast<camel::core::type::ArrayType *>(expected);
            const auto array  = std::dynamic_pointer_cast<camel::core::data::ArrayData>(data);
            Type *elementType = arrayType->elemType();
            if (array == nullptr || elementType == nullptr || arrayType->anyRank() ||
                arrayType->extents().size() > 1) {
                return false;
            }
            if (arrayType->extents().size() == 1) {
                auto *shape = camel::core::type::ArrayType::create(
                    elementType,
                    std::vector<int64_t>{static_cast<int64_t>(array->raw().size())});
                if (!arrayType->assignableFrom(shape)) {
                    return false;
                }
            }
            std::unordered_map<size_t, Type *> holeTypeAt;
            const auto holes = composed->holes();
            for (size_t i = 0; i < holes.size() && i < refTypes.size(); ++i) {
                holeTypeAt[holes[i]] = refTypes[i];
            }
            for (size_t i = 0; i < array->raw().size(); ++i) {
                if (const auto hole = holeTypeAt.find(i); hole != holeTypeAt.end()) {
                    if (hole->second == nullptr ||
                        (!elementType->assignableFrom(hole->second) &&
                         !camel::core::type::entersImplicitly(elementType, hole->second))) {
                        return false;
                    }
                    continue;
                }
                if (!valueEntersCompositeSlot(node, array->raw()[i], written, i, elementType)) {
                    return false;
                }
            }
            return true;
        }
        if (expected->code() == TypeCode::Tuple) {
            const auto *tupleType = static_cast<const camel::core::type::TupleType *>(expected);
            const auto tuple      = std::dynamic_pointer_cast<camel::core::data::TupleData>(data);
            if (tuple == nullptr || tuple->raw().size() != tupleType->size()) {
                return false;
            }
            std::unordered_map<size_t, Type *> holeTypeAt;
            const auto holes = composed->holes();
            for (size_t i = 0; i < holes.size() && i < refTypes.size(); ++i) {
                holeTypeAt[holes[i]] = refTypes[i];
            }
            for (size_t i = 0; i < tuple->raw().size(); ++i) {
                Type *elementType = tupleType->typeAt(i);
                if (const auto hole = holeTypeAt.find(i); hole != holeTypeAt.end()) {
                    if (elementType == nullptr || hole->second == nullptr ||
                        !(elementType->assignableFrom(hole->second) ||
                          camel::core::type::entersImplicitly(elementType, hole->second))) {
                        return false;
                    }
                    continue;
                }
                if (!valueEntersCompositeSlot(node, tuple->raw()[i], written, i, elementType)) {
                    return false;
                }
            }
            return true;
        }
        if (expected->code() == TypeCode::Struct) {
            const auto *structType = static_cast<const camel::core::type::StructType *>(expected);
            const auto object      = std::dynamic_pointer_cast<camel::core::data::StructData>(data);
            if (object == nullptr || object->raw().size() != structType->size()) {
                return false;
            }
            std::unordered_map<std::string, Type *> refTypeByName;
            for (size_t i = 0; i < composed->refs().size() && i < refTypes.size(); ++i) {
                refTypeByName[std::string(composed->refs()[i])] = refTypes[i];
            }
            size_t index = 0;
            for (const auto &[name, value] : object->raw()) {
                const std::optional<size_t> fieldIndex = structType->findField(name);
                if (!fieldIndex.has_value()) {
                    return false;
                }
                Type *fieldType = structType->typeAt(*fieldIndex);
                if (value != nullptr && value->type() != nullptr &&
                    value->type()->code() == TypeCode::Ref) {
                    const auto ref  = std::dynamic_pointer_cast<camel::core::data::RefData>(value);
                    const auto hole = ref != nullptr ? refTypeByName.find(std::string(ref->ref()))
                                                     : refTypeByName.end();
                    if (hole == refTypeByName.end()) {
                        return false;
                    }
                    if (fieldType == nullptr || hole->second == nullptr ||
                        !(fieldType->assignableFrom(hole->second) ||
                          camel::core::type::entersImplicitly(fieldType, hole->second))) {
                        return false;
                    }
                    ++index;
                    continue;
                }
                if (!valueEntersCompositeSlot(node, value, written, index, fieldType)) {
                    return false;
                }
                ++index;
            }
            return true;
        }
        return false;
    }

    /// The value type of a composite literal S1 left unrecorded: computed elements, a spread, or
    /// an array whose elements are not all written. It is a type question only -- no folding, no
    /// value, no diagnostic; a part that cannot be stated leaves the literal without a type.
    Type *computedCompositeType(const gct::node_ptr_t &node, Type *expected) {
        const gct::data_ptr_t &data = node->data();
        const auto composed = std::dynamic_pointer_cast<camel::core::data::CompositeData>(data);
        if (data == nullptr || data->type() == nullptr || composed == nullptr) {
            return nullptr;
        }
        const gct::Tree *tree = gct::Tree::of(node);
        const auto *spreads   = tree->spreadItemsOf(data);
        const bool hasSpreads = spreads != nullptr && !spreads->empty();
        if (!hasSpreads && composed->resolved()) {
            return nullptr;
        }
        Type *valueType = nullptr;
        if (hasSpreads) {
            const auto array = std::dynamic_pointer_cast<camel::core::data::ArrayData>(data);
            if (array == nullptr) {
                return nullptr;
            }
            std::unordered_map<size_t, size_t> spreadAt;
            for (size_t i = 0; i < spreads->size(); ++i) {
                spreadAt[(*spreads)[i].index] = i;
            }
            std::unordered_map<size_t, gct::node_ptr_t> deferredAt;
            if (const auto *deferred = tree->deferredItemsOf(data); deferred != nullptr) {
                for (const auto &item : *deferred) {
                    deferredAt[item.index] = item.expr;
                }
            }
            std::unordered_map<size_t, std::string> refOfSlot;
            for (size_t h = 0; h < composed->holes().size() && h < composed->refs().size(); ++h) {
                refOfSlot[composed->holes()[h]] = std::string(composed->refs()[h]);
            }
            Type *elementType = nullptr;
            const bool elementFromExpected =
                expected != nullptr && isConcrete(expected) &&
                (expected->code() == TypeCode::Array || expected->code() == TypeCode::Stream);
            if (elementFromExpected) {
                elementType =
                    expected->code() == TypeCode::Array
                        ? static_cast<const camel::core::type::ArrayType *>(expected)->elemType()
                        : static_cast<const camel::core::type::StreamType *>(expected)->elemType();
            }
            bool streamSpread = false;
            for (size_t i = 0; i < array->raw().size(); ++i) {
                if (const auto spread = spreadAt.find(i); spread != spreadAt.end()) {
                    Type *operand = nodeValueType((*spreads)[spread->second].operand);
                    if (operand == nullptr) {
                        return nullptr;
                    }
                    if (operand->code() == TypeCode::Array) {
                        Type *element =
                            static_cast<const camel::core::type::ArrayType *>(operand)->elemType();
                        // An untyped empty array has no element to contribute (the empty array
                        // literal takes its element from the position): spreading it in a growing
                        // value -- `[...xs, e]` -- leaves the element to the other items.
                        if (element != nullptr && element->code() != TypeCode::Void) {
                            if (elementType == nullptr) {
                                elementType = element;
                            } else if (!elementFromExpected) {
                                elementType = camel::core::type::joinTypes(elementType, element);
                            }
                        }
                    } else if (operand->code() == TypeCode::Stream) {
                        streamSpread = true;
                        Type *element =
                            static_cast<const camel::core::type::StreamType *>(operand)->elemType();
                        if (element != nullptr && element->code() != TypeCode::Void) {
                            if (elementType == nullptr) {
                                elementType = element;
                            } else if (!elementFromExpected) {
                                elementType = camel::core::type::joinTypes(elementType, element);
                            }
                        }
                    } else {
                        return nullptr;
                    }
                    continue;
                }
                Type *item = nullptr;
                if (const auto deferred = deferredAt.find(i); deferred != deferredAt.end()) {
                    item = nodeValueType(deferred->second);
                } else if (const auto ref = refOfSlot.find(i); ref != refOfSlot.end()) {
                    item = referenceValueType(ref->second);
                } else if (i < array->raw().size() && array->raw()[i] != nullptr) {
                    item = array->raw()[i]->type();
                }
                if (item == nullptr) {
                    return nullptr;
                }
                elementType =
                    elementType == nullptr
                        ? item
                        : (elementFromExpected ? elementType
                                               : camel::core::type::joinTypes(elementType, item));
            }
            if (elementType == nullptr || !isConcrete(elementType)) {
                return nullptr;
            }
            valueType =
                streamSpread
                    ? static_cast<Type *>(camel::core::type::StreamType::create(
                          elementType,
                          camel::core::sem::ResourceSignature{},
                          camel::core::type::TupleType::create()))
                    : static_cast<Type *>(camel::core::type::ArrayType::create(elementType));
        } else {
            camel::core::type::type_vec_t refTypes;
            refTypes.reserve(composed->refs().size());
            for (const std::string &ref : composed->refs()) {
                Type *type = referenceValueType(ref);
                if (type == nullptr) {
                    return nullptr;
                }
                // An element with no type of its own yet (the literal `null` before its
                // position gives it one) leaves the composite without a type: the builder
                // joins it with the other elements, and a type stated here must not claim
                // one the graph builder would not choose.
                if (type->code() == TypeCode::Void) {
                    return nullptr;
                }
                refTypes.push_back(type);
            }
            auto *own = dynamic_cast<camel::core::type::CompositeType *>(data->type());
            const auto *arrayOwn =
                data->type()->code() == TypeCode::Array
                    ? static_cast<const camel::core::type::ArrayType *>(data->type())
                    : nullptr;
            // An array literal whose elements are all generic function values holds a compile-time
            // list of templates: the graph builder makes no array value of it, and states the
            // list's type as the array of the elements' value types joined in order, keeping the
            // type reached so far where two element types have no common one
            // (`Builder::genericFunctionListTypeOf`; a template value keeps an unbound `with`
            // parameter that has a default, a partial application has bound its `with` arguments
            // away). The record states that same type.
            if (arrayOwn != nullptr && arrayOwn->elemType() != nullptr &&
                arrayOwn->elemType()->code() == TypeCode::Ref && !refTypes.empty() &&
                std::all_of(refTypes.begin(), refTypes.end(), [](Type *type) {
                    return type != nullptr && type->code() == TypeCode::TypeFunc &&
                           static_cast<const TypeFunctionType *>(type)->functionValue();
                })) {
                Type *elementType = refTypes.front();
                for (size_t i = 1; i < refTypes.size(); ++i) {
                    if (Type *joined = camel::core::type::joinTypes(elementType, refTypes[i]);
                        joined != nullptr) {
                        elementType = joined;
                    }
                }
                const std::int64_t extent = static_cast<std::int64_t>(refTypes.size());
                valueType                 = camel::core::type::ArrayType::create(
                    elementType,
                    std::span<const std::int64_t>(&extent, 1));
            } else if (own != nullptr && own->resolved()) {
                // The builder keeps a literal whose own type is already resolved (`{ count: x }`
                // has a `{ count: int? }` type although `x` is not a constant): only a type with
                // variables to bind is resolved by filling its holes.
                valueType = data->type();
            } else {
                Type *cloned    = data->type()->clone();
                auto *composite = dynamic_cast<camel::core::type::CompositeType *>(cloned);
                if (composite == nullptr) {
                    return nullptr;
                }
                valueType = composite->resolve(refTypes);
            }
        }
        if (valueType == nullptr || !isConcrete(valueType)) {
            return nullptr;
        }
        if (expected != nullptr && isConcrete(expected) &&
            (expected->assignableFrom(valueType) ||
             computedCompositeEntersExpected(node, data, expected) ||
             computedArrayEntersExpected(node, data, valueType, expected))) {
            return expected;
        }
        return valueType;
    }

    /// Whether a composite literal argument takes the type a position states: the rule
    /// `Builder::compositeWithHolesInType` fills the literal by. A literal that is already a value
    /// of the position's type takes it; otherwise the position must hold the literal's length or
    /// its fields and every element must enter the type the position gives that element -- an
    /// element that is already a value of a type by ordinary assignment, whether it was written or
    /// computed, and a written constant by its value (`computedCompositeEntersExpected`). The
    /// walk's own tolerance for an element that only enters a `T[]` position by being put into a
    /// form is not a fill the build makes, so it is not part of this answer.
    bool computedLiteralAtPosition(const gct::Node *literal, Type *expected) {
        if (literal == nullptr || expected == nullptr || !isConcrete(expected)) {
            return false;
        }
        gct::node_ptr_t node = const_cast<gct::Node *>(literal);
        if (Type *valueType = computedCompositeType(node, nullptr);
            valueType != nullptr && expected->assignableFrom(valueType)) {
            return true;
        }
        return computedCompositeEntersExpected(node, literal->data(), expected);
    }

    /// The type a composite literal's slot states at `hole` in `shape`: an array's element, the
    /// field a struct literal names, a tuple's element. The graph builder reads the same slots
    /// for the elements it gives a position (`Builder::visitDataNode`'s fill).
    Type *literalSlotType(Type *shape, const gct::data_ptr_t &data, size_t hole) const {
        if (shape == nullptr || data == nullptr) {
            return nullptr;
        }
        if (shape->code() == TypeCode::Array) {
            auto *array = tt::as_ptr<ArrayType>(shape);
            return array != nullptr ? array->elemType() : nullptr;
        }
        if (shape->code() == TypeCode::Struct) {
            if (data->type() == nullptr || data->type()->code() != TypeCode::Struct) {
                return nullptr;
            }
            auto *own = tt::as_ptr<StructType>(data->type());
            auto *pos = tt::as_ptr<StructType>(shape);
            if (own != nullptr && pos != nullptr && hole < own->size()) {
                const std::optional<size_t> at = pos->findField(own->fieldName(hole));
                if (at.has_value()) {
                    return pos->typeAt(*at);
                }
            }
            return nullptr;
        }
        if (shape->code() == TypeCode::Tuple) {
            auto *pos = tt::as_ptr<TupleType>(shape);
            return pos != nullptr && hole < pos->size() ? pos->typeAt(hole) : nullptr;
        }
        return nullptr;
    }

    /// The function type a composite literal's slot at `hole` stands in: the position's slot where
    /// it states one, the literal's own data type where the position states none (a literal whose
    /// data already took the position's type). Null for any other slot.
    Type *literalSlotPosition(Type *expected, const gct::data_ptr_t &data, size_t hole) const {
        Type *slot = expected != nullptr && !containsTypeVar(expected)
                         ? literalSlotType(expected, data, hole)
                         : nullptr;
        if (slot == nullptr || slot->code() != TypeCode::Function) {
            slot = literalSlotType(data != nullptr ? data->type() : nullptr, data, hole);
        }
        return slot != nullptr && slot->code() == TypeCode::Function ? slot : nullptr;
    }

    /// Records the declarations standing at the function-typed slots of a composite literal from
    /// the one fit the resolver makes of each name at its slot: the record states what the graph
    /// builder fills and the parameter a refusal names (expressions 6.1; design principles 6.4).
    /// The construction tree records the names written at the literal's slots and the slot each
    /// one stands at (`Tree::literalNamesOf`); the fit is asked here from the name and the slot's
    /// type, as the walk asks it for a name written at a position.
    void recordLiteralSlotFills(
        const gct::node_ptr_t &node, const gct::data_ptr_t &data, Type *expected) {
        if (node == nullptr || data == nullptr || conditionOwner_ != nullptr) {
            return;
        }
        const auto *names = gct::Tree::of(node)->literalNamesOf(data);
        if (names == nullptr) {
            return;
        }
        std::vector<gct::TypedTree::ResolutionRecord::FilledSlot> slots;
        for (const gct::Tree::LiteralName &element : *names) {
            Type *position = literalSlotPosition(expected, data, element.slot);
            if (position == nullptr || !isConcrete(position)) {
                continue;
            }
            const std::string &name = element.name;
            if (camel::core::isOverloadableOperatorGroup(name) || isOperatorName(name)) {
                continue;
            }
            UseSite site;
            site.kind                   = UseSiteKind::Value;
            site.name                   = name;
            site.tree                   = &tree;
            site.row                    = rowForName(name, site.localCandidates);
            site.expected               = position;
            const Resolution resolution = resolveSite(site);
            if (resolution.status == Resolution::Status::Selected) {
                const Candidate *candidate = resolution.selectedCandidate();
                if (candidate == nullptr || candidate->form != Candidate::Form::CamelFunction ||
                    candidate->native || candidate->decorated || candidate->isGeneric() ||
                    candidate->signature == nullptr || resolution.filledDefaults.empty()) {
                    continue;
                }
                gct::TypedTree::ResolutionRecord::FilledSlot slot;
                slot.hole                    = static_cast<std::uint32_t>(element.slot);
                slot.position                = position;
                slot.selectedSourceSignature = candidate->signature;
                slot.filledDefaults          = resolution.filledDefaults;
                slots.push_back(std::move(slot));
            } else if (
                resolution.status == Resolution::Status::NoMatch &&
                resolution.refusedFill.has_value()) {
                gct::TypedTree::ResolutionRecord::FilledSlot slot;
                slot.hole                    = static_cast<std::uint32_t>(element.slot);
                slot.position                = position;
                slot.selectedSourceSignature = resolution.refusedFill->declared;
                slot.refusal                 = resolution.refusedFill;
                slots.push_back(std::move(slot));
            }
        }
        if (slots.empty()) {
            return;
        }
        gct::TypedTree::TypedNode *record = writableRecord(node);
        if (record == nullptr) {
            return;
        }
        if (record->resolution == nullptr) {
            record->resolution = std::make_shared<gct::TypedTree::ResolutionRecord>();
        }
        auto &stored = record->resolution->filledSlots;
        for (auto &slot : slots) {
            const auto existing = std::find_if(stored.begin(), stored.end(), [&](const auto &one) {
                return one.hole == slot.hole;
            });
            if (existing != stored.end()) {
                *existing = std::move(slot);
            } else {
                stored.push_back(std::move(slot));
            }
        }
    }

    /// Records the slots of a composite literal standing at `position`: the literal's own node,
    /// or the operand scope that hoisted its written names before a computed element, whose
    /// literal the construction tree keeps beside the scope. The call path states the position of
    /// its arguments after the walk, as a binding states its own while walking the value; the
    /// slots are read from that position here.
    void recordLiteralPosition(const gct::node_ptr_t &node, Type *position) {
        if (node == nullptr || position == nullptr || conditionOwner_ != nullptr) {
            return;
        }
        if (node->type() == gct::NodeKind::DATA) {
            recordLiteralSlotFills(node, node->data(), position);
            return;
        }
        if (const gct::node_ptr_t literal = gct::Tree::of(node)->literalScopeOf(node)) {
            recordLiteralSlotFills(literal, literal->data(), position);
        }
    }

    /// A literal's own type: the type its data was made with. One whose data still names the
    /// expressions its elements compute has no type of its own yet.
    void walkData(const gct::node_ptr_t &node, Type *expected) {
        if (expected != nullptr) {
            recordExpected(node, expected);
        }
        const auto &data = node->data();
        if (data == nullptr || data->type() == nullptr) {
            return;
        }
        if (camel::core::type::isComposite(data->type()->code())) {
            const auto composed = std::dynamic_pointer_cast<camel::core::data::CompositeData>(data);
            const auto *spreads = gct::Tree::of(node)->spreadItemsOf(data);
            if ((composed != nullptr && !composed->resolved()) ||
                (spreads != nullptr && !spreads->empty())) {
                Type *computed = computedCompositeType(node, expected);
                if (Type *type = computed; type != nullptr) {
                    recordType(node, type);
                }
                recordLiteralSlotFills(node, data, expected);
                return;
            }
        }
        // A literal in a position takes the position's type where the builder would convert it
        // into that type (gct/literal_entering.h, Builder::literalDataInType); elsewhere its own
        // type stands.
        Type *type = data->type();
        if (expected != nullptr && isConcrete(expected) &&
            gct::literalEntersPosition(node, expected)) {
            type = expected;
        }
        recordType(node, type);
    }

    /// `let x: T = e` and `e as T` are one node: the target type is the position's expectation
    /// for the value, and the node's own type.
    void walkCast(const gct::node_ptr_t &node, const Place &place) {
        if (place.expected != nullptr) {
            recordExpected(node, place.expected);
        }
        const gct::node_ptr_t &operand = node->size() > 0 ? node->at(0) : nullptr;
        Type *written                  = node->targetType();
        // A lambda whose parameter types are unwritten takes the function type at its position.
        const auto *unwritten      = operand != nullptr ? tree.unwrittenParamsOf(operand) : nullptr;
        const bool unwrittenLambda = operand != nullptr && operand->type() == gct::NodeKind::FUNC &&
                                     operand->name().empty() && unwritten != nullptr &&
                                     !unwritten->empty();
        // An instance body writes its type variables (`let xs: T[] = ...`): the target read with
        // the instance's bindings is the position the operand stands in, the same reading
        // `walkFunction` and `walkNRef` give the written types there, so a repetition in the copy
        // knows the array or stream its position asks for. The node's own record stays the written
        // target's (a lambda of unwritten parameters keeps its resolved record, the signature it
        // takes): the graph builder reads the written type of a cast to tell a literal converted
        // to a type written with a type variable (`let zero: T = 0`) from a concrete one, and a
        // resolved record would take that writing for a concrete target.
        Type *target = written;
        if (written != nullptr && !isConcrete(written) &&
            (!typeBindings_.empty() || gct::hasTypeOfPlaceholder(written))) {
            if (Type *resolved = resolveTypeOf(written, node); resolved != nullptr) {
                target = resolved;
                if (unwrittenLambda) {
                    written = resolved;
                }
            }
        }
        if (isConcrete(written)) {
            recordType(node, written);
            if (operand != nullptr) {
                recordExpected(operand, written);
                walk(operand, Place{written, place.atFunctionBody, place.declaredExit, false});
            }
            return;
        }
        // A cast written with a `typeof`: its target is the type the operand has, and the node's
        // record is that type, so the name or the position the cast hands a value to reads it
        // (`let a: typeof(...) = ...`). The written target stays on the node for the builder.
        if (target != nullptr && isConcrete(target) && written != nullptr &&
            gct::hasTypeOfPlaceholder(written)) {
            recordType(node, target);
        }
        if (operand != nullptr) {
            walk(
                operand,
                Place{
                    isConcrete(target) ? target : nullptr,
                    place.atFunctionBody,
                    place.declaredExit,
                    false});
        }
    }

    /// A member read (`t.0`, `p.name`; `Builder::visitAccsNode`): the type of the tuple element or
    /// struct field the target's recorded type names. The target stands in no position; an enum,
    /// a tagged value, an array, a function and any other composite have no member read here, and
    /// an index past the tuple or a field the struct does not name is the builder's report to
    /// make, so nothing is recorded for them. A destructuring declaration's access nodes carry the
    /// same shape and are read the same way.
    void walkAccs(const gct::node_ptr_t &node, const Place &place) {
        if (place.expected != nullptr) {
            recordExpected(node, place.expected);
        }
        const gct::node_ptr_t &target = node->size() > 0 ? node->at(0) : nullptr;
        if (target == nullptr) {
            return;
        }
        walk(target, Place{});
        Type *targetType = recordedTypeOf(target);
        // A draft's own fields (`d.exit`, `d.ports`; `Builder::visitAccsNode`): the node the graph
        // hands its value out of and the ordinary parameter ports are the draft's, not members of
        // a composite value, and the builder reads them through the module's field operators. The
        // read stands in the field's type (`Node`, `Node[]`); a name the draft does not have is
        // the builder's report to make, so nothing is recorded for it here.
        if (isDraftHandleType(targetType)) {
            if (!node->accessByIndex()) {
                if (const std::optional<DraftField> field = draftFieldOf(node->accessKey());
                    field.has_value()) {
                    if (Type *fieldType = draftFieldType(*field); fieldType != nullptr) {
                        recordType(node, fieldType);
                    }
                }
            }
            return;
        }
        // A destructuring declaration (`let (a, b) = x`, a with argument unpacked the same way)
        // writes one access node per name, all carrying the declaration's written slot count and
        // the same target type. The first slot records the layout and answers a count mismatch;
        // the old GIR reports the same sentence at the same source until S4 deletes it.
        const gct::Tree *accsTree = gct::Tree::of(node);
        const size_t unpackNames  = accsTree != nullptr ? accsTree->unpackCount(node) : 0;
        if (unpackNames != 0 && node->accessIndex() == 0) {
            bool targetIsTuple = targetType != nullptr && isConcrete(targetType) &&
                                 targetType->code() == TypeCode::Tuple &&
                                 camel::core::type::asTagged(targetType) == nullptr;
            size_t tupleSize   = 0;
            if (targetIsTuple) {
                const auto *tupleType = tt::as_ptr<camel::core::type::TupleType>(targetType);
                tupleSize             = tupleType->size();
            }
            recordUnpackFacts(node, targetIsTuple && unpackNames != tupleSize);
        }
        if (targetType == nullptr || !isConcrete(targetType) || !targetType->isComposite() ||
            camel::core::type::asTagged(targetType) != nullptr) {
            return;
        }
        Type *member = nullptr;
        if (targetType->code() == TypeCode::Tuple) {
            const auto *tupleType = tt::as_ptr<camel::core::type::TupleType>(targetType);
            if (node->accessIndex() < tupleType->size()) {
                member = tupleType->typeAt(node->accessIndex());
            }
        } else if (targetType->code() == TypeCode::Struct && !node->accessByIndex()) {
            const auto *structType = tt::as_ptr<camel::core::type::StructType>(targetType);
            const std::optional<size_t> field = structType->findField(node->accessKey());
            if (field.has_value()) {
                member = structType->typeAt(*field);
            }
        }
        if (member != nullptr && isConcrete(member)) {
            recordType(node, member);
        }
    }

    /// The binding of an `indices` round's name: an int whose value is the position, so a
    /// static access in the round reads the member at that position.
    Binding staticIndexBinding(size_t index) {
        return staticDataBinding(
            Type::Int64(),
            std::make_shared<camel::core::data::LongData>(static_cast<int64_t>(index)));
    }

    /// The binding of a round name whose value the checker knows: a field name, an index, or an
    /// element of a compile-time sequence. A static access in the round reads it as a key.
    Binding staticDataBinding(Type *type, camel::core::data::data_ptr_t data) {
        Binding binding{type, {}};
        ConstValue value;
        value.known = true;
        value.value      = std::move(data);
        binding.constant = value;
        return binding;
    }

    /// A static access `t.[key]`: its target and key are read as ordinary expressions, and its
    /// type is the member the key names. The key is settled here once, with the shared compile-time
    /// evaluator over the checker's own names and records: a literal, a constant name, a pure call
    /// or a nested static fold all take the same path. A key with no constant is refused here,
    /// once, at the key; the graph builder reads the key or the refusal from the record.
    /// `static error "…"`: the message literal is read for its own record, and the expression
    /// has the type 'never' -- no value leaves it, so every type the position asks for is met.
    void walkStaticError(const gct::node_ptr_t &node, const Place &place) {
        if (place.expected != nullptr) {
            recordExpected(node, place.expected);
        }
        if (node->size() > 0 && node->at(0) != nullptr) {
            walk(node->at(0), Place{});
        }
        recordType(node, Type::Never());
    }

    void walkStaticAccess(const gct::node_ptr_t &node, const Place &place) {
        if (place.expected != nullptr) {
            recordExpected(node, place.expected);
        }
        const size_t errorsBefore = rootDiagnostics_->count(camel::core::error::Severity::Error) +
                                    diagnostics->count(camel::core::error::Severity::Error);
        const gct::node_ptr_t target = node->size() > 0 ? node->at(0) : nullptr;
        const gct::node_ptr_t key    = node->size() > 1 ? node->at(1) : nullptr;
        if (target != nullptr) {
            walk(target, Place{});
        }
        if (key != nullptr) {
            walk(key, Place{});
        }
        Type *targetType       = recordedTypeOf(target);
        const bool targetKnown = targetType != nullptr && isConcrete(targetType);
        std::optional<std::string> keyText;
        std::optional<camel::compile::const_eval::EvalFailure> keyFailure;
        bool keyArgumentsKnown = true;
        bool valueCallKey      = false;
        if (key != nullptr) {
            camel::compile::const_eval::ConstEvalScope scope;
            scope.module = &module;
            scope.tree   = &tree;
            scope.round  = generics != nullptr ? &generics->roundPath : nullptr;
            auto view    = std::make_shared<CheckerConstView>(this);
            view->scope  = &scope;
            scope.view   = view;
            const camel::compile::const_eval::ConstEvalRuntime runtime{module.context().get()};
            try {
                const camel::core::data::data_ptr_t keyData =
                    camel::compile::const_eval::ConstantEvaluator::runExpression(
                        key,
                        typeBindings_,
                        scope,
                        0,
                        &runtime);
                keyText = camel::compile::const_eval::keyTextOfData(keyData);
            } catch (const camel::compile::const_eval::EvalFailure &failure) {
                keyText    = std::nullopt;
                keyFailure = failure;
                // A key the checker cannot settle in this walk is left to the graph builder's key
                // path for the names its value view does not hold (an unknown-round name, a name
                // without a binding) and for a call whose selection the checker did not record
                // completely. The access is left without a key or a refusal, so the builder settles
                // it there. A name a static loop state, a loop element or a match binds is no key:
                // it is refused here, the way a parameter is. A call through a value binding is no
                // program call either: it has no checked body to run, and its refusal is recorded
                // here too.
                bool keyDeferred = false;
                valueCallKey     = false;
                if (key != nullptr && key->type() == gct::NodeKind::LINK) {
                    gct::node_ptr_t head = key->size() > 0 ? key->at(0) : nullptr;
                    while (head != nullptr && (head->type() == gct::NodeKind::WITH ||
                                               head->type() == gct::NodeKind::TAPP)) {
                        head = head->size() > 0 ? head->at(0) : nullptr;
                    }
                    if (head != nullptr) {
                        if (head->type() == gct::NodeKind::FUNC) {
                            valueCallKey = true;
                        } else if (
                            head->type() == gct::NodeKind::DREF &&
                            lookupValueBinding(head->name()) != nullptr) {
                            valueCallKey = true;
                        }
                    }
                }
                if (key != nullptr && key->type() == gct::NodeKind::DREF) {
                    const Binding *binding = lookupValueBinding(key->name());
                    if (binding == nullptr || binding->record.kind == BindingRef::Kind::None) {
                        keyDeferred = true;
                    }
                }
                if (key != nullptr && key->type() == gct::NodeKind::LINK && !valueCallKey) {
                    const gct::TypedTree::TypedNode *keyRecord = findRecord(key);
                    if (keyRecord == nullptr || keyRecord->resolution == nullptr ||
                        keyRecord->resolution->selectedNode == nullptr ||
                        keyRecord->resolution->checkedBody == nullptr) {
                        keyDeferred = true;
                    }
                }
                if (keyDeferred) {
                    return;
                }
                // A call key is refused by its arguments before its body is entered. The old
                // fold named the call (not the parameter inside it) for such a failure; the same
                // answer is recovered here by asking whether the written arguments are constant.
                if (key->type() == gct::NodeKind::LINK) {
                    for (size_t i = 1; i < key->size() && keyArgumentsKnown; ++i) {
                        try {
                            (void)camel::compile::const_eval::ConstantEvaluator::runExpression(
                                key->at(i),
                                typeBindings_,
                                scope,
                                0,
                                &runtime);
                        } catch (const camel::compile::const_eval::EvalFailure &) {
                            keyArgumentsKnown = false;
                        }
                    }
                }
            }
        }
        if (!keyText.has_value()) {
            // A target whose type the checker does not know yet (a generic declaration, or a
            // static form it reads only in an instance) leaves the refusal to the walk that has
            // the type: the checker does not report a key it cannot even apply here.
            if (!targetKnown) {
                return;
            }
            // The arm is not the one a concrete `match type` subject selects: the graph builder
            // never expands it, so a key it cannot settle is not a refusal the program made.
            if (typeMatchUnselected_ > 0) {
                return;
            }
            // In an ordinary rule's right side the key is the graph builder's to settle: a key it
            // cannot settle there voids this application of the rule and says why in `why_not`,
            // instead of being a refusal of the program (principles 9.7; reference graph 3.5).
            if (ruleRightSideWalk_ > 0) {
                return;
            }
            // A key that does not reduce to a constant is refused once. The record carries the
            // refusal so the graph builder stops silently here; a `typeof` over the access records
            // the already-reported refusal rather than guessing the operand's type.
            std::string subject = "expression";
            if (key != nullptr) {
                if (key->type() == gct::NodeKind::DREF) {
                    subject = key->name();
                } else if (key->type() == gct::NodeKind::LINK) {
                    gct::node_ptr_t head = key->size() > 0 ? key->at(0) : nullptr;
                    while (head != nullptr && (head->type() == gct::NodeKind::WITH ||
                                               head->type() == gct::NodeKind::TAPP)) {
                        head = head->size() > 0 ? head->at(0) : nullptr;
                    }
                    if (head != nullptr && head->type() == gct::NodeKind::DREF) {
                        subject = head->name();
                    }
                }
            }
            // A key written as a call that failed in the one evaluation is reported by the
            // graph builder as that call's own `FoldCall*` diagnostic, at the same access. The
            // checker records which refusal it met; it does not report `StaticAccessNotConstant`
            // in its place. A key that is not a call keeps the static-access refusal.
            using FoldRefusal = gct::TypedTree::TypedNode::StaticKeyFoldRefusal;
            if (keyFailure.has_value() && key != nullptr && key->type() == gct::NodeKind::LINK) {
                const size_t errorsNow =
                    rootDiagnostics_->count(camel::core::error::Severity::Error) +
                    diagnostics->count(camel::core::error::Severity::Error);
                if (errorsNow > errorsBefore) {
                    // A call whose body the checker already reported an error in is not folded
                    // and adds no second diagnostic: the body's own error is the one the program
                    // reads. The builder stops silently on this record.
                    publishStaticAccessKey(node, std::nullopt, true);
                    return;
                }
                FoldRefusal foldRefusal      = FoldRefusal::None;
                std::string foldCall         = subject;
                std::string foldReason       = keyFailure->why;
                if (valueCallKey) {
                    // The callee names a value, not a declaration: there is no checked body for
                    // the call, so the key is not evaluable whatever its arguments are, and the
                    // call keeps the NotEvaluable refusal it had when the builder folded it.
                    foldRefusal = FoldRefusal::NotEvaluable;
                    foldReason  = "the callee is a function value rather than a declaration, so "
                                  "the call has no checked body at build time";
                } else if (!keyArgumentsKnown) {
                    foldRefusal = FoldRefusal::ArgumentNotConstant;
                } else if (
                    keyFailure->kind == camel::compile::const_eval::EvalProblem::NameNotConstant) {
                    // The body reads a name that resolved to nothing: the body's own
                    // UnresolvedReference is the diagnostic the program reads. The key is
                    // refused without a second `FoldCall*` diagnostic, as a body that did not
                    // build was refused before the fold moved into the checker.
                    publishStaticAccessKey(node, std::nullopt, true);
                    return;
                } else {
                    switch (keyFailure->kind) {
                    case camel::compile::const_eval::EvalProblem::NameNotConstant:
                        foldRefusal = FoldRefusal::HasEffects;
                        break;
                    case camel::compile::const_eval::EvalProblem::ArgumentNotConstant:
                        foldRefusal = FoldRefusal::ArgumentNotConstant;
                        break;
                    case camel::compile::const_eval::EvalProblem::Effects:
                        foldRefusal = FoldRefusal::HasEffects;
                        break;
                    case camel::compile::const_eval::EvalProblem::TooDeep:
                        foldRefusal = FoldRefusal::TooDeep;
                        break;
                    case camel::compile::const_eval::EvalProblem::ResultNotConstantKind:
                        foldRefusal = FoldRefusal::ResultNotConstantKind;
                        break;
                    case camel::compile::const_eval::EvalProblem::TypeNotConcrete:
                    case camel::compile::const_eval::EvalProblem::Construct:
                    case camel::compile::const_eval::EvalProblem::TooManyRounds:
                        foldRefusal = FoldRefusal::NotEvaluable;
                        break;
                    }
                    if (!keyFailure->call.empty()) {
                        foldCall = keyFailure->call;
                    }
                }
                if (foldRefusal != FoldRefusal::None) {
                    publishStaticAccessKey(node, std::nullopt, true);
                    publishStaticAccessFoldRefusal(node, foldRefusal, foldCall, foldReason);
                    return;
                }
            }
            if (!staticKeyRefusalReported_) {
                staticKeyRefusalReported_ = true;
                rootDiagnostics_->of(SemanticDiag::StaticAccessNotConstant)
                    .atOrigin(key != nullptr ? key->origin() : node->origin())
                    .commit(subject);
            }
            ++staticKeyRefusals_;
            if (gct::TypedTree::TypedNode *record = writableRecord(node)) {
                record->staticAccessKeyRefused = true;
            }
            publishStaticAccessKey(node, std::nullopt, true);
            return;
        }
        if (gct::TypedTree::TypedNode *record = writableRecord(node)) {
            record->staticAccessKey = *keyText;
        }
        publishStaticAccessKey(node, keyText, false);
        if (!targetKnown) {
            return;
        }
        Type *member = nullptr;
        if (targetType->code() == TypeCode::Tuple &&
            camel::core::type::tree::isInternal(targetType)) {
            const auto *tupleType = tt::as_ptr<TupleType>(targetType);
            uint32_t index        = 0;
            const auto parsed =
                std::from_chars(keyText->data(), keyText->data() + keyText->size(), index);
            if (parsed.ec == std::errc() && parsed.ptr == keyText->data() + keyText->size() &&
                index < tupleType->size()) {
                member = tupleType->typeAt(index);
            }
        } else if (targetType->code() == TypeCode::Struct) {
            const auto *structType = tt::as_ptr<camel::core::type::StructType>(targetType);
            if (const auto field = structType->findField(*keyText); field.has_value()) {
                member = structType->typeAt(*field);
            }
        }
        if (member != nullptr && isConcrete(member)) {
            recordType(node, member);
        }
    }

    /// The operands of a write nothing is recorded for: they stand in no position of their own.
    void walkAssignOperands(
        const gct::node_ptr_t &target, const gct::node_ptr_t &written, const Place &place) {
        for (const gct::node_ptr_t &child : {target, written}) {
            if (child != nullptr) {
                walk(child, Place{nullptr, place.atFunctionBody, place.declaredExit, false});
            }
        }
    }

    /// A plain write whose place this coverage can type (`Builder::pathAssignmentOf` for a path
    /// and `Builder::ssaAssignmentOf` for a name): the value stands in the type of the place
    /// written. Returns whether the write was recorded; the caller walks the operands in no
    /// position otherwise.
    bool recordPlainWrite(
        const gct::node_ptr_t &node, const gct::node_ptr_t &target, const gct::node_ptr_t &written,
        const Place &place) {
        // The path, from the leaf back to the variable it starts at: a field of a struct or a
        // tuple, or an element of an array.
        std::vector<gct::node_ptr_t> path;
        gct::node_ptr_t root = target;
        while (root != nullptr && root->type() != gct::NodeKind::DREF) {
            const bool element = isElementPlace(root);
            if (root->type() != gct::NodeKind::ACCS && !element) {
                return false;
            }
            path.push_back(root);
            root = element ? root->at(1) : root->at(0);
        }
        if (root != nullptr && root->type() == gct::NodeKind::DREF && !path.empty()) {
            // A path write: the root is a writable `var`, every step is a place the recorded
            // types name, the index expressions stand in no position, the value enters the last
            // place's type, and the write's own type is the root's whole value, which the
            // builder rebuilds and rebinds (`Builder::pathAssignmentOf`).
            const std::string &name = moduleLevelName(root->name());
            const Binding *binding  = lookupValueBinding(name);
            Type *rootType          = binding != nullptr ? binding->type : nullptr;
            std::reverse(path.begin(), path.end());
            // A draft's own fields (`d.exit = c`, `d.ports = ps`, `d.ports[i] = p`; `Builder::
            // draftFieldAssignmentOf`): the field is the draft's and not a member of a composite
            // value, the value stands in the field's type, and the write's own value is the draft
            // the root holds. The index of a port place stands in no position. A draft the block
            // does not write, or a place that is none of its fields, is left to the builder.
            if (binding != nullptr && binding->record.writable && isDraftHandleType(rootType) &&
                path.front()->type() == gct::NodeKind::ACCS && !path.front()->accessByIndex()) {
                const std::optional<DraftField> named = draftFieldOf(path.front()->accessKey());
                DraftField field                      = DraftField::Exit;
                bool typed                            = false;
                if (named.has_value()) {
                    if (path.size() == 1) {
                        field = *named;
                        typed = true;
                    } else if (
                        *named == DraftField::Ports && path.size() == 2 &&
                        isElementPlace(path[1])) {
                        field = DraftField::Port;
                        typed = true;
                    }
                }
                Type *fieldType = typed ? draftFieldType(field) : nullptr;
                if (fieldType != nullptr) {
                    walk(root, Place{});
                    if (field == DraftField::Port && path[1]->at(2) != nullptr) {
                        walk(path[1]->at(2), Place{});
                    }
                    recordExpected(written, fieldType);
                    walk(
                        written,
                        Place{fieldType, place.atFunctionBody, place.declaredExit, false});
                    recordArgumentExpectation(written, fieldType);
                    recordType(node, rootType);
                    return true;
                }
            }
            if (binding != nullptr && binding->record.writable && rootType != nullptr &&
                isConcrete(rootType)) {
                Type *placeType = rootType;
                bool typed      = true;
                for (const gct::node_ptr_t &step : path) {
                    if (step->type() == gct::NodeKind::ACCS) {
                        if (placeType->code() == TypeCode::Struct && !step->accessByIndex()) {
                            const auto *structType =
                                tt::as_ptr<camel::core::type::StructType>(placeType);
                            const std::optional<size_t> field =
                                structType->findField(step->accessKey());
                            if (!field.has_value()) {
                                typed = false;
                                break;
                            }
                            placeType = structType->typeAt(*field);
                        } else if (
                            placeType->code() == TypeCode::Tuple &&
                            step->accessIndex() <
                                tt::as_ptr<camel::core::type::TupleType>(placeType)->size()) {
                            placeType = tt::as_ptr<camel::core::type::TupleType>(placeType)->typeAt(
                                step->accessIndex());
                        } else {
                            typed = false;
                            break;
                        }
                    } else {
                        if (placeType->code() != TypeCode::Array) {
                            typed = false;
                            break;
                        }
                        placeType = tt::as_ptr<camel::core::type::ArrayType>(placeType)->elemType();
                    }
                    if (placeType == nullptr || !isConcrete(placeType)) {
                        typed = false;
                        break;
                    }
                }
                if (typed) {
                    walk(root, Place{});
                    for (const gct::node_ptr_t &step : path) {
                        if (isElementPlace(step) && step->at(2) != nullptr) {
                            walk(step->at(2), Place{});
                        }
                    }
                    recordExpected(written, placeType);
                    walk(
                        written,
                        Place{placeType, place.atFunctionBody, place.declaredExit, false});
                    recordArgumentExpectation(written, placeType);
                    recordType(node, rootType);
                    return true;
                }
            }
        }
        // A write of the name itself (`Builder::ssaAssignmentOf`): the variable the name holds
        // sets the position the value enters, and the write is the value the variable then holds
        // when the value already has that type; a value the builder converts into the variable's
        // type by an implicit conversion is not given a type here.
        if (target->type() == gct::NodeKind::DREF) {
            const std::string &name = moduleLevelName(target->name());
            const Binding *binding  = lookupValueBinding(name);
            walk(target, Place{});
            Type *held = binding != nullptr && binding->record.writable ? binding->type : nullptr;
            if (held == nullptr || !isConcrete(held)) {
                walk(written, Place{});
                return true;
            }
            recordExpected(written, held);
            walk(written, Place{held, place.atFunctionBody, place.declaredExit, false});
            recordArgumentExpectation(written, held);
            Type *writtenType = recordedTypeOf(written);
            if (writtenType != nullptr && isConcrete(writtenType) && held->equals(writtenType)) {
                recordType(node, held);
            }
            return true;
        }
        return false;
    }

    /// A write (`x = e`, `x.f = e`, `x[i] = e`; `Builder::visitAssignNode`): a plain write of a
    /// Whether `named` names an operator group this stage resolves by identity. The compiler's
    /// own internal names (built-in prefixes and the operators no program overloads) are not
    /// operator use sites here.
    bool isOperatorUse(const gct::Node *named) const {
        return named != nullptr && !named->name().empty() &&
               isOperatorUseName(named->name(), tree.operRefOf(named).has_value());
    }

    /// The same question asked of a callee name: the name written at a call, or the conversion
    /// name a type variable bound in the instance is read under. `explicitOperator` is the
    /// tree's own operator reference on the written callee.
    bool isOperatorUseName(const std::string &name, bool explicitOperator) const {
        if (name.empty()) {
            return false;
        }
        if (camel::core::isOverloadableOperatorGroup(name) ||
            camel::core::isInequalityOperatorGroup(name) || name == "__slice__" ||
            explicitOperator) {
            return true;
        }
        // A native group is an operator group whatever its name is called: the prelude's `len`
        // and `int`, the graph module's `callee`, a tensor module's `sum`. The builder reaches
        // all of them by the group path, so their calls are operator use sites here too.
        std::vector<const gct::Node *> localCandidates;
        const RowView row = rowForName(name, localCandidates);
        // The module's own function holds the name: `func f16(x: int) => int` is that function,
        // and a group of the same name in the prelude (the conversions are groups: `f16`, `int`)
        // is shadowed -- the graph builder reads the call through the declaration as written.
        // Only a name that is no operator of the language and no import row is read this way; a
        // module's `operator ==` overload names an operator group (`__eq__`) and stays its rule.
        if (row.own && row.owner == nullptr && !row.opened && !row.declarations.empty() &&
            std::all_of(
                row.declarations.begin(),
                row.declarations.end(),
                [](const name::Declaration *declaration) {
                    return declaration != nullptr && declaration->node != nullptr &&
                           declaration->node->isFunc();
                })) {
            return false;
        }
        // The prelude's native functions (`println`, `len`) are ordinary calls that the builder
        // reaches through their written declarations; only a module's own native group and an
        // imported operator group are operator use sites here.
        const bool isGroup =
            candidates != nullptr && candidates->isOperatorGroupName(module, moduleLevelName(name));
        // A block head's own operator declarations (`nodes`, `name`, `inline`) are read from the
        // head's group: the row that holds the name is the head's, and its table does not carry
        // the declaration in the list a row starts from.
        const bool isHeadGroup = row.owner != nullptr && candidates != nullptr &&
                                 candidates->isOperatorGroupName(*row.owner, moduleLevelName(name));
        // A name is an operator use when the candidate source finds an operator group under it,
        // whatever row it was read from: inside a view block or an instantiated generic the row
        // does not carry the module-level import or built-in flags (`graphs`, `reinterp`). The
        // prelude's native functions that are no group (`println`) stay ordinary calls, and the
        // module's own table of body-less natives is an operator group as the builder reads it.
        return isGroup || isHeadGroup || row.ownNative;
    }

    /// The variable a write target is rooted at, when the builder would rebuild that variable as
    /// a whole value (`Builder::pathAssignmentOf` / `ssaAssignmentOf`): a writable `var`, through
    /// a path of fields and elements. `rootType` is the variable's whole type.
    bool writableTargetRoot(const gct::node_ptr_t &target, Type *&rootType) const {
        rootType = nullptr;
        if (target == nullptr) {
            return false;
        }
        gct::node_ptr_t root = target;
        bool path            = false;
        while (root != nullptr && root->type() != gct::NodeKind::DREF) {
            const bool element = isElementPlace(root);
            if (root->type() != gct::NodeKind::ACCS && !element) {
                return false;
            }
            path = true;
            root = element ? root->at(1) : root->at(0);
        }
        (void)path;
        if (root == nullptr || root->type() != gct::NodeKind::DREF) {
            return false;
        }
        const std::string &name = moduleLevelName(root->name());
        const Binding *binding  = lookupValueBinding(name);
        if (binding == nullptr || !binding->record.writable) {
            return false;
        }
        rootType = binding->type;
        return rootType != nullptr && isConcrete(rootType);
    }

    struct WriteRoot {
        const Binding *binding = nullptr;
        std::string name;
    };

    /// The name a place expression starts at: the bare name or the root of a path of fields and
    /// elements (`s.x`, `xs[i]`, `rs[i].f`). A fresh value (a call, a literal) roots at no name.
    WriteRoot writeRootOf(const gct::node_ptr_t &expr) const {
        gct::node_ptr_t root = expr;
        while (root != nullptr && root->type() != gct::NodeKind::DREF) {
            const bool element = isElementPlace(root);
            if (root->type() != gct::NodeKind::ACCS && !element) {
                return {};
            }
            root = element ? root->at(1) : root->at(0);
        }
        if (root == nullptr || root->type() != gct::NodeKind::DREF) {
            return {};
        }
        const std::string name = moduleLevelName(root->name());
        return WriteRoot{lookupValueBinding(name), name};
    }

    /// Report the closure-write rule for a root the walk has confirmed faces the old builder's
    /// captured-writable-name check. The candidate counters count the entry; only the builder's
    /// non-exempt cases become a diagnostic.
    void noteCapturedWrite(
        CaptureWriteForm form, const gct::node_ptr_t &expr, camel::source::origin_id_t at) {
        if (!captureNormal_ || expr == nullptr) {
            return;
        }
        const WriteRoot root = writeRootOf(expr);
        if (root.binding == nullptr || !root.binding->record.writable) {
            return;
        }
        Type *valueType = root.binding->type;
        if (const CaptureBindingInfo *info =
                capture_.find(root.binding->record.declaration, root.name);
            info != nullptr && info->type != nullptr) {
            valueType = info->type;
        }
        capture_.noteWrite(form, root.binding->record, root.name, at, valueType, captureSinkPtr());
    }

    /// A compound write (`+=`) is the plain operator over the place's value when the builder
    /// rebuilds a variable (the target is a writable variable or path), and the compound
    /// operator group otherwise (the builder stores through the cell). The target read that
    /// feeds the operator is itself a use site when it is a subscript.
    bool walkCompoundWrite(
        const gct::node_ptr_t &node, const gct::node_ptr_t &target, const gct::node_ptr_t &written,
        const Place &place) {
        const std::string &compound = node->assignmentOperator();
        if (compound.empty()) {
            return false;
        }
        Type *rootType     = nullptr;
        std::string group  = compound;
        const bool rebuild = writableTargetRoot(target, rootType);
        if (rebuild) {
            if (const auto plain = camel::core::plainGroupOfCompoundAssignment(compound);
                plain.has_value()) {
                group = std::string(*plain);
            }
        }
        UseSite site;
        site.kind          = UseSiteKind::Operator;
        site.node          = node;
        site.callee        = target;
        site.name          = group;
        site.tree          = &tree;
        site.row           = rowForName(group, site.localCandidates);
        site.expected      = place.expected;
        site.expectedAt    = node;
        site.operatorSite  = true;
        site.compoundWrite = true;
        site.assignTarget  = target;
        site.subscriptRead = false;
        site.whenOwner     = conditionOwner_;
        site.normArgs.push_back(argumentView(target, std::nullopt));
        site.normArgs.push_back(argumentView(written, std::nullopt));
        const Resolution resolution = resolveSite(site);
        recordResolution(node, site, resolution);
        recordArgumentPositions(node, nullptr, site, resolution);
        if (rootType != nullptr) {
            recordType(node, rootType);
        }
        return resolution.status == Resolution::Status::Selected &&
               resolution.selectedCandidate() != nullptr;
    }

    /// place this coverage types is recorded here; a compound write (`+=`) and any other write
    /// are the operator call the builder makes of the store, so their operands stand in no
    /// position this coverage states.
    void walkAssign(const gct::node_ptr_t &node, const Place &place) {
        if (place.expected != nullptr) {
            recordExpected(node, place.expected);
        }
        const gct::node_ptr_t &target  = node->assignmentTarget();
        const gct::node_ptr_t &written = node->assignmentValue();
        if (node->assignmentForm() == gct::AssignmentForm::Compound && target != nullptr &&
            written != nullptr) {
            walkAssignOperands(target, written, place);
            const bool selected = walkCompoundWrite(node, target, written, place);
            if (selected) {
                // The old builder checks the writable root after the compound operation and its
                // target have been resolved; a failed operator or path is left to its own report.
                noteCapturedWrite(CaptureWriteForm::Compound, target, target->origin());
            }
            return;
        }
        if (node->assignmentForm() == gct::AssignmentForm::Plain && target != nullptr &&
            written != nullptr && target->type() == gct::NodeKind::DREF) {
            // A direct write to a captured writable name: the old builder reports before building
            // the value written, at the assignment node. The target use is recorded when the
            // write is walked below.
            noteCapturedWrite(CaptureWriteForm::Direct, target, node->origin());
        }
        bool recorded = false;
        if (node->assignmentForm() == gct::AssignmentForm::Plain && target != nullptr &&
            written != nullptr) {
            recorded = recordPlainWrite(node, target, written, place);
        }
        if (!recorded) {
            walkAssignOperands(target, written, place);
        } else {
            if (target != nullptr && target->type() != gct::NodeKind::DREF) {
                // A path write: the old builder reaches the writable-root rule after the path has
                // been rebuilt; the target expression carries the report origin.
                noteCapturedWrite(CaptureWriteForm::Path, target, target->origin());
            } else if (
                target != nullptr && target->type() == gct::NodeKind::DREF && captureNormal_) {
                // A plain write of a `var`: the name now stands for the written value. A write
                // made by a nested body is refused by the capture rule and does not move it.
                const WriteRoot root = writeRootOf(target);
                if (root.binding != nullptr && root.binding->record.writable) {
                    capture_.updateValue(
                        root.binding->record.declaration,
                        root.name,
                        captureValueType(written),
                        originOfValue(written));
                }
            }
        }
        if (node->assignmentForm() == gct::AssignmentForm::Plain ||
            node->assignmentForm() == gct::AssignmentForm::Compound) {
            // A write's target and written value are the two arguments of the store call the
            // builder makes when the write is not a rebinding. Each records its position after
            // the write is walked: the target takes none, the value the place it is written to
            // when the write stated one, and neither is left absent.
            for (const gct::node_ptr_t &argument : {target, written}) {
                if (argument == nullptr) {
                    continue;
                }
                const gct::TypedTree::TypedNode *record = findRecord(argument);
                if (record == nullptr || record->argumentExpected ==
                                             gct::TypedTree::TypedNode::ArgumentExpected::Absent) {
                    recordArgumentExpectation(argument, nullptr);
                }
            }
        }
    }

    /// A node walked the way the default case of the walker walks it: it takes no position of its
    /// own, its children stand in the function's body scope when it has one, and none is dropped.
    void walkDefaultChild(const gct::node_ptr_t &child, const Place &place) {
        if (child == nullptr) {
            return;
        }
        const bool childBody = child->type() != gct::NodeKind::EXEC && place.atFunctionBody;
        walk(child, Place{nullptr, childBody, place.declaredExit, false});
    }

    /// A `let`/`var` binding (`Builder::visitNRefNode`): the name takes the type of the value it is
    /// given -- its child, a CAST when a type was written, a native value's own type -- and a `var`
    /// holds `variableHeldType` of it, the type its later writes enter their value as. A cell
    /// declared with only its type has no value to record; a `var`'s binding holds the written
    /// type.
    void walkNRef(const gct::node_ptr_t &node, const Place &place) {
        if (place.expected != nullptr) {
            recordExpected(node, place.expected);
        }
        const bool isVar = std::exchange(declaresVariable_, false);
        for (size_t i = 0; i < node->size(); ++i) {
            walkDefaultChild(node->at(i), place);
        }
        declaresVariable_    = isVar;
        const bool typedCell = node->size() > 0 && node->at(0)->type() == gct::NodeKind::TYPE;
        Type *valueType      = nullptr;
        Type *boundType      = nullptr;
        if (Type *native = tree.nativeValueTypeOf(node); native != nullptr) {
            valueType = native;
            boundType = native;
            recordType(node, valueType);
        } else if (typedCell) {
            Type *cellType = resolveTypeOf(node->at(0)->dataType(), node->at(0));
            if (isConcrete(cellType)) {
                // A written cell type is the name's type for a `var` and a `let` alike: the
                // initializer may be a narrower value (`head` under a nullable annotation) and
                // the name is read at the type written for it.
                boundType = cellType;
            }
        } else if (node->size() > 0) {
            // The initializer is a value like one a position reads: an operand block
            // (`(f(), 0..1)`, `[i]` with a computed item) hands on the literal's own type, so the
            // name takes the value the block builds rather than having no type at all.
            valueType = recordedValueTypeOf(node->at(0));
            if (valueType == nullptr) {
                valueType = resolvedCastTypeOf(node->at(0));
            }
            if (valueType == nullptr) {
                // A lambda is a unit of its own: its walk keeps the type it states in the
                // lambda's unit record, so the name's value is read there before the general
                // expression read walks the lambda again.
                valueType = lambdaUnitTypeOf(node->at(0));
            }
            if (valueType == nullptr) {
                // A rule binding's name read as a value (`let rules = [int_add_zero]`): the
                // rule the binding's defaulted `with` parameters leave, or its own signature.
                valueType = ruleBindingNodeValueType(node->at(0));
            }
            if (valueType == nullptr) {
                // The initializer's own record can be empty where the call it stands for was
                // read in an overlay (a computation through a function value, an operator result
                // on the way to a name): the checker's own read of the expression has it.
                valueType = typeOfExpression(node->at(0));
            }
            // A lambda's own record is the type it writes, whose exit an unwritten one leaves
            // open: the value the name holds is the lambda's type with the exit its body states,
            // the type the graph builder builds the value with. The body was walked above, so the
            // facts state it.
            if (const auto *function =
                    valueType != nullptr ? camel::core::type::asFunctionType(valueType) : nullptr;
                function != nullptr && !function->hasExitType()) {
                gct::node_ptr_t lambda = node->at(0);
                while (lambda != nullptr && lambda->type() == gct::NodeKind::CAST &&
                       castIsIdentity(lambda)) {
                    lambda = lambda->size() > 0 ? lambda->at(0) : nullptr;
                }
                if (lambda != nullptr && lambda->type() == gct::NodeKind::FUNC &&
                    lambda->name().empty()) {
                    const auto found = functionFacts_.find(lambda);
                    if (found != functionFacts_.end() && isConcrete(found->second.exitType)) {
                        if (FunctionType *completed =
                                functionTypeWithExit(function, found->second.exitType);
                            completed != nullptr) {
                            valueType = completed;
                        }
                    }
                }
            }
            if (valueType != nullptr && isConcrete(valueType)) {
                recordType(node, valueType);
                boundType =
                    isVar ? gct::variableHeldType(valueType, node->declaresType()) : valueType;
                if (!isConcrete(boundType)) {
                    boundType = nullptr;
                }
            } else if (
                const gct::TypedTree::TypedNode *initializer = findRecord(node->at(0));
                initializer != nullptr && initializer->pending) {
                // The name stands for a value whose generic result is not settled yet; a `typeof`
                // of the name follows that call, not a second inference of its own.
                recordPending(node, true);
            }
        }
        const std::string &declared = node->name();
        if (!declared.empty() && declared != gct::kDiscardName) {
            Binding binding;
            binding.type   = boundType;
            if (!isVar) {
                for (size_t i = 0; i < node->size(); ++i) {
                    const gct::node_ptr_t &child = node->at(i);
                    if (child == nullptr || child->type() == gct::NodeKind::TYPE) {
                        continue;
                    }
                    gct::node_ptr_t value = child;
                    while (value != nullptr && value->type() == gct::NodeKind::CAST &&
                           castIsIdentity(value)) {
                        value = value->size() > 0 ? value->at(0) : nullptr;
                    }
                    ConstValue constant;
                    if (literalConstant(value, constant)) {
                        binding.constant = constant;
                    }
                }
            }
            binding.record = bindingRecord(
                isVar ? BindingRef::Kind::Variable : BindingRef::Kind::Local,
                node,
                isVar);
            bindValue(declared, binding);
            recordBinding(node, binding.record);
            if (recordsCapture()) {
                camel::source::origin_id_t origin = camel::source::kInvalidOriginId;
                gct::node_ptr_t valueNode         = nullptr;
                for (size_t i = 0; i < node->size(); ++i) {
                    const gct::node_ptr_t &child = node->at(i);
                    if (child == nullptr || child->type() == gct::NodeKind::TYPE) {
                        continue;
                    }
                    origin    = originOfValue(child);
                    valueNode = child;
                }
                if (valueNode == nullptr && tree.nativeValueTypeOf(node) != nullptr) {
                    origin = node->origin();
                }
                Type *captureType = captureValueType(valueNode);
                if (captureType == nullptr) {
                    captureType = binding.type;
                }
                capture_.declare(
                    node,
                    moduleLevelName(declared),
                    binding.record.writable,
                    captureType,
                    origin);
            }
            if (!declared.empty() &&
                std::all_of(declared.begin(), declared.end(), [](unsigned char c) {
                    return c >= '0' && c <= '9';
                })) {
                Type *refType = valueType != nullptr ? valueType : boundType;
                if (refType != nullptr) {
                    temporaryRefTypes_[declared] = refType;
                }
            }
        }
    }

    /// A `var` cell (`Builder::visitVariNode`): it marks its child's binding a `var`, so the name
    /// holds `variableHeldType`, and the cell's own value is its child's.
    void walkVari(const gct::node_ptr_t &node, const Place &place) {
        if (place.expected != nullptr) {
            recordExpected(node, place.expected);
        }
        const bool outer  = declaresVariable_;
        declaresVariable_ = true;
        for (size_t i = 0; i < node->size(); ++i) {
            walkDefaultChild(node->at(i), place);
        }
        declaresVariable_ = outer;
        if (node->size() > 0) {
            if (Type *type = recordedTypeOf(node->at(0)); type != nullptr && isConcrete(type)) {
                recordType(node, type);
            }
        }
    }

    /// The prelude's named `Range`: the type every interval `a..b` is, whether or not the module
    /// imported the name (design principles 6.2, 7.4). The interval's type is the library's, never
    /// a name the module may shadow or import in its place.
    Type *preludeRangeType() {
        const auto &context = module.context();
        if (context == nullptr) {
            return nullptr;
        }
        const auto prelude = context->preludeModule();
        if (prelude == nullptr) {
            return nullptr;
        }
        prelude->declareTypes();
        const auto range = prelude->getExportedType(Reference("Range"));
        return range.has_value() ? *range : nullptr;
    }

    /// The value a round's body hands out when that value is a spread (`...e`): the block's last
    /// statement, or the body itself when the body is the spread (`Builder::visitLoopNode` /
    /// `Builder::visitEachNode` ask the body's value the same way). A spread in any other position
    /// is a call's rest argument or an array literal's item, which have their own positions.
    gct::node_ptr_t spreadValueOf(const gct::node_ptr_t &body) const {
        if (body == nullptr) {
            return nullptr;
        }
        const gct::node_ptr_t value = body->type() == gct::NodeKind::EXEC && body->size() > 0
                                          ? body->at(body->size() - 1)
                                          : body;
        return value != nullptr && value->type() == gct::NodeKind::SPRD ? value : nullptr;
    }

    /// The run a round's spread hands out, read at the type stage: the element one round's run
    /// hands out, and whether the run is delivered as a stream (`Builder::spreadPieceOf`'s two
    /// facts). A stream value is one; an array value's elements join and a string's code points
    /// are its elements; a range's integer positions are a stream when its stop is left out
    /// (`a..`), the same missing-end word `Builder::isOpenIntervalExpr` reads from the tree. A
    /// run of anything else is the one the builder refuses (`SpreadRoundNotSequence`); no reading
    /// is kept for it, so the repetition keeps the reading it has without a run.
    struct RoundRun {
        Type *element = nullptr;
        bool streams  = false;
    };
    RoundRun roundRunOf(const gct::node_ptr_t &spread) {
        RoundRun run;
        if (spread == nullptr || spread->size() == 0) {
            return run;
        }
        const gct::node_ptr_t &operand = spread->at(0);
        if (operand == nullptr) {
            return run;
        }
        // The operand stands where the round's names are bound, and is read here because a
        // spread's own node is not typed by the ordinary walk (`case SPRD` keeps its children to
        // the places that read the run). It stands in no position: the run is not the
        // repetition's value, so no expected type reaches it (`ExpectedValueScope(..., nullptr)`
        // around the body). A round that was already read -- an overlay walk of the same tree --
        // keeps that reading.
        Type *runType = recordedTypeOf(operand);
        if (runType == nullptr) {
            walk(operand, Place{});
            runType = nodeValueType(operand);
        }
        if (runType == nullptr) {
            return run;
        }
        const std::optional<Type *> element = loops::sequenceElement(runType);
        if (!element.has_value() || *element == nullptr) {
            return run;
        }
        run.element = *element;
        if (runType->code() == TypeCode::Stream) {
            run.streams = true;
        } else if (
            loops::isRangeType(runType) && operand->type() == gct::NodeKind::LINK &&
            operand->size() == 3 && operand->at(0) != nullptr &&
            operand->at(0)->type() == gct::NodeKind::DREF &&
            operand->at(0)->name() == camel::core::kCompositionCall) {
            // A range whose stop is left out has no end to count to: its elements are the stream
            // the range counts on with, one pull a round. The missing end is the word the AST
            // put in the tree as a `void` data node, the same fact the builder reads.
            const gct::node_ptr_t &stop = operand->at(2);
            run.streams = stop != nullptr && stop->type() == gct::NodeKind::DATA &&
                          stop->data() != nullptr && stop->data()->type() != nullptr &&
                          stop->data()->type()->code() == TypeCode::Void;
        }
        return run;
    }

    /// The value a type's own `operator for` answers: the result type a selected declaration or
    /// rule of the `__iter__` group gives for the type, when that result is concrete. A repetition
    /// reads its space's element through the same group the builder's `iterableElements` walks, so
    /// a type whose operator answers a stream is a stream-shaped space on both sides of the
    /// compiler. No selected answer, an open result or a stage that cannot decide one (a generic
    /// operator not yet instantiated) leaves the space with no answer; the repetition keeps what
    /// its recorded type gives. This is a query only: it records no use site and no type.
    Type *iterationResultType(Type *valueType) {
        if (valueType == nullptr || !isConcrete(valueType)) {
            return nullptr;
        }
        const char *group = camel::core::iterationOperatorGroup();
        if (group == nullptr || *group == '\0') {
            return nullptr;
        }
        UseSite site;
        site.kind         = UseSiteKind::Operator;
        site.name         = group;
        site.tree         = &tree;
        site.row          = rowForName(group, site.localCandidates);
        site.operatorSite = true;
        site.whenOwner    = conditionOwner_;
        ArgView argument;
        argument.type = valueType;
        site.normArgs.push_back(argument);
        const Resolution resolution = resolveSite(site);
        if (resolution.status != Resolution::Status::Selected || resolution.resultType == nullptr ||
            !isConcrete(resolution.resultType)) {
            return nullptr;
        }
        return resolution.resultType;
    }

    /// The type a value written as an operand block stands for: the block records none of its own,
    /// so the value's type is the type of the child it hands on, the last one -- the reading a
    /// call's argument takes (`argumentView`) and the builder's literal build takes. A node that
    /// records a type keeps it.
    Type *recordedValueTypeOf(const gct::node_ptr_t &expression) const {
        if (expression == nullptr) {
            return nullptr;
        }
        gct::node_ptr_t value = expression;
        while (value->type() == gct::NodeKind::EXEC && value->operands() && value->size() > 0) {
            if (Type *recorded = recordedTypeOf(value); recorded != nullptr) {
                return recorded;
            }
            value = value->back();
        }
        return recordedTypeOf(value);
    }

    /// The type of a lambda written where a value is read (`let g = func () => int { ... }`):
    /// the lambda's walk states its type on the lambda node in the lambda's own unit record
    /// (`walkFunction` enters that unit, as the graph builder does when it builds the lambda's
    /// body), so a body reading the lambda's value asks that record. The node of the enclosing
    /// body's unit record has no answer for a lambda its walk opened a unit of its own for.
    Type *lambdaUnitTypeOf(const gct::node_ptr_t &expression) const {
        if (generics == nullptr || expression == nullptr) {
            return nullptr;
        }
        gct::node_ptr_t value = expression;
        while (value != nullptr && value->type() == gct::NodeKind::CAST && castIsIdentity(value)) {
            value = value->size() > 0 ? value->at(0) : nullptr;
        }
        if (value == nullptr || value->type() != gct::NodeKind::FUNC || !value->name().empty() ||
            gct::Tree::of(value) != &tree) {
            return nullptr;
        }
        const gct::Tree::NodeId id = tree.idOf(value);
        if (id == gct::Tree::kInvalidNodeId) {
            return nullptr;
        }
        const InstanceRecord *unit = generics->table.findUnit(&tree, id);
        if (unit == nullptr) {
            return nullptr;
        }
        const auto round = unit->records.find(typeOfRounds_);
        if (round == unit->records.end()) {
            return nullptr;
        }
        const auto found = round->second.find(id);
        return found == round->second.end() ? nullptr : found->second.type;
    }

    /// The value type of a rule binding written as a value (`let rules = [int_add_zero]`): the
    /// rule its defaulted `with` parameters leave when the binding has no ordinary parameter
    /// (`ruleBindingValueType`), else the binding function's own concrete signature. Null for a
    /// node that is not a rule binding's function or a name of one.
    Type *ruleBindingNodeValueType(const gct::node_ptr_t &expression) const {
        gct::node_ptr_t value = expression;
        while (value != nullptr) {
            if (value->type() == gct::NodeKind::CAST && castIsIdentity(value)) {
                value = value->size() > 0 ? value->at(0) : nullptr;
                continue;
            }
            if (value->type() == gct::NodeKind::EXEC && value->operands() && value->size() > 0) {
                value = value->back();
                continue;
            }
            break;
        }
        if (value == nullptr) {
            return nullptr;
        }
        const gct::node_ptr_t root = tree.root();
        if (value->type() == gct::NodeKind::DREF) {
            const std::string qualified = moduleLevelName(value->name());
            size_t count                = 0;
            for (size_t i = 0; root != nullptr && i < root->size(); ++i) {
                const gct::node_ptr_t &child = root->at(i);
                if (child == nullptr || child->type() != gct::NodeKind::FUNC ||
                    !child->ruleBinding() || child->name() != qualified) {
                    continue;
                }
                ++count;
                value = child;
            }
            if (count != 1) {
                return nullptr;
            }
        }
        if (value == nullptr || value->type() != gct::NodeKind::FUNC || !value->ruleBinding()) {
            return nullptr;
        }
        Type *signature =
            value->size() > 0 && value->at(0) != nullptr ? value->at(0)->dataType() : nullptr;
        if (Type *rule = ruleBindingValueType(value, camel::core::type::asFunctionType(signature));
            rule != nullptr) {
            return rule;
        }
        return signature != nullptr && isConcrete(signature) ? signature : nullptr;
    }

    /// The type of a value where the walker reads one: the type its expression records, or, for
    /// an operand block (`(s, 0..1)`, `[i]` with a computed item), the type of the value it hands
    /// on. A repetition's space and first value, a block's value and a branch arm's value read
    /// through this: the builder reads the same value on the same child.
    Type *valueTypeOf(const gct::node_ptr_t &expression) {
        if (expression == nullptr) {
            return nullptr;
        }
        if (Type *type = typeOfExpression(expression); type != nullptr) {
            return type;
        }
        if (Type *carried = recordedValueTypeOf(expression); carried != nullptr) {
            if (isConcrete(carried)) {
                return carried;
            }
            // A template walk records the type its declaration gives (`T[]`); an instance
            // reads that same node under its bindings.
            if (!typeBindings_.empty()) {
                if (Type *resolved = camel::core::type::substituteTypeVars(carried, typeBindings_);
                    resolved != nullptr && isConcrete(resolved)) {
                    return resolved;
                }
            }
        }
        if (Type *cast = resolvedCastTypeOf(expression); cast != nullptr) {
            return cast;
        }
        return nullptr;
    }

    /// A name read (`Builder::visitDRefNode`): the type the name stands for where it is written.
    /// The compiler's own reads -- an operator by id, a built-in operator's name, an operator
    /// group's name, a DREF that states type arguments -- and the names this coverage cannot type
    /// are left unrecorded.
    /// A call (`Builder::visitLinkNode`): the callee and arguments keep the walk they had; after
    /// them the use site is resolved and its selection recorded. A call written inside a `when`
    /// condition is a predicate use; an operator callee stays for the operator path.
    /// An ordinary full call whose selected declaration has `var` parameters: each written argument
    /// at a fixed `var` position is a writable root the builder asks the capture rule about. The
    /// argument mapping is the completed binding, not the written positions: named, default and
    /// rest arguments have already been placed by `completeForCandidate`.
    void reportVarArgWrites(const UseSite &site, const Resolution &resolution) {
        if (!captureNormal_ || resolution.status != Resolution::Status::Selected) {
            return;
        }
        const Candidate *selected = resolution.selectedCandidate();
        if (selected == nullptr || selected->signature == nullptr ||
            !hasVarParameter(*selected->signature)) {
            return;
        }
        const BindingPlan plan = planBinding(site, resolution.candidates);
        BoundArguments bound;
        if (!completeForCandidate(plan, site, *selected, bound)) {
            return;
        }
        for (const gct::node_ptr_t &node : varPositionArguments(*selected->signature, bound)) {
            noteCapturedWrite(CaptureWriteForm::VarArg, node, node->origin());
        }
    }

    /// A lambda whose parameter types were left unwritten and whose body has not been walked yet.
    /// The call's children were walked before its overload was resolved, so an argument lambda
    /// had no position then. Once a call is selected, this is the narrow set the p6 shape needs:
    /// a lambda parameter destructured as a tuple, given the expected function type by the
    /// selected signature. The body is walked again with that position, as the graph builder
    /// would after completing the signature. Annotated lambdas and lambdas already walked keep
    /// their earlier walk; an unwalked shape the completion does not cover still falls through
    /// to the builder's own completion.
    bool isDeferredLambdaArgument(const gct::node_ptr_t &argument) const {
        if (argument == nullptr || argument->type() != gct::NodeKind::FUNC ||
            !argument->name().empty()) {
            return false;
        }
        // A lambda whose position gave it a concrete function type already has what the call
        // needs; one whose exit is still open is waiting for the position to state it, whether
        // its parameter types are written or not. The exit a lambda writes is the one it states;
        // the exit its body was read with (the record may carry it) is still the position's to
        // state where the lambda leaves it out.
        bool writesExit = false;
        if (argument->size() > 0 && argument->at(0) != nullptr &&
            argument->at(0)->type() == gct::NodeKind::TYPE) {
            if (const auto *declared =
                    camel::core::type::asFunctionType(argument->at(0)->dataType());
                declared != nullptr && declared->hasExitType()) {
                writesExit = true;
            }
        }
        if (writesExit) {
            return false;
        }
        const auto *unwritten = tree.unwrittenParamsOf(argument);
        return (unwritten != nullptr && !unwritten->empty()) ||
               camel::core::type::asFunctionType(recordedTypeOf(argument)) != nullptr;
    }

    /// Walk a lambda whose position leaves its exit to the body: the known parameter types are
    /// completed from the position, the body is walked, and its exit is written back on the
    /// lambda. The call is then fitted again so the result type the position's type variable
    /// settles is concrete before the call is recorded.
    FunctionType *
    completeDeferredLambdaExit(const gct::node_ptr_t &argument, const FunctionType *position) {
        FunctionType *walkPosition = functionTypeWithoutExit(position);
        if (walkPosition == nullptr) {
            return nullptr;
        }
        walkFunction(argument, walkPosition, true);
        const auto found = functionFacts_.find(argument);
        Type *exit       = found != functionFacts_.end() && isConcrete(found->second.exitType)
                               ? found->second.exitType
                               : nullptr;
        if (exit == nullptr) {
            bool inconclusive = false;
            bool openExit     = false;
            inferExitType(argument, exit, inconclusive, openExit, false);
            if (inconclusive || !isConcrete(exit)) {
                return nullptr;
            }
        }
        const auto *written = camel::core::type::asFunctionType(recordedTypeOf(argument));
        if (written == nullptr) {
            return nullptr;
        }
        FunctionType *completed = functionTypeWithExit(written, exit);
        if (completed != nullptr) {
            recordType(argument, completed);
        }
        return completed;
    }

    /// The function a written name stands for in a position of `expected` type: a Value use
    /// site. The checker names it there once and writes the choice (the declaration and its
    /// signature) to the record, as the walk does for a name the position writes a type for
    /// (`let f: (x: int) => int = inc`). A name already resolved, an operator group's name (its
    /// value is the rule group's, which the graph builder's operator path builds), a name read
    /// by id, and a position that still names a type variable are left as they are.
    bool resolveValueNameAt(const gct::node_ptr_t &argument, Type *expected) {
        if (argument == nullptr || expected == nullptr || conditionOwner_ != nullptr ||
            expected->code() != TypeCode::Function || !isConcrete(expected) ||
            argument->type() != gct::NodeKind::DREF) {
            return false;
        }
        const std::string &name = argument->name();
        if (name.empty() || tree.operRefOf(argument).has_value() ||
            name.starts_with(camel::core::kBuiltinPrefix) || tree.typeArgsOf(argument) != nullptr ||
            isOperatorUse(argument)) {
            return false;
        }
        if (const gct::TypedTree::TypedNode *record = findRecord(argument);
            record != nullptr &&
            (record->resolution != nullptr ||
             record->selected.kind != gct::TypedTree::SelectedDecl::Kind::None)) {
            return false;
        }
        UseSite site;
        site.kind                   = UseSiteKind::Value;
        site.node                   = argument;
        site.callee                 = argument;
        site.name                   = name;
        site.tree                   = &tree;
        site.row                    = rowForName(name, site.localCandidates);
        site.expected               = expected;
        site.expectedAt             = argument;
        const Resolution resolution = resolveSite(site);
        recordResolution(argument, site, resolution);
        if (resolution.status == Resolution::Status::Selected) {
            requestInstanceAtUse(site, resolution);
            return true;
        }
        return false;
    }

    /// A call the walk left undecided because an argument that is a written name had no type
    /// yet (`on_string(twice, 'a')`): where the call has one callee the graph builder reads by
    /// its one signature -- one ordinary function, one resource-generic template, or a callee
    /// value of a function type (the builder's `knownCalleeType`) -- that signature states the
    /// argument's position. The name is resolved there once and the call is resolved again with
    /// it named. A call with named, defaulted or spread arguments keeps the old reading: only
    /// positional arguments of the callee's exact arity are named here.
    bool completeDeferredValueArguments(
        const gct::node_ptr_t &call, const gct::node_ptr_t *withNode, const UseSite &site,
        const Resolution &resolution) {
        if (call == nullptr || site.kind != UseSiteKind::Call || conditionOwner_ != nullptr) {
            return false;
        }
        const FunctionType *signature = nullptr;
        if (resolution.candidates.size() == 1) {
            const Candidate &candidate = resolution.candidates.front();
            const bool ordinary        = candidate.form == Candidate::Form::CamelFunction &&
                                         !candidate.native && !candidate.decorated &&
                                         !candidate.restParams && !candidate.withRest;
            const bool resourceGeneric = candidate.form == Candidate::Form::CamelGeneric &&
                                         !candidate.native && !candidate.decorated &&
                                         candidate.templateDecl != nullptr &&
                                         isResourceGenericTemplate(*candidate.templateDecl);
            if ((ordinary || resourceGeneric) && candidate.signature != nullptr) {
                signature = candidate.signature;
            }
        } else if (resolution.candidates.empty()) {
            gct::node_ptr_t target = call->size() > 0 ? call->at(0) : nullptr;
            if (target != nullptr && target->type() == gct::NodeKind::WITH) {
                target = target->size() > 0 ? target->at(0) : nullptr;
            }
            while (target != nullptr && target->type() == gct::NodeKind::TAPP &&
                   target->size() > 0) {
                target = target->at(0);
            }
            Type *callee = target != nullptr ? recordedTypeOf(target) : nullptr;
            if (callee != nullptr && callee->code() == TypeCode::Function) {
                signature = tt::as_ptr<FunctionType>(callee);
            }
        }
        if (signature == nullptr) {
            return false;
        }
        bool named      = false;
        const auto side = [&](const gct::node_ptr_t &owner, bool with) {
            if (owner == nullptr) {
                return;
            }
            const size_t count = with ? signature->withTypesCount() : signature->normTypesCount();
            if (owner->size() != count + 1 || tree.argumentNamesOf(owner) != nullptr) {
                return;
            }
            for (size_t i = 0; i < count; ++i) {
                const bool constas =
                    with ? signature->withIsConstasAt(i) : signature->normIsConstasAt(i);
                if (constas) {
                    continue;
                }
                Type *position = with ? signature->withTypeAt(i) : signature->normTypeAt(i);
                named          = resolveValueNameAt(owner->at(i + 1), position) || named;
            }
        };
        if (withNode != nullptr && *withNode != nullptr) {
            side(*withNode, true);
        }
        side(call, false);
        return named;
    }

    /// A function value written as a call's argument whose record the walk made before the call
    /// fixed the position: a partially applied function (`fixpoint<simplify<false>, 8>`) and a
    /// function name that has a type of its own (`apply(scale, 5)`). The call's selected signature
    /// now states the concrete function type the argument stands at; resolving the value again
    /// with that expected type lets the resolver derive the template's type variables, select the
    /// declaration the position means, and write the defaults it fills. A value the position does
    /// not select keeps the record its walk gave it.
    ///
    /// `fillOnly` is a call the position refused because of this argument: the record keeps the
    /// parameter the declaration leaves without a value, so the graph builder reports it from the
    /// fit's own answer (`both` in `apply(both, 5)`).
    bool recordValueArgumentPosition(
        const gct::node_ptr_t &argument, Type *position, bool fillOnly = false) {
        if (argument == nullptr || position == nullptr || !isConcrete(position) ||
            position->code() != TypeCode::Function) {
            return false;
        }
        const bool withNode = argument->type() == gct::NodeKind::WITH;
        if (!withNode && argument->type() != gct::NodeKind::DREF) {
            return false;
        }
        gct::node_ptr_t callee =
            withNode ? (argument->size() > 0 ? argument->at(0) : nullptr) : argument;
        gct::node_ptr_t target      = callee;
        const gct::node_ptr_t *tapp = nullptr;
        if (target != nullptr && target->type() == gct::NodeKind::TAPP) {
            tapp   = &target;
            target = target->size() > 0 ? target->at(0) : nullptr;
        }
        if (target == nullptr || target->type() != gct::NodeKind::DREF) {
            return false;
        }
        const std::string &name = target->name();
        if (name.empty() || name.starts_with(camel::core::kBuiltinPrefix) ||
            tree.typeArgsOf(target) != nullptr) {
            return false;
        }
        // A value the program bound (`let f = scale`) is no declaration name: the type the binding
        // was given is the whole of what it states, and a position neither names a declaration
        // there nor fills one (expressions 6.1).
        if (lookupValueBinding(name) != nullptr) {
            return false;
        }
        UseSite site;
        site.kind         = UseSiteKind::Value;
        site.node         = argument;
        site.callee       = callee;
        site.name         = name;
        site.tree         = &tree;
        site.row          = rowForName(name, site.localCandidates);
        site.expected     = position;
        site.expectedAt   = argument;
        site.whenOwner    = conditionOwner_;
        site.operatorSite = isOperatorUse(target);
        if (tapp != nullptr) {
            fillExplicitTypes(*tapp, site.explicitTypes);
        }
        if (withNode) {
            const std::vector<std::optional<std::string>> *withNames =
                tree.argumentNamesOf(argument);
            for (size_t i = 1; i < argument->size(); ++i) {
                std::optional<std::string> written;
                if (withNames != nullptr && i - 1 < withNames->size()) {
                    written = (*withNames)[i - 1];
                }
                appendArgumentViews(site.withArgs, argument->at(i), written);
            }
        }
        const Resolution resolution = resolveSite(site);
        const bool selected         = resolution.status == Resolution::Status::Selected &&
                                      resolution.resultType != nullptr &&
                                      resolution.selectedCandidate() != nullptr;
        const bool refused = fillOnly && resolution.status == Resolution::Status::NoMatch &&
                             resolution.refusedFill.has_value();
        if (!selected && !refused) {
            return false;
        }
        if (selected) {
            const Candidate::Form form = resolution.selectedCandidate()->form;
            if (form != Candidate::Form::CamelGeneric && form != Candidate::Form::CamelFunction) {
                return false;
            }
        }
        recordExpected(argument, position);
        recordResolution(argument, site, resolution);
        if (selected) {
            requestInstanceAtUse(site, resolution);
        }
        return true;
    }

    /// still states a type (an array of rule names standing in a `Rule[]` parameter), and the
    /// graph builder reads it. An argument the walk concluded about keeps its record, and a
    /// parameter type that still names a type variable states no position. A call whose choice
    /// waits on a later stage (a `when` condition) states a position where every candidate it
    /// waits on writes the same parameter type; a choice that is ambiguous or whose conditions
    /// are all unmet states none. A written declaration is such a candidate whatever its form, a
    /// native declaration included (the `with` clause of `rewrite`'s operator rule names
    /// `rules: Rule[]`): its parameters state a position before that later stage answers. The
    /// `with` arguments of an operator use (`p->rewrite<rules>`) are read as the call's binding,
    /// since the link is an operator site.
    void recordArgumentPositions(
        const gct::node_ptr_t &call, const gct::node_ptr_t *withNode, const UseSite &site,
        const Resolution &resolution) {
        // Every argument a source call or a `with` application writes records its position, even
        // when the fit states none: the record is the only place the graph builder reads an
        // argument's position from, so a written argument must not be left absent. The fit's
        // own record is written before the position readers below; an argument the fit did not
        // read records none rather than leaving a selected signature's instantiated parameter in
        // force. A default the call completed is recorded too, at none, because its declaration
        // leaves it to the call rather than to a written position.
        const auto recordCell = [&](const gct::node_ptr_t &argument) {
            if (argument == nullptr) {
                return;
            }
            const auto found = resolution.argumentExpectations.find(argument);
            recordArgumentExpectation(
                argument,
                found == resolution.argumentExpectations.end() ? nullptr : found->second);
        };
        const auto recordCells = [&](const gct::node_ptr_t &owner) {
            if (owner == nullptr) {
                return;
            }
            for (size_t i = 1; i < owner->size(); ++i) {
                recordCell(owner->at(i));
            }
        };
        if (withNode != nullptr && *withNode != nullptr) {
            recordCells(*withNode);
        }
        recordCells(call);
        for (const auto &[node, expected] : resolution.argumentExpectations) {
            if (node != nullptr) {
                recordArgumentExpectation(node, expected);
            }
        }
        if (call == nullptr) {
            return;
        }
        // The position an argument's own record states, when the checker recorded one. A call's
        // fit wrote every one of its arguments' records before this point; a value call's records
        // come from the callee's function type below. No reader here derives a position from a
        // selected signature.
        const auto positionOf = [&](const gct::node_ptr_t &argument) -> Type * {
            const gct::TypedTree::TypedNode *record = findRecord(argument);
            return record != nullptr && record->argumentExpected ==
                                            gct::TypedTree::TypedNode::ArgumentExpected::Stated
                       ? record->expected
                       : nullptr;
        };
        // The function type a call through a value states: the callee's own walk, or the binding
        // its name reads. A call through a value or a computed function (a field, a call's
        // result) has no declaration under the written name to choose from.
        const auto valueCalleeType = [&]() -> Type * {
            gct::node_ptr_t target = call->size() > 0 ? call->at(0) : nullptr;
            if (target != nullptr && target->type() == gct::NodeKind::WITH && target->size() > 0) {
                target = target->at(0);
            }
            if (target != nullptr && target->type() == gct::NodeKind::TAPP && target->size() > 0) {
                target = target->at(0);
            }
            Type *calleeType = target != nullptr ? recordedTypeOf(target) : nullptr;
            if (calleeType == nullptr && target != nullptr &&
                target->type() == gct::NodeKind::DREF) {
                if (const Binding *valueBinding =
                        lookupValueBinding(moduleLevelName(target->name()));
                    valueBinding != nullptr) {
                    calleeType = valueBinding->type;
                }
            }
            return calleeType;
        };
        const bool callSite = site.kind == UseSiteKind::Call;
        const bool chosen   = resolution.status == Resolution::Status::Selected;
        const bool refused =
            !chosen && resolution.status == Resolution::Status::NoMatch && callSite;
        const bool fillOnly  = refused && resolution.candidates.size() == 1;
        const bool valueFill = refused && resolution.candidates.empty();
        bool valueStated     = valueFill;
        bool fillingOnly     = fillOnly || valueFill;
        if (!chosen && !fillOnly && !valueFill &&
            resolution.status == Resolution::Status::Undecided &&
            (callSite || site.kind == UseSiteKind::Operator)) {
            bool holders = false;
            if (!resolution.undecided.empty()) {
                for (const std::size_t index : resolution.undecided) {
                    if (index < resolution.candidates.size()) {
                        holders = true;
                        break;
                    }
                }
            } else {
                holders = !resolution.candidates.empty();
            }
            if (!holders) {
                valueStated = true;
            }
        }
        const camel::core::type::FunctionType *valueHead = nullptr;
        if (valueStated) {
            // A call through a value (`let ap = apply; ap(both, 5)`): the value's function type
            // states its parameters, read from the callee's walk or the binding the callee name
            // reads. A call through a computed function (a field, a call's result) is the same.
            valueHead = camel::core::type::asFunctionType(valueCalleeType());
            if (valueHead == nullptr) {
                return;
            }
        }
        const bool valueCall = valueStated && !fillingOnly;
        // A call through a value states its arguments' positions in the callee's own function
        // type: the same record an ordinary call's fit writes, so every argument has one source.
        // A refused call with one declaration states the positions that declaration's own fill or
        // refusal reads, exactly as a value call does from its function type.
        const camel::core::type::FunctionType *fillHead = nullptr;
        if (fillOnly && !resolution.candidates.empty()) {
            fillHead = resolution.positionSignature(resolution.candidates.front());
        }
        const auto writeCells = [&](const camel::core::type::FunctionType *head,
                                    const gct::node_ptr_t &owner,
                                    bool with) {
            if (head == nullptr || owner == nullptr) {
                return;
            }
            const auto *names = tree.argumentNamesOf(owner);
            for (size_t i = 1; i < owner->size(); ++i) {
                const gct::node_ptr_t &argument = owner->at(i);
                size_t slot                     = i - 1;
                if (names != nullptr && slot < names->size() && (*names)[slot].has_value() &&
                    !(*names)[slot]->empty()) {
                    const auto named = namedArgumentSlot(*head, *(*names)[slot], with);
                    if (!named.has_value()) {
                        continue;
                    }
                    slot = *named;
                }
                const size_t positionCount = with ? head->withTypesCount() : head->normTypesCount();
                if (slot >= positionCount) {
                    continue;
                }
                Type *position = with ? head->withTypeAt(slot) : head->normTypeAt(slot);
                if (position == nullptr || camel::core::type::containsTypeVar(position)) {
                    continue;
                }
                if (!resolution.argumentExpectations.contains(argument)) {
                    recordArgumentExpectation(argument, position);
                }
            }
        };
        if (valueHead != nullptr) {
            if (withNode != nullptr && *withNode != nullptr) {
                writeCells(valueHead, *withNode, true);
            }
            writeCells(valueHead, call, false);
        } else if (fillHead != nullptr) {
            if (withNode != nullptr && *withNode != nullptr) {
                writeCells(fillHead, *withNode, true);
            }
            writeCells(fillHead, call, false);
        }
        // The remaining reader is the function position a declaration name stands at: the fit's
        // fill or refusal of a function-typed argument is recorded from the same position cell,
        // never from a signature the builder would resolve beside it.
        const auto record = [&](const gct::node_ptr_t &argument) {
            if (argument == nullptr || argument->type() == gct::NodeKind::FUNC) {
                return;
            }
            Type *position = positionOf(argument);
            if (valueCall) {
                // A call through a value or a computed function: a literal's slots are read at the
                // position the callee states, and a declaration name at a function-typed position
                // keeps the fit's fill or refusal, as a call written with a name does.
                if (position == nullptr) {
                    return;
                }
                if (position->code() == TypeCode::Function) {
                    if (argument->type() == gct::NodeKind::DREF ||
                        argument->type() == gct::NodeKind::WITH) {
                        recordValueArgumentPosition(argument, position, true);
                    }
                    return;
                }
                if (argument->type() == gct::NodeKind::DATA ||
                    (argument->type() == gct::NodeKind::EXEC && argument->operands())) {
                    recordExpected(argument, position);
                    recordLiteralPosition(argument, position);
                }
                return;
            }
            if (position == nullptr) {
                return;
            }
            if (fillingOnly && (position->code() != TypeCode::Function ||
                                (argument->type() != gct::NodeKind::DREF &&
                                 argument->type() != gct::NodeKind::WITH))) {
                return;
            }
            if (findRecord(argument) != nullptr) {
                recordValueArgumentPosition(argument, position, fillingOnly);
            }
        };
        // A `with` argument whose declaration position was still a type variable when the fit
        // checked it takes the selected signature's instantiated parameter only when that position
        // is function-typed: a function name there names the function of that type. Another form
        // states its own position (a shape expression, a rule set, a value the operator reads as
        // it stands) and the call gives it none beyond the one it writes.
        if (chosen && withNode != nullptr && *withNode != nullptr &&
            resolution.selectedSignature != nullptr) {
            const FunctionType &head = *resolution.selectedSignature;
            // A `with` pack states no position for each of its arguments: `with <...args>` takes
            // each one at the type the expression has, and `with <..args: T>` states T for the
            // pack itself, not a position for expression forms the call must see through.
            const size_t fixedWith = head.withTypesCount() - (head.hasWithRest() ? 1 : 0);
            const auto *names      = tree.argumentNamesOf(*withNode);
            for (size_t i = 1; i < (*withNode)->size(); ++i) {
                const gct::node_ptr_t &argument = (*withNode)->at(i);
                if (argument == nullptr || argument->type() == gct::NodeKind::SPRD ||
                    positionOf(argument) != nullptr) {
                    continue;
                }
                size_t slot = i - 1;
                if (names != nullptr && slot < names->size() && (*names)[slot].has_value() &&
                    !(*names)[slot]->empty()) {
                    const auto named = namedArgumentSlot(head, *(*names)[slot], true);
                    if (!named.has_value()) {
                        continue;
                    }
                    slot = *named;
                }
                if (slot >= fixedWith) {
                    continue;
                }
                Type *position = head.withTypeAt(slot);
                if (position != nullptr && isConcrete(position) &&
                    camel::core::type::asFunctionType(position) != nullptr) {
                    recordArgumentExpectation(argument, position);
                }
            }
        }
        if (withNode != nullptr && *withNode != nullptr) {
            for (size_t i = 1; i < (*withNode)->size(); ++i) {
                record((*withNode)->at(i));
            }
        }
        for (size_t i = 1; i < call->size(); ++i) {
            record(call->at(i));
        }
    }

    /// Whether `node` is a block's value (an edit or a view block): one call of the block's own
    /// closure, the function node the graph tree marks with the block's kind (view 1, edit 2).
    bool blockValueClosure(const gct::node_ptr_t &node, int *kind = nullptr) const {
        if (node == nullptr || node->type() != gct::NodeKind::LINK || node->size() == 0 ||
            node->at(0) == nullptr || node->at(0)->type() != gct::NodeKind::FUNC) {
            return false;
        }
        const int blockKind = tree.blockKindOf(node->at(0));
        if (blockKind == 0) {
            return false;
        }
        if (kind != nullptr) {
            *kind = blockKind;
        }
        return true;
    }

    /// A block that stands at a position which states its type takes the type the position states,
    /// the same rule and the same function the graph builder reads where the block's head wrote no
    /// type (`Builder::visitBlockHeaded`, `block_position.h`): the position itself is the block's
    /// value, and an edit block's position must state a function. The graph tree gives the closure
    /// its result at a typed `let`, a `return` and a written head; a call's declaration is chosen
    /// after its arguments are walked, so the argument's position is the type the parameter
    /// declaration states (blockArgumentPositions), and the block is given that type here before
    /// the call is resolved.
    void giveBlockPositionType(const gct::node_ptr_t &node, Type *position) {
        int kind = 0;
        if (!blockValueClosure(node, &kind) || position == nullptr || !isConcrete(position)) {
            return;
        }
        Type *declared = node->at(0)->at(0) != nullptr ? node->at(0)->at(0)->dataType() : nullptr;
        const auto *closureType = camel::core::type::asFunctionType(declared);
        if (closureType != nullptr && closureType->hasExitType()) {
            // The head wrote the type, or the position the graph tree already applied to the
            // block (a typed `let`, a `return`): the head's declaration stands over the position,
            // and the block keeps the type its walk computed.
            return;
        }
        const BlockPositionValue place = blockValueAtPosition(kind == 2, position);
        if (place.value != nullptr) {
            recordType(node, place.value);
        } else if (place.refusedAgainst != nullptr) {
            diagnostics->of(SemanticDiag::EditBlockTypeNotAFunction)
                .atOrigin(node->origin())
                .commit(place.refusedAgainst->toString());
        }
    }

    /// The position each block argument of a call fills, where the call's callee has one written
    /// declaration and the argument is positional: the parameter the argument's index names states
    /// the block's type before the call chooses its declaration (`use(edit d from f { ... })`).
    /// A call through a value, an operator, a generic written with type arguments, a callee with
    /// several declarations, and named, defaulted, spread or `with` arguments state no position
    /// here; the call's own resolution then reads the argument as it was walked. The vector is
    /// indexed like the call's children, null where no position is read.
    std::vector<Type *> blockArgumentPositions(const gct::node_ptr_t &call) const {
        std::vector<Type *> positions;
        if (call == nullptr || call->size() < 2 || tree.argumentNamesOf(call) != nullptr) {
            return positions;
        }
        // An argument that cannot state its type before the call's declaration is chosen takes the
        // parameter's type while it is walked: a block (whose head may leave its type out), a
        // call whose result the declaration's position fixes (a generic call whose type variables
        // the parameter binds, as the builder builds it under the same position), and a pending
        // enum construction (`Option::None`), whose enum type only the position states.
        const auto positionArgument = [&](const gct::node_ptr_t &argument) -> bool {
            if (argument == nullptr || argument->type() == gct::NodeKind::SPRD) {
                return false;
            }
            if (blockValueClosure(argument)) {
                return true;
            }
            if (argument->type() == gct::NodeKind::LINK) {
                return true;
            }
            if (argument->type() == gct::NodeKind::DREF) {
                const auto variant = enumVariantOfName(names, module, argument->name());
                return variant.has_value() && variant->type != nullptr &&
                       variant->type->decl() != nullptr && variant->type->decl()->generic() &&
                       variant->variant != nullptr && variant->variant->shape == VariantShape::Unit;
            }
            return false;
        };
        bool hasPositioned = false;
        for (size_t i = 1; i < call->size() && !hasPositioned; ++i) {
            hasPositioned = positionArgument(call->at(i));
        }
        if (!hasPositioned) {
            return positions;
        }
        gct::node_ptr_t target = call->at(0);
        if (target == nullptr || target->type() == gct::NodeKind::WITH) {
            return positions;
        }
        while (target->type() == gct::NodeKind::TAPP && target->size() > 0) {
            target = target->at(0);
        }
        if (target == nullptr || target->type() != gct::NodeKind::DREF) {
            return positions;
        }
        const std::string &name = target->name();
        if (name.empty() || name.starts_with(camel::core::kBuiltinPrefix) ||
            tree.typeArgsOf(target) != nullptr || isOperatorUse(target)) {
            return positions;
        }
        std::vector<const gct::Node *> local;
        const RowView row = rowForName(name, local);
        if (!local.empty() || row.declarations.size() != 1) {
            return positions;
        }
        const name::Declaration *declaration = row.declarations.front();
        if (declaration == nullptr || declaration->signature == nullptr ||
            declaration->kind != camel::compile::NameKind::Function || declaration->pass ||
            declaration->operatorGroup) {
            return positions;
        }
        const FunctionType *signature = declaration->signature;
        if (signature->hasRest() || signature->hasWithRest() || signature->hasConstas() ||
            signature->withTypesCount() != 0 || signature->normTypesCount() != call->size() - 1) {
            return positions;
        }
        positions.assign(call->size(), nullptr);
        for (size_t i = 1; i < call->size(); ++i) {
            const gct::node_ptr_t &argument = call->at(i);
            if (!positionArgument(argument)) {
                continue;
            }
            positions[i] = signature->normTypeAt(i - 1);
        }
        return positions;
    }

    /// Record the refusal of a lambda argument the call gives no position: the builder states it
    /// at the first parameter the position does not determine, exactly as it would state any
    /// other. The lambda's written type is read the way its walk read it.
    void recordLambdaRefusal(const gct::node_ptr_t &argument) {
        if (argument == nullptr || argument->type() != gct::NodeKind::FUNC ||
            !argument->name().empty() || argument->size() == 0 || argument->at(0) == nullptr) {
            return;
        }
        Type *declared = argument->at(0)->dataType();
        if (declared != nullptr &&
            (!typeBindings_.empty() || gct::hasTypeOfPlaceholder(declared))) {
            if (Type *resolved = resolveTypeOf(declared, argument); resolved != nullptr) {
                declared = resolved;
            }
        }
        auto *funcType = camel::core::type::asFunctionType(declared);
        if (funcType == nullptr) {
            return;
        }
        std::optional<gct::TypedTree::LambdaCompletion> completion =
            completeLambdaSignature(argument, funcType, nullptr);
        if (!completion.has_value() || !completion->refused) {
            return;
        }
        if (gct::TypedTree::TypedNode *record = writableRecord(argument)) {
            record->lambda = *completion;
        }
    }

    /// Complete the lambdas a call gives a position to: an argument lambda waiting for its call
    /// (an unwritten parameter, a pack in its `with` list, an unwritten exit it takes from the
    /// position) is walked with the type of the parameter it stands at. The signature is the one
    /// the resolver recorded with the fit's bindings, so a generic candidate's variables are
    /// solved; a position whose exit is the call's result type variable walks the lambda's body
    /// first and the lambda's exit settles the call, which is fitted again. A call through a
    /// value (`g(func (x) { ... })`) answers its argument from the value's function type. A call
    /// that chose no overload over a name with declarations gives its argument lambdas nothing to
    /// take a position from: the refusal is recorded there, where the builder states it.
    bool completeDeferredLambdaArguments(
        const gct::node_ptr_t &call, const gct::node_ptr_t *withNode, UseSite &site,
        const Resolution &resolution) {
        if (call == nullptr) {
            return false;
        }
        bool changed                    = false;
        const DeferredPosition deferred = deferredArgumentPosition(resolution);
        const FunctionType *signature   = deferred.signature;
        const bool fromWaiting          = deferred.fromWaiting;
        const bool selected             = resolution.status == Resolution::Status::Selected;
        // A call through a value (`let p = apply; p(func (x) { ... }, 3)`): the position is the
        // value's own function type, read from what the callee's walk recorded or, where the
        // callee's name keeps no record, from the binding the name reads.
        const auto valueCalleeSignature = [&]() -> const FunctionType * {
            gct::node_ptr_t target = call->size() > 0 ? call->at(0) : nullptr;
            if (target != nullptr && target->type() == gct::NodeKind::WITH && target->size() > 0) {
                target = target->at(0);
            }
            if (target != nullptr && target->type() == gct::NodeKind::TAPP && target->size() > 0) {
                target = target->at(0);
            }
            Type *calleeType = target != nullptr ? recordedTypeOf(target) : nullptr;
            const Binding *valueBinding =
                site.name.empty() ? nullptr : lookupValueBinding(moduleLevelName(site.name));
            if (calleeType == nullptr && valueBinding != nullptr) {
                calleeType = valueBinding->type;
            }
            return camel::core::type::asFunctionType(calleeType);
        };
        const auto valueCalleeCall = [&]() {
            return site.kind == UseSiteKind::Call &&
                   (site.name.empty() || lookupValueBinding(moduleLevelName(site.name)) != nullptr);
        };
        // Whether a call that chose nothing refuses its argument lambdas: a name with
        // declarations that no single overload takes (two overloads and no written type, a call
        // whose arguments fit none) gives them nothing to take a position from. A call through a
        // value or a call still waiting on a type variable gives no refusal of its own.
        bool refuse = false;
        if (!selected && resolution.status != Resolution::Status::Undecided) {
            if (site.operatorSite) {
                refuse = false;
            } else if (site.row.held || !site.localCandidates.empty()) {
                refuse = resolution.status == Resolution::Status::Ambiguous ||
                         resolution.status == Resolution::Status::NoMatch;
            } else if (valueCalleeCall()) {
                signature = valueCalleeSignature();
            }
        }
        if (signature == nullptr && resolution.status == Resolution::Status::Undecided &&
            valueCalleeCall()) {
            // The call through a value is still waiting on a type this stage keeps no record
            // of; the value's function type is the position its argument lambdas take.
            signature = valueCalleeSignature();
        }
        const auto complete = [&](const gct::node_ptr_t &argument, Type *position) {
            if (!isDeferredLambdaArgument(argument)) {
                return;
            }
            if (position == nullptr) {
                recordLambdaRefusal(argument);
                return;
            }
            const auto *function = camel::core::type::asFunctionType(position);
            if (isConcrete(position)) {
                walkFunction(argument, position, true);
                return;
            }
            if (function == nullptr) {
                recordLambdaRefusal(argument);
                return;
            }
            if (fromWaiting) {
                // The call's choice waits on a type this stage does not have (the fit left the
                // variable of the position's exit open, and a `when` condition reads it). The
                // parameters the fit did settle still state the lambda's own: the body walked
                // with them states the exit the call waits on, and the completed type is the
                // record the call's own fit reads.
                completeDeferredLambdaExit(argument, function);
                return;
            }
            if (selected) {
                // The position's exit is still the call's result type variable. Walk the body
                // with the parameter types the call fixed, then give the call the lambda's exit
                // so the fit can bind that variable (a map's element type from its function's
                // return).
                FunctionType *completed = completeDeferredLambdaExit(argument, function);
                if (completed == nullptr) {
                    return;
                }
                for (ArgView &arg : site.withArgs) {
                    if (arg.node == argument) {
                        arg.type = completed;
                    }
                }
                for (ArgView &arg : site.normArgs) {
                    if (arg.node == argument) {
                        arg.type = completed;
                    }
                }
                changed = true;
                return;
            }
            // A call through a value whose parameter types are concrete and whose result is
            // still open: the body decides the result, and the value's type says nothing of it.
            FunctionType *withoutExit = functionTypeWithoutExit(function);
            if (withoutExit != nullptr && isConcrete(withoutExit)) {
                walkFunction(argument, withoutExit, true);
                return;
            }
            recordLambdaRefusal(argument);
        };
        const auto completeList = [&](const gct::node_ptr_t &owner, bool with) {
            if (owner == nullptr || owner->size() <= 1) {
                return;
            }
            const auto *names = tree.argumentNamesOf(owner);
            for (size_t i = 1; i < owner->size(); ++i) {
                const gct::node_ptr_t &argument = owner->at(i);
                if (argument == nullptr || argument->type() == gct::NodeKind::SPRD) {
                    continue;
                }
                std::optional<std::string> written;
                if (names != nullptr && i - 1 < names->size()) {
                    written = (*names)[i - 1];
                }
                if (signature == nullptr) {
                    if (refuse && isDeferredLambdaArgument(argument)) {
                        recordLambdaRefusal(argument);
                    }
                    continue;
                }
                if (!isDeferredLambdaArgument(argument)) {
                    continue;
                }
                size_t slot = i - 1;
                if (written.has_value() && !written->empty()) {
                    if (const auto named = namedArgumentSlot(*signature, *written, with);
                        named.has_value()) {
                        slot = *named;
                    }
                }
                complete(argument, argumentPositionAt(*signature, slot, with));
            }
        };
        if (withNode != nullptr) {
            completeList(*withNode, true);
        }
        completeList(call, false);
        return changed;
    }

    /// The value an action rule's block answers (graph-editing README 16.1): the new writing of
    /// the matched value, and so a node of its graph. That is the block's result type, and the
    /// check is made here, where the rule is declared, at the answer itself: a value that is not
    /// a node handle is refused before the run, because the run can only drop what it reads as a
    /// node and a value that is no handle at all is not a drop but a crash. `Node?` and `Node!`
    /// are answers as well -- the block may answer that it has no writing, and the engine drops
    /// that application -- and the value type of the node is the engine's to judge, where the
    /// application meets the type of the matched value.
    void checkActionRuleAnswer(
        const gct::Node *right, const std::string &ruleName,
        camel::source::origin_id_t ruleOrigin) {
        // The right side's body is the block the rule's `edit` holds, so its tail value is the
        // call of the closure the action block builds; the closure's exit type is the block's
        // value type, which the side function's open signature leaves unwritten.
        const gct::Node *closure = actionRuleClosure(right);
        if (closure == nullptr) {
            return;
        }
        Type *answer      = nullptr;
        bool inconclusive = false;
        bool openExit     = false;
        inferExitType(closure, answer, inconclusive, openExit, false);
        if (answer == nullptr || inconclusive || !isConcrete(answer)) {
            return; // the body check reports what makes the answer unreadable
        }
        // The block is written over the `graph` module as its head (README 3, 4): its `Node` is
        // the handle type the value is required to be.
        const std::shared_ptr<camel::core::module::Module> head = tree.blockHeadModuleOf(closure);
        if (head == nullptr) {
            return;
        }
        head->declareTypes();
        const auto nodeType = head->getExportedType(Reference("Node"));
        if (!nodeType.has_value() || *nodeType == nullptr) {
            return;
        }
        // The engine reads one tag over the node handle; what is left under that one tag must be
        // the node handle itself.
        Type *payload = actionAnswerPayload(answer);
        if (payload == nullptr || payload->code() == (*nodeType)->code()) {
            return;
        }
        const gct::Node *at = sideResultExpression(closure);
        const camel::source::origin_id_t origin =
            at != nullptr && at->origin() != camel::source::kInvalidOriginId ? at->origin()
                                                                             : ruleOrigin;
        if (origin != camel::source::kInvalidOriginId) {
            diagnostics->of(SemanticDiag::RuleActionAnswerNotNode)
                .atOrigin(origin)
                .commit(ruleName, answer->toString());
        } else {
            diagnostics->of(SemanticDiag::RuleActionAnswerNotNode)
                .commit(ruleName, answer->toString());
        }
    }

    /// A rule's two sides are two writings of one value, so an ordinary rule's sides answer one
    /// result type. A side written as one operator or one call is the left side a rule can be
    /// filed under; a left side of any other shape is the graph builder's `RuleLeftIsNotAnOperator`
    /// to report, so the result-type check does not stand in front of that answer. A rule set's
    /// ordinary rule answers the transform's lift and its derivative, two types by design; the
    /// module's tag is the only thing that says so. An action rule's block answers a node there as
    /// it does anywhere else.
    ///
    /// The maker's side arguments are references to the generated side functions, so the check is
    /// made after the module's functions have been read, when both side results are known. A
    /// generic rule's sides are templates and are judged at their instance; the maker call is
    /// recognized by the marks on the functions it references, and the instantiated maker skips
    /// this declaration check.
    void checkRuleDeclarations() {
        const gct::node_ptr_t root = tree.root();
        if (root == nullptr) {
            return;
        }
        const std::unordered_map<std::string, const gct::Node *> sideFunctions =
            ruleSideFunctions(root);
        if (sideFunctions.empty()) {
            return;
        }
        const std::vector<RuleMaker> makers = ruleMakers(root, sideFunctions);
        for (const RuleMaker &maker : makers) {
            const gct::Node *node   = maker.node;
            const gct::Node *callee = node->size() > 0 ? node->at(0) : nullptr;
            if (callee == nullptr ||
                (callee->type() != gct::NodeKind::DREF && callee->type() != gct::NodeKind::NREF)) {
                continue;
            }
            // The rule and its maker are identified by the native implementation the call
            // selected, not by the maker's written name: the three makers are ordinary native
            // declarations now, and a generic rule's sides are templates this declaration check
            // leaves to their instances.
            const gct::TypedTree::TypedNode *record = findRecord(const_cast<gct::Node *>(node));
            const std::string makerUri =
                record != nullptr ? record->selected.nativeUri : std::string();
            const camel::core::type::FunctionType *makerSignature =
                record != nullptr ? record->selected.signature : nullptr;
            if (!checkedRuleMaker(makerUri, makerSignature)) {
                continue;
            }
            // An action rule refuses type or `with` parameters (`RuleActionUnsupported`), so it is
            // not a generic instance and reaches no generic maker.
            const bool action          = ruleActionMarker(node, maker.rightAt);
            const std::string ruleName = ruleNameOf(node);
            if (action) {
                checkActionRuleAnswer(maker.right, ruleName, node->origin());
                continue;
            }
            if (moduleIsRuleSet_) {
                continue;
            }
            const gct::Node *leftExpression = sideResultExpression(maker.left);
            if (leftExpression == nullptr || leftExpression->type() != gct::NodeKind::LINK) {
                continue;
            }
            Type *leftResult  = exitTypeOfFunction(maker.left);
            Type *rightResult = exitTypeOfFunction(maker.right);
            if (leftResult == nullptr || rightResult == nullptr || !isConcrete(leftResult) ||
                !isConcrete(rightResult) || leftResult->equals(rightResult)) {
                continue;
            }
            // A side that gives `never` hands on no value, so it meets the other side's type: the
            // checker's reading of `static error` is `never`, and every position's type is met by
            // it (`walkStaticError`). The right side's `static` step that cannot be done is then
            // the application's to abandon, with `why_not` (principles 9.7; reference graph 3.5).
            if (leftResult->code() == TypeCode::Never || rightResult->code() == TypeCode::Never) {
                continue;
            }
            // The two sides answer one result type. When the result is a function value, a side
            // that wrote no resource clause is read by its own body (BodyReader, the reader the
            // function-value fit asks as well), never by the other side's clause: a right side
            // whose closure prints reaches `console` (design principles 3.3), and the pure left
            // side does not make that pure. Each side's body answers for itself and the two
            // answers are compared with the parameters and the exit; a body the reader cannot
            // finish, or one that writes a cell, leaves its answer to the graph builder's effect
            // analysis.
            const RuleSideClause leftClause  = closeRuleSideClause(tree, maker.left, leftResult);
            const RuleSideClause rightClause = closeRuleSideClause(tree, maker.right, rightResult);
            Type *leftClosed                 = leftClause.closed;
            Type *rightClosed                = rightClause.closed;
            const bool clauseRead            = leftClause.read && rightClause.read;
            if (clauseRead) {
                if (leftClosed->equals(rightClosed)) {
                    continue;
                }
            } else if (!camel::core::type::typeEqualsIgnoringResources(leftResult, rightResult)) {
                // The clause is the builder's to answer; a difference the written types state
                // themselves is still reported here.
            } else {
                continue;
            }
            diagnostics->of(SemanticDiag::RuleSidesResultTypeMismatch)
                .atOrigin(node->origin())
                .commit(ruleName, leftClosed->toString(), rightClosed->toString());
        }
    }

    /// The result a call through a function value states: the signature the value is held under,
    /// when that signature is fixed and takes this many ordinary arguments. A call through a
    /// computed function value (`vjp(f)(x)`) and through a binding (`let g = vjp(f); g(x)`) are
    /// the same question; the builder has always answered it, and downstream calls read the type
    /// this stage records for them.
    Type *functionValueCallResult(
        const gct::node_ptr_t &callee, size_t argCount, Type *knownCallee = nullptr,
        bool withApplied = false) {
        Type *calleeType = recordedTypeOf(callee);
        if (calleeType == nullptr) {
            calleeType = knownCallee;
        }
        // A `with` application of a function value (`f<w>(x)`): the `with` values are the
        // callee's, and the ordinary arguments go to the signature they leave.
        const bool calleeIsWith =
            callee != nullptr && callee->type() == gct::NodeKind::WITH && callee->size() > 0;
        if (calleeIsWith) {
            calleeType = recordedTypeOf(callee->at(0));
        }
        const bool withConsumed = withApplied || calleeIsWith;
        if (calleeType != nullptr && !isConcrete(calleeType)) {
            calleeType = resolveTypeOf(calleeType, callee);
        }
        const auto *function = asFunctionType(calleeType);
        if (function == nullptr || (!withConsumed && function->withTypesCount() != 0)) {
            return nullptr;
        }
        Type *result = function->hasExitType() ? function->exitType() : nullptr;
        if (result == nullptr && callee != nullptr && callee->type() == gct::NodeKind::FUNC) {
            // A `try` block's function type is written without an exit (`try { ... }`): the exit
            // is what the body's records answer through the same inference the builder's exit
            // follows. The call through that function value reads it here, so the names it
            // binds downstream (`let s = try { ... }`) get a type.
            Type *inferred    = nullptr;
            bool inconclusive = false;
            bool openExit     = false;
            inferExitType(callee, inferred, inconclusive, openExit, false);
            if (!inconclusive && isConcrete(inferred)) {
                result = inferred;
            }
        }
        const size_t ordinary = function->normTypesCount() - function->normConstasCount();
        if (argCount != ordinary) {
            return nullptr;
        }
        if (result != nullptr && !isConcrete(result)) {
            result = resolveTypeOf(result, callee);
        }
        return result != nullptr && isConcrete(result) ? result : nullptr;
    }

    /// The initializer a `let`/`var` binding gives its name: the declaration node's value child.
    gct::node_ptr_t boundInitializer(const Binding &binding) const {
        if (binding.record.kind != BindingRef::Kind::Local &&
            binding.record.kind != BindingRef::Kind::Variable) {
            return nullptr;
        }
        const auto *declared = static_cast<const gct::Node *>(binding.record.declaration);
        if (declared == nullptr) {
            return nullptr;
        }
        gct::node_ptr_t declaration = const_cast<gct::Node *>(declared);
        gct::node_ptr_t value       = nullptr;
        for (size_t i = 0; i < declaration->size(); ++i) {
            const gct::node_ptr_t &child = declaration->at(i);
            if (child == nullptr || child->type() == gct::NodeKind::TYPE) {
                continue;
            }
            value = child;
        }
        return value;
    }

    /// Whether a name declares more than one function or a decorated function: the names whose
    /// calls choose among several functions, as a call written with the name does.
    bool namesAnOverload(const std::string &name) const {
        std::vector<const gct::Node *> local;
        const RowView row = rowForName(name, local);
        if (row.declarations.size() + local.size() > 1) {
            return true;
        }
        const std::string preludeName = moduleLevelName(name);
        if (const name::ModuleNames *own = names.find(&module);
            own != nullptr && own->decoratedNames.contains(preludeName)) {
            return true;
        }
        if (const auto context = module.context();
            context != nullptr && context->preludeModule() != nullptr) {
            if (const name::ModuleNames *prelude = names.find(context->preludeModule().get());
                prelude != nullptr && prelude->decoratedNames.contains(preludeName)) {
                return true;
            }
        }
        for (const auto &[source, sourceName] :
             module.importedSourcesOf(Reference(name), camel::core::module::ImportLayer::All)) {
            // The source module's names are the ones it declares, namespaces included.
            if (const name::ModuleNames *table = names.find(source.get());
                table != nullptr && table->decoratedNames.contains(sourceName.toString())) {
                return true;
            }
        }
        return false;
    }

    /// The name a call's callee was bound to, when the callee is a `let` whose value is a name
    /// that chooses among several functions or names a decorated function (`let f = lib::bump;
    /// f(4)`): the call chooses from the bound name's functions, as a call written with that
    /// name does. A `let` bound to a plain function value stays a call through that value, and a
    /// `var` is not followed (the name may hold another value at the call). A chain of such
    /// `let`s is followed to its end. Empty when the callee is not bound to such a name.
    std::string boundCalleeName(const std::string &written) const {
        std::string current = written;
        for (size_t depth = 0; depth < 8; ++depth) {
            const Binding *binding = lookupValueBinding(current);
            if (binding == nullptr) {
                return current == written || !namesAnOverload(current) ? std::string() : current;
            }
            if (binding->record.writable) {
                return {};
            }
            gct::node_ptr_t value = boundInitializer(*binding);
            while (value != nullptr && value->type() == gct::NodeKind::CAST &&
                   castIsIdentity(value)) {
                value = value->size() > 0 ? value->at(0) : nullptr;
            }
            if (value == nullptr || value->type() != gct::NodeKind::DREF) {
                return {};
            }
            const std::string &next = value->name();
            if (next.empty() || next == current) {
                return {};
            }
            current = next;
        }
        return {};
    }

    /// Whether a name stands for one generic function (a template) the build knows: a local
    /// template of the block or a template of a declaration row.
    bool namesOneGenericTemplate(const std::string &name) {
        std::vector<const gct::Node *> local;
        const RowView row = rowForName(name, local);
        if (local.size() == 1) {
            return functionHasHeadTypeParams(local.front(), &tree);
        }
        return local.empty() && row.declarations.size() == 1 &&
               row.declarations.front() != nullptr &&
               row.declarations.front()->templateDecl != nullptr;
    }

    /// The template names a list of generic function values holds, in order: the elements an
    /// array literal of template names computes (`[id, keep]`, `let named: Id[] = [id, keep,
    /// id]`, `[plus, minus]`, `[int_add_zero]`), or a name bound to one of them. False when the
    /// container is not a literal of template names (a run-time value, a computed element).
    bool genericFunctionContainerTemplates(
        const gct::node_ptr_t &base, std::vector<std::string> &templates) {
        gct::node_ptr_t list = base;
        if (const Binding *binding = list != nullptr && list->type() == gct::NodeKind::DREF
                                         ? lookupValueBinding(list->name())
                                         : nullptr;
            binding != nullptr) {
            list = boundInitializer(*binding);
        }
        while (list != nullptr) {
            if (list->type() == gct::NodeKind::CAST && castIsIdentity(list)) {
                list = list->size() > 0 ? list->at(0) : nullptr;
                continue;
            }
            if (list->type() == gct::NodeKind::EXEC && list->operands() && list->size() > 0) {
                list = list->back();
                continue;
            }
            break;
        }
        if (list == nullptr || list->type() != gct::NodeKind::DATA || list->data() == nullptr) {
            return false;
        }
        const auto composed =
            std::dynamic_pointer_cast<camel::core::data::CompositeData>(list->data());
        if (composed == nullptr) {
            return false;
        }
        for (const std::string &ref : composed->refs()) {
            if (!namesOneGenericTemplate(ref)) {
                return false;
            }
        }
        templates = composed->refs();
        return !templates.empty();
    }

    /// The constant position a container read writes (`passes[0]`, `passes[i]` in a static
    /// round): an integer literal, or a name whose binding the walk knows a compile-time value
    /// for (an `indices` round's position, a constant `let`). Null for any other index.
    std::optional<int64_t> constantIndexValue(const gct::node_ptr_t &index) const {
        gct::node_ptr_t value = index;
        while (value != nullptr && value->type() == gct::NodeKind::CAST && castIsIdentity(value)) {
            value = value->size() > 0 ? value->at(0) : nullptr;
        }
        if (value == nullptr) {
            return std::nullopt;
        }
        camel::core::data::data_ptr_t data;
        if (value->type() == gct::NodeKind::DATA && value->data() != nullptr) {
            data = value->data();
        } else if (value->type() == gct::NodeKind::DREF) {
            const Binding *binding = lookupValueBinding(value->name());
            if (binding != nullptr && binding->constant.has_value() && binding->constant->known) {
                data = binding->constant->value;
            }
        }
        if (data == nullptr) {
            return std::nullopt;
        }
        if (const auto longValue = std::dynamic_pointer_cast<camel::core::data::LongData>(data)) {
            return longValue->data();
        }
        if (const auto intValue = std::dynamic_pointer_cast<camel::core::data::IntData>(data)) {
            return static_cast<int64_t>(intValue->data());
        }
        return std::nullopt;
    }

    /// A call of a template taken from a container of generic function values at a constant
    /// index (`passes[0](7)`, `passes[i](i)` in a static round, `ops[1](10)`, `named[2](9)`):
    /// the index selects the template, and the call states the same selection and instance a
    /// call of that template's own name would state. The graph builder reads the choice from the
    /// record (`Builder::genericFunctionFromContainer` names the element, the call record names
    /// the template and the instance its arguments bind).
    ///
    /// Returns whether the call is a container call of a template; the record is written then,
    /// with the resolution the call states (a rejected one too, as an ordinary call writes it).
    bool recordGenericContainerCall(
        const gct::node_ptr_t &node, const gct::node_ptr_t &target, const Place &place) {
        if (target == nullptr || target->type() != gct::NodeKind::LINK || target->size() != 3) {
            return false;
        }
        const gct::node_ptr_t &operatorNode = target->at(0);
        if (operatorNode == nullptr || operatorNode->type() != gct::NodeKind::DREF ||
            !camel::core::isSubscriptOperatorGroup(operatorNode->name())) {
            return false;
        }
        std::vector<std::string> templates;
        if (!genericFunctionContainerTemplates(target->at(1), templates)) {
            return false;
        }
        const std::optional<int64_t> position = constantIndexValue(target->at(2));
        if (!position.has_value() || *position < 0 ||
            static_cast<size_t>(*position) >= templates.size()) {
            return false;
        }
        const std::string &templateName = templates[static_cast<size_t>(*position)];
        UseSite site;
        site.kind       = UseSiteKind::Call;
        site.node       = node;
        site.callee     = target;
        site.name       = templateName;
        site.tree       = &tree;
        site.row        = rowForName(templateName, site.localCandidates);
        site.expected   = place.expected;
        site.expectedAt = node;
        site.whenOwner  = conditionOwner_;
        const std::vector<std::optional<std::string>> *names = tree.argumentNamesOf(node);
        for (size_t i = 1; i < node->size(); ++i) {
            std::optional<std::string> written;
            if (names != nullptr && i - 1 < names->size()) {
                written = (*names)[i - 1];
            }
            appendArgumentViews(site.normArgs, node->at(i), written);
        }
        Resolution resolution = resolveSite(site);
        if (resolution.resultType == nullptr && resolution.status == Resolution::Status::Selected) {
            if (completeDeferredLambdaArguments(node, nullptr, site, resolution)) {
                resolution = resolveSite(site);
            }
        }
        recordResolution(node, site, resolution);
        recordArgumentPositions(node, nullptr, site, resolution);
        requestInstanceAtUse(site, resolution);
        return true;
    }

    /// The function a function-typed local value carries, read from the binding the callee name
    /// reads (`let f = ...`, a function parameter, a with parameter whose type is concrete). The
    /// resolver makes it the site's one candidate and fits the call's arguments against it; the
    /// record names the call as through-value, not as a declaration under the written name. A
    /// with parameter bound to an overload group has the group's empty placeholder type `()`
    /// instead of one function type; its call chooses among the group's declarations and records
    /// the selected signature the same way. The group is the module's declarations or the local
    /// nodes of the body that wrote it, whichever the identity text names.
    void fillLocalValueCallee(UseSite &site, const std::string &name, bool concreteOnly) const {
        if (!site.localCandidates.empty() || !site.row.held) {
            return;
        }
        const Binding *binding = localValueBinding(name);
        if (binding == nullptr || binding->type == nullptr) {
            return;
        }
        if (site.kind == UseSiteKind::Call && binding->type->code() == TypeCode::Tuple &&
            tt::as_ptr<TupleType>(binding->type)->size() == 0) {
            const camel::core::type::Type *identity = camel::core::type::findTypeBinding(
                typeBindings_,
                camel::compile::passedTemplateBindingName(name));
            if (identity != nullptr && generics != nullptr) {
                if (const auto group = generics->callableGroups.find(identity->toString());
                    group != generics->callableGroups.end()) {
                    site.localValueDeclarations = group->second;
                    return;
                }
                if (const auto local = generics->callableLocalGroups.find(identity->toString());
                    local != generics->callableLocalGroups.end()) {
                    site.localCandidates = local->second;
                    return;
                }
            }
        }
        if (binding->type->code() != TypeCode::Function ||
            (concreteOnly && !isConcrete(binding->type))) {
            return;
        }
        const gct::Node *declaration = static_cast<const gct::Node *>(binding->record.declaration);
        if (binding->record.kind == BindingRef::Kind::Parameter && declaration != nullptr &&
            declaration->type() == gct::NodeKind::FUNC && declaration->at(0) != nullptr) {
            // A parameter has no node of its own in the graph tree: its declaration is the
            // function's signature node, never the enclosing function.
            declaration = declaration->at(0);
        }
        site.localValueDeclaration = declaration;
        site.localValueSignature   = tt::as_ptr<FunctionType>(binding->type);
    }

    void walkLink(const gct::node_ptr_t &node, const Place &place) {
        if (place.expected != nullptr) {
            recordExpected(node, place.expected);
            giveBlockPositionType(node, place.expected);
        }
        if (node->size() > 1 && node->at(0) != nullptr &&
            node->at(0)->type() == gct::NodeKind::DREF) {
            if (const auto variant = enumVariantOfName(names, module, node->at(0)->name());
                variant.has_value()) {
                if (variant->variant->shape != VariantShape::Unit) {
                    walkEnumConstruction(node, place, *variant);
                }
                return;
            }
        }
        // A lambda written after `->` that leaves its parameter's type out takes it from the
        // receiver (design principles 7.1, 7.9): the position of its parameter is the value the
        // pipe hands it. Its walk waits until the arguments are walked, whose types the position
        // is built from; it is walked below with the other children.
        const bool pipeLambdaCallee = node->size() > 0 && node->at(0) != nullptr &&
                                      node->at(0)->type() == gct::NodeKind::FUNC &&
                                      node->at(0)->name().empty() &&
                                      !node->at(0)->decoratedBlock() && tree.isPipe(node);
        // A block argument takes its type from the parameter declaration that fills it, before
        // the call chooses its declaration (giveBlockPositionType).
        const std::vector<Type *> blockPositions = blockArgumentPositions(node);
        for (size_t i = 0; i < node->size(); ++i) {
            if (i == 0 && pipeLambdaCallee) {
                continue;
            }
            const bool childBody =
                node->at(i)->type() != gct::NodeKind::EXEC && place.atFunctionBody;
            const bool calleeWith = i == 0 && node->at(i)->type() == gct::NodeKind::WITH;
            Type *expected        = i < blockPositions.size() ? blockPositions[i] : nullptr;
            const bool outerCallee = placementCallee_;
            placementCallee_       = i == 0;
            walk(
                node->at(i),
                Place{expected, childBody, place.declaredExit, false, calleeWith, i > 0});
            placementCallee_ = outerCallee;
        }
        if (pipeLambdaCallee) {
            // The position of the pipe lambda's parameters: the arguments the pipe hands the
            // call, one each, in the order the call takes them, with a tagged receiver giving
            // the value it carries (the lambda's parameter holds the payload, not the tag).
            camel::core::type::FunctionTypeFactory parameters;
            parameters.setHasCompileInfo(false);
            bool ready = true;
            for (size_t i = 1; i < node->size(); ++i) {
                // The receiver's own record can be empty where the call it stands for was read in
                // an overlay (a condition-guarded generic call inside an instance); the checker's
                // own read of the expression has its type, the same way a name read has it.
                Type *argumentType = node->at(i) != nullptr ? valueTypeOf(node->at(i)) : nullptr;
                if (argumentType == nullptr) {
                    ready = false;
                    break;
                }
                if (i == 1) {
                    if (const auto *tagged = camel::core::type::asTagged(argumentType)) {
                        argumentType = tagged->payloadType();
                    }
                }
                parameters.addNormArg("", argumentType, false);
            }
            walkFunction(node->at(0), ready ? parameters.buildOpen() : nullptr, false);
        }
        if (node->size() == 0) {
            return;
        }
        gct::node_ptr_t callee          = node->at(0);
        const gct::node_ptr_t *withNode = nullptr;
        gct::node_ptr_t target          = callee;
        if (target != nullptr && target->type() == gct::NodeKind::WITH) {
            withNode = &callee;
            target   = target->size() > 0 ? target->at(0) : nullptr;
        }
        const gct::node_ptr_t *tapp = nullptr;
        if (target != nullptr && target->type() == gct::NodeKind::TAPP) {
            tapp = &target;
        }
        const gct::node_ptr_t named = tapp != nullptr ? (*tapp)->at(0) : target;
        if (named == nullptr || named->type() != gct::NodeKind::DREF) {
            // A call through a computed function value (`vjp(step)(b)`): no declaration is named,
            // so the signature the callee was typed under is what states the result.
            if (target != nullptr && node->size() > 0) {
                if (recordGenericContainerCall(node, target, place)) {
                    return;
                }
                Type *result =
                    functionValueCallResult(target, node->size() - 1, nullptr, withNode != nullptr);
                if (result != nullptr) {
                    recordType(node, result);
                }
                if (node->size() > 1 && !pipeLambdaCallee) {
                    // The argument lambdas such a call gives a position to take it from the
                    // value's function type, the same way a call through a local value does.
                    UseSite valueSite;
                    valueSite.kind   = UseSiteKind::Call;
                    valueSite.node   = node;
                    valueSite.callee = target;
                    valueSite.tree   = &tree;
                    Resolution valueResolution;
                    completeDeferredLambdaArguments(node, withNode, valueSite, valueResolution);
                    // The positions the callee's function type states for these arguments: a
                    // literal argument's function-typed slots are read at its parameter's type
                    // and a declaration name at a function-typed position keeps its fit's fill
                    // or refusal, as a call written with a name records them.
                    Resolution positionResolution;
                    positionResolution.status = Resolution::Status::Undecided;
                    recordArgumentPositions(node, withNode, valueSite, positionResolution);
                }
            }
            return;
        }
        const std::string &name = named->name();
        if (name == camel::core::kCompositionCall) {
            // `a..b` is the interval value (design principles 6.2, 7.4): its type is the library's
            // named `Range`, never an array or a fabricated integer range. The bounds were walked
            // above; the node's type is the only place the rounds are read from.
            if (Type *range = preludeRangeType(); range != nullptr) {
                recordType(node, range);
                publishType(node, range);
            }
            return;
        }
        if (name.empty() || name.starts_with(camel::core::kBuiltinPrefix) ||
            tree.typeArgsOf(named) != nullptr) {
            return;
        }
        const bool operatorCallee = isOperatorUse(named);
        const bool predicate      = conditionOwner_ != nullptr;
        // A call written as an operator (its symbol, its subscript, a compound write) is the
        // Operator use site. A call that writes by name a name an operator group is reached
        // through (`debug::print`, `slice`, `len`, `f32`, a module's own native group) is an
        // ordinary call of that name: its kind is Call so the name layers decide it (design
        // principles 14.2: the module's own declaration wins over the prelude's), while
        // `operatorSite` still gathers the group's rules for the fit.
        const bool operatorWritten =
            tree.operRefOf(named).has_value() || camel::core::isOverloadableOperatorGroup(name) ||
            camel::core::isInequalityOperatorGroup(name) || name == "__slice__";
        // A `when` condition's operator call is the operator path's; a type test written with its
        // types (`is_plain::<T>()`) is a predicate site; a call of an ordinary function is the
        // call it names and is resolved like any other, so the record the shared evaluator reads
        // in the condition is the one this walk publishes (the condition's own answer stays the
        // builder's until the condition's records are republished for a candidate).
        UseSite site;
        site.kind        = operatorWritten ? UseSiteKind::Operator
                                           : (predicate && tapp != nullptr ? UseSiteKind::Predicate
                                                                           : UseSiteKind::Call);
        site.node        = node;
        site.callee      = target;
        site.operatorRef = tree.operRefOf(named);
        site.name        = name;
        site.tree       = &tree;
        site.row        = rowForName(name, site.localCandidates);
        site.expected   = place.expected;
        site.expectedAt = node;
        site.whenOwner  = conditionOwner_;
        if (!operatorCallee) {
            // A call through a `let` bound to an overloaded name (`let f = lib::bump; f(4)`):
            // the call chooses from the bound name's functions, as a call written with that
            // name does; its row is the one that name starts from.
            if (const std::string bound = boundCalleeName(name); !bound.empty()) {
                site.boundName = bound;
                site.row       = rowForName(bound, site.localCandidates);
            }
            fillLocalValueCallee(site, name, true);
        }
        if (operatorCallee) {
            site.operatorSite  = true;
            site.subscriptRead = camel::core::isSubscriptOperatorGroup(name);
        }
        if (tapp != nullptr) {
            fillExplicitTypes(*tapp, site.explicitTypes);
        }
        if (withNode != nullptr) {
            const std::vector<std::optional<std::string>> *withNames =
                tree.argumentNamesOf(*withNode);
            for (size_t i = 1; i < (*withNode)->size(); ++i) {
                std::optional<std::string> written;
                if (withNames != nullptr && i - 1 < withNames->size()) {
                    written = (*withNames)[i - 1];
                }
                appendArgumentViews(site.withArgs, (*withNode)->at(i), written);
            }
        }
        const std::vector<std::optional<std::string>> *names = tree.argumentNamesOf(node);
        for (size_t i = 1; i < node->size(); ++i) {
            std::optional<std::string> written;
            if (names != nullptr && i - 1 < names->size()) {
                written = (*names)[i - 1];
            }
            appendArgumentViews(site.normArgs, node->at(i), written);
        }
        Resolution resolution = resolveSite(site);
        if (site.kind == UseSiteKind::Call && resolution.status != Resolution::Status::Selected &&
            completeDeferredValueArguments(node, withNode, site, resolution)) {
            // A name argument the callee's one signature states a function type for is named
            // now; the call is resolved again with it named.
            resolution = resolveSite(site);
        }
        if (site.kind == UseSiteKind::Call && resolution.status == Resolution::Status::Selected &&
            (resolution.pending || resolution.resultType == nullptr)) {
            // A selected call whose result still names a type variable may be waiting on a
            // lambda's exit (`map<func (x) ...>`): finish the lambda against the parameter types
            // the call fixed and let the fit see that exit before the result is recorded.
            if (completeDeferredLambdaArguments(node, withNode, site, resolution)) {
                resolution = resolveSite(site);
            }
        }
        if (resolution.resultType == nullptr && site.kind == UseSiteKind::Call) {
            if (const Binding *value = lookupValueBinding(moduleLevelName(name));
                value != nullptr) {
                if (Type *result = functionValueCallResult(
                        target,
                        site.normArgs.size(),
                        value->type,
                        withNode != nullptr);
                    result != nullptr) {
                    resolution.resultType = result;
                }
            }
        }
        // A conversion written as a type variable the instance has bound to a concrete type
        // (`T(x)` in `sum::<T>`): where the written name has no declaration of its own, the
        // builder reads it as the conversion named after that type (`f32(x)` where `T = f32`;
        // design principles 7.1). Asked under that name, the conversion group's rules decide the
        // call the way they decide a written `f32(x)`, so the rule selected here is the one the
        // builder builds. A variable bound to a type with no conversion named after it, and a
        // variable an open template has not bound, keep the reading they had.
        if (site.kind == UseSiteKind::Call && !site.operatorRef.has_value() &&
            resolution.status == Resolution::Status::NoMatch && resolution.candidates.empty() &&
            lookupValueBinding(moduleLevelName(name)) == nullptr) {
            if (Type *bound = camel::core::type::findTypeBinding(typeBindings_, name);
                bound != nullptr && isConcrete(bound)) {
                if (const char *conversion = camel::core::conversionNameOf(*bound)) {
                    UseSite converted = site;
                    converted.name    = conversion;
                    converted.localCandidates.clear();
                    converted.row              = rowForName(conversion, converted.localCandidates);
                    const bool convertedCallee = isOperatorUseName(conversion, false);
                    // A conversion is written by name (`T(x)`, `f32(x)`): the same ordinary call
                    // a written `f32(0)` is, with the group's rules gathered through
                    // `operatorSite`; the kind is Call, not Operator.
                    converted.kind          = UseSiteKind::Call;
                    converted.operatorSite  = convertedCallee;
                    converted.subscriptRead = camel::core::isSubscriptOperatorGroup(conversion);
                    Resolution convertedResolution = resolveSite(converted);
                    if (convertedResolution.status != Resolution::Status::NoMatch) {
                        if (convertedResolution.status == Resolution::Status::Undecided &&
                            convertedResolution.resultType == nullptr) {
                            convertedResolution.resultType = bound;
                        }
                        site       = std::move(converted);
                        resolution = std::move(convertedResolution);
                    }
                }
            }
        }
        // A conversion through a type variable (`T(x)` in a generic body) has no declaration to
        // choose until the instance binds `T`. Leaving it as NoMatch would freeze that reading
        // into the instance, where the call is a concrete conversion the builder can answer; the
        // stage that cannot decide marks it Undecided instead.
        const bool boundTypeVariable =
            std::any_of(typeBindings_.begin(), typeBindings_.end(), [&](const auto &binding) {
                return binding.first == name;
            });
        const Type *calleeType = recordedTypeOf(named);
        const bool throughTypeVariable =
            boundTypeVariable || (calleeType != nullptr && calleeType->code() == TypeCode::TypeVar);
        if (throughTypeVariable && resolution.status == Resolution::Status::NoMatch &&
            resolution.candidates.empty()) {
            resolution.status = Resolution::Status::Undecided;
            // In an instance the variable names the type the conversion produces (`T(0)` with
            // `T = int` is an `int`); a call that takes that value as an argument reads the type
            // from here. The template keeps an open variable and no result.
            if (boundTypeVariable) {
                for (const auto &binding : typeBindings_) {
                    if (binding.first == name && binding.second != nullptr &&
                        isConcrete(binding.second)) {
                        resolution.resultType = binding.second;
                        break;
                    }
                }
            }
        }
        // A call through a value (`let p = len; p('abc')`, a parameter holding a function) has no
        // declaration under the written name to choose from: its callee is the one function the
        // binding carries. A callee binding this walk could not state as a concrete function type
        // is left undecided for the graph builder's value path; a call it did state was resolved
        // against that function and recorded as through-value, so a no-match over no candidate is
        // still the builder's to read.
        if (site.kind == UseSiteKind::Call && resolution.status == Resolution::Status::NoMatch &&
            resolution.candidates.empty() && lookupValueBinding(moduleLevelName(name)) != nullptr) {
            resolution.status = Resolution::Status::Undecided;
        }
        // A pipe's receiver that is a `T?`/`T!` is taken apart when no overload takes it as it is
        // (`Builder::visitPipeLink` / `peelPipeReceiver`): the callee sees the payload, and the
        // receiver's tag is put back over its result. A condition this stage cannot decide is not
        // a direct match; without taking the receiver apart, every link of a pipe chain would add
        // a tag and the right side of `??`/`!!` would be read at the wrong payload.
        if ((site.kind == UseSiteKind::Call || site.kind == UseSiteKind::Operator) &&
            resolution.status != Resolution::Status::Selected &&
            resolution.status != Resolution::Status::Ambiguous && tree.isPipe(node) &&
            !site.normArgs.empty()) {
            if (camel::core::type::TupleType *tagged =
                    camel::core::type::asTagged(site.normArgs[0].type);
                tagged != nullptr) {
                UseSite peeled              = site;
                peeled.normArgs[0].type     = tagged->payloadType();
                Resolution peeledResolution = resolveSite(peeled);
                if (peeledResolution.resultType != nullptr &&
                    isConcrete(peeledResolution.resultType)) {
                    Type *result = peeledResolution.resultType;
                    if (tagged->isNullable()) {
                        if (result->code() != TypeCode::Void &&
                            camel::core::type::asNullable(result) == nullptr) {
                            result = camel::core::type::TupleType::nullable(result);
                        }
                    } else if (camel::core::type::asFallible(result) == nullptr) {
                        result = camel::core::type::TupleType::fallible(result);
                    }
                    peeledResolution.resultType = result;
                    resolution                  = std::move(peeledResolution);
                }
            }
        }
        // `x == null` / `x != null` (an equality or inequality group written with two operands,
        // one of them the `null` literal) is the tag test of the value, not a comparison of two
        // values (design principles 3.8): the record names that test, and whether the written
        // operator negates it. `null == null` and a subject type that takes no value are not a
        // test of anything and keep the reading they had.
        if (site.kind == UseSiteKind::Operator && tapp == nullptr && withNode == nullptr &&
            site.withArgs.empty() && site.normArgs.size() == 2 && node->size() == 3 &&
            (camel::core::isEqualityOperatorGroup(name) ||
             camel::core::isInequalityOperatorGroup(name))) {
            const bool nullFirst  = isNullLiteral(node->at(1));
            const bool nullSecond = isNullLiteral(node->at(2));
            if (nullFirst != nullSecond) {
                Type *subjectType = site.normArgs[nullFirst ? 1 : 0].type;
                if (!takesNoValue(subjectType)) {
                    recordNullTest(node, camel::core::isInequalityOperatorGroup(name));
                    return;
                }
            }
        }
        recordResolution(node, site, resolution);
        if (site.kind == UseSiteKind::Call || site.kind == UseSiteKind::Operator) {
            completeDeferredLambdaArguments(node, withNode, site, resolution);
        }
        if (site.kind == UseSiteKind::Call) {
            reportVarArgWrites(site, resolution);
        }
        recordArgumentPositions(node, withNode, site, resolution);
        if (site.kind == UseSiteKind::Call || site.kind == UseSiteKind::Operator ||
            site.kind == UseSiteKind::Predicate) {
            requestInstanceAtUse(site, resolution);
        }
    }

    /// A `with` expression (`f<w>`): its callee and written with arguments keep the walk they had.
    /// As a value in a position that expects a function, `f<w>` is a partial application: the
    /// binding is recorded on the WITH node. A WITH that is a call's callee is that call's binding
    /// and must not be recorded a second time as a value (`Place::withCallee`).
    void walkWith(const gct::node_ptr_t &node, const Place &place) {
        if (place.expected != nullptr) {
            recordExpected(node, place.expected);
        }
        for (size_t i = 0; i < node->size(); ++i) {
            const gct::node_ptr_t &child = node->at(i);
            const bool childBody = child->type() != gct::NodeKind::EXEC && place.atFunctionBody;
            const bool outerCallee       = placementCallee_;
            placementCallee_             = i == 0;
            walk(child, Place{nullptr, childBody, place.declaredExit, false, false, i > 0, i > 0});
            placementCallee_ = outerCallee;
        }
        if (place.withCallee) {
            return;
        }
        gct::node_ptr_t target = node->size() > 0 ? node->at(0) : nullptr;
        if (target == nullptr || target->type() == gct::NodeKind::WITH) {
            return;
        }
        const gct::node_ptr_t *tapp = nullptr;
        if (target->type() == gct::NodeKind::TAPP) {
            tapp = &target;
        }
        const gct::node_ptr_t named = tapp != nullptr ? (*tapp)->at(0) : target;
        if (named == nullptr || named->type() != gct::NodeKind::DREF) {
            return;
        }
        const std::string &name = named->name();
        if (name.empty() || name.starts_with(camel::core::kBuiltinPrefix) ||
            tree.typeArgsOf(named) != nullptr) {
            return;
        }
        UseSite site;
        site.kind         = UseSiteKind::Value;
        site.node         = node;
        site.callee       = target;
        site.name         = name;
        site.tree         = &tree;
        site.row          = rowForName(name, site.localCandidates);
        site.expected     = place.expected;
        site.expectedAt   = node;
        site.whenOwner    = conditionOwner_;
        site.operatorSite = isOperatorUse(named);
        fillLocalValueCallee(site, name, false);
        if (tapp != nullptr) {
            fillExplicitTypes(*tapp, site.explicitTypes);
        }
        const std::vector<std::optional<std::string>> *withNames = tree.argumentNamesOf(node);
        for (size_t i = 1; i < node->size(); ++i) {
            std::optional<std::string> written;
            if (withNames != nullptr && i - 1 < withNames->size()) {
                written = (*withNames)[i - 1];
            }
            appendArgumentViews(site.withArgs, node->at(i), written);
        }
        const Resolution resolution = resolveSite(site);
        recordResolution(node, site, resolution);
        recordArgumentPositions(nullptr, &node, site, resolution);
        requestInstanceAtUse(site, resolution);
        // A `with` application read as a value (`let g = f<w>`, an element of a container of
        // generic function values) is the template's value: the resolution leaves the partial
        // application's result unstated (a template's own type is a later stage's, so one
        // candidate stays undecided), so the record states the type the graph builder gives the
        // same value (`Builder::genericFunctionTypeOf`), the bound `with` parameters dropped.
        if (resolution.resultType == nullptr && recordedTypeOf(node) == nullptr) {
            const Candidate *templateCandidate = resolution.selectedCandidate();
            if (templateCandidate == nullptr &&
                resolution.status == Resolution::Status::Undecided &&
                resolution.candidates.size() == 1 &&
                resolution.candidates.front().genericTemplate) {
                templateCandidate = &resolution.candidates.front();
            }
            if (templateCandidate != nullptr && templateCandidate->templateDecl != nullptr) {
                // A named template binding inside a call's argument list is specialized at the
                // parameter's position: the call first chooses its declaration with the argument
                // left open (the position states its types), then the position is recorded on the
                // WITH (`recordArgumentPositions`). Stating the template type here would make
                // that position compare a template value with the parameter and refuse it.
                const bool namedBinding =
                    std::any_of(site.withArgs.begin(), site.withArgs.end(), [](const ArgView &arg) {
                        return arg.name.has_value();
                    });
                const bool argumentPosition = place.callArgument || place.withArgument;
                const bool hasTypeParameters =
                    containsTypeVar(templateCandidate->templateDecl->funcType);
                if (namedBinding && argumentPosition && hasTypeParameters) {
                    return;
                }
                if (Type *valueType = genericFunctionValueTypeOf(
                        templateCandidate->templateDecl,
                        site.withArgs.size());
                    valueType != nullptr) {
                    recordType(node, valueType);
                }
            }
        }
    }

    /// An explicit type application (`Builder::visitTypeApplication`): its callee and type
    /// children keep the walk they had, then the application is resolved as a template use.
    void walkTApp(const gct::node_ptr_t &node, const Place &place) {
        if (place.expected != nullptr) {
            recordExpected(node, place.expected);
        }
        for (size_t i = 0; i < node->size(); ++i) {
            const bool childBody =
                node->at(i)->type() != gct::NodeKind::EXEC && place.atFunctionBody;
            const bool outerCallee = placementCallee_;
            placementCallee_       = i == 0;
            walk(node->at(i), Place{nullptr, childBody, place.declaredExit, false});
            placementCallee_ = outerCallee;
        }
        if (node->size() == 0) {
            return;
        }
        gct::node_ptr_t named = node->at(0);
        while (named != nullptr && named->type() == gct::NodeKind::TAPP && named->size() > 0) {
            named = named->at(0);
        }
        if (named == nullptr || named->type() != gct::NodeKind::DREF) {
            return;
        }
        const std::string &name = named->name();
        if (name.empty() || name.starts_with(camel::core::kBuiltinPrefix) ||
            tree.typeArgsOf(named) != nullptr) {
            return;
        }
        if (isOperatorUse(named)) {
            UseSite site;
            site.kind          = UseSiteKind::Operator;
            site.node          = node;
            site.callee        = node->at(0);
            site.name          = name;
            site.tree          = &tree;
            site.row           = rowForName(name, site.localCandidates);
            site.expected      = place.expected;
            site.expectedAt    = node;
            site.whenOwner     = conditionOwner_;
            site.operatorSite  = true;
            site.subscriptRead = camel::core::isSubscriptOperatorGroup(name);
            fillExplicitTypes(node, site.explicitTypes);
            const Resolution resolution = resolveSite(site);
            recordResolution(node, site, resolution);
            requestInstanceAtUse(site, resolution);
            return;
        }
        UseSite site;
        site.kind       = UseSiteKind::ExplicitTypeApplication;
        site.node       = node;
        site.callee     = node->at(0);
        site.name       = name;
        site.tree       = &tree;
        site.row        = rowForName(name, site.localCandidates);
        site.expected   = place.expected;
        site.expectedAt = node;
        site.whenOwner  = conditionOwner_;
        fillExplicitTypes(node, site.explicitTypes);
        const Resolution resolution = resolveSite(site);
        recordResolution(node, site, resolution);
        requestInstanceAtUse(site, resolution);
    }

    /// `Shape::Circle(x)` / `Shape::Rect{...}`: walk each field in the field's type, infer a
    /// generic instance from the fields and the position, and record the construction's type.
    /// No selected declaration is written: construction is not an overload choice.
    void walkEnumConstruction(
        const gct::node_ptr_t &node, const Place &place, const EnumVariantInfo &info) {
        const EnumDecl *decl       = info.type->decl();
        const EnumVariant &variant = *info.variant;
        EnumType *expected         = camel::core::type::asEnumType(place.expected);
        if (expected != nullptr &&
            (expected->decl() != decl || !expected->complete() || expected->pending())) {
            expected = nullptr;
        }
        const std::vector<Type *> &writtenFields = enumFieldTypes(info, expected);
        std::vector<Type *> actualFields;
        if (variant.shape == VariantShape::Struct) {
            if (node->size() > 1) {
                const gct::node_ptr_t &literal = node->at(1);
                walk(literal, Place{nullptr, place.atFunctionBody, place.declaredExit, false});
                Type *literalType = recordedTypeOf(literal);
                if (literalType != nullptr && literalType->code() == TypeCode::Struct) {
                    const auto *record = tt::as_ptr<StructType>(literalType);
                    for (const std::string &fieldName : variant.fieldNames) {
                        const auto position = record->findField(fieldName);
                        actualFields.push_back(
                            position.has_value() ? record->typeAt(*position) : nullptr);
                    }
                }
            }
        } else {
            for (size_t i = 1; i < node->size(); ++i) {
                Type *wanted = i - 1 < writtenFields.size() && isConcrete(writtenFields[i - 1])
                                   ? writtenFields[i - 1]
                                   : nullptr;
                const gct::node_ptr_t &argument = node->at(i);
                walk(argument, Place{wanted, place.atFunctionBody, place.declaredExit, false});
                actualFields.push_back(recordedTypeOf(argument));
            }
        }
        EnumType *instance = nullptr;
        if (!decl->generic()) {
            instance = info.type;
        } else {
            camel::core::type::type_bindings_t bindings;
            for (size_t i = 0; i < variant.fieldTypes.size() && i < actualFields.size(); ++i) {
                if (variant.fieldTypes[i] != nullptr && actualFields[i] != nullptr) {
                    camel::core::type::unifyTypeVars(
                        variant.fieldTypes[i],
                        actualFields[i],
                        bindings);
                }
            }
            std::vector<Type *> arguments;
            bool complete = true;
            for (const std::string &parameter : decl->params()) {
                Type *bound = camel::core::type::findTypeBinding(bindings, parameter);
                if (bound == nullptr && expected != nullptr) {
                    const size_t index = static_cast<size_t>(&parameter - decl->params().data());
                    bound              = expected->params()[index];
                }
                if (!isConcrete(bound)) {
                    complete = false;
                    break;
                }
                arguments.push_back(bound);
            }
            if (complete) {
                instance = EnumType::get(const_cast<EnumDecl *>(decl), arguments);
            }
        }
        if (instance != nullptr && isConcrete(instance)) {
            recordType(node, instance);
        } else if (decl->generic()) {
            recordPending(node, true);
        }
    }

    /// The entries of a body formal as a diagnostic names them (`'s', 'k'`, or `none`).
    static std::string bodyEntriesText(const std::vector<std::string> &entries) {
        if (entries.empty()) {
            return "none";
        }
        std::string text;
        for (size_t i = 0; i < entries.size(); ++i) {
            if (i != 0) {
                text += ", ";
            }
            text += "'" + entries[i] + "'";
        }
        return text;
    }

    /// Whether a name a placement's entry reads is bound where the placement stands: a value of
    /// the scopes around it, a local function or template, or a name the module's rows answer
    /// (its own values, functions and generics, its imports, the prelude).
    bool placementEntryBound(const std::string &name) const {
        std::vector<const gct::Node *> local;
        return rowForName(name, local).held;
    }

    /// The type the entry at `index` takes: the formal's function type states its entries in the
    /// order the declaration wrote them. A body variable whose type this stage does not state (an
    /// arm's, read by the region matcher the compiler does not have) gives its entries no
    /// position.
    static Type *entryTypeOf(const camel::core::type::FunctionType *formalType, size_t index) {
        if (formalType == nullptr || index >= formalType->normTypesCount()) {
            return nullptr;
        }
        return formalType->normTypeAt(index);
    }

    /// The call a placement's name stands for when the checker built it on the written node
    /// earlier (`cloneInto` copies it with the name): the same placement read again where the
    /// copy stands. The callee is the function value; the arguments are the entries in order, a
    /// `where` value or the bound name's reference, and an entry the formal declares with neither
    /// was reported where the placement was written and has no value to read. The diagnostics
    /// this walk would state again are the ones the diagnostics hold once.
    bool walkBuiltPlacement(
        const gct::node_ptr_t &node, const gct::node_ptr_t &call, const Binding &formal,
        const std::vector<gct::Tree::WhereBinding> *written, const Place &place) {
        if (place.expected != nullptr) {
            recordExpected(node, place.expected);
        }
        const std::vector<std::string> &entries = formal.entries;
        const auto *formalType                  = camel::core::type::asFunctionType(formal.type);
        const bool outerCallee                  = placementCallee_;
        placementCallee_                        = true;
        if (call->size() > 0) {
            walk(call->at(0), Place{});
        }
        placementCallee_ = outerCallee;
        for (size_t i = 0; i < entries.size() && i + 1 < call->size(); ++i) {
            bool given = false;
            if (written != nullptr) {
                for (const gct::Tree::WhereBinding &binding : *written) {
                    if (binding.entry == entries[i]) {
                        given = true;
                        break;
                    }
                }
            }
            if (!given && !placementEntryBound(entries[i])) {
                continue;
            }
            walk(call->at(i + 1), Place{entryTypeOf(formalType, i)});
        }
        Type *result =
            formalType != nullptr && formalType->hasExitType() ? formalType->exitType() : nullptr;
        recordType(call, result);
        recordType(node, result);
        return true;
    }

    /// A placement of a body variable (`e`, or `e where s = first, k = 2 * j`): the name stands
    /// for the function value the body formal declares where the formal is in scope and placed
    /// here, and the name reads the binding that shadows it otherwise. The parser wrote only what
    /// the program wrote: the name, the entries its `where` lists with their origins, and the
    /// values as the name's children. The checker decides here what the name is and fills the
    /// call in: each entry, in the order the formal declares them, takes the value the `where`
    /// gives it or the binding of the entry's name where the placement stands. What the
    /// declaration leaves open is reported here: a `where` after a name that is no placed body
    /// variable, an entry the formal does not declare, an entry given twice, an entry with no
    /// value. Returns whether the name was a placement; false leaves the walk to the ordinary
    /// read of the name.
    bool walkPlacement(const gct::node_ptr_t &node, const Place &place) {
        const std::vector<gct::Tree::WhereBinding> *written = tree.whereBindingsOf(node);
        const bool hasWhere            = written != nullptr && !written->empty();
        const std::string &writtenName = node->name();
        if (placementCallee_ && !hasWhere) {
            // The callee of a call is the function value the body variable is, not a placement
            // of it.
            return false;
        }
        const ValueName name = resolveValueName(writtenName);
        const bool placed =
            placementAllowed_ && name.binding != nullptr && name.binding->bodyFormal;
        if (!placed) {
            if (!hasWhere) {
                return false;
            }
            captureSink()
                .of(SemanticDiag::WhereBaseNotBodyVariable)
                .atOrigin(node->origin())
                .commit(writtenName);
            return true;
        }
        if (const gct::node_ptr_t built = tree.placementCallOf(node); built != nullptr) {
            return walkBuiltPlacement(node, built, *name.binding, written, place);
        }
        const Binding &formal                   = *name.binding;
        const std::vector<std::string> &entries = formal.entries;
        const auto *formalType                  = camel::core::type::asFunctionType(formal.type);
        if (place.expected != nullptr) {
            recordExpected(node, place.expected);
        }
        // The values the `where` writes are the name's children in the order it writes them. A
        // binding naming an entry the formal does not declare, or giving an entry a second value,
        // is refused at its binding and its value is no argument of the placement: it stays where
        // it was written and is read as little as the parser's refusal read it.
        const size_t valueCount = node->size();
        std::vector<gct::node_ptr_t> values;
        values.reserve(valueCount);
        for (size_t i = 0; i < valueCount; ++i) {
            values.push_back(node->at(i));
        }
        std::vector<gct::node_ptr_t> argOf(entries.size(), nullptr);
        std::vector<bool> given(entries.size(), false);
        for (size_t i = 0; hasWhere && i < written->size() && i < values.size(); ++i) {
            const gct::Tree::WhereBinding &binding = (*written)[i];
            const camel::source::origin_id_t at =
                binding.at != camel::source::kInvalidOriginId ? binding.at : node->origin();
            const auto found = std::find(entries.begin(), entries.end(), binding.entry);
            if (found == entries.end()) {
                captureSink()
                    .of(SemanticDiag::WhereEntryNotDeclared)
                    .atOrigin(at)
                    .commit(writtenName, binding.entry, bodyEntriesText(entries));
                continue;
            }
            const size_t index = static_cast<size_t>(found - entries.begin());
            if (given[index]) {
                captureSink()
                    .of(SemanticDiag::WhereEntryRepeated)
                    .atOrigin(at)
                    .commit(writtenName, binding.entry);
                continue;
            }
            given[index] = true;
            argOf[index] = values[i];
        }
        // The call the placement stands for: the function value the name means, with the entries
        // in the order the formal declares them. A `where` value is the argument its entry takes;
        // an entry with no `where` takes the binding of its name where the placement stands, when
        // there is one. The values no entry took stay the name's children.
        tree.releaseChildren(*node);
        gct::node_ptr_t callee = tree.makeDRef(writtenName);
        callee->setOrigin(node->origin());
        std::vector<gct::node_ptr_t> args;
        args.reserve(entries.size());
        for (size_t i = 0; i < entries.size(); ++i) {
            if (given[i]) {
                args.push_back(argOf[i]);
                continue;
            }
            gct::node_ptr_t ref = tree.makeDRef(entries[i]);
            ref->setOrigin(node->origin());
            args.push_back(ref);
            if (!placementEntryBound(entries[i])) {
                captureSink()
                    .of(SemanticDiag::BodyEntryNotBound)
                    .atOrigin(node->origin())
                    .commit(writtenName, entries[i]);
            }
        }
        gct::node_ptr_t call = tree.makeLink(entries.size() + 1);
        call->setOrigin(node->origin());
        *call << callee;
        for (const gct::node_ptr_t &arg : args) {
            *call << arg;
        }
        for (size_t i = 0; i < values.size(); ++i) {
            bool taken = false;
            for (size_t e = 0; e < entries.size(); ++e) {
                if (given[e] && argOf[e] == values[i]) {
                    taken = true;
                    break;
                }
            }
            if (!taken) {
                *node << values[i];
            }
        }
        tree.setPlacementCall(node, call);
        const bool outerCallee = placementCallee_;
        placementCallee_       = true;
        walk(callee, Place{});
        placementCallee_ = outerCallee;
        for (size_t i = 0; i < entries.size(); ++i) {
            if (given[i] && argOf[i] != nullptr) {
                walk(
                    argOf[i],
                    Place{
                        entryTypeOf(formalType, i),
                        place.atFunctionBody,
                        place.declaredExit,
                        false,
                        false,
                        true,
                        false});
            } else if (!given[i] && placementEntryBound(entries[i])) {
                walk(
                    args[i],
                    Place{
                        entryTypeOf(formalType, i),
                        place.atFunctionBody,
                        place.declaredExit,
                        false,
                        false,
                        true,
                        false});
            }
        }
        Type *result =
            formalType != nullptr && formalType->hasExitType() ? formalType->exitType() : nullptr;
        recordType(call, result);
        recordType(node, result);
        return true;
    }

    void walkDRef(const gct::node_ptr_t &node, const Place &place) {
        if (walkPlacement(node, place)) {
            return;
        }
        if (place.expected != nullptr) {
            recordExpected(node, place.expected);
        }
        for (size_t i = 0; i < node->size(); ++i) {
            walkDefaultChild(node->at(i), place);
        }
        const std::string &written = node->name();
        if (const auto variant = enumVariantOfName(names, module, written); variant.has_value()) {
            if (variant->variant->shape == VariantShape::Unit) {
                const EnumDecl *decl = variant->type->decl();
                EnumType *instance   = nullptr;
                if (!decl->generic()) {
                    instance = variant->type;
                } else if (
                    EnumType *expected = camel::core::type::asEnumType(place.expected);
                    expected != nullptr && expected->decl() == decl && expected->complete() &&
                    !expected->pending()) {
                    instance = expected;
                }
                if (instance != nullptr && isConcrete(instance)) {
                    recordType(node, instance);
                } else if (decl->generic()) {
                    recordPending(node, true);
                }
            }
            return;
        }
        if (written.empty() || tree.operRefOf(node).has_value() ||
            written.starts_with(camel::core::kBuiltinPrefix) ||
            camel::core::isOverloadableOperatorGroup(written) || isOperatorName(written) ||
            tree.typeArgsOf(node) != nullptr) {
            return;
        }
        const ValueName name = resolveValueName(written);
        Type *valueType      = name.type;
        if (valueType == nullptr) {
            valueType = importedValueType(written);
        }
        if (valueType == nullptr || !typeStageStated(valueType)) {
            if (Type *own = ownFunctionValueType(written); own != nullptr) {
                valueType = own;
            } else if (Type *side = ruleSideFunctionValueType(written); side != nullptr) {
                // A side function the rule maker refers to: its type is the declaration's written
                // function type before the side's own body has been walked.
                valueType = side;
            } else if (
                Type *named = bareNameValueType(written, !place.withArgument); named != nullptr) {
                // A generic function's template (`let f = id`, an element of `[id, keep]`) or a
                // rule binding's value (`[int_add_zero]`): the type the same name states in a
                // composite literal (`referenceValueType`), so the name read and the literal
                // element read give one type for one name.
                valueType = named;
            }
        }
        if (valueType != nullptr && typeStageStated(valueType)) {
            recordType(node, valueType);
        }
        if (const Binding *binding = name.binding; binding != nullptr) {
            recordBinding(node, binding->record);
            if (!isConcrete(binding->type) && bindingWaitsOnResult(*binding)) {
                // The name reads a binding whose generic call has not settled its result; the
                // use waits with it, so a `typeof` of the name follows that call.
                recordPending(node, true);
            }
            if (captureNormal_) {
                const std::string &bindingName = name.preludeName;
                Type *useType                  = name.type;
                if (useType == nullptr) {
                    useType = binding->type;
                }
                camel::core::type::Type *viewType     = nullptr;
                camel::source::origin_id_t viewOrigin = camel::source::kInvalidOriginId;
                if (isNarrowedValue(node)) {
                    viewType   = useType;
                    viewOrigin = narrowedOriginOf(written);
                }
                if (capture_.recordUse(
                        binding->record,
                        bindingName,
                        useType,
                        captureSinkPtr(),
                        capturePublic_,
                        viewType,
                        viewOrigin)) {
                    if (markCaptured(node) && captureOnly_) {
                        std::string detail = bindingName + "@" + std::to_string(node->origin());
                        if (const auto &context = module.context(); context != nullptr) {
                            if (const auto sourceContext = context->sourceContext();
                                sourceContext != nullptr) {
                                const camel::core::error::CharRange where =
                                    sourceContext->resolveOrigin(node->origin());
                                detail += "@" + std::to_string(where.start.line + 1) + ":" +
                                          std::to_string(where.start.character + 1);
                            }
                        }
                    }
                }
            }
        }
        if (conditionOwner_ == nullptr && place.expected != nullptr) {
            UseSite site;
            site.kind                   = UseSiteKind::Value;
            site.node                   = node;
            site.callee                 = node;
            site.name                   = written;
            site.tree                   = &tree;
            site.row                    = rowForName(written, site.localCandidates);
            site.expected               = place.expected;
            site.expectedAt             = node;
            const Resolution resolution = resolveSite(site);
            recordResolution(node, site, resolution);
            requestInstanceAtUse(site, resolution);
        }
    }

    /// Whether the first value written at `expr` is a numeric literal expression the loop position
    /// `state` holds: a literal written there, or an expression of literals the graph builder folds
    /// to one. This is the builder's `Builder::literalValueOfExpr` question asked before the graph
    /// exists; an operator the program overloads is not folded, by the same predicate the builder
    /// uses, so both stages give the first value the same type.
    bool literalEntersLoopState(const gct::node_ptr_t &expr, Type *state) {
        if (expr == nullptr || state == nullptr) {
            return false;
        }
        if (gct::literalEntersPosition(expr, state)) {
            return true;
        }
        if (expr->type() != gct::NodeKind::LINK) {
            return false;
        }
        const std::optional<literal::Value> exact =
            const_eval::foldLiteralExpression(expr, [this](const std::string &group) {
                return candidates != nullptr && candidates->hasProgramOperatorOverloads(group);
            });
        return exact.has_value() && camel::compile::literal::kindEnters(*exact, state);
    }

    /// A loop (`Builder::visitLoopNode`): the first values and the sequence stand where the loop
    /// stands; the condition sees the state names, the filter and the body the state names and the
    /// element, each in a scope of its own (the builder opens one per part).
    void walkLoop(const gct::node_ptr_t &node, const Place &place) {
        const bool iterable       = camel::core::loopHasIterable(node->loopKind());
        const size_t stateCount   = node->loopStateCount();
        const size_t elementCount = iterable ? node->loopElementCount() : 0;

        // The written types of the head, then the types the position gives each state. This is
        // the builder's `loopExpected`: the loop's value is the sequence of its rounds, so one
        // state takes the sequence's element and several take the components of that element
        // tuple; a written head type wins.
        std::vector<Type *> written(stateCount, nullptr);
        for (size_t j = 0; j < stateCount; ++j) {
            if (const gct::node_ptr_t stated = node->loopStateType(j); stated != nullptr) {
                written[j] = resolveTypeOf(stated->dataType(), stated);
            }
        }
        std::vector<Type *> loopExpected(stateCount, nullptr);
        for (size_t j = 0; j < stateCount; ++j) {
            loopExpected[j] = written[j];
        }
        if (place.expected != nullptr) {
            for (size_t j = 0; j < stateCount; ++j) {
                if (loopExpected[j] != nullptr) {
                    continue;
                }
                Type *state = loops::stateExpected(place.expected, stateCount, j);
                if (state == nullptr) {
                    continue;
                }
                // A literal in the state's position takes that type; a name or a call keeps its
                // own type and is reported where the loop's value does not fit the position.
                if (stateCount == 1 || (node->loopInitial(j) != nullptr &&
                                        literalEntersLoopState(node->loopInitial(j), state))) {
                    loopExpected[j] = state;
                }
            }
        }
        // The loop's record keeps the position the loop itself stands in. The state expectations
        // `loopExpected` are the components that position gives each state; the graph builder
        // reads the position and asks the same question, so the record stays the value's position
        // and not one state's type.
        recordExpected(node, place.expected);

        // The first values and the sequence are evaluated before the head's names exist. A first
        // value stands at its state's expectation; the sequence stands in no position.
        std::vector<Type *> initialTypes(stateCount, nullptr);
        for (size_t j = 0; j < stateCount; ++j) {
            const gct::node_ptr_t initial = node->loopInitial(j);
            if (initial == nullptr) {
                continue;
            }
            if (loopExpected[j] != nullptr) {
                recordExpected(initial, loopExpected[j]);
            }
            walk(initial, Place{loopExpected[j], false, place.declaredExit, false});
            initialTypes[j] = valueTypeOf(initial);
        }
        Type *sequenceType = nullptr;
        if (const gct::node_ptr_t sequence = node->loopSequence(); sequence != nullptr) {
            walk(sequence, Place{});
            sequenceType = valueTypeOf(sequence);
        }

        // The round's element types, from the sequence's type. A tuple space gives one element per
        // sequence component; one name over that space reads the tuple of elements. A Range's
        // element is its integer position, read by the same query as an array's; a type whose own
        // `operator for` answers a stream reads its element from that answer, and its space is
        // stream shaped.
        std::vector<Type *> elements(elementCount, nullptr);
        bool iterableStream  = false;
        bool tupleSpace      = false;
        Type *spaceTupleType = nullptr;
        if (iterable && sequenceType != nullptr && isConcrete(sequenceType) &&
            sequenceType->code() == TypeCode::Tuple) {
            tupleSpace                           = true;
            spaceTupleType                       = sequenceType;
            const auto *spaceTuple               = tt::as_ptr<TupleType>(sequenceType);
            const std::vector<Type *> components = loops::tupleComponents(sequenceType);
            if (!components.empty()) {
                if (elementCount == 1) {
                    elements[0] = loops::singleOrTuple(components);
                } else {
                    for (size_t i = 0; i < elementCount && i < components.size(); ++i) {
                        elements[i] = components[i];
                    }
                }
            }
            // A head with several names over a tuple space pairs one name with one sequence: a
            // count that is not the tuple's leaves no order for the names
            // (`builder_control.cpp#Builder::visitLoopNode`). One name over the space takes the
            // whole tuple and is not an unpack.
            if (elementCount > 1) {
                recordUnpackFacts(node, elementCount != spaceTuple->size());
            }
        } else if (iterable && sequenceType != nullptr && isConcrete(sequenceType)) {
            std::optional<Type *> element = loops::sequenceElement(sequenceType);
            if (!element.has_value()) {
                if (Type *iterated = iterationResultType(sequenceType);
                    iterated != nullptr && iterated->code() == TypeCode::Stream) {
                    element        = loops::sequenceElement(iterated);
                    iterableStream = true;
                }
            }
            if (element.has_value()) {
                if (elementCount == 1) {
                    elements[0] = *element;
                } else if (
                    elementCount > 1 && *element != nullptr &&
                    (*element)->code() == TypeCode::Tuple) {
                    const auto *roundTuple = tt::as_ptr<TupleType>(*element);
                    if (roundTuple->size() == elementCount) {
                        for (size_t i = 0; i < elementCount; ++i) {
                            elements[i] = roundTuple->typeAt(i);
                        }
                    }
                }
            }
        }

        // The state types: written, else the type of a first value that has one, else the type the
        // loop's position gives the state. An empty array literal with no written type or position
        // has no state type; the builder reports it as untyped.
        std::vector<Type *> stateTypes(stateCount, nullptr);
        for (size_t j = 0; j < stateCount; ++j) {
            const Type *initialType = initialTypes[j];
            const bool untypedArray = initialType != nullptr &&
                                      initialType->code() == TypeCode::Array &&
                                      camel::core::type::isUntypedArrayType(initialType);
            if (written[j] != nullptr) {
                stateTypes[j] = written[j];
            } else if (
                loopExpected[j] != nullptr &&
                literalEntersLoopState(node->loopInitial(j), loopExpected[j])) {
                // A literal expression in the state's position takes that type; the type of a
                // folded expression is the loop position's, not the default its operands have.
                stateTypes[j] = loopExpected[j];
            } else if (
                initialType != nullptr && initialType->code() != TypeCode::Void && !untypedArray) {
                stateTypes[j] = initialTypes[j];
            } else if (loopExpected[j] != nullptr) {
                stateTypes[j] = loopExpected[j];
            } else {
                stateTypes[j] = nullptr;
            }
        }

        // The outer `var`s the body writes become carried states (design principles 3.5): the
        // builder's carried order is the order the writes appear. A write in a nested function,
        // a static loop or a comprehension's static generator is not a write this loop can hand
        // back and is skipped. The type comes from the S1 binding; no type stays empty.
        struct Carried {
            std::string name;
            Type *type              = nullptr;
            const void *declaration = nullptr;
            gct::node_ptr_t value;
            bool plainDirect = false;
        };
        const auto skipNested = [](const gct::node_ptr_t &child) {
            return child != nullptr &&
                   (child->type() == gct::NodeKind::FUNC || child->type() == gct::NodeKind::SLOOP ||
                    child->type() == gct::NodeKind::SFOR);
        };
        std::vector<Carried> carried;
        {
            std::unordered_set<std::string> skipped;
            for (size_t j = 0; j < stateCount; ++j) {
                skipped.insert(node->loopStateName(j));
            }
            for (size_t i = 0; i < elementCount; ++i) {
                skipped.insert(node->loopElementName(i));
            }
            std::unordered_set<std::string> declaredInBody;
            std::function<void(const gct::node_ptr_t &)> collectDeclarations =
                [&](const gct::node_ptr_t &child) {
                    if (child == nullptr || skipNested(child)) {
                        return;
                    }
                    if (child->type() == gct::NodeKind::NREF) {
                        declaredInBody.insert(child->name());
                    }
                    for (size_t i = 0; i < child->size(); ++i) {
                        collectDeclarations(child->at(i));
                    }
                };
            collectDeclarations(node->loopBody());
            std::unordered_set<std::string> seen;
            std::function<void(const gct::node_ptr_t &)> scan = [&](const gct::node_ptr_t &child) {
                if (child == nullptr || skipNested(child)) {
                    return;
                }
                if (child->type() == gct::NodeKind::ASSIGN && child->size() >= 2) {
                    gct::node_ptr_t root = child->at(0);
                    while (root != nullptr && root->type() != gct::NodeKind::DREF) {
                        if (root->type() == gct::NodeKind::ACCS) {
                            root = root->at(0);
                        } else if (isElementPlace(root)) {
                            root = root->at(1);
                        } else {
                            root = nullptr;
                        }
                    }
                    if (root != nullptr && root->type() == gct::NodeKind::DREF) {
                        const std::string name = moduleLevelName(root->name());
                        if (!skipped.contains(name) && !declaredInBody.contains(name)) {
                            const Binding *binding = lookupValueBinding(name);
                            if (binding != nullptr &&
                                binding->record.kind == BindingRef::Kind::Variable) {
                                if (seen.insert(name).second) {
                                    const bool plainDirect =
                                        child->assignmentForm() == gct::AssignmentForm::Plain &&
                                        child->at(0)->type() == gct::NodeKind::DREF;
                                    carried.push_back(
                                        Carried{
                                            name,
                                            binding->type,
                                            binding->record.declaration,
                                            child->at(1),
                                            plainDirect});
                                }
                            }
                        }
                    }
                }
                for (size_t i = 0; i < child->size(); ++i) {
                    scan(child->at(i));
                }
            };
            scan(node->loopBody());
        }

        const auto bindHeads = [&](bool withElement) {
            for (size_t j = 0; j < stateCount; ++j) {
                Binding binding;
                binding.type   = stateTypes[j];
                binding.record = bindingRecord(BindingRef::Kind::LoopState, node, false);
                bindValue(node->loopStateName(j), binding);
                if (recordsCapture()) {
                    // The old graph builder's loop state is a region port with no source origin:
                    // captureInto reports it at the invalid origin (displayed as the file start).
                    capture_.declare(
                        binding.record.declaration,
                        node->loopStateName(j),
                        binding.record.writable,
                        binding.type,
                        camel::source::kInvalidOriginId);
                }
            }
            if (withElement && iterable) {
                for (size_t i = 0; i < elementCount; ++i) {
                    Binding binding;
                    binding.type   = elements[i];
                    binding.record = bindingRecord(BindingRef::Kind::LoopElement, node, false);
                    bindValue(node->loopElementName(i), binding);
                    if (recordsCapture()) {
                        // The loop's element name is likewise a region port, with no source origin.
                        capture_.declare(
                            binding.record.declaration,
                            node->loopElementName(i),
                            binding.record.writable,
                            binding.type,
                            camel::source::kInvalidOriginId);
                    }
                }
            }
        };
        const auto bodyExpected = [&]() -> Type * {
            if (stateCount > 0) {
                return loops::singleOrTuple(
                    std::vector<Type *>(stateTypes.begin(), stateTypes.begin() + stateCount));
            }
            if (place.expected != nullptr) {
                return loops::sequenceElement(place.expected).value_or(nullptr);
            }
            return nullptr;
        };
        // A part of a loop stands at its own position: the condition and filter at `bool`, the body
        // at its next state (or, for a head of no state, at the element the loop collects).
        const auto walkPositioned = [&](const gct::node_ptr_t &part, Type *expected) {
            if (part == nullptr) {
                return;
            }
            if (expected != nullptr) {
                recordExpected(part, expected);
            }
            if (part->type() == gct::NodeKind::EXEC) {
                walkExec(part, Place{expected, false, place.declaredExit, false}, expected);
            } else {
                walk(part, Place{expected, false, place.declaredExit, false});
            }
        };
        // The run a round's body spreads (`...e`), when its value is one: read where the round's
        // names are bound, below, and before those scopes end. A body that spreads nothing has
        // none, and keeps the reading its recorded type gives.
        RoundRun roundRun;
        const auto walkParts = [&]() {
            if (const gct::node_ptr_t condition = node->loopCondition(); condition != nullptr) {
                ScopeGuard scope(*this);
                bindHeads(false);
                walkPositioned(condition, Type::Bool());
            }
            if (const gct::node_ptr_t filter = node->loopFilter(); filter != nullptr) {
                ScopeGuard scope(*this);
                bindHeads(true);
                walkPositioned(filter, Type::Bool());
            }
            if (const gct::node_ptr_t body = node->loopBody(); body != nullptr) {
                ScopeGuard scope(*this);
                bindHeads(true);
                walkPositioned(body, bodyExpected());
                if (const gct::node_ptr_t spread = spreadValueOf(body); spread != nullptr) {
                    roundRun = roundRunOf(spread);
                }
            }
        };

        // The body is walked with the state types. A state whose first value gives no type stays
        // without one; the builder reports it as untyped.
        walkParts();
        for (size_t j = 0; j < node->loopStateCount(); ++j) {
            walkDefaultChild(node->loopStateType(j), place);
        }
        // A carried write's type can come from the value it wrote when the outer binding had none:
        // a plain `x = e` writes the whole value, while a path or compound write does not.
        for (Carried &write : carried) {
            if (write.type == nullptr && write.plainDirect && write.value != nullptr) {
                Type *valueType = typeOfExpression(write.value);
                if (valueType != nullptr && isConcrete(valueType)) {
                    write.type = valueType;
                }
            }
        }

        // The result: an array or stream of the declared states (one state, or the tuple of them),
        // and with no state an array or stream of the body's value. The delivery is the position's
        // (docs/reference/repetition.cn.md 5): an expected stream is delivered as a stream
        // whatever the space is, as an expected array is for `each`. A stream is also delivered
        // when the space is a stream -- written so, a tuple with a stream component, or a type
        // whose own `operator for` answers a stream -- there is no finite space (`while`), or a
        // round's spread run is itself a stream (what the rounds put in stands one after another;
        // a run that is a stream is handed out as one); the head's carried states are not
        // positions the value hands out.
        const bool streamSpace =
            sequenceType != nullptr &&
            (sequenceType->code() == TypeCode::Stream || iterableStream || (tupleSpace && [&]() {
                 const auto *spaceTuple = tt::as_ptr<TupleType>(sequenceType);
                 for (size_t i = 0; i < spaceTuple->size(); ++i) {
                     Type *component = spaceTuple->typeAt(i);
                     if (component != nullptr && component->code() == TypeCode::Stream) {
                         return true;
                     }
                 }
                 return false;
             }()));
        // A round whose body is a spread hands out the run's elements: its element is the body's
        // value. Without a spread the body keeps the type its recorded reading gives.
        Type *bodyType = roundRun.element;
        if (bodyType == nullptr && node->loopBody() != nullptr) {
            bodyType = valueTypeOf(node->loopBody());
        }
        const bool hasBodyValue =
            stateCount > 0 || (bodyType != nullptr && bodyType->code() != TypeCode::Void);
        // What the loop hands out is the shape its position asks for (
        // docs/reference/repetition.cn.md 5): an array position collects the rounds whatever the
        // space -- a stream space, a `while`-only head and a spread stream included -- and a stream
        // position hands them out one at a time; with no array or stream position the space
        // decides. The `each` reads its delivery the same way (`deliversStream` there), so the two
        // repetitions state one rule. The builder reads the delivery from this one answer
        // (`LoopFacts.stream`): a loop whose delivery is a stream hands its rounds out one at a
        // time, so a round runs when the consumer asks for its position and a round's fault ends
        // the stream at that position.
        const bool expectedArray =
            place.expected != nullptr && place.expected->code() == TypeCode::Array;
        const bool expectedStream =
            place.expected != nullptr && place.expected->code() == TypeCode::Stream;
        const bool deliversStream =
            hasBodyValue && !expectedArray &&
            (expectedStream || streamSpace || !iterable || roundRun.streams);
        Type *positionType = nullptr;
        if (stateCount == 1) {
            positionType = stateTypes[0];
        } else if (stateCount > 1) {
            positionType = loops::singleOrTuple(
                std::vector<Type *>(stateTypes.begin(), stateTypes.begin() + stateCount));
        }
        Type *resultType = nullptr;
        if (stateCount > 0) {
            if (positionType != nullptr) {
                if (deliversStream) {
                    Type *terminal = loops::singleOrTuple(stateTypes);
                    resultType     = loops::streamOf(positionType, terminal);
                } else {
                    resultType = loops::arrayOf(positionType);
                }
            }
        } else if (bodyType != nullptr) {
            if (bodyType->code() == TypeCode::Void) {
                resultType = Type::Void();
            } else if (deliversStream) {
                resultType = loops::streamOf(bodyType);
            } else {
                resultType = loops::arrayOf(bodyType);
            }
        }
        if (resultType != nullptr) {
            recordType(node, resultType);
        }

        gct::TypedTree::LoopFacts facts;
        facts.stream   = deliversStream;
        facts.elements = elements;
        facts.states.reserve(stateCount + carried.size());
        for (size_t j = 0; j < stateCount; ++j) {
            facts.states.push_back(gct::TypedTree::LoopStateFact{node, stateTypes[j], false});
        }
        for (const Carried &write : carried) {
            facts.states.push_back(
                gct::TypedTree::LoopStateFact{write.declaration, write.type, true});
        }
        recordLoopFacts(node, std::move(facts));
    }

    /// A repetition (`EACH` / `COMPREHENSION`, `Builder::visitEachNode` / `visitComprehension`):
    /// the space stands where the repetition stands; the round's condition and its body each see
    /// the element names in a scope of their own.
    void collectDrefNames(
        const gct::node_ptr_t &node, std::vector<std::string> &names,
        std::unordered_set<const gct::Node *> &seen) {
        if (node == nullptr || !seen.insert(node).second) {
            return;
        }
        if (node->type() == gct::NodeKind::DREF) {
            names.push_back(node->name());
        }
        // A function's own body has its own scope: its parameters are not names the key reads
        // from the enclosing round. (A closure value it makes is still checked where the value is
        // written, by the surrounding capture rules.)
        if (node->type() == gct::NodeKind::FUNC) {
            return;
        }
        for (size_t i = 0; i < node->size(); ++i) {
            collectDrefNames(node->at(i), names, seen);
        }
    }

    /// The leaves of one head pattern over one source's element type, with their access paths.
    /// A name is one leaf; a tuple reads each component by position; a struct reads each field by
    /// name. A shape the element cannot give is reported as the unpacking mismatch it is.
    bool resolveEachLeaves(
        const gct::EachPattern &pattern, Type *type, size_t source,
        std::vector<gct::TypedTree::EachPathPart> &path,
        std::vector<gct::TypedTree::EachLeafFact> &leaves, const gct::node_ptr_t &node) {
        using camel::compile::gct::EachPattern;
        if (pattern.kind == EachPattern::Kind::Name) {
            gct::TypedTree::EachLeafFact leaf;
            leaf.name   = pattern.name;
            leaf.type   = type;
            leaf.source = source;
            leaf.path   = path;
            leaves.push_back(std::move(leaf));
            return true;
        }
        if (pattern.kind == EachPattern::Kind::Tuple) {
            if (type == nullptr || !isConcrete(type) || type->code() != TypeCode::Tuple) {
                diagnostics->of(SemanticDiag::TupleUnpackingCountMismatch)
                    .atOrigin(node->origin())
                    .commit();
                return false;
            }
            const auto *tuple = tt::as_ptr<TupleType>(type);
            if (tuple->size() != pattern.children.size()) {
                diagnostics->of(SemanticDiag::TupleUnpackingCountMismatch)
                    .atOrigin(node->origin())
                    .commit();
                return false;
            }
            for (size_t i = 0; i < pattern.children.size(); ++i) {
                path.push_back(gct::TypedTree::EachPathPart{false, i, {}});
                if (!resolveEachLeaves(
                        pattern.children[i],
                        tuple->typeAt(i),
                        source,
                        path,
                        leaves,
                        node)) {
                    return false;
                }
                path.pop_back();
            }
            return true;
        }
        if (type == nullptr || !isConcrete(type) || type->code() != TypeCode::Struct) {
            diagnostics->of(SemanticDiag::TupleUnpackingCountMismatch)
                .atOrigin(node->origin())
                .commit();
            return false;
        }
        const auto *structType = tt::as_ptr<StructType>(type);
        for (size_t i = 0; i < pattern.children.size(); ++i) {
            const std::string &field       = pattern.fieldNames[i];
            const std::optional<size_t> at = structType->findField(field);
            if (!at.has_value()) {
                diagnostics->of(SemanticDiag::TupleUnpackingCountMismatch)
                    .atOrigin(node->origin())
                    .commit();
                return false;
            }
            path.push_back(gct::TypedTree::EachPathPart{true, *at, field});
            if (!resolveEachLeaves(
                    pattern.children[i],
                    structType->typeAt(*at),
                    source,
                    path,
                    leaves,
                    node)) {
                return false;
            }
            path.pop_back();
        }
        return true;
    }

    /// `each for PATTERN in SPACE (if C) (by K)? do B`: the pattern names are grouped by key.
    /// The leaves are the original element's fields (for the key and the filter), the key is the
    /// group's key, and every other name is a projection built as a stateless loop over the
    /// source's whole-element substream.
    void walkKeyedRepetition(const gct::node_ptr_t &node, const Place &place, Type *spaceType) {
        using camel::compile::gct::EachPattern;
        using EachLeafFact      = camel::compile::gct::TypedTree::EachLeafFact;
        const EachPattern *head = tree.eachPatternOf(node);
        EachPattern fallback;
        if (head == nullptr) {
            fallback.kind = EachPattern::Kind::Name;
            fallback.name = node->eachElementName();
            fallback.keyName =
                node->eachKeyExpr() != nullptr && node->eachKeyExpr()->type() == gct::NodeKind::DREF
                    ? node->eachKeyExpr()->name()
                    : std::string();
            head = &fallback;
        }

        struct Source {
            Type *type    = nullptr;
            Type *element = nullptr;
            bool stream   = false;
        };
        std::vector<Source> sources;
        bool pairSpace = false;
        std::vector<EachPattern> sourcePatterns;
        if (spaceType != nullptr && isConcrete(spaceType) && spaceType->code() == TypeCode::Tuple) {
            const auto *tuple                    = tt::as_ptr<TupleType>(spaceType);
            const std::vector<Type *> components = loops::tupleComponents(spaceType);
            if (head->kind == EachPattern::Kind::Tuple && !components.empty() &&
                head->children.size() == components.size()) {
                pairSpace = true;
                for (size_t i = 0; i < components.size(); ++i) {
                    Type *component = tuple->typeAt(i);
                    sources.push_back(
                        Source{
                            component,
                            components[i],
                            component != nullptr && component->code() == TypeCode::Stream});
                    sourcePatterns.push_back(head->children[i]);
                }
            } else {
                Type *element = loops::singleOrTuple(components);
                sources.push_back(
                    Source{
                        spaceType,
                        element,
                        element != nullptr && element->code() == TypeCode::Stream});
                sourcePatterns.push_back(*head);
            }
        } else if (spaceType != nullptr) {
            const std::optional<Type *> element = loops::sequenceElement(spaceType);
            sources.push_back(
                Source{
                    spaceType,
                    element.value_or(nullptr),
                    spaceType->code() == TypeCode::Stream});
            sourcePatterns.push_back(*head);
        }

        std::vector<EachLeafFact> leaves;
        std::vector<EachLeafFact> projections;
        bool shapeOk = true;
        for (size_t s = 0; s < sources.size() && shapeOk; ++s) {
            if (sources[s].element == nullptr) {
                shapeOk = false;
                break;
            }
            std::vector<gct::TypedTree::EachPathPart> path;
            shapeOk =
                resolveEachLeaves(sourcePatterns[s], sources[s].element, s, path, leaves, node);
        }
        gct::TypedTree::EachFacts facts;
        facts.keyed      = true;
        facts.keyDefined = head->keyDefined;
        facts.pairSpace  = pairSpace;
        facts.keyName    = head->keyName;
        facts.sources.reserve(sources.size());
        for (const Source &source : sources) {
            facts.sources.push_back({source.type, source.element, source.stream});
        }
        if (!shapeOk) {
            recordEachFacts(node, std::move(facts));
            return;
        }

        const std::string keyName     = head->keyName;
        const gct::node_ptr_t keyExpr = node->eachKeyExpr();
        std::vector<EachLeafFact> uniqueLeaves;
        std::unordered_set<std::string> seenNames;
        for (const EachLeafFact &leaf : leaves) {
            if (leaf.name == "_" || !seenNames.insert(leaf.name).second) {
                continue;
            }
            uniqueLeaves.push_back(leaf);
        }
        const auto bindLeafValues = [&](const std::vector<EachLeafFact> &which) {
            for (const EachLeafFact &leaf : which) {
                if (leaf.name == "_") {
                    continue;
                }
                Binding binding;
                binding.type   = leaf.type;
                binding.record = bindingRecord(BindingRef::Kind::LoopElement, node, false);
                bindValue(leaf.name, binding);
                if (recordsCapture()) {
                    capture_.declare(
                        binding.record.declaration,
                        leaf.name,
                        binding.record.writable,
                        binding.type,
                        camel::source::kInvalidOriginId);
                }
            }
        };
        const auto findLeaf = [&](const std::string &name, size_t source) -> const EachLeafFact * {
            for (const EachLeafFact &leaf : leaves) {
                if (leaf.name == name && leaf.source == source) {
                    return &leaf;
                }
            }
            return nullptr;
        };

        bool keyFound = keyExpr != nullptr && !keyName.empty();
        if (keyFound) {
            if (pairSpace && head->keyDefined) {
                facts.keyProblem     = gct::TypedTree::EachFacts::KeyProblem::CoGroupNotShared;
                facts.keyProblemName = keyName;
                keyFound             = false;
            } else if (pairSpace) {
                for (size_t s = 0; s < sources.size(); ++s) {
                    if (findLeaf(keyName, s) == nullptr) {
                        facts.keyProblem = gct::TypedTree::EachFacts::KeyProblem::CoGroupNotShared;
                        facts.keyProblemName = keyName;
                        keyFound             = false;
                        break;
                    }
                }
            } else if (!head->keyDefined && findLeaf(keyName, 0) == nullptr) {
                facts.keyProblem     = gct::TypedTree::EachFacts::KeyProblem::NotInPattern;
                facts.keyProblemName = keyName;
                keyFound             = false;
            }
        } else {
            facts.keyProblem     = gct::TypedTree::EachFacts::KeyProblem::NotInPattern;
            facts.keyProblemName = keyName;
        }
        Type *keyType = nullptr;
        const auto keyLeaf =
            pairSpace ? (sources.empty() ? nullptr : findLeaf(keyName, 0)) : findLeaf(keyName, 0);
        if (keyFound && keyExpr != nullptr) {
            {
                ScopeGuard scope(*this);
                bindLeafValues(uniqueLeaves);
                walk(keyExpr, Place{});
                keyType = typeOfExpression(keyExpr);
            }
            // A key expression is evaluated per round before the groups are made. It may read the
            // pattern's names, the module's functions and constants, function values and
            // operators; a local value or capture of an enclosing function is no part of a round.
            // (repetition 5.4, the key-expression rule.)
            std::vector<std::string> read;
            std::unordered_set<const gct::Node *> seen;
            collectDrefNames(keyExpr, read, seen);
            for (const std::string &name : read) {
                if (name == "_") {
                    continue;
                }
                bool isLeaf = false;
                for (const EachLeafFact &leaf : leaves) {
                    if (leaf.name == name) {
                        isLeaf = true;
                        break;
                    }
                }
                if (isLeaf) {
                    continue;
                }
                if (localValueBinding(name) != nullptr) {
                    if (facts.keyProblem == gct::TypedTree::EachFacts::KeyProblem::None) {
                        facts.keyProblem =
                            gct::TypedTree::EachFacts::KeyProblem::ReadsOutsidePattern;
                        facts.keyProblemName = name;
                    }
                    break;
                }
            }
        }
        if (keyType == nullptr) {
            keyType = keyLeaf != nullptr ? keyLeaf->type
                                         : (leaves.empty() ? nullptr : leaves.front().type);
        }
        if (keyType == nullptr) {
            keyType = Type::Int64();
        }

        Type *bodyExpected = nullptr;
        if (place.expected != nullptr) {
            if (place.expected->code() == camel::core::type::MapType::typeCode()) {
                bodyExpected = tt::as_ptr<camel::core::type::MapType>(place.expected)->valueType();
            } else if (place.expected->code() == TypeCode::Stream) {
                bodyExpected =
                    tt::as_ptr<camel::core::type::StreamType>(place.expected)->elemType();
            } else if (place.expected->code() == TypeCode::Array) {
                bodyExpected = tt::as_ptr<ArrayType>(place.expected)->firstDimensionElement();
            }
        }
        const auto walkPart = [&](const gct::node_ptr_t &part, Type *expected) {
            if (part == nullptr) {
                return;
            }
            if (expected != nullptr) {
                recordExpected(part, expected);
            }
            if (part->type() == gct::NodeKind::EXEC) {
                walkExec(part, Place{expected, false, place.declaredExit, false}, expected);
            } else {
                walk(part, Place{expected, false, place.declaredExit, false});
            }
        };
        if (const gct::node_ptr_t condition = node->eachCondition(); condition != nullptr) {
            ScopeGuard scope(*this);
            bindLeafValues(uniqueLeaves);
            walkPart(condition, Type::Bool());
        }
        // The body sees the key as one value and every other pattern name as the stream its
        // projection loop makes from the source's whole-element substream.
        std::vector<EachLeafFact> projLeaves;
        {
            std::unordered_set<std::string> made;
            for (const EachLeafFact &leaf : leaves) {
                if (leaf.name == "_" || leaf.name == keyName || !made.insert(leaf.name).second) {
                    continue;
                }
                projLeaves.push_back(leaf);
            }
        }
        if (const gct::node_ptr_t body = node->eachBody(); body != nullptr) {
            ScopeGuard scope(*this);
            Binding keyBinding;
            keyBinding.type   = keyType;
            keyBinding.record = bindingRecord(BindingRef::Kind::LoopElement, node, false);
            bindValue(keyName, keyBinding);
            if (recordsCapture()) {
                capture_.declare(
                    keyBinding.record.declaration,
                    keyName,
                    keyBinding.record.writable,
                    keyType,
                    camel::source::kInvalidOriginId);
            }
            for (const EachLeafFact &leaf : projLeaves) {
                Binding binding;
                binding.type   = loops::streamOf(leaf.type);
                binding.record = bindingRecord(BindingRef::Kind::LoopElement, node, false);
                bindValue(leaf.name, binding);
                if (recordsCapture()) {
                    capture_.declare(
                        binding.record.declaration,
                        leaf.name,
                        binding.record.writable,
                        binding.type,
                        camel::source::kInvalidOriginId);
                }
            }
            walkPart(body, bodyExpected);
        }
        Type *bodyType   = node->eachBody() != nullptr ? valueTypeOf(node->eachBody()) : nullptr;
        Type *resultType = nullptr;
        if (bodyType == nullptr) {
            resultType = nullptr;
        } else if (bodyType->code() == TypeCode::Stream) {
            resultType = bodyType;
        } else if (bodyType->code() == TypeCode::Void) {
            resultType = Type::Void();
        } else {
            resultType = camel::core::type::MapType::get(keyType, bodyType);
        }
        if (resultType != nullptr) {
            recordType(node, resultType);
        }

        // One projection per non-key leaf: a stateless loop over the source's whole-element
        // substream whose body reads the leaf's path from the round's element. It stands beside the
        // body, not as a second substream: the body's port stays one stream per source.
        for (const EachLeafFact &leaf : projLeaves) {
            const std::string subName = "eachSub" + std::to_string(leaf.source);
            gct::node_ptr_t projection =
                tree.makeLoop(camel::core::LoopKind::For, {}, {"eachElem"});
            projection->setOrigin(node->origin());
            gct::node_ptr_t sub = tree.makeDRef(subName);
            sub->setOrigin(node->origin());
            *projection << sub;
            gct::node_ptr_t element = tree.makeDRef("eachElem");
            element->setOrigin(node->origin());
            gct::node_ptr_t access = element;
            for (const gct::TypedTree::EachPathPart &part : leaf.path) {
                gct::node_ptr_t step =
                    part.field ? tree.makeAccs(part.name) : tree.makeAccs(part.index);
                step->setOrigin(node->origin());
                *step << access;
                access = step;
            }
            gct::node_ptr_t body = tree.makeExec(false);
            body->setOrigin(node->origin());
            *body << access;
            *projection << body;
            {
                ScopeGuard scope(*this);
                Binding subBinding;
                subBinding.type = loops::streamOf(
                    leaf.source < sources.size() ? sources[leaf.source].element : nullptr);
                subBinding.record = bindingRecord(BindingRef::Kind::LoopElement, node, false);
                bindValue(subName, subBinding);
                walk(projection, Place{});
            }
            *node << projection;
            facts.projections.push_back(leaf);
        }

        facts.elements = {};
        for (const EachLeafFact &leaf : uniqueLeaves) {
            facts.elements.push_back(leaf.type);
        }
        facts.stream   = resultType != nullptr && resultType->code() == TypeCode::Stream;
        facts.keyType  = keyType;
        facts.leaves   = std::move(leaves);
        recordEachFacts(node, std::move(facts));
    }

    void walkRepetition(const gct::node_ptr_t &node, const Place &place) {
        if (place.expected != nullptr) {
            recordExpected(node, place.expected);
        }
        const size_t nameCount = node->eachNameCount();
        // The space stands in no position of the repetition's own.
        Type *spaceType = nullptr;
        if (const gct::node_ptr_t space = node->eachSpace(); space != nullptr) {
            walk(space, Place{});
            spaceType = valueTypeOf(space);
        }
        if (node->eachHasKey()) {
            walkKeyedRepetition(node, place, spaceType);
            return;
        }

        std::vector<Type *> elements(nameCount, nullptr);
        bool iterableStream = false;
        bool spaceIsTuple   = false;
        if (spaceType != nullptr && isConcrete(spaceType) && spaceType->code() == TypeCode::Tuple) {
            spaceIsTuple                         = true;
            const auto *spaceTuple               = tt::as_ptr<TupleType>(spaceType);
            const std::vector<Type *> components = loops::tupleComponents(spaceType);
            if (nameCount == 1) {
                elements[0] = loops::singleOrTuple(components);
            } else if (!components.empty()) {
                for (size_t i = 0; i < nameCount && i < components.size(); ++i) {
                    elements[i] = components[i];
                }
            }
            // A tuple space pairs one name with one sequence: a different count leaves no order
            // for the names and no component for one of them
            // (`builder_control.cpp#Builder::visitEachNode`). One
            // name over the space takes the whole tuple and is not an unpack.
            if (nameCount > 1) {
                recordUnpackFacts(node, nameCount != spaceTuple->size());
            }
        } else if (spaceType != nullptr && isConcrete(spaceType)) {
            std::optional<Type *> element = loops::sequenceElement(spaceType);
            if (!element.has_value()) {
                // A custom `__iter__` answers a sequence (a string's characters, a map's pairs,
                // a range's stream): the space's element is that answer's element, the same one
                // the builder's `iterableElements` takes (`__iter__` group).
                if (Type *iterated = iterationResultType(spaceType); iterated != nullptr) {
                    if (std::optional<Type *> fromIterated = loops::sequenceElement(iterated);
                        fromIterated.has_value()) {
                        element        = *fromIterated;
                        iterableStream = iterated->code() == TypeCode::Stream;
                    }
                }
            }
            if (element.has_value()) {
                if (nameCount == 1) {
                    elements[0] = *element;
                } else if (nameCount > 1) {
                    // Several names over one sequence read the round's tuple components. A round
                    // whose type is not a tuple of that many elements has no such order
                    // (`builder_control.cpp#Builder::visitEachNode`).
                    bool countMatches = false;
                    if (*element != nullptr && (*element)->code() == TypeCode::Tuple) {
                        const auto *roundTuple = tt::as_ptr<TupleType>(*element);
                        countMatches           = roundTuple->size() == nameCount;
                        if (countMatches) {
                            for (size_t i = 0; i < nameCount; ++i) {
                                elements[i] = roundTuple->typeAt(i);
                            }
                        }
                    }
                    recordUnpackFacts(node, !countMatches);
                }
            }
        }

        const auto bindElements = [&] {
            for (size_t i = 0; i < nameCount; ++i) {
                Binding binding;
                binding.type   = elements[i];
                binding.record = bindingRecord(BindingRef::Kind::LoopElement, node, false);
                bindValue(node->eachElementName(i), binding);
                if (recordsCapture()) {
                    // A repetition's element is a region port of the round, with no source origin.
                    capture_.declare(
                        binding.record.declaration,
                        node->eachElementName(i),
                        binding.record.writable,
                        binding.type,
                        camel::source::kInvalidOriginId);
                }
            }
        };
        // The body stands at the repetition's element position. A result position that is an array
        // or stream gives its element; a void position takes no value. The guard is the round's
        // condition and stands at `bool`.
        Type *bodyExpected = nullptr;
        if (place.expected != nullptr) {
            if (place.expected->code() == TypeCode::Array) {
                bodyExpected = tt::as_ptr<ArrayType>(place.expected)->firstDimensionElement();
            } else if (place.expected->code() == TypeCode::Stream) {
                bodyExpected =
                    tt::as_ptr<camel::core::type::StreamType>(place.expected)->elemType();
            }
        }
        const auto walkPart = [&](const gct::node_ptr_t &part, Type *expected) {
            if (part == nullptr) {
                return;
            }
            if (expected != nullptr) {
                recordExpected(part, expected);
            }
            if (part->type() == gct::NodeKind::EXEC) {
                walkExec(part, Place{expected, false, place.declaredExit, false}, expected);
            } else {
                walk(part, Place{expected, false, place.declaredExit, false});
            }
        };
        // The run a round's body spreads (`...e`), when its value is one: read where the round's
        // names are bound, below, and before those scopes end. A body that spreads nothing has
        // none, and keeps the reading its recorded type gives.
        RoundRun roundRun;
        if (const gct::node_ptr_t condition = node->eachCondition(); condition != nullptr) {
            ScopeGuard scope(*this);
            bindElements();
            walkPart(condition, Type::Bool());
        }
        if (const gct::node_ptr_t body = node->eachBody(); body != nullptr) {
            ScopeGuard scope(*this);
            bindElements();
            walkPart(body, bodyExpected);
            // Only an each hands out a round's run; a comprehension's element keeps the reading
            // its recorded type gives (a spread belongs in a loop, an each and an array literal
            // item, not an element). The form is the fact: `each` and a bracket comprehension are
            // the one COMPREHENSION node kind, told apart by the form they were written in.
            if (node->eachForm() != camel::core::RepetitionForm::Comprehension) {
                if (const gct::node_ptr_t spread = spreadValueOf(body); spread != nullptr) {
                    roundRun = roundRunOf(spread);
                }
            }
        }

        // A space is stream shaped when it is a stream, a tuple with a stream component, or a type
        // whose own `operator for` answers a stream -- the whole of what the builder's
        // `iterableElements` reads as a stream space (`__iter__` group).
        const bool streamSpace =
            spaceType != nullptr &&
            (spaceType->code() == TypeCode::Stream || iterableStream || (spaceIsTuple && [&]() {
                 const auto *spaceTuple = tt::as_ptr<TupleType>(spaceType);
                 for (size_t i = 0; i < spaceTuple->size(); ++i) {
                     Type *component = spaceTuple->typeAt(i);
                     if (component != nullptr && component->code() == TypeCode::Stream) {
                         return true;
                     }
                 }
                 return false;
             }()));
        Type *bodyType = nullptr;
        // A round whose body is a spread hands out the run's elements: its element is the body's
        // value. Without a spread the body keeps the type its recorded reading gives.
        if (roundRun.element != nullptr) {
            bodyType = roundRun.element;
        } else if (node->eachBody() != nullptr) {
            bodyType = valueTypeOf(node->eachBody());
            if (bodyType == nullptr) {
                // A template body's round can still name the declaration's type variables
                // (`concat` over `T[]`): keep that type on the repetition so an instance reads it
                // under its own bindings through the argument view.
                bodyType = recordedTypeOf(node->eachBody());
            }
        }
        Type *resultType = nullptr;
        // A bracket comprehension's value is the array of its rounds: it always collects, whatever
        // its source, so a stream space does not make the comprehension a stream. An `each` -- the
        // COMPREHENSION node kind written with the form `each` -- answers the shape its position
        // asks for, an array or a stream, and without one follows the space it walks, or the run
        // its round spreads: a run that is a stream is handed out as one (
        // docs/reference/repetition.cn.md 5). The rounds' delivery is that same shape beside the
        // body: a body that gives a value, no bracket comprehension and no array position, a
        // stream-shaped space or a stream run -- the builder reads this one answer
        // (`EachFacts.stream`), whether or not the body's type is known yet.
        const bool expectedArray =
            place.expected != nullptr && place.expected->code() == TypeCode::Array;
        const bool expectedStream =
            place.expected != nullptr && place.expected->code() == TypeCode::Stream;
        const bool comprehension  = node->eachForm() == camel::core::RepetitionForm::Comprehension;
        const bool deliversStream = (bodyType == nullptr || bodyType->code() != TypeCode::Void) &&
                                    !(comprehension || expectedArray) &&
                                    (expectedStream || streamSpace || roundRun.streams);
        if (bodyType == nullptr) {
            resultType = nullptr;
        } else if (bodyType->code() == TypeCode::Void) {
            resultType = Type::Void();
        } else if (deliversStream) {
            resultType = loops::streamOf(bodyType);
        } else {
            resultType = loops::arrayOf(bodyType);
        }
        if (resultType != nullptr) {
            recordType(node, resultType);
        }
        gct::TypedTree::EachFacts facts;
        facts.elements = elements;
        facts.stream   = deliversStream;
        recordEachFacts(node, std::move(facts));
    }

    /// The names a block's entry puts in force before its statements (`Builder::visitExecNode` /
    /// `registerGenericTemplates`): a generic function is hoisted into the current function scope;
    /// at the module's top level an ordinary or a generic function is registered in the root's own
    /// scopes, where the table has no record of it, so it becomes a module shadow. An ordinary
    /// function inside a function is not hoisted: it is bound when its statement is reached.
    void hoistBlockEntry(const gct::node_ptr_t &exec) {
        for (size_t i = 0; i < exec->size(); ++i) {
            const gct::node_ptr_t &child = exec->at(i);
            if (child == nullptr || child->type() != gct::NodeKind::FUNC) {
                continue;
            }
            const std::string &name = child->name();
            if (name.empty() || child->nativeDeclaration()) {
                continue;
            }
            if (scopes_.empty()) {
                // The ordinary graphs of a block registered in the root's own scopes: a rule's
                // binding function is one of them (it is not a template), a generic is not.
                moduleShadows_.insert(name);
                if (!child->ruleBinding()) {
                    addOverloadNode(moduleShadowOverloads_[name], child);
                    registerLocalDeclaration(child, nullptr);
                }
                continue;
            }
            if (child->ruleBinding()) {
                continue; // not a template: an ordinary function, bound where it is declared
            }
            Type *declared = child->size() > 0 && child->at(0) != nullptr
                                 ? resolveTypeOf(child->at(0)->dataType(), child->at(0))
                                 : nullptr;
            const bool generic = functionIsTemplateShape(child, gct::Tree::of(child), declared);
            if (generic) {
                scopes_.back().templates.insert(name);
                addOverloadNode(scopes_.back().overloads[name], child);
                registerLocalDeclaration(child, &scopes_.back());
            }
        }
    }

    /// The parameters of a function body (`Builder::buildFuncBody`): the `with` parameters then
    /// the ordinary ones, by name, as values of the body's scope.
    void bindParameters(camel::core::type::FunctionType *funcType, const gct::Node *declaration) {
        if (funcType == nullptr || !funcType->hasArgNames()) {
            return;
        }
        const size_t withCount = funcType->withTypesCount();
        const size_t count     = funcType->argNamesCount();
        const std::vector<camel::source::origin_id_t> origins =
            parameterOrigins(module, declaration);
        for (size_t i = 0; i < count; ++i) {
            const std::string_view name = funcType->argNameAt(i);
            if (name.empty() || name == gct::kDiscardName) {
                continue;
            }
            const camel::source::origin_id_t origin =
                i < origins.size() ? origins[i] : camel::source::kInvalidOriginId;
            if (i < withCount) {
                bindParameter(
                    name,
                    funcType->withTypeAt(i),
                    funcType->withIsVarAt(i),
                    declaration,
                    origin);
            } else {
                bindParameter(
                    name,
                    funcType->normTypeAt(i - withCount),
                    funcType->normIsVarAt(i - withCount),
                    declaration,
                    origin);
            }
        }
    }

    /// The name a `match` case binds in the arm's scope. `case x` over a `T?` / `T!` binds the
    /// payload; `case error e` and an enum pattern bind names this stage leaves untyped, and a
    /// pattern that binds only `_` binds nothing.
    void bindCasePattern(const gct::node_ptr_t &caseNode, Type *subjectType) {
        const gct::CaseType kind = caseNode->caseType();
        if (kind == gct::CaseType::Bind) {
            const std::string &binding           = caseNode->binding();
            camel::core::type::TupleType *tagged = camel::core::type::asTagged(subjectType);
            Type *payload = tagged != nullptr && isConcrete(tagged->payloadType())
                                ? tagged->payloadType()
                                : nullptr;
            const BindingRef record =
                bindingRecord(BindingRef::Kind::MatchBinding, caseNode, false);
            Binding bound;
            bound.type   = payload;
            bound.record = record;
            bindValue(binding, bound);
            if (recordsCapture()) {
                // The old graph builder reads the case's projection at the case node's origin.
                capture_.declare(
                    record.declaration,
                    binding,
                    record.writable,
                    bound.type,
                    caseNode->origin());
            }
            return;
        }
        if (kind == gct::CaseType::Enum) {
            const auto &enumCase = caseNode->enumCase();
            const EnumType *enumType = camel::core::type::asEnumType(subjectType);
            const EnumDecl *decl     = enumType != nullptr ? enumType->decl() : nullptr;
            const bool typed =
                decl != nullptr && decl->defined() && enumType->complete() && !enumType->pending();
            std::optional<size_t> tag;
            if (typed && enumCase.label != nullptr) {
                const std::string &label = *enumCase.label;
                const size_t last        = label.rfind("::");
                const std::string shortName =
                    last == std::string::npos ? label : label.substr(last + 2);
                tag = decl->findVariant(shortName);
            }
            for (size_t i = 0; i < enumCase.count; ++i) {
                Type *fieldType = nullptr;
                if (typed && tag.has_value()) {
                    const EnumVariant &variant = decl->variants()[*tag];
                    if (caseNode->enumStructPattern()) {
                        if (enumCase.fields != nullptr && enumCase.fields[i] != nullptr) {
                            const auto field = variant.findField(*enumCase.fields[i]);
                            if (field.has_value()) {
                                fieldType = enumType->fieldType(*tag, *field);
                            }
                        }
                    } else if (i < variant.fieldCount()) {
                        fieldType = enumType->fieldType(*tag, i);
                    }
                }
                Binding bound;
                bound.type   = isConcrete(fieldType) ? fieldType : nullptr;
                bound.record = bindingRecord(BindingRef::Kind::MatchBinding, caseNode, false);
                bindValue(*enumCase.bindings[i], bound);
                if (recordsCapture()) {
                    capture_.declare(
                        bound.record.declaration,
                        *enumCase.bindings[i],
                        bound.record.writable,
                        bound.type,
                        caseNode->origin());
                }
            }
            return;
        }
        if (kind == gct::CaseType::Error) {
            // `case error e` binds the failure a `T!` holds: the Error value the builder's failure
            // read gives (`std:op/tag_error_info`'s result type). Every fallible value's error side
            // has that one type, so the binding carries it and the arm's reads of the failure
            // (`e.message`, a function of the message) are typed as the builder types them.
            Binding bound;
            bound.type   = camel::core::type::errorType();
            bound.record = bindingRecord(BindingRef::Kind::MatchBinding, caseNode, false);
            bindValue(caseNode->binding(), bound);
            if (recordsCapture()) {
                capture_.declare(
                    bound.record.declaration,
                    caseNode->binding(),
                    bound.record.writable,
                    bound.type,
                    caseNode->origin());
            }
            return;
        }
        // A value, `true` or `else` case binds no name: its `binding()` is not one to read.
    }

    /// `expr` as the comparison of a name with `null`, in either order (`Builder::nullTestOf`):
    /// the name, and whether the name is not null where the comparison holds.
    struct NullTestName {
        std::string name;
        bool inequality                   = false;
        camel::source::origin_id_t origin = camel::source::kInvalidOriginId;
    };
    std::optional<NullTestName> nullTestName(const gct::node_ptr_t &expr) const {
        if (expr == nullptr || expr->type() != gct::NodeKind::LINK || expr->size() != 3 ||
            expr->at(0) == nullptr || expr->at(0)->type() != gct::NodeKind::DREF) {
            return std::nullopt;
        }
        const std::string &op = expr->at(0)->name();
        const bool inequality = camel::core::isInequalityOperatorGroup(op);
        if (!camel::core::isEqualityOperatorGroup(op) && !inequality) {
            return std::nullopt;
        }
        const bool nullFirst                = isNullLiteral(expr->at(1));
        const gct::node_ptr_t &subject      = expr->at(nullFirst ? 2 : 1);
        const gct::node_ptr_t &comparedWith = expr->at(nullFirst ? 1 : 2);
        if (subject == nullptr || subject->type() != gct::NodeKind::DREF ||
            !isNullLiteral(comparedWith)) {
            return std::nullopt;
        }
        return NullTestName{
            subject->name(),
            inequality,
            subject->origin() != camel::source::kInvalidOriginId ? subject->origin()
                                                                 : expr->origin()};
    }

    /// The operands `&&` joins in `expr` (`Builder::conjunctsOf`): each holds where `expr` does.
    void
    collectConjuncts(const gct::node_ptr_t &expr, std::vector<gct::node_ptr_t> &conjuncts) const {
        if (expr == nullptr) {
            return;
        }
        if (isLogicalPick(expr, gct::BranchKind::LogicalAnd) && expr->size() >= 3) {
            collectConjuncts(expr->at(0), conjuncts);
            collectConjuncts(rightSideOf(expr), conjuncts);
            return;
        }
        conjuncts.push_back(expr);
    }

    /// The names a condition narrows in each arm (`Builder::visitConditionPickNode`): a
    /// `x != null` that is the whole condition or one of the operands `&&` joins narrows `x` in
    /// the then arm; a `x == null` that is the whole condition narrows it in the else arm.
    /// Nothing under `!` or `||` narrows.
    void collectNarrowing(
        const gct::node_ptr_t &cond, std::vector<std::string> &thenNarrowed,
        std::vector<std::string> &elseNarrowed,
        std::vector<camel::source::origin_id_t> &thenOrigins,
        std::vector<camel::source::origin_id_t> &elseOrigins) const {
        std::vector<gct::node_ptr_t> conjuncts;
        collectConjuncts(cond, conjuncts);
        for (const gct::node_ptr_t &conjunct : conjuncts) {
            const auto test = nullTestName(conjunct);
            if (!test.has_value()) {
                continue;
            }
            if (test->inequality) {
                thenNarrowed.push_back(test->name);
                thenOrigins.push_back(test->origin);
            } else if (conjuncts.size() == 1) {
                elseNarrowed.push_back(test->name);
                elseOrigins.push_back(test->origin);
            }
        }
    }

    /// A name a null test narrowed in an arm (`Builder::visitConditionPickNode`'s `Opened`): a
    /// nullable binding that is not a `var` stands for its payload there.
    void narrowName(const std::string &name, camel::source::origin_id_t origin) {
        const Binding *current = localValueBinding(name);
        if (current == nullptr) {
            if (auto it = moduleValues_.find(name); it != moduleValues_.end()) {
                current = &it->second;
            }
        }
        Type *type                             = current != nullptr ? current->type : nullptr;
        camel::core::type::TupleType *nullable = camel::core::type::asNullable(type);
        if (nullable == nullptr || lookupVar(name)) {
            return;
        }
        // The narrowed name is the same declaration, read as its payload for the arm.
        Type *payload = nullable->payloadType();
        Binding narrowed;
        narrowed.type   = isConcrete(payload) ? payload : nullptr;
        narrowed.record = current != nullptr ? current->record : BindingRef{};
        bindValue(name, narrowed);
        if (scopes_.empty()) {
            moduleNarrowed_.insert(name);
            moduleNarrowOrigins_[name] = origin;
        } else {
            scopes_.back().narrowed.insert(name);
            scopes_.back().narrowOrigins[name] = origin;
        }
    }

    /// The null test that opened the narrowed view a name is read through, or the invalid
    /// origin when the name is not narrowed here. A value binding nearer than the narrowing
    /// shadows it, matching `isNarrowedValue`.
    camel::source::origin_id_t narrowedOriginOf(const std::string &name) const {
        for (auto scope = scopes_.rbegin(); scope != scopes_.rend(); ++scope) {
            if (const auto found = scope->narrowOrigins.find(name);
                found != scope->narrowOrigins.end()) {
                return found->second;
            }
            if (scope->values.find(name) != scope->values.end()) {
                return camel::source::kInvalidOriginId;
            }
        }
        const auto found = moduleNarrowOrigins_.find(name);
        return found != moduleNarrowOrigins_.end() ? found->second
                                                   : camel::source::kInvalidOriginId;
    }

    /// Whether the name as written here is the value a null test narrowed: the binding lookup
    /// finds is the one an enclosing arm's `narrowName` bound, not a shadow of it. Mirrors
    /// `Builder::isNarrowedName` without the builder's SSA values.
    bool isNarrowedValue(const gct::node_ptr_t &expr) const {
        if (expr == nullptr || expr->type() != gct::NodeKind::DREF) {
            return false;
        }
        const std::string &name = expr->name();
        for (auto scope = scopes_.rbegin(); scope != scopes_.rend(); ++scope) {
            if (scope->narrowed.contains(name)) {
                return true;
            }
            if (scope->values.find(name) != scope->values.end()) {
                return false;
            }
        }
        return moduleNarrowed_.contains(name);
    }

    /// The narrowing a name would take in an arm: its payload when it is a nullable `let` or
    /// parameter, null when the name is not narrowed by a null test. `hasNarrowing` says whether
    /// the name is one the builder's `narrowName` would rebind at all, even if the payload has no
    /// concrete type to record.
    Type *narrowedPayloadType(const std::string &name, bool &hasNarrowing) const {
        hasNarrowing                           = false;
        const Binding *current                 = lookupValueBinding(name);
        Type *type                             = current != nullptr ? current->type : nullptr;
        camel::core::type::TupleType *nullable = camel::core::type::asNullable(type);
        if (nullable == nullptr || lookupVar(name)) {
            return nullptr;
        }
        hasNarrowing  = true;
        Type *payload = nullable->payloadType();
        return payload != nullptr && isConcrete(payload) ? payload : nullptr;
    }

    /// An arm's body (`Builder::visitBodyNode(arm.exec)`): it stands at the branch's position,
    /// and its own tail is that position. The caller has entered the arm's scope.
    void walkArmBody(const gct::node_ptr_t &exec, Type *position) {
        if (exec == nullptr) {
            return;
        }
        if (exec->type() == gct::NodeKind::EXEC) {
            walkExec(exec, Place{position, false, nullptr, false}, position);
        } else {
            walk(exec, Place{position, false, nullptr, false});
        }
    }

    /// An arm (`Builder::buildArm`): a scope of its own, in which the names a null test narrowed
    /// stand for their payload.
    void walkArm(
        const gct::node_ptr_t &exec, Type *position, const std::vector<std::string> &narrowed = {},
        const std::vector<camel::source::origin_id_t> &origins = {}) {
        if (exec == nullptr) {
            return;
        }
        ScopeGuard scope(*this);
        for (size_t i = 0; i < narrowed.size(); ++i) {
            narrowName(
                narrowed[i],
                i < origins.size() ? origins[i] : camel::source::kInvalidOriginId);
        }
        walkArmBody(exec, position);
    }

    /// One `match` case (`Builder::buildBranch` / `buildCaseChain`): the pattern's names bind in
    /// the arm's scope for the guard and the body.
    void walkMatchCase(
        const gct::node_ptr_t &caseNode, Type *subjectType, Type *position, const Place &place) {
        ScopeGuard scope(*this);
        if (const gct::node_ptr_t key = tree.caseKeyOf(caseNode); key != nullptr) {
            // The compile-time key of a keyed pattern (`case E::[v]`): read for the names it
            // uses, as the guard is; the graph builder resolves the variant from it.
            walk(key, Place{});
        }
        bindCasePattern(caseNode, subjectType);
        if (const gct::node_ptr_t guard = tree.caseGuardOf(caseNode); guard != nullptr) {
            recordExpected(guard, Type::Bool());
            walk(guard, Place{Type::Bool(), place.atFunctionBody, place.declaredExit, false});
        }
        if (const gct::Tree::FuncArm *arm = tree.funcArmOf(caseNode); arm != nullptr) {
            walkFuncArm(caseNode, *arm, position);
            return;
        }
        if (caseNode->size() > 0) {
            walkArmBody(caseNode->at(caseNode->size() - 1), position);
        }
    }

    /// A `case func` arm: its pattern block's body variables are bound for the arm's right side
    /// with the entries they declare, and the side is walked as the function value it is (its
    /// placements are read where they are written, in the arm). The arm is refused at its `case`:
    /// matching a function value by the body it computes needs the region matcher, which is not
    /// built. The refusal is one written arm's, stated once wherever the arm is read (a generic
    /// body's instance copy is the same arm), and it reaches the module's checker sink even when
    /// the body it stands in is walked into a private overlay.
    void
    walkFuncArm(const gct::node_ptr_t &caseNode, const gct::Tree::FuncArm &arm, Type *position) {
        ScopeGuard scope(*this);
        for (const gct::Tree::BodyFormal &formal : arm.bodyVars) {
            if (formal.name.empty()) {
                continue;
            }
            Binding binding;
            // The arm's body variable is typed by the region matcher the arm is matched by; this
            // stage states no type for it, so its placements stay quiet here.
            binding.type       = nullptr;
            binding.record     = bindingRecord(BindingRef::Kind::Parameter, caseNode, false);
            binding.bodyFormal = true;
            binding.entries    = formal.entries;
            bindValue(formal.name, binding);
        }
        const bool outerAllowed = placementAllowed_;
        const bool outerCallee  = placementCallee_;
        placementAllowed_       = true;
        placementCallee_        = false;
        if (caseNode->size() > 0) {
            walkArmBody(caseNode->at(caseNode->size() - 1), position);
        }
        placementAllowed_ = outerAllowed;
        placementCallee_  = outerCallee;
        const camel::source::origin_id_t at =
            arm.caseOrigin != camel::source::kInvalidOriginId ? arm.caseOrigin : caseNode->origin();
        if (instanceDepth_ == 0 && reportedFuncArms_.insert(at).second) {
            std::string names;
            for (const gct::Tree::BodyFormal &formal : arm.bodyVars) {
                if (!names.empty()) {
                    names += ", ";
                }
                names += "'" + formal.name + "'";
            }
            rootDiagnostics_->of(SemanticDiag::FunctionMatchUnavailable)
                .atOrigin(at)
                .commit(names.empty() ? std::string("none") : names);
        }
    }

    /// Function declarations and lambdas. A generic template's body is checked when it is
    /// instantiated; a rule's binding function is a value the rule's own selection makes.
    /// A declaration's `when` condition: walked in the declaration's context, in the private
    /// overlay so no type or expectation record reaches the graph builder; a predicate call the
    /// condition asks keeps its selection and result type in that overlay, and the tree publishes
    /// only the selection. It never binds a value or expands a template.
    void walkConditionOf(const gct::node_ptr_t &owner) {
        if (owner == nullptr) {
            return;
        }
        const auto *when = tree.whenOf(owner);
        if (when == nullptr || when->condition == nullptr) {
            return;
        }
        const gct::Node *outerOwner                   = conditionOwner_;
        const std::vector<std::string> outerNamespace = namespacePath_;
        conditionOwner_                               = owner;
        ++overlayDepth_;
        {
            ScopeGuard scope(*this);
            namespacePath_ = namespacesOf(owner);
            walk(when->condition, Place{});
        }
        --overlayDepth_;
        namespacePath_  = outerNamespace;
        conditionOwner_ = outerOwner;
    }

    /// Whether a written expression holds a call anywhere: a tag argument the normal walk leaves
    /// unread needs the checker's records only when the builder evaluating it reaches a call.
    bool holdsCall(const gct::node_ptr_t &node, std::unordered_set<const gct::Node *> &seen) {
        if (node == nullptr || !seen.insert(node).second) {
            return false;
        }
        if (node->type() == gct::NodeKind::LINK) {
            return true;
        }
        for (size_t i = 0; i < node->size(); ++i) {
            if (holdsCall(node->at(i), seen)) {
                return true;
            }
        }
        return false;
    }

    /// Whether a written body holds a placement or a `case func` arm anywhere: a template body the
    /// normal walk leaves to its instances still has these read where they are written, so a
    /// template that holds one is read for its captures (which states them) at its declaration.
    bool holdsPlacement(const gct::node_ptr_t &node, std::unordered_set<const gct::Node *> &seen) {
        if (node == nullptr || !seen.insert(node).second) {
            return false;
        }
        if (node->type() == gct::NodeKind::DREF) {
            const std::vector<gct::Tree::WhereBinding> *written = tree.whereBindingsOf(node);
            if (written != nullptr && !written->empty()) {
                return true;
            }
        } else if (node->type() == gct::NodeKind::CASE) {
            if (tree.funcArmOf(node) != nullptr) {
                return true;
            }
        }
        for (size_t i = 0; i < node->size(); ++i) {
            if (holdsPlacement(node->at(i), seen)) {
                return true;
            }
        }
        return false;
    }

    /// The build-time values a `#` tag takes (`#where(...)`, `#on(tiles::gpu(0))`): the arguments
    /// are expressions the builder evaluates through the calls' records (`const_eval_call`). The
    /// normal walk reads a node's tags not at all; each argument that holds a call is walked here
    /// in the private overlay -- no diagnostic the tag's own reader states is stated twice -- and
    /// only the calls' answers are published on the tree, where the builder reads them: the
    /// checked selection (`recordResolution`) and the operator identity (`recordSelected`).
    void walkTagArguments(const gct::node_ptr_t &node) {
        if (node == nullptr ||
            (tree.tagUsesOf(node) == nullptr && tree.fieldTagUsesOf(node) == nullptr)) {
            return;
        }
        const std::vector<std::string> outerNamespace = namespacePath_;
        if (node->type() == gct::NodeKind::FUNC || node->type() == gct::NodeKind::DECL) {
            // A tag inherited from an enclosing namespace block is written where the block is, and
            // the declaration's own namespace path includes that block's.
            const std::vector<std::string> declared = namespacesOf(node);
            if (!declared.empty()) {
                namespacePath_ = declared;
            }
        }
        const auto walkArguments = [this](const std::vector<gct::node_ptr_t> &arguments) {
            for (const gct::node_ptr_t &argument : arguments) {
                std::unordered_set<const gct::Node *> seen;
                if (!holdsCall(argument, seen)) {
                    continue;
                }
                PrivateBodyGuard guard(*this);
                walk(argument, Place{});
            }
        };
        const auto walkUses = [this, &walkArguments](const std::vector<gct::TagUse> &uses) {
            for (const gct::TagUse &use : uses) {
                if (use.inherited && use.scope != 0) {
                    // A tag written on a namespace block is evaluated by the builder at the block
                    // (its scope), not at the declarations that inherit it: the declarations carry
                    // copies whose arguments the builder never reads. The block's own arguments
                    // are read here, once, in the namespace path of the declaration that inherits
                    // the block.
                    if (!walkedTagScopes_.insert(use.scope).second) {
                        continue;
                    }
                    const auto *scopes = tree.namespaceTagScopes();
                    if (scopes == nullptr) {
                        continue;
                    }
                    const auto found = scopes->find(use.scope);
                    if (found == scopes->end()) {
                        continue;
                    }
                    for (const gct::TagUse &block : found->second.uses) {
                        walkArguments(block.args);
                    }
                    continue;
                }
                walkArguments(use.args);
            }
        };
        if (const auto *uses = tree.tagUsesOf(node); uses != nullptr) {
            walkUses(*uses);
        }
        if (const auto *fields = tree.fieldTagUsesOf(node); fields != nullptr) {
            for (const auto &field : *fields) {
                walkUses(field.second);
            }
        }
        namespacePath_ = outerNamespace;
    }

    /// The calls written in the extents of a declaration's signature types (`f32[conv_out(n, k)]`):
    /// the builder runs one at the call that binds every name it reads (`foldExtentCall`), through
    /// the shared evaluator, which reads the call's record. The normal walk reads a signature's
    /// type as a type and never enters its extent expression; each call is walked here in the
    /// private overlay with the names it reads bound as the int-typed values they stand for (a
    /// dimension's length, a `constas` value), so the call's answer is recorded on its own node as
    /// any call the normal pass walks.
    void walkExtentCalls(const gct::node_ptr_t &node) {
        const gct::node_ptr_t head = node != nullptr && node->size() > 0 ? node->at(0) : nullptr;
        if (head == nullptr || head->dataType() == nullptr) {
            return;
        }
        std::unordered_set<const camel::core::type::Type *> seenTypes;
        std::unordered_set<const gct::Node *> walkedCalls;
        const auto walkCall = [&](const camel::core::type::ExtentExpr &expr) {
            if (expr.op != camel::core::type::ExtentExpr::Op::Call || expr.call == nullptr) {
                return;
            }
            const gct::Node *raw = static_cast<const gct::Node *>(expr.call.get());
            if (raw == nullptr || !walkedCalls.insert(raw).second) {
                return;
            }
            const gct::node_ptr_t call = const_cast<gct::Node *>(raw);
            ScopeGuard scope(*this);
            for (const std::string &name : expr.callNames) {
                if (!name.empty()) {
                    scopes_.back().values[name] = Binding{Type::Int64(), {}};
                }
            }
            PrivateBodyGuard guard(*this);
            walk(call, Place{});
        };
        const std::function<void(const camel::core::type::ExtentExpr &)> walkExpression =
            [&](const camel::core::type::ExtentExpr &expr) {
                walkCall(expr);
                for (const auto &part : {expr.lhs, expr.rhs}) {
                    if (part != nullptr) {
                        walkExpression(*part);
                    }
                }
            };
        std::function<void(const camel::core::type::Type *)> walkType;
        walkType = [&](const camel::core::type::Type *type) {
            if (type == nullptr || !seenTypes.insert(type).second) {
                return;
            }
            if (type->code() == TypeCode::Array) {
                const auto *array = static_cast<const camel::core::type::ArrayType *>(type);
                for (const camel::core::type::ExtentForm &extent : array->extents()) {
                    if (!extent.isComputed() || extent.expression() == nullptr) {
                        continue;
                    }
                    walkExpression(*extent.expression());
                }
            }
            camel::core::type::forEachTypeMember(type, [&](const camel::core::type::Type *member) {
                walkType(member);
            });
        };
        walkType(head->dataType());
    }

    /// A lambda's parameters that left their type unwritten, and a pack its `with` list writes
    /// (`<...ws> (...xs) => ...`), take what they stand for from the function type of the position
    /// the lambda stands in (design principles 7.9). The completion is what the graph builder
    /// reads: the written signature with every pack expanded into its members (`ws_0`, `xs_0`,
    /// ..., a `with` list the lambda does not write adopted from the position), the packs its
    /// list wrote, or the first parameter the position does not determine, with the name and the
    /// reason the builder states. The builder completes nothing of its own: a lambda that needs
    /// no completion has no completion record, and one whose position is not settled yet (a type
    /// variable of a template's body, a call argument whose call has not been selected) records
    /// nothing here. Empty when the lambda needs no completion or its position cannot be decided
    /// yet.
    std::optional<gct::TypedTree::LambdaCompletion>
    completeLambdaSignature(const gct::node_ptr_t &node, FunctionType *funcType, Type *position) {
        using Completion = gct::TypedTree::LambdaCompletion;
        if (node == nullptr || funcType == nullptr || !node->name().empty()) {
            return std::nullopt;
        }
        const auto *unwritten = tree.unwrittenParamsOf(node);
        // A pack among the `with` parameters is open in the same sense a parameter without a
        // type is: the function type of the position says what it stands for (the pack rule of
        // design principles 7.6). It is not in the GCT's unwritten list -- that list is about
        // parameter types -- so it joins the holes here, at its own index (the `with` parameters
        // are numbered first).
        const bool withPack = funcType->hasWithRest();
        std::vector<gct::Tree::UnwrittenParam> holes;
        if (unwritten != nullptr) {
            holes = *unwritten;
        }
        if (withPack) {
            holes.push_back({funcType->withTypesCount() - 1, node->origin(), true});
            std::stable_sort(holes.begin(), holes.end(), [](const auto &a, const auto &b) {
                return a.index < b.index;
            });
        }
        if (holes.empty()) {
            return std::nullopt;
        }
        const auto refused = [&](const gct::Tree::UnwrittenParam &param, std::string reason) {
            Completion refusal;
            refusal.refused       = true;
            refusal.refusalName   = lambdaArgName(funcType, param.index);
            refusal.refusalOrigin = param.origin;
            refusal.refusalReason = std::move(reason);
            return refusal;
        };
        if (position == nullptr) {
            return refused(holes[0], "nothing here expects a function type");
        }
        // A position that holds one of the template's type variables is the instance's to settle;
        // the instance walk completes the copy there.
        if (Type *evaluated = evaluateTypeLayer(position); evaluated != nullptr) {
            position = evaluated;
        }
        if (!isConcrete(position)) {
            return std::nullopt;
        }
        if (position->code() != TypeCode::Function) {
            return refused(
                holes[0],
                std::format(
                    "the type expected here, '{}', is not a function type",
                    position->toString()));
        }
        const auto *expectedFunc = camel::core::type::asFunctionType(position);
        const size_t withCount   = funcType->withTypesCount();
        const size_t total       = withCount + funcType->normTypesCount();
        // A rest parameter (`(..xs) => body`) stands for the parameters the lambda's list leaves
        // over: it absorbs the expected type's members from its index on, so it is the one shape
        // where the lambda's parameter count may be smaller than the expected type's. The flag is
        // the written parameter's (GCT recorded it), not a difference in arithmetic -- an omitted
        // parameter type keeps the strict comparison, because a hole that takes one type cannot
        // stand for several.
        const gct::Tree::UnwrittenParam *restHole = nullptr;
        for (const gct::Tree::UnwrittenParam &param : holes) {
            if (param.rest) {
                restHole = &param;
                break;
            }
        }
        // A lambda takes the `with` list it does not write from the position it stands in as well
        // (design principles 7.9: the types it does not write come from the function type of the
        // position). A transform's result declares the differentiated function's own `with` list
        // -- `Vjp<F>` is `<..WithOf<F>> (..ParamsOf<F>) => ...` -- and the library's `vjp` answers
        // a lambda written `(..xs) => ...`, so this is the one place the two lists differ: without
        // adopting the position's list the value would answer `(..ParamsOf<F>)` while the
        // declaration promises the `with` prefix too, and `vjp(f)<2.0>(3.0)` would pass a `with`
        // argument to a function with no `with` port. A lambda that *writes* a `with` list of its
        // own keeps it, and one that writes a different number of them than the position has is
        // told so below.
        const size_t expectedWith = expectedFunc->withTypesCount();
        const size_t adoptedWith  = withCount == 0 && expectedWith > 0 ? expectedWith : size_t{0};
        // A pack among the `with` parameters stands for the position's `with` list from its own
        // index on, one `with` parameter each, exactly as an ordinary rest parameter stands for
        // the ordinary ones: the arity it leaves open is the position's, so the count compared
        // below is the position's too. A pack is last in the list (the parser refuses one that is
        // not), so the parameters before it are the written ones.
        const size_t withPackAt    = withPack ? withCount - 1 : withCount;
        const size_t effectiveWith = withPack ? expectedWith : withCount + adoptedWith;
        const size_t expectedTotal = expectedWith + expectedFunc->normTypesCount();
        if (withPack && expectedWith < withPackAt) {
            return refused(
                holes[0],
                std::format(
                    "the expected type '{}' has {} `with` parameters and the lambda writes {} "
                    "before its pack",
                    expectedFunc->toString(),
                    expectedWith,
                    withPackAt));
        }
        if (restHole == nullptr) {
            if (expectedTotal != effectiveWith + funcType->normTypesCount()) {
                return refused(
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
            // An ordinary rest parameter stands for the expected type's ordinary members from its
            // own position on, and for however many there are -- none included -- so the one
            // thing the position owes it is to reach it. The position is counted among the
            // expected type's ordinary members: the lambda's `with` parameters are numbered
            // before them, and a `with` list the lambda writes is never longer or shorter than the
            // position's (only a pack absorbs a difference, and a pack has its own comparison
            // above), so counting them here as well would demand `with` members' worth of
            // ordinary ones that nothing stands in for.
            //
            // A pack among the `with` parameters is not this comparison's subject: it sits at a
            // `with` index, so the position it needs in front of it is a number of `with` members,
            // which the comparison above already states, and the members past that point are what
            // it stands for.
            return refused(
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
            return funcType->hasArgNames() ? std::string(funcType->argNameAt(index))
                                           : std::string{};
        };
        camel::core::type::FunctionTypeFactory factory;
        factory.setHasCompileInfo(funcType->hasArgNames());
        // The result type: the one written, or the one the expected function type gives. An
        // expected result that still holds a type variable says nothing, and the body decides.
        Type *exitType = funcType->hasExitType() ? funcType->exitType() : nullptr;
        if (exitType == nullptr && expectedFunc->hasExitType() &&
            !containsTypeVar(expectedFunc->exitType())) {
            exitType = expectedFunc->exitType();
        }
        factory.setExitType(exitType);
        Completion completion;
        size_t withAdded = 0;
        size_t normAdded = 0;
        // The `with` list a lambda does not write is the position's (design principles 7.9), and a
        // call numbers `with` parameters before the ordinary ones, so the adopted list goes in
        // first.
        for (size_t k = 0; k < adoptedWith; ++k) {
            factory.addWithArg(
                expectedFunc->hasArgNames() ? std::string(expectedFunc->argNameAt(k))
                                            : std::string(),
                expectedFunc->withTypeAt(k),
                expectedFunc->withIsVarAt(k),
                expectedFunc->withNeedsCompileTimeAt(k));
            ++withAdded;
        }
        size_t hole = 0;
        for (size_t i = 0; i < total; ++i) {
            Type *type  = typeAt(i);
            bool isHole = hole < holes.size() && holes[hole].index == i;
            if (isHole) {
                const gct::Tree::UnwrittenParam &param = holes[hole++];
                if (param.rest && i < withCount) {
                    // A pack among the `with` parameters stands for the position's `with` list
                    // from its own index on, one `with` parameter each, named after the pack
                    // (`ws_0`, `ws_1`, ...) as an ordinary rest parameter names the parameters it
                    // stands for. The body reads the pack itself as the tuple of them, built where
                    // the body is, so what it can forward is `ws` and not one name per element.
                    const std::string base = nameAt(i);
                    gct::TypedTree::LambdaPack pack;
                    pack.name   = base;
                    pack.inWith = true;
                    pack.first  = withAdded;
                    for (size_t k = i; k < expectedWith; ++k) {
                        Type *const expanded = expectedFunc->withTypeAt(k);
                        if (expanded == nullptr) {
                            return refused(
                                param,
                                "the expected function type does not say what this parameter is");
                        }
                        factory.addWithArg(
                            base + "_" + std::to_string(k - i),
                            expanded,
                            expectedFunc->withIsVarAt(k),
                            expectedFunc->withNeedsCompileTimeAt(k));
                        pack.members.push_back(expanded);
                        ++withAdded;
                    }
                    if (!base.empty()) {
                        completion.packs.push_back(std::move(pack));
                    }
                    continue;
                }
                if (param.rest) {
                    // The rest parameter stands for the expected type's members from this
                    // position on: one parameter each, named after the rest parameter (`xs_0`,
                    // `xs_1`, ...), typed by that member. The single `void` slot the GCT signature
                    // kept stands for none of them, so nothing is added for it. A rest parameter
                    // stands for any number of parameters including none, which is why the arity
                    // check above only requires the expected type to reach this position.
                    const std::string base = nameAt(i);
                    // The ordinary parameters the rest hole stands for, and only them: the
                    // expected type's `with` list is not one of the lambda's parameters (a `with`
                    // value reaches the body as a value of the function, not as an argument), so
                    // the range is the expected type's ordinary count, not its total.
                    gct::TypedTree::LambdaPack pack;
                    pack.name  = base;
                    pack.first = normAdded;
                    for (size_t k = i; k - withCount < expectedFunc->normTypesCount(); ++k) {
                        Type *const expanded = k < withCount
                                                   ? expectedFunc->withTypeAt(k)
                                                   : expectedFunc->normTypeAt(k - withCount);
                        if (expanded == nullptr) {
                            return refused(
                                param,
                                "the expected function type does not say what this parameter is");
                        }
                        factory.addNormArg(base + "_" + std::to_string(k - i), expanded, false);
                        pack.members.push_back(expanded);
                        ++normAdded;
                    }
                    if (!base.empty()) {
                        completion.packs.push_back(std::move(pack));
                    }
                    continue;
                }
                // A hole is filled from a member the position has. A rest parameter, or a pack
                // among the `with` parameters, is the one shape where the lambda's list may be
                // longer than what the comparison above measures -- that comparison is about the
                // hole the shape stands for -- so a parameter written after it asks here whether
                // the position reaches it at all. Reading past the end instead would take whatever
                // lies next in the type's storage.
                const size_t memberAt = i < withCount ? i : i - withCount;
                const size_t members =
                    i < withCount ? expectedWith : expectedFunc->normTypesCount();
                if (memberAt >= members) {
                    return refused(
                        param,
                        std::format(
                            "the expected type '{}' ends before the parameter at position {}, "
                            "which the lambda writes",
                            expectedFunc->toString(),
                            i + 1));
                }
                Type *const wanted = i < withCount ? expectedFunc->withTypeAt(i)
                                                   : expectedFunc->normTypeAt(i - withCount);
                if (wanted == nullptr) {
                    return refused(
                        param,
                        "the expected function type does not say what this parameter is");
                }
                if (containsTypeVar(wanted)) {
                    std::vector<std::string> names;
                    camel::compile::gct::collectTypeVarsWithoutPlaceholders(wanted, names);
                    return refused(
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
                ++withAdded;
            } else {
                factory.addNormArg(nameAt(i), type, funcType->normIsVarAt(i - withCount));
                ++normAdded;
            }
        }
        completion.signature = factory.buildOpen();
        // The body builds the ordinary pack's tuple first and the `with` pack's after it.
        std::stable_partition(
            completion.packs.begin(),
            completion.packs.end(),
            [](const gct::TypedTree::LambdaPack &pack) { return !pack.inWith; });
        return completion;
    }

    /// A rule side (the function the rule declaration marked as `Left`, `Right` or `Condition`) is
    /// read for its captures where the rule is written, even when the normal walk leaves its body
    /// to the builder because a `with` parameter, a type parameter or a static side keeps its types
    /// open. The write belongs to the rule body, not to a binding or a use: an unused rule reports
    /// it. A template body that places a body variable or holds a `case func` arm is read the same
    /// way: the placement names and the arm's refusal are stated where the declaration is written,
    /// not when an instance is first asked for.
    void walkRuleSideCaptures(const gct::node_ptr_t &node, FunctionType *funcType) {
        if (node == nullptr || funcType == nullptr) {
            return;
        }
        CaptureOnlyGuard guard(*this);
        const auto outerBindings = typeBindings_;
        try {
            typeBindings_.clear();
            Type *declaredExit = funcType->hasExitType() && isConcrete(funcType->exitType())
                                     ? funcType->exitType()
                                     : nullptr;
            walkFunctionBody(node, funcType, declaredExit, false, false, node, true, nullptr);
        } catch (const camel::core::error::BuildAbortException &) {
            // The body's types are the builder's while they are open; only its captures are read
            // here, so a build that refuses a type it cannot settle is not a report of its own.
        } catch (const camel::compile::const_eval::EvalFailure &) {
            // A value the walk cannot evaluate at build time settles nothing here.
        }
        typeBindings_ = outerBindings;
    }

    void walkFunction(const gct::node_ptr_t &node, Type *position, bool callArgument = false) {
        // The body of a function walked at its declaration is a unit of its own: a private walk
        // inside it (a static round, a `match type` arm, a rest expansion, a `when`) writes its
        // records into this function's unit record, which the graph builder reads with the same
        // round path while it builds the body.
        std::optional<RecordFrame> unitFrame;
        if (InstanceRecord *unit = unitRecordOf(node); unit != nullptr) {
            unitFrame.emplace(*this, unit);
        }
        // The declaration is read where its statement stands: from there on the name means this
        // function in the scope around it (a block's generic templates were hoisted when the block
        // was entered). A top-level function is the name table's.
        bindFunctionDeclaration(node);
        walkTagArguments(node);
        walkExtentCalls(node);
        // A rule's binding function (`with <tile: int> rule ...`) is a function like any other
        // one: its `with` parameters are bound to the types it writes, and its body -- the maker
        // call that makes the rule value -- is walked and recorded here like any other body. The
        // graph builder builds the rule's value from the maker call's record; without this walk
        // the call had none and the builder answered it from the rule's maker.
        if (node->nativeDeclaration() || node->size() < 2) {
            walkConditionOf(node);
            return;
        }
        Type *declared = node->at(0) != nullptr ? node->at(0)->dataType() : nullptr;
        // An instance or static fold binds the type variables the signature writes (T in a
        // generic body's lambda annotation); read the declared type with those bindings.
        if (declared != nullptr &&
            (!typeBindings_.empty() || gct::hasTypeOfPlaceholder(declared))) {
            if (Type *resolved = resolveTypeOf(declared, node); resolved != nullptr) {
                declared = resolved;
            }
        }
        if (declared != nullptr && gct::hasTypeOfPlaceholder(declared) && !isConcrete(declared)) {
            // A result type may name a parameter (`=> typeof(q)`): resolve it with the
            // function's parameters in scope, the same scope its body will be walked in.
            Type *shapeType = typeBindings_.empty()
                                  ? declared
                                  : camel::core::type::substituteTypeVars(declared, typeBindings_);
            if (auto *shape = camel::core::type::asFunctionType(shapeType); shape != nullptr) {
                ScopeGuard resultScope(*this);
                bindParameters(shape, node);
                bindTupleParameters(node, shape);
                if (Type *resolved = resolveTypeOf(shape, node); resolved != nullptr) {
                    declared = resolved;
                }
            }
        }
        auto *funcType = camel::core::type::asFunctionType(declared);
        // A lambda's unwritten parameters and packs take what they stand for from the function type
        // of the position the lambda stands in (design principles 7.9). The completion is recorded
        // for the graph builder, which completes nothing of its own; a refusal is recorded and the
        // builder states it, so no body is walked here. An argument lambda stands before the
        // call's overload is resolved, so its position is known only after the call is selected;
        // such a lambda waits here and the selected call's completion walks it again.
        std::vector<std::pair<std::string, Type *>> packBindings;
        std::optional<gct::TypedTree::LambdaCompletion> lambdaCompletion;
        if (node->name().empty() && funcType != nullptr) {
            const auto *unwritten = tree.unwrittenParamsOf(node);
            const bool needsCompletion =
                (unwritten != nullptr && !unwritten->empty()) || funcType->hasWithRest();
            if (needsCompletion && position == nullptr && callArgument) {
                walkConditionOf(node);
                return;
            }
            if (needsCompletion) {
                lambdaCompletion = completeLambdaSignature(node, funcType, position);
            }
            if (lambdaCompletion.has_value()) {
                if (gct::TypedTree::TypedNode *record = writableRecord(node)) {
                    record->lambda = *lambdaCompletion;
                }
                // An instance copy's records are the declaring tree's records at the copy's node
                // ids, and the graph builder builds the copy's lambda from that record. A copy
                // walked inside the private overlay (a `match type` arm, a static form, a tag
                // argument) keeps its types private there; the completion the builder builds from
                // is the walk's answer and is published on the tree's record.
                if (instanceDepth_ > 0 && gct::Tree::of(node) == &tree &&
                    tree.idOf(node) != gct::Tree::kInvalidNodeId) {
                    typed->entry(tree.idOf(node)).lambda = *lambdaCompletion;
                }
                if (lambdaCompletion->refused) {
                    walkConditionOf(node);
                    return;
                }
                if (lambdaCompletion->signature != nullptr) {
                    funcType = lambdaCompletion->signature;
                    declared = lambdaCompletion->signature;
                }
                for (const auto &pack : lambdaCompletion->packs) {
                    packBindings.emplace_back(
                        pack.name,
                        camel::core::type::TupleType::create(pack.members));
                }
            }
        }
        // The defaults are read at the declaration, before the body: a declaration whose body
        // this walk leaves to the instances (a generic, a rest or a `with` pack) still has its
        // defaults evaluated by the builder at the declaration.
        walkParameterDefaults(node, funcType);
        if (!functionSignatureStatedHere(funcType, declared, gct::Tree::of(node), node)) {
            bool readWhereWritten = node->ruleSide() != gct::RuleSide::None;
            if (!readWhereWritten && node->size() > 1) {
                std::unordered_set<const gct::Node *> seen;
                readWhereWritten = holdsPlacement(node->at(1), seen);
            }
            if (readWhereWritten) {
                walkRuleSideCaptures(node, funcType);
            }
            walkConditionOf(node);
            return;
        }
        if (node->name().empty()) {
            // A lambda's value is the function type it writes (design principles 3.6, 7.9): the
            // parameters it leaves unwritten and the result the position decides stay the graph
            // builder's until the body check and the call moves. Where the completion above
            // filled the signature, the record is the completed type the builder reads.
            recordType(node, declared);
        }
        Type *declaredExit          = funcType->hasExitType() && isConcrete(funcType->exitType())
                                          ? funcType->exitType()
                                          : nullptr;
        // A lambda written where the position takes no value (`with <f: (item: int) => void>`)
        // drops the value its body ends with (`Builder::visitFuncNode`, droppedByPosition_).
        bool dropsBodyValue = false;
        if (node->name().empty() && !funcType->hasExitType() && position != nullptr &&
            position->code() == TypeCode::Function) {
            const auto *expectedFunc = camel::core::type::asFunctionType(position);
            dropsBodyValue           = expectedFunc != nullptr && expectedFunc->hasExitType() &&
                                       takesNoValue(expectedFunc->exitType());
        }
        // The body is a scope of its own: its parameters and its lets are names of the body, not
        // of the place the function is written in. A headed block's head module answers for the
        // names its body reads (`Builder::buildFuncBody`).
        auto &started        = functionFacts_[node];
        started.state        = FunctionFacts::State::Checking;
        started.sawRecursion = false;
        // The declaration's condition is read while the body is on the stack too: a predicate it
        // asks may resolve a call whose result type reaches this function, and that read has to
        // see the `Checking` fact to mark the recursion.
        walkConditionOf(node);
        const bool ruleRightSide = node->ruleSide() == gct::RuleSide::Right;
        std::optional<RuleRightSideWalkScope> ruleRightSideScope;
        if (ruleRightSide) {
            ruleRightSideScope.emplace(*this);
        }
        walkFunctionBody(
            node,
            funcType,
            declaredExit,
            dropsBodyValue,
            true,
            node,
            true,
            nullptr,
            packBindings.empty() ? nullptr : &packBindings);
        walkedBodies_.insert(node);
        Type *exitType    = nullptr;
        bool inconclusive = false;
        bool openExit     = false;
        inferExitType(node, exitType, inconclusive, openExit, dropsBodyValue);
        const bool sawRecursion = functionFacts_[node].sawRecursion;
        if (declaredExit != nullptr) {
            // A written exit is the fact; the body's records do not override it.
            exitType     = declaredExit;
            openExit     = false;
            inconclusive = false;
        } else if (sawRecursion) {
            // An unwritten exit that met its own body on the stack stays unknown.
            exitType     = nullptr;
            openExit     = false;
            inconclusive = true;
        } else if (inconclusive) {
            exitType = nullptr;
            openExit = false;
        }
        storeFunctionFacts(node, exitType, openExit, sawRecursion, inconclusive);
        if (node->name().empty() && funcType != nullptr) {
            // A lambda's value is the function type it states, its exit completed from the body
            // where the lambda wrote none: `func (x: int) { ... }` is `(x: int) => void`. The
            // record carries that function type so a value built from the lambda -- a record
            // literal whose field is the lambda, a rule's function argument -- has the type the
            // builder reads for it. A position that states an exit still states it: the call's
            // completion walks the lambda again against the position it fixed.
            FunctionType *valueType = funcType;
            if (!funcType->hasExitType() && exitType != nullptr && isConcrete(exitType) &&
                !inconclusive && !sawRecursion) {
                if (FunctionType *withExit = functionTypeWithExit(funcType, exitType)) {
                    valueType = withExit;
                }
            }
            // A lambda that wrote no clause has the one its body reaches: the effect summary read
            // once for the body, the same reading the graph builder gives the graph it builds for
            // the lambda. The value's recorded type then carries the resources its calls see. A
            // set naming no class the clause language has a word for (`anyOf`) is not written on a
            // lambda written in place: its signature is the position's (design principles 7.9).
            if (valueType->resources().mode == sem::ResourceSignature::Mode::Generic) {
                const EffectSummary effect = effectSummaries().of(node);
                if (effect.complete && !effect.writes &&
                    effect.resources.mode == sem::ResourceSignature::Mode::Concrete &&
                    effect.resources.anyOf.empty()) {
                    if (FunctionType *closed =
                            functionTypeWithResources(valueType, effect.resources)) {
                        valueType = closed;
                    }
                }
            }
            recordType(node, valueType);
        }
    }

    /// A `return`'s value stands in the position `Builder::expectedExitTypeHere` gives the exit:
    /// at the function's body its declared exit type, in a block or an arm the position the
    /// construct stands at. Every other exit carries no position here.
    void walkExit(const gct::node_ptr_t &node, const Place &place) {
        Type *exitExpected = nullptr;
        if (node->exitType() == ExitType::Return) {
            exitExpected = place.atFunctionBody ? place.declaredExit : place.expected;
        }
        if (exitExpected != nullptr) {
            recordExpected(node, exitExpected);
            if (node->size() > 0) {
                const gct::node_ptr_t &value = node->at(0);
                recordExpected(value, exitExpected);
                walk(value, Place{exitExpected, place.atFunctionBody, place.declaredExit, false});
            }
            return;
        }
        for (size_t i = 0; i < node->size(); ++i) {
            walk(node->at(i), Place{});
        }
        // The exit stands in no position this walk knows, yet it hands on the value its child
        // gives: the record states that value's type, so the graph builder reads the exit where
        // the position type is decided (`Builder::visitInPosition`) from a record rather than
        // from one the walk left empty. The expected stays the position's; a position that gave
        // none reads none.
        if (node->size() > 0) {
            if (Type *valueType = recordedValueTypeOf(node->at(0)); valueType != nullptr) {
                recordType(node, valueType);
            }
        }
    }

    /// The statements of a block (`Builder::visitExecNode`): a statement whose value nothing
    /// takes is in no position; the last statement of a function body or an arm stands at the
    /// tail position the body was given; a name that binds and a named function declaration are
    /// not the block's value. The block's own value type is the tail's when it hands one on.
    void walkExec(const gct::node_ptr_t &node, const Place &place, Type *tailExpected) {
        if (place.expected != nullptr) {
            recordExpected(node, place.expected);
        }
        // Tags written on the block (`#kernel { ... }`): their arguments are build-time values the
        // builder evaluates through the calls' records.
        walkTagArguments(node);
        // The `using namespace` statements of this block are in force in it and in what it holds.
        const UsingGuard usingGuard(*this, node);
        RootGuard rootGuard(*this);
        // The names the block's entry puts in force before its first statement: a generic written
        // directly in it (and, at the module's top level, an ordinary function too).
        hoistBlockEntry(node);
        if (node->operands()) {
            // An operand scope (the elements of a literal, the names of a declaration) is in the
            // position of the element or field it builds: it keeps that position rather than
            // taking the reset a statement's position takes.
            //
            // A composite literal's elements are hoisted operands: a name before a computed
            // element is numbered and stands for the written name, and a computed element is an
            // operand of its own. The construction tree records the literal a scope wraps and the
            // slot each hoisted name stands at; a function-typed slot states its function type to
            // that operand, as the graph builder visits the element at that position, and the
            // other slots keep the literal's position, as the builder leaves them their own types.
            const gct::node_ptr_t literal = gct::Tree::of(node)->literalScopeOf(node);
            for (size_t i = 0; i < node->size(); ++i) {
                const gct::node_ptr_t &child = node->at(i);
                Type *childExpected          = place.expected;
                if (literal != nullptr) {
                    if (const auto *hoisted = gct::Tree::of(child)->hoistedLiteralNameOf(child);
                        hoisted != nullptr) {
                        if (Type *slot = literalSlotPosition(
                                place.expected,
                                literal->data(),
                                hoisted->slot)) {
                            childExpected = slot;
                        }
                    }
                }
                walk(child, Place{childExpected, false, nullptr, false});
            }
            return;
        }
        const bool valueDropped  = place.dropped;
        const auto declarationAt = [&](size_t index) {
            const gct::node_ptr_t &child = node->at(index);
            return isLocalFunctionDeclaration(child);
        };
        const auto hasValueAfter = [&](size_t index) {
            for (size_t j = index + 1; j < node->size(); ++j) {
                if (!declarationAt(j)) {
                    return true;
                }
            }
            return false;
        };
        const bool tailDropsValue = tailExpected != nullptr && takesNoValue(tailExpected);
        for (size_t i = 0; i < node->size(); ++i) {
            const gct::node_ptr_t &child = node->at(i);
            const bool last              = i + 1 == node->size();
            const bool declaration       = declarationAt(i);
            const bool bindsAName =
                child->type() == gct::NodeKind::NREF || child->type() == gct::NodeKind::VARI;
            const bool tailPosition =
                tailExpected != nullptr && last && !declaration && !(bindsAName && tailDropsValue);
            const bool unused   = valueDropped || hasValueAfter(i);
            Type *childExpected = tailPosition ? tailExpected : nullptr;
            // A block written inside a body is a block of its own (design principles 8.3): a
            // `return` in it gives its value, not the function's.
            const bool childBody = child->type() != gct::NodeKind::EXEC && place.atFunctionBody;
            walk(child, Place{childExpected, childBody, place.declaredExit, unused});
            // A `return` of this block is the block's value; nothing after it is reached.
            if (child->type() == gct::NodeKind::EXIT && child->exitType() == ExitType::Return) {
                break;
            }
        }
        // The block's value type: `void` when nothing takes its value, otherwise the type its
        // last value statement records (a name, a call or a `return` has none yet). An assignment
        // is a statement and has no value (design principles 3.5; statements 4): a block that ends
        // in one gives nothing, the rule for every block -- a function body, an arm, a loop body,
        // a lambda, a `sync` block.
        Type *blockType = nullptr;
        if (valueDropped || (tailExpected != nullptr && takesNoValue(tailExpected)) ||
            (place.expected != nullptr && takesNoValue(place.expected))) {
            blockType = Type::Void();
        } else {
            if (const gct::node_ptr_t tail = blockTailStatement(node); tail != nullptr) {
                blockType = tail->type() == gct::NodeKind::ASSIGN ? Type::Void()
                                                                  : recordedValueTypeOf(tail);
            }
        }
        if (blockType != nullptr) {
            recordType(node, blockType);
        }
    }

    /// The value type of a branch: `void` when it hands none on (an `if` without `else`, a
    /// position that takes no value, a statement whose value the block drops), else the
    /// `joinTypes` fold of its arms' value types; unrecorded when any arm's type is.
    void recordJoinType(const gct::node_ptr_t &node, const Place &place) {
        if (node->size() < 2) {
            return;
        }
        const gct::node_ptr_t &first = node->at(1);
        const gct::node_ptr_t &last  = node->at(node->size() - 1);
        bool valueless               = false;
        if (first != nullptr && first->caseType() == gct::CaseType::True) {
            // An `if` without `else`, or whose `else` is empty, has no value (design
            // principles 4.1).
            valueless =
                !(last != nullptr && last->caseType() == gct::CaseType::Else && last->size() == 1 &&
                  last->at(0) != nullptr && last->at(0)->size() > 0);
        }
        if (valueless || place.dropped ||
            (place.expected != nullptr && takesNoValue(place.expected))) {
            recordType(node, Type::Void());
            return;
        }
        Type *joined = nullptr;
        for (size_t i = 1; i < node->size(); ++i) {
            const gct::node_ptr_t &armCase = node->at(i);
            if (armCase == nullptr || armCase->size() == 0) {
                return;
            }
            const gct::node_ptr_t &exec = armCase->at(armCase->size() - 1);
            Type *armType               = recordedValueTypeOf(exec);
            if (armType == nullptr) {
                return; // unrecorded: the graph builder's answer stands
            }
            if (joined == nullptr) {
                joined = armType;
            } else {
                joined = camel::core::type::joinTypes(joined, armType);
                if (joined == nullptr) {
                    return;
                }
            }
        }
        if (joined != nullptr) {
            recordType(node, joined);
        }
    }

    /// `a ?? b`, `a !! b` and `x!` (`Builder::visitTaggedPickNode` / `visitUnwrapPickNode`): the
    /// subject stands in no position; the right side of `??` / `!!` stands in the payload type of
    /// the subject's `T?` / `T!`, and the branch's value is the payload, or the subject's own type
    /// for the chained form (`a ?? b` where `b` is itself a `T?`). A subject this coverage cannot
    /// type leaves the right side and the value unrecorded. A `!` reads a `T?` / `T!` and gives
    /// its payload.
    void walkTaggedPick(const gct::node_ptr_t &node, const Place &place, gct::BranchKind kind) {
        if (place.expected != nullptr) {
            recordExpected(node, place.expected);
        }
        const gct::node_ptr_t &subject = node->at(0);
        walk(subject, Place{});
        Type *subjectType                    = recordedTypeOf(subject);
        camel::core::type::TupleType *tagged = camel::core::type::asTagged(subjectType);
        // `??` on a value that cannot be null is still allowed and is built as an ordinary `??`
        // on the value put back into its nullable form (Builder::visitTaggedPickNode /
        // reopenKnownNotNull): the right side must still fit the payload and the result still
        // follows the plain/chained rule. The reopened type is the fact; the warning the old
        // builder reports stays with the builder until S4. `!!` does not reopen, and a `void`
        // subject is no value to reopen.
        if (kind == gct::BranchKind::NullThen && tagged == nullptr && subjectType != nullptr &&
            isConcrete(subjectType) && subjectType->code() != TypeCode::Void) {
            Type *reopened = camel::core::type::TupleType::nullable(subjectType);
            if (reopened != nullptr) {
                gct::TypedTree::NarrowingFacts facts;
                facts.reopened = reopened;
                recordNarrowingFacts(node, std::move(facts));
                subjectType = reopened;
                tagged      = camel::core::type::asTagged(subjectType);
            }
        }
        if (kind == gct::BranchKind::Unwrap) {
            if (tagged == nullptr || !isConcrete(subjectType)) {
                return;
            }
            Type *payload = tagged->payloadType();
            if (payload != nullptr && isConcrete(payload)) {
                recordType(node, payload);
            }
            return;
        }
        // The right side is an arm of its own (`Builder::visitTaggedPickNode`): its exec stands
        // in the payload's position, its own arm scope around it.
        const gct::node_ptr_t &armCase = node->at(1);
        const gct::node_ptr_t &exec =
            armCase != nullptr && armCase->size() > 0 ? armCase->at(0) : nullptr;
        if (exec == nullptr) {
            return;
        }
        if (tagged == nullptr || !isConcrete(subjectType)) {
            ScopeGuard scope(*this);
            walkArmBody(exec, nullptr);
            return;
        }
        Type *payload     = tagged->payloadType();
        Type *armExpected = payload != nullptr && isConcrete(payload) ? payload : nullptr;
        {
            ScopeGuard scope(*this);
            walkArmBody(exec, armExpected);
        }
        Type *fallback = recordedTypeOf(exec);
        if (armExpected == nullptr || fallback == nullptr || !isConcrete(fallback)) {
            return;
        }
        const bool plain   = armExpected->unify(fallback) != nullptr ||
                             camel::core::type::entersImplicitly(armExpected, fallback);
        const bool chained = !plain && camel::core::type::entersImplicitly(subjectType, fallback);
        if (plain) {
            recordType(node, armExpected);
        } else if (chained) {
            recordType(node, subjectType);
        }
    }

    /// A branch (`if`, `match`, `&&`, `||`): the arms stand at the branch's position, the `if`
    /// condition and the `case` guards are `bool`, and the branch's value is `void` when it hands
    /// none on, else the join of its arms' values (`Builder::visitPickNode`, `buildBranch`).
    void walkPick(const gct::node_ptr_t &node, const Place &place) {
        const auto kind = node->branchKind();
        // The narrowing a set of names takes in one arm: the payload type of a nullable `let` or
        // parameter, in the order the tests name them. A name the builder would not narrow (a
        // `var`, a non-nullable type) is absent; a payload with no concrete type is present with
        // no type, not with a guess.
        const auto narrowedFacts = [&](const std::vector<std::string> &names) {
            std::vector<gct::TypedTree::NarrowingFacts::NameType> facts;
            std::unordered_set<std::string> seen;
            for (const std::string &name : names) {
                if (!seen.insert(name).second) {
                    continue;
                }
                bool hasNarrowing = false;
                Type *type        = narrowedPayloadType(name, hasNarrowing);
                if (hasNarrowing) {
                    facts.push_back(gct::TypedTree::NarrowingFacts::NameType{name, type});
                }
            }
            return facts;
        };
        if (kind == gct::BranchKind::NullThen || kind == gct::BranchKind::ErrorThen ||
            kind == gct::BranchKind::Unwrap) {
            walkTaggedPick(node, place, kind);
            return;
        }
        if (place.expected != nullptr) {
            recordExpected(node, place.expected);
        }
        if (kind == gct::BranchKind::LogicalAnd || kind == gct::BranchKind::LogicalOr) {
            // The operands of `&&` and `||` are `bool` whatever the expression's position wants
            // (`Builder::visitConditionPickNode`, operandScope).
            Type *const boolType = Type::Bool();
            std::vector<std::string> thenNarrowed;
            std::vector<std::string> elseNarrowed;
            std::vector<camel::source::origin_id_t> thenOrigins;
            std::vector<camel::source::origin_id_t> elseOrigins;
            collectNarrowing(node->at(0), thenNarrowed, elseNarrowed, thenOrigins, elseOrigins);
            walk(node->at(0), Place{boolType, place.atFunctionBody, place.declaredExit, false});
            for (size_t i = 1; i < node->size(); ++i) {
                const gct::node_ptr_t &armCase = node->at(i);
                if (armCase != nullptr && armCase->size() > 0) {
                    const bool thenArm = armCase->caseType() == gct::CaseType::True;
                    const std::vector<std::string> &narrowed =
                        thenArm ? thenNarrowed : elseNarrowed;
                    const std::vector<camel::source::origin_id_t> &origins =
                        thenArm ? thenOrigins : elseOrigins;
                    walkArm(armCase->at(0), boolType, narrowed, origins);
                }
            }
            gct::TypedTree::NarrowingFacts narrowing;
            narrowing.thenArm = narrowedFacts(thenNarrowed);
            narrowing.elseArm = narrowedFacts(elseNarrowed);
            if (!narrowing.thenArm.empty() || !narrowing.elseArm.empty()) {
                recordNarrowingFacts(node, std::move(narrowing));
            }
            recordJoinType(node, place);
            return;
        }
        // `Cond`: an `if` (the first case is `true`) or a `match`.
        const bool ifBranch = node->size() > 1 && node->at(1) != nullptr &&
                              node->at(1)->caseType() == gct::CaseType::True;
        if (ifBranch) {
            if (conditionTestsNull(node->at(0))) {
                // An `if` whose condition compares names with `null` is a condition pick: its
                // condition is read as the branch's position, not as `bool` (or as the tag test
                // the builder makes); its arms stand at the branch's position.
                walk(
                    node->at(0),
                    Place{place.expected, place.atFunctionBody, place.declaredExit, false});
            } else {
                // The condition of an `if` is a `bool` (design principles 4.1): the position's
                // type does not reach into it.
                walk(
                    node->at(0),
                    Place{Type::Bool(), place.atFunctionBody, place.declaredExit, false});
            }
            std::vector<std::string> thenNarrowed;
            std::vector<std::string> elseNarrowed;
            std::vector<camel::source::origin_id_t> thenOrigins;
            std::vector<camel::source::origin_id_t> elseOrigins;
            collectNarrowing(node->at(0), thenNarrowed, elseNarrowed, thenOrigins, elseOrigins);
            for (size_t i = 1; i < node->size(); ++i) {
                const gct::node_ptr_t &armCase = node->at(i);
                if (armCase != nullptr && armCase->size() > 0) {
                    const bool thenArm = armCase->caseType() == gct::CaseType::True;
                    const std::vector<std::string> &narrowed =
                        thenArm ? thenNarrowed : elseNarrowed;
                    const std::vector<camel::source::origin_id_t> &origins =
                        thenArm ? thenOrigins : elseOrigins;
                    walkArm(armCase->at(0), place.expected, narrowed, origins);
                }
            }
            gct::TypedTree::NarrowingFacts narrowing;
            narrowing.thenArm = narrowedFacts(thenNarrowed);
            narrowing.elseArm = narrowedFacts(elseNarrowed);
            if (!narrowing.thenArm.empty() || !narrowing.elseArm.empty()) {
                recordNarrowingFacts(node, std::move(narrowing));
            }
        } else {
            // A `match`: the value matched is of its own type; a guard is a `bool`. A name an
            // enclosing null test narrowed is handed to the match as its reopened nullable form
            // (Builder::visitPickNode's `isNarrowedName` path); the pattern cases and the reopened
            // type are then the tagged subject's. This is a record only: the old builder still
            // reports the `KnownNotNull` warning for the reopen until S4 moves it.
            walk(node->at(0), Place{});
            Type *subjectType      = recordedTypeOf(node->at(0));
            Type *matchSubjectType = subjectType;
            // The builder reopens a narrowed name's match only when the match writes a `case
            // null`: a match without one is the ordinary match on the `T`.
            bool nullCase = false;
            for (size_t i = 1; i < node->size(); ++i) {
                const gct::node_ptr_t &caseNode = node->at(i);
                if (caseNode != nullptr && caseNode->caseType() == gct::CaseType::Value &&
                    caseNode->size() > 0 && isNullLiteral(caseNode->at(0))) {
                    nullCase = true;
                    break;
                }
            }
            if (nullCase && subjectType != nullptr && isConcrete(subjectType) &&
                subjectType->code() != TypeCode::Void &&
                camel::core::type::asTagged(subjectType) == nullptr &&
                isNarrowedValue(node->at(0))) {
                Type *reopened = camel::core::type::TupleType::nullable(subjectType);
                if (reopened != nullptr) {
                    gct::TypedTree::NarrowingFacts facts;
                    facts.reopened = reopened;
                    recordNarrowingFacts(node, std::move(facts));
                    matchSubjectType = reopened;
                }
            }
            for (size_t i = 1; i < node->size(); ++i) {
                const gct::node_ptr_t &caseNode = node->at(i);
                if (caseNode == nullptr) {
                    continue;
                }
                walkMatchCase(caseNode, matchSubjectType, place.expected, place);
            }
        }
        recordJoinType(node, place);
    }

    /// The id of the tag `written` names, read in `from`'s tags: a local declaration, a core tag
    /// of an unqualified name, or the tag an import brings. This is the one resolution the graph
    /// builder also reads (`resolveTagUse`): a qualified tag is found through the import that
    /// names its module, so two modules of one name each answer with their own tag, and the
    /// display-name registry is not asked for a program tag.
    std::optional<camel::core::tag::TagId>
    writtenTagId(const camel::core::module::Module &from, const std::string &written) const {
        return camel::compile::gir::resolveTagUse(from, from.context()->programExports(), written);
    }

    /// Whether a type's declaration carries the tag `written` names as this module writes it. A
    /// local or core tag is read from the declarations' facts directly, and before the build
    /// attaches those facts, from the tag uses written on the declaration in its module's
    /// construction tree. A tag this module cannot name is left to the build's tag answer when
    /// one is installed, and is open otherwise.
    std::optional<bool> tagAnswerForType(const std::string &written, Type *subject) const {
        if (subject == nullptr) {
            return std::nullopt;
        }
        std::optional<camel::core::tag::TagId> tagId;
        if (const auto local = module.declaredTag(written); local.has_value()) {
            tagId = *local;
        } else {
            tagId = writtenTagId(module, written);
        }
        if (!tagId.has_value()) {
            const camel::core::type::TypeCaseTagEvaluator &ask =
                camel::core::type::typeCaseTagEvaluator();
            if (ask) {
                return ask(written, subject);
            }
            return std::nullopt;
        }
        const camel::core::tag::Decl *tag = camel::core::tag::get(*tagId);
        if (tag == nullptr || tag->key == camel::core::attr::kNoKey) {
            return false;
        }
        const camel::core::module::Module *declaring = nullptr;
        const std::string *name                      = nullptr;
        if (subject->code() == TypeCode::Struct) {
            if (const camel::core::type::StructDecl *decl =
                    static_cast<const StructType *>(subject)->decl();
                decl != nullptr) {
                declaring = decl->module();
                name      = &decl->name();
            }
        } else if (
            const EnumType *enumType = camel::core::type::asEnumType(subject);
            enumType != nullptr) {
            if (const EnumDecl *decl = enumType->decl(); decl != nullptr) {
                declaring = decl->module();
                name      = &decl->name();
            }
        }
        if (declaring == nullptr || name == nullptr) {
            return false;
        }
        const camel::core::attr::AttrSetId facts =
            camel::core::tag::ofDeclaration(*declaring, Reference(*name));
        if (facts != camel::core::attr::kNoAttrs &&
            camel::core::attr::valueOf(facts, tag->key) != camel::core::attr::kNoValue) {
            return true;
        }
        // The graph builder attaches declaration tags when it declares the module, after this
        // stage walks the module. Before that, the tag uses written on the declaration are the
        // answer the build will attach.
        if (const camel::compile::name::ModuleNames *named = names.find(declaring);
            named != nullptr && named->tree != nullptr) {
            for (const auto &entry : named->declarations) {
                if (entry == nullptr) {
                    continue;
                }
                const camel::compile::name::Declaration &decl = *entry;
                if (decl.kind != camel::compile::NameKind::Type || decl.name != *name ||
                    decl.node == nullptr) {
                    continue;
                }
                const auto *uses = named->tree->tagUsesOf(decl.node);
                if (uses == nullptr) {
                    continue;
                }
                for (const gct::TagUse &use : *uses) {
                    if (const auto used = writtenTagId(*declaring, use.name);
                        used.has_value() && *used == *tagId) {
                        return true;
                    }
                }
            }
        }
        return false;
    }

    /// The three answers a `match type` case gives about a subject: it selects it, it does not,
    /// or a part of the subject the case reads has not been settled yet -- and then this case
    /// and every case after it wait. A shape pattern reads only the type's outside, a tag reads
    /// the declaration the subject names, an identity reads the whole type; a part the case does
    /// not name is never read, so a wildcard answers even for a subject nothing is known of.
    enum class CaseAnswer { No, Yes, Wait };

    /// The answer one case gives for a subject whose outside and inside may still hold
    /// unevaluated parts (`Match<rules>[]` is an array whose element the type layer does not
    /// compute here). A wildcard, or a shape the outside states, selects the case; a shape the
    /// outside rules out does not; a shape with no stated outside waits. A tag is answered from
    /// the subject's declaration, a subject that names none waits; an identity selects on an
    /// equal type, does not when both types are settled and differ or when their stated outsides
    /// differ, and waits when the subject may still become the pattern. An identity pattern whose
    /// array rank or length is left open is read by the same spelling `Builder::typeCaseMatches`
    /// uses (`T[..]` and `T[?]`).
    CaseAnswer caseAnswerFor(const gct::node_ptr_t &caseNode, Type *subject) {
        const uint16_t shapes    = camel::core::type::typeShapeBits(subject);
        const uint16_t patterns  = caseNode->typeCasePatterns();
        const bool outsideStated = typeOutsideStated(subject);
        if ((patterns & shapes) != 0) {
            return CaseAnswer::Yes;
        }
        bool wait = patterns != 0 && !outsideStated;
        for (size_t tag = 0; tag < caseNode->typeCaseTagCount(); ++tag) {
            const std::optional<bool> answer =
                tagAnswerForType(caseNode->typeCaseTagAt(tag), subject);
            if (!answer.has_value() || !outsideStated) {
                wait = true;
                continue;
            }
            if (*answer) {
                return CaseAnswer::Yes;
            }
        }
        for (size_t identity = 0; identity < caseNode->typeCaseTypeCount(); ++identity) {
            Type *pattern = substituteTypeVars(caseNode->typeCaseTypeAt(identity), typeBindings_);
            if (pattern == nullptr || containsTypeVar(pattern)) {
                // A pattern that still names a type this instance does not bind is not read
                // here: the selection stays open rather than skipping the arm, which would read
                // as "this case does not select the subject".
                return CaseAnswer::Wait;
            }
            // An identity pattern is exact (`case f32` does not select `f64`), except for an
            // array whose rank or length the pattern leaves open: `T[..]` selects an array of
            // any rank of that element type, the zero rank (the element itself) included, and
            // `T[?]` a rank-one array of that element type whatever its length. This is the
            // spelling `Builder::typeCaseMatches` reads.
            if (pattern->openRank()) {
                auto *want = static_cast<ArrayType *>(pattern);
                if (subject->equals(want->elemType())) {
                    return CaseAnswer::Yes;
                }
                if (subject->code() == TypeCode::Array) {
                    auto *have = static_cast<ArrayType *>(subject);
                    if (have->elemType()->equals(want->elemType())) {
                        return CaseAnswer::Yes;
                    }
                    if (isConcrete(have->elemType())) {
                        // The element is settled and differs: no rank makes it the pattern.
                        continue;
                    }
                    wait = true;
                    continue;
                }
                if (isConcrete(subject)) {
                    continue;
                }
                wait = true;
                continue;
            }
            if (pattern->code() == TypeCode::Array) {
                auto *want = static_cast<ArrayType *>(pattern);
                if (!want->anyRank() && want->rank() == 1 && want->extents()[0].isUnknown() &&
                    subject->code() == TypeCode::Array) {
                    auto *have = static_cast<ArrayType *>(subject);
                    if (!have->anyRank() && have->rank() == 1 &&
                        have->elemType()->equals(want->elemType())) {
                        return CaseAnswer::Yes;
                    }
                }
            }
            if (subject->equals(pattern)) {
                return CaseAnswer::Yes;
            }
            if (!outsideStated || !typeOutsideStated(pattern)) {
                wait = true;
                continue;
            }
            if (isConcrete(subject) && isConcrete(pattern)) {
                // Both types are settled and they are not equal: this pattern cannot match.
                continue;
            }
            if (subject->code() != pattern->code()) {
                // The stated outsides differ, so the pattern cannot match whichever way the
                // open parts fall.
                continue;
            }
            wait = true;
        }
        return wait ? CaseAnswer::Wait : CaseAnswer::No;
    }

    /// The case a value-level `match type` selects. Returns null when the selection is still
    /// open -- a case whose answer waits, or one this reading cannot answer (a guard that needs
    /// a value, a tag whose answer is absent) -- so an open selection records no type rather
    /// than guessing one. A subject whose type layer evaluation stops at an unevaluated part
    /// (`Match<rules>[]` whose element is the build's) is read by what its outside states. A
    /// guard that is a predicate of type constants is answered here the way a declaration's
    /// `when` condition is, so the arm it selects has a type like any other. Shape and identity
    /// patterns are the type layer's; pack and array patterns this reading does not spell and
    /// leave no case selected.
    const gct::Node *selectedTypeMatchCase(const gct::node_ptr_t &node) {
        if (node == nullptr || node->size() < 2 || node->at(0) == nullptr) {
            return nullptr;
        }
        Type *subject = resolveTypeOf(node->at(0)->dataType(), node->at(0));
        if (subject == nullptr) {
            // The type layer states none of it: what is written here, with this walk's bindings
            // applied, is what the cases are read against when it holds no `typeof` the walk
            // could not name. A `typeof` placeholder left open is a type this stage does not
            // state, not an unevaluated one.
            Type *written = substituteTypeVars(node->at(0)->dataType(), typeBindings_);
            if (written == nullptr || gct::hasTypeOfPlaceholder(written)) {
                return nullptr;
            }
            subject = written;
        }
        for (size_t i = 1; i < node->size(); ++i) {
            const gct::node_ptr_t &caseNode = node->at(i);
            if (caseNode == nullptr || caseNode->type() != gct::NodeKind::TCASE) {
                continue;
            }
            const CaseAnswer answer = caseAnswerFor(caseNode, subject);
            if (answer == CaseAnswer::Wait) {
                return nullptr;
            }
            if (answer == CaseAnswer::No) {
                continue;
            }
            if (const gct::node_ptr_t caseGuard = tree.caseGuardOf(caseNode);
                caseGuard != nullptr) {
                // A guarded case selects the subject only when its guard holds (design principles
                // 7.5). The guard is read as a declaration's `when` condition is: the checker walks
                // it with this instance's type variables bound and publishes what its predicate
                // calls answer, so the shared evaluator can decide it from those records. The
                // answer selects the arm (true) or sends the subject on to the case written after
                // it (false); a guard the evaluator cannot read leaves the selection open, as
                // before, so nothing is recorded on a guess.
                ConstantBindings known;
                known.types             = typeBindings_;
                const bool outerPublish = publishConditionRecords_;
                const OracleAnswer answer =
                    TypeConditionOracle(*this).condition(caseGuard, nullptr, &known);
                publishConditionRecords_ = outerPublish;
                if (answer == OracleAnswer::Holds) {
                    return caseNode;
                }
                if (answer == OracleAnswer::Fails) {
                    continue;
                }
                return nullptr;
            }
            return caseNode;
        }
        return nullptr;
    }

    /// `match type T { case ... => ... }`: the arms' values are the static forms the normal pass
    /// leaves to the builder, so they are read with the instance's type variables bound and only
    /// their operator identities are kept. The subject is a type, not an expression. When the
    /// subject and the selected case are known, the value's type is the selected arm's type, so
    /// an omitted function result whose body is this value can be read from the checked copy.
    void walkTypeMatch(const gct::node_ptr_t &node, const Place &place) {
        PrivateBodyGuard guard(*this);
        if (place.expected != nullptr) {
            recordExpected(node, place.expected);
        }
        // A `typeof` written in the subject type is answered here, under the static expansion
        // round path (or the empty path of a match type outside one), so the builder reads the
        // checker's type instead of inferring it. The case patterns below are walked as before.
        if (node->size() > 0 && node->at(0) != nullptr &&
            gct::hasTypeOfPlaceholder(node->at(0)->dataType())) {
            StaticTypeWalkScope typeWalk(*this);
            (void)resolveTypeOf(node->at(0)->dataType(), node->at(0));
        }
        const gct::Node *selected = selectedTypeMatchCase(node);
        Type *selectedResult      = nullptr;
        uint32_t caseIndex        = 0;
        // The arm this stage selected, by the round the match stands in: the graph builder builds
        // that arm and decides nothing about a guard itself (`TypedNode::typeMatchRoundCases`).
        if (selected != nullptr) {
            if (gct::TypedTree::TypedNode *record = writableRecord(node); record != nullptr) {
                record->typeMatchRoundCases[typeOfRounds_] = const_cast<gct::Node *>(selected);
            }
        }
        for (size_t i = 1; i < node->size(); ++i) {
            const gct::node_ptr_t &caseNode = node->at(i);
            if (caseNode == nullptr || caseNode->type() != gct::NodeKind::TCASE) {
                continue;
            }
            const uint32_t arm = caseIndex++;
            // The guard is read before an arm is selected, in the round the match itself is in;
            // the arm's body is its own round, the one the builder builds the selected arm in.
            if (const gct::node_ptr_t caseGuard = tree.caseGuardOf(caseNode);
                caseGuard != nullptr) {
                walk(
                    caseGuard,
                    Place{Type::Bool(), place.atFunctionBody, place.declaredExit, false});
            }
            if (caseNode->size() > 0) {
                const bool unselected = selected != nullptr && caseNode != selected;
                if (unselected) {
                    ++typeMatchUnselected_;
                }
                TypeOfRoundScope armRound(*this, node, arm);
                // An arm's body stands at the position of the match (Builder::visitBodyNode gives
                // the arm the match's position as its tail): an expression body takes that
                // expectation through walk, a block's tail statement through walkExec.
                if (caseNode->at(0) != nullptr && caseNode->at(0)->type() == gct::NodeKind::EXEC) {
                    walkExec(caseNode->at(0), place, place.expected);
                } else {
                    walk(caseNode->at(0), place);
                }
                if (caseNode == selected) {
                    // The selected arm's value is its body's recorded type, read in the arm's
                    // own round, and it is the type of the match the builder reads. A body that
                    // ends in a `return` states no type of its own: the value it hands on is the
                    // returned value's (`return` in an arm gives the arm's value, not only the
                    // function's).
                    Type *result = recordedTypeOf(caseNode->at(0));
                    if (!isConcrete(result)) {
                        gct::node_ptr_t tail = caseNode->at(0);
                        while (tail != nullptr && tail->type() == gct::NodeKind::EXEC &&
                               tail->size() > 0) {
                            if (Type *recorded = recordedTypeOf(tail); isConcrete(recorded)) {
                                result = recorded;
                                break;
                            }
                            tail = tail->back();
                        }
                        Type *returned = nullptr;
                        if (tail != nullptr && tail->type() == gct::NodeKind::EXIT &&
                            tail->exitType() == ExitType::Return && tail->size() > 0) {
                            returned = recordedValueTypeOf(tail->at(0));
                        }
                        if (isConcrete(returned)) {
                            result = returned;
                        }
                    }
                    if (isConcrete(result)) {
                        selectedResult = result;
                    }
                }
                if (unselected) {
                    --typeMatchUnselected_;
                }
            }
        }
        if (selected != nullptr && selected->size() > 0 && selectedResult != nullptr) {
            recordType(node, selectedResult);
        }
    }

    /// The declaration node of a type written in this module's construction tree, or null. A
    /// type a module declares has its field tags recorded beside this node; an imported type's
    /// declaration lives in the other module's tree, which is not this one's to read.
    gct::node_ptr_t typeDeclarationNode(const std::string &name) const {
        const gct::node_ptr_t root = tree.root();
        if (root == nullptr) {
            return nullptr;
        }
        std::unordered_set<const gct::Node *> seen;
        std::function<gct::node_ptr_t(const gct::node_ptr_t &)> find =
            [&](const gct::node_ptr_t &node) -> gct::node_ptr_t {
            if (node == nullptr || !seen.insert(node).second) {
                return nullptr;
            }
            if (node->type() == gct::NodeKind::DECL && node->name() == name && node->size() > 0 &&
                node->at(0) != nullptr && node->at(0)->type() == gct::NodeKind::TYPE) {
                return node;
            }
            // Types are not declared inside function bodies; skip those while looking for a
            // declaration written in a namespace block.
            if (node->type() == gct::NodeKind::FUNC) {
                return nullptr;
            }
            for (size_t i = 0; i < node->size(); ++i) {
                if (gct::node_ptr_t found = find(node->at(i)); found != nullptr) {
                    return found;
                }
            }
            return nullptr;
        };
        return find(root);
    }

    /// The tags of a field's `tags` record for the round at `index`: their types and, when the
    /// written arguments are compile-time data, their values. `known` is false when the field's
    /// declaration cannot answer here (the subject is still a type variable, or its declaration
    /// is not in this module's tree). A concrete subject with no tags -- including one whose type
    /// is not a struct, and a type declared in another module -- has no tags, which is what the
    /// graph builder gives it.
    FieldTagCollection collectFieldTags(Type *subject, size_t index) {
        FieldTagCollection out;
        if (subject == nullptr || !isConcrete(subject)) {
            return out;
        }
        out.known = true;
        if (subject->code() != TypeCode::Struct) {
            return out;
        }
        const camel::core::type::StructDecl *decl = tt::as_ptr<StructType>(subject)->decl();
        if (decl == nullptr || decl->module() != &module) {
            return out;
        }
        const gct::node_ptr_t declaration = typeDeclarationNode(decl->name());
        if (declaration == nullptr) {
            out.known = false;
            return out;
        }
        const auto *fieldTags = tree.fieldTagUsesOf(declaration);
        if (fieldTags == nullptr) {
            return out;
        }
        const auto found = fieldTags->find(index);
        if (found == fieldTags->end()) {
            return out;
        }
        std::unordered_set<std::string> names;
        std::unordered_set<camel::core::tag::TagId> seen;
        for (const gct::TagUse &use : found->second) {
            seen.clear();
            collectFieldTagUse(module, use, out.tags, names, seen);
        }
        // The graph builder reads the field's facts in the order their qualified tag names
        // sort; the type of `tags` uses that same order.
        std::stable_sort(out.tags.begin(), out.tags.end(), [](const auto &left, const auto &right) {
            return left.qualified < right.qualified;
        });
        return out;
    }

    /// The struct type of a field's `tags` for the round at `index`, or null when the field's
    /// declaration cannot answer here.
    Type *fieldTagsType(Type *subject, size_t index) {
        FieldTagCollection collected = collectFieldTags(subject, index);
        if (!collected.known) {
            return nullptr;
        }
        std::vector<field_tags::Tag> tags;
        tags.reserve(collected.tags.size());
        for (auto &entry : collected.tags) {
            tags.push_back(std::move(entry.tag));
        }
        return field_tags::tagsType(tags);
    }

    /// The value of a field's `tags` for the round at `index`, or null when the field's declaration
    /// cannot answer or a written argument is not compile-time data the checker can read.
    camel::core::data::data_ptr_t fieldTagsValue(Type *subject, size_t index) {
        FieldTagCollection collected = collectFieldTags(subject, index);
        if (!collected.known) {
            return nullptr;
        }
        std::vector<field_tags::Tag> tags;
        tags.reserve(collected.tags.size());
        camel::core::data::StructDataFactory record;
        for (auto &entry : collected.tags) {
            if (entry.value == nullptr) {
                return nullptr;
            }
            tags.push_back(entry.tag);
            record.add(entry.tag.name, entry.value);
        }
        Type *type = field_tags::tagsType(tags);
        auto value = record.buildAs(tt::as_ptr<StructType>(type));
        if (value == nullptr) {
            value = record.build();
        }
        return value;
    }

    /// A static fold: its state's initial values, its walked shape and its body in each round.
    /// The body is in a state scope and a round scope of its own, with the round's value and
    /// field type bound under the names the head wrote.
    size_t staticRoundLimit() const {
        return camel::execute::staticRoundLimit(module.context().get());
    }

    /// The compile-time sequence a static head's operand writes out, read under the checker's own
    /// names and values. Its rounds are the sequence's compile-time elements; a call or a name the
    /// checker's view does not hold gives none. A sequence past the static rounds limit is also
    /// none for the checker: the loop is checked as one any-round, and the builder reports the
    /// limit where the loop must be evaluated.
    std::optional<camel::compile::const_eval::StaticSequence>
    foldedSequenceOf(const gct::node_ptr_t &operand) {
        if (operand == nullptr) {
            return std::nullopt;
        }
        camel::compile::const_eval::ConstEvalScope scope;
        scope.module = &module;
        scope.tree   = &tree;
        scope.round  = generics != nullptr ? &generics->roundPath : nullptr;
        auto view    = std::make_shared<CheckerConstView>(this);
        view->scope  = &scope;
        scope.view   = view;
        try {
            CheckerSequenceScope adapter(this, &scope);
            std::optional<camel::compile::const_eval::StaticSequence> sequence =
                camel::compile::const_eval::staticLoopSequenceOf(operand, adapter);
            if (sequence.has_value() && sequence->rounds() > staticRoundLimit()) {
                return std::nullopt;
            }
            return sequence;
        } catch (const camel::compile::const_eval::EvalFailure &) {
            return std::nullopt;
        }
    }

    /// The rounds a `static for ... in indices <operand>` or `static loop ... for i in indices
    /// <operand>` has when the operand's type states them: a tuple's arity, or an array's first
    /// extent. An array whose extent is not constant states its positions through its value, which
    /// the shared sequence reader counts. A count the checker cannot read gives none, and the form
    /// is walked as one any-round.
    std::optional<size_t> indexRoundsOf(const gct::node_ptr_t &operand, Type *operandType) {
        if (operandType == nullptr) {
            return std::nullopt;
        }
        if (operandType->code() == TypeCode::Tuple &&
            camel::core::type::tree::isInternal(operandType)) {
            const auto count = camel::core::type::tree::arity(operandType);
            if (!count.has_value() || *count > staticRoundLimit()) {
                return std::nullopt;
            }
            return count;
        }
        if (operandType->code() == TypeCode::Array) {
            const auto *arrayType = static_cast<const camel::core::type::ArrayType *>(operandType);
            if (!arrayType->anyRank() && !arrayType->extents().empty() &&
                arrayType->extents()[0].isConstant()) {
                const size_t count = static_cast<size_t>(arrayType->extents()[0].constant());
                if (count > staticRoundLimit()) {
                    return std::nullopt;
                }
                return count;
            }
            const std::optional<camel::compile::const_eval::StaticSequence> sequence =
                foldedSequenceOf(operand);
            if (sequence.has_value() && !sequence->byElements()) {
                return sequence->rounds();
            }
        }
        return std::nullopt;
    }

    void walkStaticLoop(const gct::node_ptr_t &node, const Place &place) {
        PrivateBodyGuard guard(*this);
        if (place.expected != nullptr) {
            recordExpected(node, place.expected);
        }
        StaticTypeWalkScope staticWalk(*this);
        const bool byIndices    = node->staticLoopIndices();
        const bool bySequence   = node->staticLoopSequence();
        const bool byFields     = !byIndices && !bySequence;
        const size_t stateCount = node->staticLoopStateCount();
        std::vector<Type *> stateTypes(stateCount, nullptr);
        std::vector<bool> stated(stateCount, false);
        // The first values stand outside the state's names, as the builder evaluates them.
        for (size_t j = 0; j < stateCount; ++j) {
            const gct::node_ptr_t initial = node->staticLoopInitial(j);
            const gct::node_ptr_t written = node->staticLoopStateType(j);
            Type *writtenType =
                written != nullptr ? resolveTypeOf(written->dataType(), written) : nullptr;
            stated[j] = written != nullptr && writtenType != nullptr;
            walk(initial, Place{writtenType, false, place.declaredExit, false});
            // The state's type is the value the first value stands for, read the way a `loop`'s
            // state type is read: an operand block hands on the literal it builds.
            stateTypes[j] = writtenType != nullptr ? writtenType : valueTypeOf(initial);
        }
        const gct::node_ptr_t operand = node->staticLoopOperand();
        const gct::node_ptr_t body    = node->staticLoopBody();
        const std::string &valueName  = node->staticLoopValueName();
        const std::string &typeName   = node->staticLoopTypeName();
        const std::string &tagsName   = node->staticLoopTagsName();
        std::vector<Type *> fieldTypes;
        std::vector<Type *> fieldTagsTypes;
        std::vector<Type *> roundTypes;
        bool fieldRoundsKnown    = false;
        bool sequenceRoundsKnown = false;
        bool indexRoundsKnown    = false;
        Type *fieldSubject       = nullptr;
        std::optional<camel::compile::const_eval::StaticSequence> knownSequence;
        if (byFields) {
            Type *subject = operand != nullptr && operand->type() == gct::NodeKind::TYPE
                                ? resolveTypeOf(operand->dataType(), operand)
                                : nullptr;
            fieldSubject  = subject;
            if (subject != nullptr) {
                if (const auto count = loops::staticMemberCount(subject);
                    count.has_value() && *count <= staticRoundLimit()) {
                    fieldRoundsKnown = true;
                    for (size_t i = 0; i < *count; ++i) {
                        fieldTypes.push_back(loops::staticMemberType(subject, i));
                    }
                } else {
                    // An unknown subject or a count past the static rounds limit is walked as one
                    // any-round here; the builder reports the limit at the loop.
                    fieldTypes.push_back(nullptr);
                }
            } else {
                fieldTypes.push_back(nullptr);
            }
            const bool bindsTags = !tagsName.empty() && tagsName != "_";
            fieldTagsTypes.reserve(fieldTypes.size());
            for (size_t i = 0; i < fieldTypes.size(); ++i) {
                fieldTagsTypes.push_back(bindsTags ? fieldTagsType(subject, i) : nullptr);
            }
        } else {
            Type *operandType = nullptr;
            if (operand != nullptr && operand->type() != gct::NodeKind::TYPE) {
                walk(operand, Place{});
                operandType = typeOfExpression(operand);
                publishType(operand, operandType);
            }
            if (byIndices) {
                // A tuple's positions are known when its arity is, and an array's when its extent
                // is set; each round is one position. Only an operand whose count cannot be read
                // is walked as one any-round.
                if (const std::optional<size_t> count = indexRoundsOf(operand, operandType);
                    count.has_value()) {
                    indexRoundsKnown = true;
                    roundTypes.assign(*count, Type::Int64());
                }
                if (!indexRoundsKnown) {
                    roundTypes.push_back(Type::Int64());
                }
            } else {
                // The rounds a sequence written out gives are its compile-time elements: the
                // shared sequence reader counts them under the checker's own names and values,
                // and each round's name is that element, so a key in the body reads it.
                if (const std::optional<camel::compile::const_eval::StaticSequence> sequence =
                        foldedSequenceOf(operand);
                    sequence.has_value() && !sequence->byElements()) {
                    sequenceRoundsKnown = true;
                    knownSequence       = sequence;
                    for (size_t i = 0; i < knownSequence->rounds(); ++i) {
                        const camel::core::data::data_ptr_t value = knownSequence->valueAt(i);
                        Type *type = value != nullptr && value->type() != nullptr
                                         ? value->type()
                                         : knownSequence->elementType;
                        roundTypes.push_back(type);
                    }
                }
                if (!sequenceRoundsKnown) {
                    // The round type is read from the type the sequence returns, never from the
                    // operand's spelling. `Range` is not a TypeCode; its shape (start/stop nullable
                    // ints and an int step -- the kernel's `isRangeValueType`) says the rounds are
                    // its integer positions. An array gives its element type, a tuple one round per
                    // component, and anything the stage cannot type leaves the rounds undecided --
                    // a function called `range` or an interval is not decided by how it is written.
                    if (operandType != nullptr && loops::isRangeType(operandType)) {
                        roundTypes.push_back(Type::Int64());
                    } else if (operandType != nullptr && operandType->code() == TypeCode::Array) {
                        roundTypes.push_back(
                            static_cast<camel::core::type::ArrayType *>(operandType)->elemType());
                    } else if (operandType != nullptr && operandType->code() == TypeCode::Tuple) {
                        if (const auto count = camel::core::type::tree::arity(operandType);
                            count.has_value()) {
                            sequenceRoundsKnown = true;
                            for (size_t i = 0; i < *count; ++i) {
                                roundTypes.push_back(
                                    camel::core::type::tree::childType(operandType, i));
                            }
                        }
                    }
                }
            }
        }
        ScopeGuard stateScope(*this);
        for (size_t j = 0; j < stateCount; ++j) {
            const std::string &name = node->staticLoopStateName(j);
            if (!name.empty() && name != "_") {
                // A state's value is a typing of the loop, not a compile-time name: a state is
                // bound as one and is no static key.
                Binding state;
                state.type   = stateTypes[j];
                state.record = bindingRecord(BindingRef::Kind::LoopState, node, false);
                scopes_.back().values[name] = state;
            }
        }
        const auto walkRound = [&](Type *roundType,
                                   Type *fieldType,
                                   uint32_t roundIndex,
                                   Type *tagsType,
                                   std::optional<size_t> indexValue         = std::nullopt,
                                   camel::core::data::data_ptr_t roundValue = nullptr) {
            TypeOfRoundScope round(*this, node, roundIndex);
            ScopeGuard roundScope(*this);
            if (!valueName.empty() && valueName != "_") {
                if (indexValue.has_value()) {
                    scopes_.back().values[valueName] = staticIndexBinding(*indexValue);
                } else if (roundValue != nullptr) {
                    scopes_.back().values[valueName] =
                        staticDataBinding(roundType, std::move(roundValue));
                } else {
                    // A round whose element the checker knows no value for: the round's known
                    // number still names the element, bound as one, and is no static key. An
                    // any-round walk leaves the name unbound for the builder's own expansion.
                    Binding element;
                    element.type = roundType;
                    if (roundIndex != gct::TypedTree::TypeOfRound::kAnyRound) {
                        element.record = bindingRecord(BindingRef::Kind::LoopElement, node, false);
                    }
                    scopes_.back().values[valueName] = element;
                }
            }
            if (!tagsName.empty() && tagsName != "_") {
                camel::core::data::data_ptr_t tagsValue =
                    fieldSubject != nullptr && tagsType != nullptr
                        ? fieldTagsValue(fieldSubject, roundIndex)
                        : nullptr;
                if (tagsValue != nullptr) {
                    scopes_.back().values[tagsName] = staticDataBinding(tagsType, tagsValue);
                } else {
                    scopes_.back().values[tagsName] = Binding{tagsType, {}};
                }
            }
            TypeBindingGuard typeBinding(*this, typeName, fieldType);
            walk(body, Place{nullptr, place.atFunctionBody, place.declaredExit, false});
        };
        if (byFields) {
            for (size_t i = 0; i < fieldTypes.size(); ++i) {
                const std::string memberName = fieldRoundsKnown && fieldSubject != nullptr
                                                   ? loops::staticMemberName(fieldSubject, i)
                                                   : std::string();
                walkRound(
                    Type::String(),
                    fieldTypes[i],
                    fieldRoundsKnown ? static_cast<uint32_t>(i)
                                     : gct::TypedTree::TypeOfRound::kAnyRound,
                    fieldTagsTypes[i],
                    std::nullopt,
                    memberName.empty()
                        ? nullptr
                        : std::make_shared<camel::core::data::StringData>(memberName));
            }
        } else if (byIndices) {
            if (indexRoundsKnown) {
                for (size_t i = 0; i < roundTypes.size(); ++i) {
                    walkRound(Type::Int64(), nullptr, static_cast<uint32_t>(i), nullptr, i);
                }
            } else {
                walkRound(Type::Int64(), nullptr, gct::TypedTree::TypeOfRound::kAnyRound, nullptr);
            }
        } else {
            for (size_t i = 0; i < roundTypes.size(); ++i) {
                const camel::core::data::data_ptr_t roundValue =
                    knownSequence.has_value() && i < knownSequence->rounds()
                        ? knownSequence->valueAt(i)
                        : nullptr;
                walkRound(
                    roundTypes[i],
                    nullptr,
                    sequenceRoundsKnown ? static_cast<uint32_t>(i)
                                        : gct::TypedTree::TypeOfRound::kAnyRound,
                    nullptr,
                    std::nullopt,
                    roundValue);
            }
        }
        // A static fold's facts: its declared states and its round types, in round order. A
        // `for n, F in fields T` round's value is the field's name; a `for j in indices` round's
        // value is its index. A static fold hands out the sequence of its states after the
        // rounds, as a run-time fold does, so its delivery is not a stream. The facts go into
        // the overlay with the rest of this static form's records; the counters read the record
        // once.
        std::vector<Type *> elements;
        if (byFields) {
            elements.assign(fieldTypes.size(), Type::String());
        } else {
            elements = roundTypes;
        }
        gct::TypedTree::LoopFacts facts;
        facts.stream   = false;
        facts.elements = std::move(elements);
        facts.states.reserve(stateCount);
        for (size_t j = 0; j < stateCount; ++j) {
            facts.states.push_back(gct::TypedTree::LoopStateFact{node, stateTypes[j], false});
        }
        recordLoopFacts(node, std::move(facts));
        // A fold's value is the sequence of the states after its rounds, as a run-time fold's is:
        // one item per round, the state itself or the states as a tuple when there are several,
        // the initial value not among them and no round an empty sequence. The body stays
        // private, but the value's type is what an enclosing expression reads as an operand, so
        // it is published where the builder looks -- as the sequence type is above.
        if (stateCount > 0) {
            bool statedValue = true;
            for (size_t j = 0; j < stateCount; ++j) {
                if (!isConcrete(stateTypes[j]) || containsTypeVar(stateTypes[j])) {
                    statedValue = false;
                    break;
                }
            }
            if (statedValue) {
                Type *elementType = loops::singleOrTuple(stateTypes);
                Type *valueType   = elementType != nullptr ? loops::arrayOf(elementType) : nullptr;
                if (valueType != nullptr) {
                    recordType(node, valueType);
                    publishType(node, valueType);
                }
            }
        }
    }

    /// A `static for` used as a value is the tuple of its rounds' values, the pack a spread
    /// `...` expands at a call. Each round's value is the type the walk recorded for the body;
    /// an open or unrecorded round leaves the pack unrecorded, as for a comprehension.
    void recordStaticForPack(const gct::node_ptr_t &node, const std::vector<Type *> &types) {
        for (Type *type : types) {
            if (type == nullptr || !isConcrete(type) || containsTypeVar(type)) {
                return;
            }
        }
        if (Type *pack = TupleType::create(types)) {
            recordType(node, pack);
        }
    }

    /// A `static for` used by a comprehension: each round's body sees the walked entry under the
    /// head's names. A static fold over a sequence also walks a `static for` over a constant
    /// tuple's positions, where the entry's type is the position's.
    void walkStaticFor(const gct::node_ptr_t &node, const Place &place) {
        PrivateBodyGuard guard(*this);
        if (place.expected != nullptr) {
            recordExpected(node, place.expected);
        }
        StaticTypeWalkScope staticWalk(*this);
        const bool byIndices          = node->staticForIndices();
        const gct::node_ptr_t operand = node->staticForOperand();
        const gct::node_ptr_t body    = node->staticForBody();
        const std::string &valueName  = node->staticForValueName();
        const std::string &typeName   = node->staticForTypeName();
        const std::string &tagsName   = node->staticForTagsName();
        if (byIndices) {
            Type *operandType = nullptr;
            if (operand != nullptr && operand->type() != gct::NodeKind::TYPE) {
                walk(operand, Place{});
                operandType = typeOfExpression(operand);
                publishType(operand, operandType);
            }
            // A tuple operand has one round per position, the same rounds the graph builder
            // expands, and an array operand one per position of its extent; a count the checker
            // cannot read stays one any-round. Each known round binds the head's name to its
            // position, so an access keyed by it has a type.
            const std::optional<size_t> indexCount = indexRoundsOf(operand, operandType);
            std::vector<Type *> roundTypes;
            const auto walkOne = [&](std::optional<size_t> indexValue) {
                TypeOfRoundScope round(
                    *this,
                    node,
                    indexValue.has_value() ? static_cast<uint32_t>(*indexValue)
                                           : gct::TypedTree::TypeOfRound::kAnyRound);
                ScopeGuard roundScope(*this);
                if (!valueName.empty() && valueName != "_") {
                    scopes_.back().values[valueName] = indexValue.has_value()
                                                           ? staticIndexBinding(*indexValue)
                                                           : Binding{Type::Int64(), {}};
                }
                if (!tagsName.empty() && tagsName != "_") {
                    scopes_.back().values[tagsName] = Binding{nullptr, {}};
                }
                walk(body, Place{nullptr, place.atFunctionBody, place.declaredExit, false});
                if (indexCount.has_value()) {
                    roundTypes.push_back(recordedTypeOf(body));
                }
            };
            if (indexCount.has_value()) {
                for (size_t i = 0; i < *indexCount; ++i) {
                    walkOne(i);
                }
                recordStaticForPack(node, roundTypes);
            } else {
                walkOne(std::nullopt);
            }
            return;
        }
        Type *subject = operand != nullptr && operand->type() == gct::NodeKind::TYPE
                            ? resolveTypeOf(operand->dataType(), operand)
                            : nullptr;
        std::vector<Type *> fieldTypes;
        bool fieldRoundsKnown = false;
        if (subject != nullptr) {
            if (const auto count = loops::staticMemberCount(subject); count.has_value()) {
                fieldRoundsKnown = true;
                for (size_t i = 0; i < *count; ++i) {
                    fieldTypes.push_back(loops::staticMemberType(subject, i));
                }
            } else {
                fieldTypes.push_back(nullptr);
            }
        } else {
            fieldTypes.push_back(nullptr);
        }
        std::vector<Type *> roundTypes;
        for (size_t i = 0; i < fieldTypes.size(); ++i) {
            TypeOfRoundScope round(
                *this,
                node,
                fieldRoundsKnown ? static_cast<uint32_t>(i)
                                 : gct::TypedTree::TypeOfRound::kAnyRound);
            ScopeGuard roundScope(*this);
            if (!valueName.empty() && valueName != "_") {
                if (fieldRoundsKnown && subject != nullptr) {
                    const std::string memberName     = loops::staticMemberName(subject, i);
                    scopes_.back().values[valueName] = staticDataBinding(
                        Type::String(),
                        std::make_shared<camel::core::data::StringData>(memberName));
                } else {
                    scopes_.back().values[valueName] = Binding{Type::String(), {}};
                }
            }
            if (!tagsName.empty() && tagsName != "_") {
                Type *tagsType = fieldTagsType(subject, i);
                camel::core::data::data_ptr_t tagsValue =
                    fieldRoundsKnown && subject != nullptr ? fieldTagsValue(subject, i) : nullptr;
                if (tagsValue != nullptr) {
                    scopes_.back().values[tagsName] = staticDataBinding(tagsType, tagsValue);
                } else {
                    scopes_.back().values[tagsName] = Binding{tagsType, {}};
                }
            }
            TypeBindingGuard typeBinding(*this, typeName, fieldTypes[i]);
            walk(body, Place{nullptr, place.atFunctionBody, place.declaredExit, false});
            if (fieldRoundsKnown) {
                roundTypes.push_back(recordedTypeOf(body));
            }
        }
        if (fieldRoundsKnown) {
            recordStaticForPack(node, roundTypes);
        }
    }

    /// A comprehension's value type: the pack its rounds' values make. A struct comprehension
    /// names its fields from the walked type, a tuple comprehension keeps the rounds' order; each
    /// round's value is the type the walk recorded for the round's body. A `match type` arm whose
    /// result is such a value states the type it gives from this record
    /// (`case struct => {static for ...}`), and the graph builder fills the pack from the round
    /// values and reads its type here instead of making the struct or tuple again.
    ///
    /// A shape comprehension (`T { static for ... }`) is a comprehension whose head names the
    /// shape, not the members: the members are the rounds' values (design principles 7.5), so its
    /// pack is read the same way, with the field names, the kind and the round count taken from
    /// the shape it writes. Recording the written shape itself would state `T`'s member types
    /// where the value has the rounds' -- for `tree_map` an unmapped tree where the mapped one
    /// stands. The shape is the fallback the walk records before this runs, for rounds the walk
    /// states no value type for. A round whose value the walk did not state, and an open walked
    /// type, leave the pack unrecorded.
    void
    recordStaticComprehensionPack(const gct::node_ptr_t &node, const gct::node_ptr_t &generator) {
        if (node == nullptr || generator == nullptr || generator->staticForBody() == nullptr) {
            return;
        }
        const bool isStruct           = node->comprehensionIsStruct();
        const bool byIndices          = generator->staticForIndices();
        const bool sameShape          = node->comprehensionSameShape();
        const gct::node_ptr_t operand = generator->staticForOperand();
        // A struct comprehension names its fields from the walked type; positions have no
        // names to give (the builder refuses that form), so it states no pack here. A shape
        // comprehension names them from the shape it writes, whatever the rounds iterate.
        if (isStruct && byIndices && !sameShape) {
            return;
        }
        Type *subject     = nullptr;
        size_t roundCount = 0;
        if (sameShape) {
            const gct::node_ptr_t shape = node->comprehensionShapeType();
            if (shape == nullptr) {
                return;
            }
            if (gct::hasTypeOfPlaceholder(shape->dataType())) {
                (void)resolveTypeOf(shape->dataType(), shape);
            }
            subject = resolveTypeOf(shape->dataType(), shape);
            if (subject == nullptr || containsTypeVar(subject)) {
                return;
            }
        }
        if (byIndices) {
            Type *operandType = operand != nullptr && operand->type() != gct::NodeKind::TYPE
                                    ? typeOfExpression(operand)
                                    : nullptr;
            const std::optional<size_t> count = indexRoundsOf(operand, operandType);
            if (!count.has_value()) {
                return;
            }
            roundCount = *count;
        } else {
            if (subject == nullptr) {
                subject = operand != nullptr && operand->type() == gct::NodeKind::TYPE
                              ? resolveTypeOf(operand->dataType(), operand)
                              : nullptr;
            }
            if (subject == nullptr || containsTypeVar(subject)) {
                return;
            }
            const std::optional<size_t> count = loops::staticMemberCount(subject);
            if (!count.has_value()) {
                return;
            }
            roundCount = *count;
        }
        std::vector<Type *> types;
        types.reserve(roundCount);
        for (size_t i = 0; i < roundCount; ++i) {
            Type *valueType = nullptr;
            {
                TypeOfRoundScope round(*this, generator, static_cast<uint32_t>(i));
                valueType = recordedTypeOf(generator->staticForBody());
            }
            if (!isConcrete(valueType) || containsTypeVar(valueType)) {
                return;
            }
            types.push_back(valueType);
        }
        Type *pack = nullptr;
        // A comprehension written with a shape takes the kind from the shape (`T { ... }`), not
        // from the way it is written: a struct shape makes a struct of the rounds' values.
        const bool structPack =
            isStruct || (sameShape && subject != nullptr && subject->code() == TypeCode::Struct);
        if (structPack) {
            camel::core::type::StructTypeFactory fields;
            for (size_t i = 0; i < roundCount; ++i) {
                if (!fields.add(camel::core::type::tree::childName(subject, i), types[i])) {
                    return;
                }
            }
            pack = fields.build();
        } else {
            pack = TupleType::create(std::move(types));
        }
        if (pack != nullptr) {
            recordType(node, pack);
        }
    }

    /// A comprehension wraps its `static for`; the generator is the value-producing part.
    void walkStaticComprehension(const gct::node_ptr_t &node, const Place &place) {
        PrivateBodyGuard guard(*this);
        if (place.expected != nullptr) {
            recordExpected(node, place.expected);
        }
        StaticTypeWalkScope staticWalk(*this);
        if (node->comprehensionSameShape()) {
            const gct::node_ptr_t shape = node->comprehensionShapeType();
            if (shape != nullptr) {
                if (gct::hasTypeOfPlaceholder(shape->dataType())) {
                    (void)resolveTypeOf(shape->dataType(), shape);
                }
                // The written shape (`T { static for ... }`) is the fallback type of the node:
                // the value shares the shape's field names and kind, and its member types are
                // the rounds' values, which `recordStaticComprehensionPack` records once the
                // generator is walked and the rounds state them (design principles 7.5). An open
                // shape leaves the fallback unrecorded.
                if (Type *type = resolveTypeOf(shape->dataType(), shape); isConcrete(type)) {
                    recordType(node, type);
                }
            }
        }
        if (const gct::node_ptr_t generator = node->comprehensionGenerator();
            generator != nullptr) {
            walk(generator, place);
            recordStaticComprehensionPack(node, generator);
        }
    }

    void walk(const gct::node_ptr_t &node, const Place &place) {
        if (node == nullptr) {
            return;
        }
        switch (node->type()) {
        case gct::NodeKind::DATA:
            walkData(node, place.expected);
            return;
        case gct::NodeKind::CAST:
            walkCast(node, place);
            return;
        case gct::NodeKind::FUNC:
            if (place.expected != nullptr) {
                recordExpected(node, place.expected);
            }
            walkFunction(node, place.expected, place.callArgument);
            return;
        case gct::NodeKind::EXIT:
            walkExit(node, place);
            return;
        case gct::NodeKind::EXEC:
            walkExec(node, place, nullptr);
            return;
        case gct::NodeKind::PICK:
            walkPick(node, place);
            return;
        case gct::NodeKind::NREF:
            walkNRef(node, place);
            return;
        case gct::NodeKind::VARI:
            walkVari(node, place);
            return;
        case gct::NodeKind::DREF:
            walkDRef(node, place);
            return;
        case gct::NodeKind::LINK:
            walkLink(node, place);
            return;
        case gct::NodeKind::WITH:
            walkWith(node, place);
            return;
        case gct::NodeKind::TAPP:
            walkTApp(node, place);
            return;
        case gct::NodeKind::ACCS:
            walkAccs(node, place);
            return;
        case gct::NodeKind::ASSIGN:
            walkAssign(node, place);
            return;
        case gct::NodeKind::LOOP:
            walkLoop(node, place);
            return;
        case gct::NodeKind::EACH:
        case gct::NodeKind::COMPREHENSION:
            walkRepetition(node, place);
            return;
        case gct::NodeKind::TMTCH:
            walkTypeMatch(node, place);
            return;
        case gct::NodeKind::SLOOP:
            walkStaticLoop(node, place);
            return;
        case gct::NodeKind::SFOR:
            walkStaticFor(node, place);
            return;
        case gct::NodeKind::SCOMP:
            walkStaticComprehension(node, place);
            return;
        // A spread's operand is the compile-time tuple it expands: an instance's call needs the
        // arguments that expansion gives, so it is read in an instance body too, as well as in
        // the private overlay (a static form). A normal function's ordinary walk keeps its
        // answers. An annotation and a variant name still carry only their own runtime
        // expressions, read in the private overlay.
        case gct::NodeKind::SACC:
            walkStaticAccess(node, place);
            return;
        case gct::NodeKind::SERR:
            walkStaticError(node, place);
            return;
        case gct::NodeKind::SPRD:
            if (overlayDepth_ > 0 || instanceDepth_ > 0) {
                for (size_t i = 0; i < node->size(); ++i) {
                    walk(
                        node->at(i),
                        Place{nullptr, place.atFunctionBody, place.declaredExit, false});
                }
            }
            return;
        case gct::NodeKind::EVAR:
        case gct::NodeKind::ANNO:
            if (overlayDepth_ > 0) {
                for (size_t i = 0; i < node->size(); ++i) {
                    walk(
                        node->at(i),
                        Place{nullptr, place.atFunctionBody, place.declaredExit, false});
                }
            }
            return;
        // A type expression, a case arm of a type match, an export list and a declaration are
        // read by their own parts; they are not runtime expressions in a position here.
        case gct::NodeKind::TYPE:
        case gct::NodeKind::TCASE:
        case gct::NodeKind::EXPT:
            return;
        case gct::NodeKind::DECL:
            // A type declaration's node: the tags it takes and the calls in its field's extents
            // are the build-time values the builder evaluates (`walkTagArguments`,
            // `walkExtentCalls`); the declaration itself is read by name.
            walkTagArguments(node);
            walkExtentCalls(node);
            return;
        default:
            if (place.expected != nullptr) {
                recordExpected(node, place.expected);
            }
            for (size_t i = 0; i < node->size(); ++i) {
                // A node written directly in the function body (a condition, an operand) is still
                // in the function's exit scope; a block written in an expression (a loop's or a
                // `with`'s body) is a block of its own, and this walker keeps its records unset.
                const bool childBody =
                    node->at(i)->type() != gct::NodeKind::EXEC && place.atFunctionBody;
                walk(node->at(i), Place{nullptr, childBody, place.declaredExit, false});
            }
            return;
        }
    }

    void run() {
        const gct::node_ptr_t root = tree.root();
        if (root == nullptr) {
            return;
        }
        // The candidates of a shape hold the declarations, modules and types of this check; a
        // check reads its own sets and leaves none for the next one.
        operatorCandidateSets_.sets.clear();
        moduleIsRuleSet_ = camel::compile::gir::moduleDeclaresRuleSet(
            module,
            module.context()->programExports(),
            tree);
        // The module root is the top level: its root scope is the module's top-level scope, its
        // `using namespace` statements are in force for everything in the module, and a function
        // written directly in it is the name table's. A function body is read after the module's
        // top-level values have been read: the builder builds a body the first time a call needs
        // it, and a name table answers for the values further down the module, so a body sees
        // every top-level value. The root's own children are walked twice for that: its values
        // and other statements in the order written, then its functions.
        atRootLevel_ = true;
        if (const auto *usings = tree.usingsOf(root); usings != nullptr && !usings->empty()) {
            usingDepth_ = 1;
            usingFrames_.push_back(usings);
        }
        size_t stopAt = root->size();
        for (size_t i = 0; i < root->size(); ++i) {
            const gct::node_ptr_t &child = root->at(i);
            if (child != nullptr && child->type() == gct::NodeKind::EXIT &&
                child->exitType() == ExitType::Return) {
                stopAt = i + 1; // a `return` of the top level: nothing after it is reached
                break;
            }
        }
        const auto declarationAt = [&](size_t index) {
            const gct::node_ptr_t &child = root->at(index);
            return isLocalFunctionDeclaration(child);
        };
        const auto hasValueAfter = [&](size_t index) {
            for (size_t j = index + 1; j < root->size(); ++j) {
                if (!declarationAt(j)) {
                    return true;
                }
            }
            return false;
        };
        for (size_t pass = 0; pass < 2; ++pass) {
            for (size_t i = 0; i < stopAt; ++i) {
                const gct::node_ptr_t &child = root->at(i);
                if (child == nullptr || declarationAt(i) != (pass == 1)) {
                    continue;
                }
                namespacePath_ = namespacesOf(child);
                walk(child, Place{nullptr, false, nullptr, hasValueAfter(i)});
            }
        }
        checkRuleDeclarations();
        // The root's value is its last value statement's, as any block's is.
        Type *blockType = nullptr;
        for (size_t i = root->size(); i > 0; --i) {
            const gct::node_ptr_t &statement = root->at(i - 1);
            if (declarationAt(i - 1)) {
                continue; // a function declaration is a statement, not a value
            }
            blockType = recordedTypeOf(statement);
            break;
        }
        if (blockType != nullptr) {
            recordType(root, blockType);
        }

        camel::utils::phase::count("typecheck.overload.candidates", resolverCandidates_);

        usingFrames_.clear();
        operatorCandidateSets_.sets.clear();
    }
};

TypeChecker::TypeChecker(
    gct::Tree &tree, camel::core::error::diagnostics_ptr_t diagnostics,
    const camel::core::module::Module &module, const camel::compile::name::NameTable &names,
    OverloadCandidateSource *candidates, GenericsState *generics)
    : impl_(
          std::make_unique<Impl>(
              tree, std::move(diagnostics), module, names, candidates, generics)) {
    tree.setTypedBodySource(this);
}

TypeChecker::~TypeChecker() {
    if (impl_ != nullptr && impl_->tree.typedBodySource() == this) {
        impl_->tree.setTypedBodySource(nullptr);
    }
}

void TypeChecker::check() { impl_->run(); }

gct::node_ptr_t TypeChecker::instanceFunction(
    const gct::Node *function, camel::core::type::Type *instanceType,
    const camel::core::type::type_bindings_t &bindings, const std::string &key,
    const std::map<std::string, camel::core::data::data_ptr_t> *constas,
    const std::map<std::string, camel::core::data::data_ptr_t> *enclosingConstas) {
    return impl_ == nullptr ? nullptr
                            : impl_->instanceFunction(
                                  function,
                                  instanceType,
                                  bindings,
                                  key,
                                  constas,
                                  enclosingConstas);
}

gct::node_ptr_t TypeChecker::restFunction(
    const gct::Node *function, camel::core::type::Type *instanceType,
    const camel::core::type::type_bindings_t &bindings, const std::string &key,
    const std::map<std::string, camel::core::data::data_ptr_t> *constas, const gct::Node *call) {
    return impl_ == nullptr
               ? nullptr
               : impl_->restFunction(function, instanceType, bindings, key, constas, call);
}

} // namespace camel::compile::typecheck
