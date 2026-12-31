// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The compiler's overload resolver's data shapes: what a use site asks and what a resolution
 * answers.
 *
 * A use site is one written call, operator, value or explicit type application. Its resolution is
 * a record of the candidates the stage read and of the one it could select -- never a graph, never
 * a bound argument value. The type checker writes the resolution's selected/pending answer into
 * the typed side table and keeps the rest for the graph builder's later stages.
 *
 * The shapes are declaration-level: a candidate names a source declaration (or, for a native
 * function, an operator group or one rule of it), not a graph. A candidate the stage cannot judge
 * from the types written here is left undecided, and an undecided candidate is never selected.
 */

#pragma once

#include "camel/compile/gct/tree.h"
#include "camel/compile/gct/typed_tree.h"
#include "camel/core/oper_id.h"
#include "camel/core/type/typevar.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace camel::core::module {
class Module;
}

namespace camel::core::type {
class FunctionType;
class Type;
} // namespace camel::core::type

class OperatorGroup;

namespace camel::compile::name {
struct Declaration;
}

namespace camel::compile {
struct Template;
}

namespace camel::compile::typecheck {

/// What a use site is.
enum class UseSiteKind : std::uint8_t {
    Call,     // an ordinary call (`f(a)`), including an operator-named `from` function
    Operator, // an operator use, including a subscript read and a compound write
    Value,    // a name read as a value (a function value, an operator group, a predicate)
    ExplicitTypeApplication, // `f::<T>(a)`
    Predicate,               // a predicate call inside a `when` condition or a `match type` guard
};

/// A constant the stage knows: its value, and the DATA node the program wrote it at when it has
/// one (a literal, an argument). A `constas` parameter the body passes on to another declaration
/// carries the value the instance key or the call gave it and no node of its own.
struct ConstValue {
    bool known            = false;
    const gct::Node *data = nullptr;
    camel::core::data::data_ptr_t value;
};

/// One argument as written at the use site. S2 reads only its type and whether the argument is a
/// literal constant; names and left-hand partial-application holes are carried for the later
/// stages, which are the ones that bind them.
struct ArgView {
    gct::node_ptr_t node          = nullptr;
    camel::core::type::Type *type = nullptr; // S1's recorded type; null when the stage has none
    std::optional<std::string> name;         // a named argument (`with x = ...`), later stages
    bool left        = false;                // a partial-application hole, later stages
    bool literalData = false;                // the argument is a DATA literal
    ConstValue value;                        // the literal constant, when `literalData`
    bool missing = false; // omitted (a default or a `with` argument), later stages
    // This argument stands for a declaration default completed at the call, not for an argument
    // the program wrote. It is the parameter's own value: the first overload stage skips generic
    // inference and
    // literal/constas checks for it, and the argument's type is the parameter type. Readers are
    // the binding completion (`overload_binding.cpp`) that sets it and the call fit that honours
    // it; no other record or kind is introduced for defaults.
    bool fromDefault = false;
    // The parameter defaults of the one declaration a bare function name stands for, when the
    // checker reads it as one declaration: a function-typed position fills the declaration's
    // trailing parameters that have them, so the argument fits the position as the filled value
    // it stands for (`overload_resolver.cpp#functionTypeFillsDefaults`).
    const gct::Tree::ParameterDefaults *defaults = nullptr;
};

/// The values an oracle may assume known for one candidate: a `constas` parameter's literal or a
/// generic candidate's known type arguments. Filled when the call has fixed them; empty when none
/// are known, so an oracle answers Unknown rather than guessing.
struct ConstantBindings {
    std::vector<std::pair<std::string, ConstValue>> values;
    camel::core::type::type_bindings_t types;

    bool empty() const { return values.empty() && types.empty(); }
};

/// The explicit type arguments a use site writes (`f::<T, U>`), and the `with` types beside them.
struct TypeArgView {
    std::vector<camel::core::type::Type *> types;
    /// The TYPE node each positional type argument was written at, where the use site has one.
    std::vector<const gct::Node *> writtenAt;
    std::vector<std::pair<std::string, camel::core::type::Type *>> withTypes;
    bool named = false;
};

/// The first row of the name lookup that holds the name, as the type checker read it. A used
/// site's candidates start from this row; imported entities and the built-in layer the row does
/// not spell as declarations are asked of the candidate source.
struct RowView {
    bool held     = false;
    bool builtin  = false;
    bool imported = false;
    bool own      = false;
    /// The row is the module's own table of body-less native declarations, which the builder
    /// reads as the module's operator groups.
    bool ownNative = false;
    bool opened    = false;
    std::string openedName;
    std::vector<const name::Declaration *> declarations;
    /// The module a `view`/`edit` block head names, when that module's table holds the written
    /// name as its own operator: the name is held by the block head and its candidates are the
    /// head module's operator group, asked in the head's layer rather than the caller's.
    const camel::core::module::Module *owner = nullptr;
};

/// One use of an overloaded construct.
struct UseSite {
    UseSiteKind kind        = UseSiteKind::Call;
    const gct::Node *node   = nullptr; // the node the choice is recorded on
    const gct::Node *callee = nullptr; // the DREF/TAPP of a call or application
    std::string name;                  // the written name, operator group name, or predicate name
    /// The name a `let`-bound callee's value was written with (`let f = lib::bump; f(4)`): the
    /// call chooses from the declarations of that name, as a call written with it does. Empty
    /// when the callee is not a name-bound overload.
    std::string boundName;
    const gct::Tree *tree = nullptr;   // the tree the site belongs to
    RowView row; // ordinary name: the first row holding it; unset for operators
    /// FUNC nodes of local declarations or a top-level expression block that the name table does
    /// not hold. When non-empty they are the row's candidates.
    std::vector<const gct::Node *> localCandidates;
    /// The declarations an overload group a binding carries as its compile-time callable value
    /// names: a `with` parameter whose type is the group's empty placeholder `()`. The call goes
    /// through the value, so its candidates are recorded as through-value and its answer names
    /// the selected signature, not a declaration under the written name.
    std::vector<const name::Declaration *> localValueDeclarations;
    /// A function-typed local value (`let f = ...`, a function parameter): the binding
    /// declaration and the function type the binding writes. A `f<w>` value read through it
    /// chooses that one function; the binding declaration is recorded as the selected declaration
    /// (a parameter has no node of its own, so the declaration is the function's signature node).
    const gct::Node *localValueDeclaration                     = nullptr;
    const camel::core::type::FunctionType *localValueSignature = nullptr;
    TypeArgView explicitTypes;
    std::vector<ArgView> withArgs; // `with` arguments first
    std::vector<ArgView> normArgs; // ordinary arguments after them
    camel::core::type::Type *expected = nullptr;
    const gct::Node *expectedAt       = nullptr;
    // Operator / compound-write / subscript sites.
    bool operatorSite             = false;
    /// The operator identity a compiler-emitted DREF carries (a `view` block lowers to
    /// `graph_of::<F>`, whose name no row holds): the group's rules are read from this identity,
    /// as the graph builder reads the group of an `operRef` DREF.
    std::optional<camel::core::OperId> operatorRef;
    bool compoundWrite            = false;
    const gct::Node *assignTarget = nullptr;
    bool subscriptRead            = false;
    // Enum construction/matching are not overload selection; `enumDeclNode` is carried for the
    // type paths that also read a name's declaration.
    const gct::Node *enumDeclNode = nullptr;
    // The declaration whose `when` condition is being read at a predicate site (or null for a
    // use outside any declaration).
    const gct::Node *whenOwner = nullptr;
};

/// One candidate of a use site. `layer` records where the candidate was gathered from; the
/// resolver considers every gathered candidate in collection order and lets the applicable set
/// decide, so a later layer's candidate is not hidden by an earlier one that does not apply.
struct Candidate {
    enum class Form : std::uint8_t {
        CamelFunction,  // an ordinary function with a body
        CamelGeneric,   // a generic function (one template of its name)
        NativeFunction, // a native entity / operator rule standing as a function
        NativeGeneric,  // a native generic function (template head parameters)
        OperatorRule,   // one rule of an operator group
        OperatorGroup,  // a whole operator group (no individual rule named)
    };
    Form form = Form::CamelFunction;
    /// The source declaration: the identity S4 consumes. For a top-level or imported function it
    /// is its name-table declaration; for a local function it is null and `node` is the FUNC.
    const name::Declaration *declaration = nullptr;
    /// The declaration template of a generic function, when the candidate came from (or was
    /// paired with) one; null for an ordinary function or a native entity.
    const camel::compile::Template *templateDecl = nullptr;
    const gct::Node *node                = nullptr;
    /// The written signature (template head parameters, parameter types, exit type).
    const camel::core::type::FunctionType *signature = nullptr;
    /// Native entity / operator group / rule the candidate names (opaque to the checker).
    const void *nativeRule                       = nullptr;
    const OperatorGroup *operGroup               = nullptr;
    const gct::Tree::WhenClause *when            = nullptr;
    const gct::Tree::ParameterDefaults *defaults = nullptr;
    const camel::core::module::Module *module    = nullptr;
    std::string moduleName;
    /// The operator layer (own/local, module, imported, prelude) or the ordinary name layer.
    int layer             = 0;
    std::size_t ruleIndex = 0;
    std::string ruleUri;
    /// The native implementation URI this candidate answers with (`std:struct/append_arr` and
    /// the like), set for native declarations and operator rules whose rule names one.
    std::string nativeUri;
    bool genericTemplate = false;
    bool decorated       = false;
    bool native          = false;
    /// The one function a function-typed local value carries, read from the binding the callee
    /// names (`UseSite.localValueSignature`): the call is recorded as through-value, not as a
    /// declaration under the written name.
    bool localValue      = false;
    bool restParams      = false;
    bool withRest        = false;
    std::vector<std::string> headParams;

    bool isGeneric() const {
        return genericTemplate || form == Form::CamelGeneric || form == Form::NativeGeneric;
    }
    /// The identity a `SelectedDecl` record holds: the declaration when there is one, else the
    /// declaration's FUNC node.
    const void *identity() const {
        return declaration != nullptr ? static_cast<const void *>(declaration)
                                      : static_cast<const void *>(node);
    }
};

/// What a use site resolved to. S2 records `selected`/`pending`; a later stage reads the rest.
struct Resolution {
    enum class Status : std::uint8_t {
        NoMatch,        // no candidate applies
        Selected,       // exactly one candidate applies
        Ambiguous,      // more than one candidate applies
        UnmetCondition, // candidates apply on types but every `when` condition fails
        Undecided,      // candidates need a stage this one does not have (S3, generics, guards)
        ConditionError, // a candidate's `when` condition is a declaration error
    };
    Status status = Status::NoMatch;
    /// The condition problem of a candidate when status is ConditionError: the checker read the
    /// condition, recorded its outcome and the condition node, and the builder only reports it.
    gct::TypedTree::ResolutionRecord::ConditionProblem conditionProblem;
    std::vector<Candidate> candidates; // collection order
    /// Conditions that held and failed (S4 wording): the candidate the report names and the
    /// condition it wrote, as two fields so no consumer parses display text.
    std::vector<std::pair<std::string, std::string>> unmetConditions;
    std::vector<std::string> ambiguity;       // applicable candidates (S4 wording)
    std::vector<std::size_t> undecided;       // candidate indices waiting on a later stage
    /// For each entry of `undecided`, that candidate's signature with the fit's type bindings
    /// substituted: the parameters a lambda argument still waiting for this call stands at,
    /// before the condition the call waits on. Null where no signature was substituted.
    std::vector<const camel::core::type::FunctionType *> undecidedSignatures;
    int selected = -1;                        // index into candidates; -1 when nothing is selected
    std::vector<camel::core::type::Type *> typeBindings;
    /// The selected generic's whole fit, the literal `constas` values the resolver knows by
    /// parameter name, and whether the resolver filled them. The checker's instance trigger reads
    /// these instead of fitting the call again.
    camel::core::type::type_bindings_t instanceBindings;
    std::map<std::string, ConstValue> instanceConstas;
    bool instanceGeneric = false;
    /// The result type of the selected declaration this stage can state (a written exit type, or
    /// one inferred from its body), null when it cannot. Never a placeholder.
    camel::core::type::Type *resultType = nullptr;
    bool pending = false;
    /// The entering stage that produced this resolution: 0 for the first (written) types, 1 for
    /// arguments entered into their parameter form, 2 for the stream entrance.
    std::uint8_t stage = 0;
    /// The operator's initial literal adaptation changed the operand types this resolution was
    /// made with.
    bool initialAdapted = false;
    /// The operator's failed-call literal retry changed the operand types this resolution was
    /// made with.
    bool literalRetryAdapted = false;
    /// The operator report belongs to the builder's program-overload path: a program candidate
    /// (a function or template in `operatorOverloads_`) took part in the ambiguity, or a program
    /// `when` condition is among the unmet ones.
    bool operatorProgram = false;
    /// The selected operator rule's identity and resolved signature (empty for non-operators).
    gct::TypedTree::ResolvedOperator resolvedOperator{};
    /// The selected candidate's signature as this resolution used it, a generic candidate's type
    /// variables already bound. The graph builder reads a call's `with` parameter types from it;
    /// null when nothing is selected.
    const camel::core::type::FunctionType *selectedSignature = nullptr;
    /// The signature the graph reads for a selected call: the declaration resolver's answer
    /// asked with the call's instance. The graph builder reads this record and asks no resolver.
    camel::core::type::FunctionType *graphSignature = nullptr;
    /// For each argument the call's declaration states a position for, the expectation its
    /// declaration gives at the moment that argument is checked: the declared parameter type,
    /// with only the type variables written at the call or bound before this argument
    /// substituted. A null value is an expectation stated as none; a missing key is an argument
    /// the fit did not read. The checker copies each present value into the argument's own
    /// record, which is the only position an enclosing call's argument is built at.
    std::map<gct::Node *, camel::core::type::Type *> argumentExpectations;
    /// What the checker folded each argument's value to, aligned with `normArgs` and `withArgs`.
    /// The checker writes these into the arguments' own records; the graph builder reads them
    /// there instead of folding the written expressions again.
    std::vector<camel::core::type::StaticArg> normStatics;
    std::vector<camel::core::type::StaticArg> withStatics;
    /// The rule set each `with` argument names, aligned with `withArgs`: the value the selected
    /// declaration's `Match<rules>` types take, recorded on the argument so the builder reads the
    /// answer instead of resolving the written rule set.
    std::vector<std::optional<camel::core::type::TypeValue>> withRuleSets;
    /// The constant the selected call itself folds to, when its operator folder fixes one. The
    /// checker writes it into the call's record; a nested call used as an argument then reads the
    /// value from its own record.
    std::optional<camel::core::type::StaticArg> staticArg;
    /// The signature a candidate's arguments stand at for this use, with the fit's type bindings
    /// applied: the selected candidate's instantiated signature (`selectedSignature`), a
    /// candidate the choice still waits on with the signature the fit settled for it
    /// (`undecidedSignatures`, indexed by its entry in `undecided`), else the candidate's written
    /// signature. A call's recorded argument positions are read from the written signature while
    /// the choice waits on a condition -- the written declaration is what states them; the
    /// settled signature completes a deferred lambda argument and states a chosen call's
    /// positions.
    const camel::core::type::FunctionType *
    positionSignature(const Candidate &candidate, std::size_t undecidedEntry = 0) const {
        if (status == Status::Selected) {
            return selectedSignature != nullptr ? selectedSignature : candidate.signature;
        }
        if (status == Status::Undecided && undecidedEntry < undecidedSignatures.size() &&
            undecidedSignatures[undecidedEntry] != nullptr) {
            return undecidedSignatures[undecidedEntry];
        }
        return candidate.signature;
    }
    /// The parameter slots the selected declaration's written defaults filled for a call that
    /// left them out (the `with` list, else the ordinary one; the position and the default's
    /// expression). The record writes them beside the selected declaration; the graph builder
    /// completes the call from these slots.
    std::vector<gct::TypedTree::ResolutionRecord::FilledDefault> filledDefaults;
    /// A value position a single declaration cannot fill: the parameter the declaration leaves
    /// without a default and the declaration it belongs to, recorded where the fit refused it so
    /// the graph builder reports the position from the record instead of fitting it again.
    std::optional<gct::TypedTree::ResolutionRecord::RefusedFill> refusedFill;

    const Candidate *selectedCandidate() const {
        return selected >= 0 && static_cast<std::size_t>(selected) < candidates.size()
                   ? &candidates[static_cast<std::size_t>(selected)]
                   : nullptr;
    }
};

/// A function declared at `signature` standing where the position states `expected`: the
/// declaration's trailing parameters the type leaves out -- the `with` ones after the leading
/// ones the type states, then the ordinary ones -- are filled from the declaration's written
/// defaults (`docs/reference/expressions.cn.md` 6.1), the same value as a hand-written
/// forwarding lambda. `fills` receives one slot per filled parameter, the `with` list then the
/// ordinary one. True when every parameter the position leaves out has a default. A parameter
/// left out without one is the type mismatch: `refusal`, when given, names its slot, and the
/// answer is false (as it is when a parameter the type states is not the declaration's).
bool functionTypeFillsDefaults(
    const camel::core::type::FunctionType *signature, std::size_t bound,
    const camel::core::type::FunctionType *expected, const gct::Tree::ParameterDefaults *defaults,
    std::vector<gct::TypedTree::ResolutionRecord::FilledDefault> &fills,
    std::optional<gct::TypedTree::ResolutionRecord::FilledDefault> *refusal = nullptr);

/// Whether a declaration's parameters have written defaults, aligned with its `with` parameters
/// and its ordinary ones. The graph builder's evaluated defaults state the same fact the
/// declaration's written `ParameterDefaults` state for the checker: which parameters a function
/// type standing for the declaration may leave out.
struct DefaultPresence {
    std::vector<bool> with;
    std::vector<bool> norm;
};

bool functionTypeFillsDefaults(
    const camel::core::type::FunctionType *signature, std::size_t bound,
    const camel::core::type::FunctionType *expected, const DefaultPresence &defaults,
    std::vector<gct::TypedTree::ResolutionRecord::FilledDefault> &fills,
    std::optional<gct::TypedTree::ResolutionRecord::FilledDefault> *refusal = nullptr);

/// The type variables a declaration's leading parameters and exit take from a position whose type
/// is the declaration's with trailing parameters left out -- the shape `functionTypeFillsDefaults`
/// reads: the parameters the position keeps are the declaration's leading ones, so the variables
/// are read from those pairs. False when a parameter the position keeps does not have the
/// declaration's form.
bool bindTypeVarsForFilledPosition(
    const camel::core::type::FunctionType *signature, std::size_t bound,
    const camel::core::type::FunctionType *expected, camel::core::type::type_bindings_t &bindings);

} // namespace camel::compile::typecheck