// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The type-checking records of one construction tree: what each expression node's type is,
 * what type its position expects, and what declaration a use selected. The tree itself stays
 * the one the parser and the construction builder make; a record is kept beside it under the
 * node's tree-internal number (Tree::idOf), so a node keeps its 32-byte layout and the records
 * never stand between a node and the graph.
 *
 * A record is written by the type-checking stage before the graph is built, and read by the
 * graph builder. It is not copied by Tree::clone: a copy is another node in another context
 * (an instance, an expansion, a lowered form), and its type is that context's. Only a syntax
 * copy of the same expression in the same context is given the original's record, by `adopt`.
 */

#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "camel/compile/gct/tree.h"
#include "camel/core/data/base.h"
#include "camel/core/oper_id.h"
#include "camel/core/type/resolver.h"
#include "camel/core/type/typevalue.h"
#include "camel/core/type/typevar.h"

class OperatorGroup;

namespace camel::core::type {
class FunctionType;
}

namespace camel::core::module {
class Module;
}

namespace camel::compile::name {
struct Declaration;
}

namespace camel::compile::gct {

/// What a `when` condition (or a `match type` guard) says at one instantiation (design
/// principles 6.4): the checker records the problem it found, or `None` when it recorded none,
/// and the graph builder reads the same values without translating them. The condition is a
/// compile-time predicate over the declaration's type parameters and `with` parameters; it is
/// evaluated when the declaration is instantiated or selected, never when it is parsed. A
/// condition the compiler cannot answer is never taken for `true`.
enum class WhenOutcome : uint8_t {
    None,            // no problem recorded: the checker found none
    Holds,           // it is true
    Fails,           // it is false: the declaration is not applicable here
    NeedsWithValue,  // it reads a `with` parameter whose value the call did not give
    NotBool,         // its value is not a bool
    NotEvaluable,    // it is not a compile-time predicate (a runtime value, a user call, ...)
    TypeNotConcrete, // a type query still sees a type variable
    UnknownName,     // a name outside the declaration (an ordinary parameter, a body name, ...)
    // A predicate call the condition cannot make, though the name exists.
    NotImported,        // declared by a module this one does not import
    NotCompileTime,     // imported, but not a generic function answered at compile time
    PredicateAmbiguous, // two imports bring predicates of that name, and neither is chosen
};

class TypedTree {
  public:
    using NodeId = Tree::NodeId;

    /// The resolved operator rule a use selected: the rule's identity and the signature it
    /// resolved to, without a graph, a bound value or a kernel handle. `native` says the rule may
    /// be routed to its kernel; `negated` says the rule's result is taken negated (`!=` over
    /// `==`). A program operator carries no kernel identity.
    struct ResolvedOperator {
        const OperatorGroup *group = nullptr;
        uint32_t ruleIndex         = 0;
        std::string uri;
        camel::core::OperId oper{};
        const camel::core::type::FunctionType *funcType = nullptr;
        /// The signature the graph calls this rule with: the checker asked the rule once with the
        /// call's own argument instance and recorded its answer. The builder reads this signature
        /// and asks no resolver of its own.
        camel::core::type::FunctionType *graphSignature = nullptr;
        const void *ruleEntity                          = nullptr;
        const name::Declaration *declaration            = nullptr;
        bool native                                     = false;
        bool negated                                    = false;
    };

    /// What a use selected: the declaration (a function, a generic template, an operator rule)
    /// that answered it. The identity is a source declaration, never a graph or a graph node.
    /// The overload resolver defines the full shape; a record that has not selected anything
    /// leaves it empty.
    struct SelectedDecl {
        enum class Kind : uint8_t {
            None,
            Function,
            Template,
            Operator,
            Rule,
            /// A call through a value (`f(t, ...)` where `f` is a function-typed binding): the
            /// selected thing is the function the binding carries, named by `signature`; there is
            /// no declaration under the written name.
            CallValue,
        };
        Kind kind               = Kind::None;
        const void *declaration = nullptr;
        ResolvedOperator resolvedOperator{};
        /// The selected declaration's signature with a generic candidate's type variables bound:
        /// the types its call positions were resolved with. The graph builder reads a call's
        /// `with` parameter types from it; null when the selection states no signature.
        const camel::core::type::FunctionType *signature = nullptr;
        /// The signature the graph reads for this call, recorded by the checker: the declaration
        /// resolver's answer for a selected operator rule, the selected signature for another
        /// form. The graph builder uses this signature and asks no resolver again; null when the
        /// selection states no graph signature.
        camel::core::type::FunctionType *graphSignature = nullptr;
        /// The native declaration's resolver did not answer this call (a stream or a generic
        /// function value where its signature reads a value): the builder reports the call from
        /// the group's rejection instead of building the selected rule.
        bool graphSignatureRefused = false;
        /// The native implementation URI the selected native declaration or operator rule names
        /// (`std:struct/append_arr`), empty when the selection has none.
        std::string nativeUri;
        /// The compiler made this call itself and wrote the record without a typing walk; the
        /// graph builder resolves its body through the unrecorded group path, since no checker
        /// selection exists to record a graph signature.
        bool madeByCompiler = false;
    };

    /// One round of a static expansion, as the checker and the graph builder name it: the static
    /// loop or `static for` node that expands the round, and the round's position. A rest/with-rest
    /// expansion is one round under its call node. A loop whose rounds the checker cannot count
    /// (`range`, an array, `indices`) records `kAnyRound`, which matches every position of that
    /// node; every other round is recorded at its position.
    struct TypeOfRound {
        const Node *owner                   = nullptr;
        uint32_t index                      = 0;
        static constexpr uint32_t kAnyRound = 0xffffffffu;
        bool matches(const TypeOfRound &actual) const {
            return owner == actual.owner && (index == kAnyRound || index == actual.index);
        }
        bool operator==(const TypeOfRound &other) const {
            return owner == other.owner && index == other.index;
        }
        bool operator<(const TypeOfRound &other) const {
            if (owner != other.owner) {
                return std::less<const Node *>{}(owner, other.owner);
            }
            return index < other.index;
        }
    };
    using TypeOfRoundPath = std::vector<TypeOfRound>;

    /// What the overload resolver decided about a use site, beyond the declaration it selected:
    /// whether the candidates were exhausted, ambiguous or left to a condition, the entering stage
    /// and operator literal adaptation that produced the answer, the conditions that held and
    /// failed, the candidates that stayed applicable, and the generic instance's bindings. The
    /// selected declaration and its signature stay in `SelectedDecl`; this record carries the
    /// answer's shape so the graph builder does not resolve the call a second time.
    struct ResolutionRecord {
        enum class Status : uint8_t {
            NoMatch,
            Selected,
            Ambiguous,
            UnmetCondition,
            Undecided,
            /// A candidate's `when` condition is a declaration error (not a bool, an ordinary
            /// name, a runtime value, ...): the record carries the problem so the builder only
            /// reports it at the condition and never reads the condition a second time.
            ConditionError,
        };
        Status status = Status::NoMatch;
        /// What the checker found wrong with a candidate's condition, when status is
        /// ConditionError: the outcome the condition report is worded by, the declaration it
        /// belongs to, the subject and detail the report names, and the condition node the
        /// report points at. `WhenOutcome::None` is no problem recorded.
        struct ConditionProblem {
            WhenOutcome outcome = WhenOutcome::None;
            std::string declaration;
            std::string subject;
            std::string detail;
            const Node *condition = nullptr;
        };
        ConditionProblem conditionProblem;
        /// How many candidates the resolver collected for the site. A NoMatch with none is a
        /// site whose candidate source (not its fit) left it unanswered: the body-less native
        /// group rules (`graph::name`, `graph::exit`) are read from the name layer of a declaring
        /// module, which the checker's export row does not carry at checking time. The graph
        /// builder answers exactly that row from its gathered group set; a NoMatch with
        /// candidates is the checker's refusal and is not re-answered.
        std::uint32_t candidateCount = 0;
        /// A native candidate recorded for a call the fit left Undecided: the implementation URI
        /// all its native candidates agree on and the one signature among them whose `with` count
        /// matches the call's. The call is not selected here; the body reader reads this
        /// candidate's operator facts through the same path it reads a selected native
        /// declaration's, and leaves the call unread when no such candidate is recorded.
        struct OpenNative {
            std::string uri;
            const camel::core::type::FunctionType *signature = nullptr;
        };
        std::optional<OpenNative> openNative;
        /// The operator's initial literal adaptation changed the operand types this resolution was
        /// made with.
        bool initialAdapted = false;
        /// The operator's failed-call literal retry changed the operand types.
        bool literalRetryAdapted = false;
        /// The operator report belongs to the program-overload path (a program candidate took
        /// part), so its wording uses that path's argument rendering.
        bool operatorProgram = false;
        /// A compound write (`a op= b`): whether the plain operator's value fits the place the
        /// write rebinds, which is the `a = a op b` assignment the write is (design principles
        /// 6.2). The checker answers it at the assignment, over the type the fit read the target
        /// with and the operator's result; the graph builder reads the answer and does not
        /// compare the types again.
        bool compoundResultFitsTarget = false;
        /// Applicable candidates, in the order the report lists them.
        std::vector<std::string> ambiguity;
        /// Conditions that held and failed, in report order: the candidate as the report names
        /// it (a rule's signature, or a declaration's name and signature) and the condition it
        /// wrote, kept as two fields so a report reads them without parsing display text.
        std::vector<std::pair<std::string, std::string>> unmetConditions;
        /// The selected generic's type variables, by name, and the ordered list of its bindings.
        camel::core::type::type_bindings_t bindings;
        std::vector<Type *> typeBindings;
        /// A parameter the call left out and the selected declaration's own written default filled:
        /// which list (`with`, else ordinary), the parameter's position, and the default's
        /// expression -- its value, with its source: the declaration's written default. The graph
        /// builder completes the call from these slots and never looks a default up by name or URI.
        struct FilledDefault {
            bool isWith         = false;
            std::uint32_t index = 0;
            const Node *value   = nullptr;
        };
        std::vector<FilledDefault> filledDefaults;
        /// A function position whose type leaves out parameters a written declaration fills from
        /// its defaults, and one of those parameters has no default: the one the position cannot
        /// give a value. The resolver records it from the same fit that fills
        /// (`functionTypeFillsDefaults`), with the declaration written beside it, so the graph
        /// builder reports the position from this record and does not fit it again.
        struct RefusedFill {
            FilledDefault slot;
            const camel::core::type::FunctionType *declared = nullptr;
            std::string declaration;
        };
        /// A declaration standing at one function-typed slot of a composite literal: the slot's
        /// position in the value, the type the slot states, and what the resolver's fit of the
        /// name at that position recorded -- the declaration's written signature, the defaults it
        /// fills or the parameter it leaves without a value. The graph builder fills or reports
        /// the slot from this record and does not fit the declaration again.
        struct FilledSlot {
            std::uint32_t hole                                             = 0;
            Type *position                                                 = nullptr;
            const camel::core::type::FunctionType *selectedSourceSignature = nullptr;
            std::vector<FilledDefault> filledDefaults;
            std::optional<RefusedFill> refusal;
        };
        std::vector<FilledSlot> filledSlots;
        /// The site itself stands at a function position the declaration cannot fill (a name
        /// written at a function-typed position, a call argument or a `with` argument included).
        std::optional<RefusedFill> refusedFill;
        /// The selected answer for each round of a static expansion, by the round path the
        /// checker walked: the type bindings the round checked with and the checked copy the
        /// round selected. A body is walked once per round on the same node, so `bindings` and
        /// `checkedBody` above stand for the last round, and each round's own answer is kept here.
        struct RoundAnswer {
            camel::core::type::type_bindings_t bindings;
            const Node *checkedBody = nullptr;
            /// The round's copy, when the walk made one: the whole bindings it was checked at
            /// (`copyBindings`), the generic function value parameters its type takes tuples
            /// for (`copyGenericOverrides`), and the key and concrete type the round's copy is
            /// kept under.
            camel::core::type::type_bindings_t copyBindings;
            std::vector<std::pair<std::string, Type *>> copyGenericOverrides;
            std::string copyKey;
            camel::core::type::Type *copyType = nullptr;
        };
        std::map<TypeOfRoundPath, RoundAnswer> rounds;
        /// The selected candidate's source identity as the resolver saw it: its node, its
        /// declaration template (for a generic), and its unbound written signature. A candidate
        /// that stands for a top-level declaration is named by the stable identity below; the
        /// node and the signature remain what a candidate without one (a local function, a node
        /// the name table does not hold) is matched by, and the written signature is what names
        /// the instance of a generic declaration.
        const void *selectedNode                                       = nullptr;
        const void *selectedTemplate                                   = nullptr;
        const camel::core::type::FunctionType *selectedSourceSignature = nullptr;
        /// The selected declaration's stable identity: the module that declares it and the
        /// declaration's ordinal in that module's name table. The graph builder reads the same
        /// declaration from the same table and takes the graph that declaration's definition
        /// made (or the generic instance its key names), so two declarations that write one
        /// signature stay apart and a node that a later tree rebuilt is not needed.
        static constexpr std::uint32_t kNoDeclarationOrdinal = 0xffffffffu;
        const camel::core::module::Module *selectedModule    = nullptr;
        std::uint32_t selectedDeclarationOrdinal             = kNoDeclarationOrdinal;
        /// The checked body the selection names and the facts a later stage needs to evaluate it
        /// without selecting again: the instance key, its concrete type, the compile-time values
        /// its own and enclosing bodies hold, and the checked copy. An ordinary selected function
        /// has its body here and an empty key. A generic selection fills these when the checker
        /// has made its checked copy; a stage that reads them does not compute a key or ask the
        /// builder's tables.
        std::string instanceKey;
        camel::core::type::Type *instanceType = nullptr;
        std::map<std::string, camel::core::data::data_ptr_t> constas;
        std::map<std::string, camel::core::data::data_ptr_t> enclosingConstas;
        const Node *checkedBody = nullptr;
        /// The identity the checked copy above was made at, whole: the walk's bindings (the
        /// resolver's, the enclosing instance's, the hidden callable-template bindings and the
        /// callable names' bound `with` argument tuples) and the generic function value
        /// parameters whose types are the passed template's bound `with` argument tuples. The
        /// graph builder instantiates the copy at these values instead of binding the
        /// declaration again and comparing the type it gets with the copy's.
        camel::core::type::type_bindings_t copyBindings;
        std::vector<std::pair<std::string, Type *>> copyGenericOverrides;
    };

    /// A name use's binding: the declaration that bound the name, how it was bound, and whether
    /// a plain write can write through it. The identity is the declaration's name node -- the
    /// `NREF` node of the `let`/`var` declaration for a local value, the `func` node for a
    /// parameter, the `case` node for a match binding, the `loop` / `each` node for a loop name --
    /// never the use. A record that resolved no local declaration leaves it empty.
    struct Binding {
        enum class Kind : uint8_t {
            None,
            Variable,     // a `var` value: a plain write rebinds or stores it
            Local,        // a `let` value: not writable
            Parameter,    // a function body's parameter (a `var` parameter is writable)
            MatchBinding, // a name a `match` case binds
            LoopState,    // a loop's state name
            LoopElement,  // a loop's or a repetition's element name
        };
        Kind kind               = Kind::None;
        const void *declaration = nullptr;
        bool writable           = false;
        /// A use of the declaration from inside a nested function body (S3-4 fills this).
        bool captured = false;
    };

    /// One state of a loop: the declaration the state name is bound to, the type the state
    /// stands for, and whether it is a `var` the body writes (a carried state). For a declared
    /// state `declaration` is the loop node; for a carried `var` it is the `var`'s declaration.
    struct LoopStateFact {
        const void *declaration = nullptr;
        Type *type              = nullptr;
        bool carried            = false;
    };

    /// What a loop or a `static loop` carries: its states in the builder's state-then-carried
    /// order, the round/element types in the head's order, and whether the value it hands out is
    /// a stream. The result type and `loopExpected` stay in `TypedNode.type` / `.expected`.
    struct LoopFacts {
        std::vector<LoopStateFact> states;
        std::vector<Type *> elements;
        bool stream = false;
    };

    /// One step of the path from a source's whole element to a pattern leaf: a tuple position or a
    /// struct field name.
    struct EachPathPart {
        bool field   = false;
        size_t index = 0;
        std::string name;
    };

    /// One name a head pattern binds, with the type it has inside the element and the path that
    /// reaches it from the source's element.
    struct EachLeafFact {
        std::string name;
        Type *type    = nullptr;
        size_t source = 0;
        std::vector<EachPathPart> path;
    };

    /// One sequence a keyed `each` walks. `type` is the space written for it, `element` the type
    /// of one round's element and `stream` whether it is read by pulling.
    struct EachSourceFact {
        Type *type    = nullptr;
        Type *element = nullptr;
        bool stream   = false;
    };

    /// What an EACH or COMPREHENSION binds per round and whether its rounds are delivered as a
    /// stream. Its result type and expected type stay in the node's record. A keyed EACH also says
    /// what its sources, leaves, key and projections are; the graph builder reads these to build
    /// the key and condition regions and the projection loops.
    struct EachFacts {
        /// A key problem the stage records but does not report: the graph builder reports it.
        enum class KeyProblem : uint8_t {
            None = 0,
            NotInPattern,
            ReadsOutsidePattern,
            CoGroupNotShared,
        };
        std::vector<Type *> elements;
        bool stream = false;
        bool keyed      = false;
        bool keyDefined = false;
        /// A paired space (several sources) rather than one source.
        bool pairSpace = false;
        std::string keyName;
        Type *keyType         = nullptr;
        KeyProblem keyProblem = KeyProblem::None;
        std::string keyProblemName;
        std::vector<EachSourceFact> sources;
        std::vector<EachLeafFact> leaves;
        std::vector<EachLeafFact> projections;
    };

    /// A null test's narrowing: for each arm the names that stand for their payload there, the
    /// reopened subject of `??` or a non-tagged `match`, and the narrowing in effect after the
    /// branch. The stage records it; it does not report `KnownNotNull`.
    struct NarrowingFacts {
        struct NameType {
            std::string name;
            Type *type = nullptr;
        };
        std::vector<NameType> thenArm;
        std::vector<NameType> elseArm;
        std::vector<NameType> after;
        std::vector<NameType> afterElse;
        Type *reopened = nullptr;
    };

    /// One parameter pack a lambda's list writes (`..xs`, `with <..ws>`): the completed signature
    /// holds one parameter per member from `first` on, named `<name>_0`, `<name>_1`, ..., and the
    /// body reads the name as the tuple of them.
    struct LambdaPack {
        std::string name;
        /// The members the pack stands for, in the completed signature's order.
        std::vector<Type *> members;
        /// The pack is among the `with` parameters.
        bool inWith = false;
        /// Its first member's index among the completed ordinary parameters, or its `with`
        /// parameters when `inWith`.
        size_t first = 0;
    };

    /// A lambda whose signature the position completes (design principles 7.9): the written
    /// function type with every pack expanded into its members and a `with` list the lambda does
    /// not write adopted from the position, the packs its list wrote, or the refusal the position
    /// gives one of its parameters. The graph builder reads this record and completes nothing of
    /// its own; a lambda that needs no completion has no completion record.
    struct LambdaCompletion {
        /// The completed function type; null for a refusal. Its exit is the one the lambda
        /// writes or the position states, and is absent when the body states it.
        camel::core::type::FunctionType *signature = nullptr;
        std::vector<LambdaPack> packs;
        bool refused = false;
        std::string refusalName;
        std::string refusalReason;
        camel::source::origin_id_t refusalOrigin = camel::source::kInvalidOriginId;
    };

    /// What the type checker knows about one expression node.
    struct TypedNode {
        /// The type of the value the node stands for.
        Type *type = nullptr;
        /// The type the node's position expects; null where the position expects none.
        Type *expected = nullptr;
        /// Whether a call recorded the position of this node as one of its arguments: absent for
        /// a node that is no call argument, none where the declaration stated no position, stated
        /// where the position is the one in `expected`. A call's argument position is read from
        /// this record, not inferred by the graph builder; a none record keeps the builder from
        /// reading a position the argument never had.
        enum class ArgumentExpected : std::uint8_t { Absent, None, Stated };
        ArgumentExpected argumentExpected = ArgumentExpected::Absent;
        /// The declaration a name or a call selected; empty when nothing was selected.
        SelectedDecl selected{};
        /// The binding a name use resolved to, or (on a binding declaration) the binding it
        /// declares; empty when the name is not a local declaration this stage resolved.
        Binding binding{};
        /// Only a generic candidate's record may wait on an instance; an ordinary expression
        /// is complete or it has no record.
        bool pending = false;
        /// What the resolver decided at a use site; null where no use site was resolved there.
        std::shared_ptr<ResolutionRecord> resolution;
        /// The compile-time value the checker folded this expression to, when it is a constant
        /// the operator folder or the written array fixes. A call's value is the one its own
        /// arguments fold to; an array's elements are the constants it wrote, with each computed
        /// element's folded value standing in its slot. The graph builder reads this and folds
        /// nothing a second time; an argument that is a call reads that call's record.
        std::optional<camel::core::type::StaticArg> staticArg;
        /// The rule set the written `with` argument names, computed once by the checker's reader.
        /// The graph builder substitutes this value for a declaration's `Match<rules>` type
        /// instead of reading the expression and its `concat` calls again.
        std::optional<camel::core::type::TypeValue> ruleSetValue;
        /// Repetition and narrowing facts; empty where the node has none of that kind.
        std::optional<LoopFacts> loop;
        std::optional<EachFacts> each;
        std::optional<NarrowingFacts> narrowing;
        /// The type each `typeof` placeholder written on this node stands for, by the
        /// placeholder's name (`typeof#<n>`): the type checker's answer for its operand.
        std::map<std::string, Type *> typeofTypes;
        /// The type each `typeof` stands for inside a static expansion, by the placeholder's name
        /// and the round path it was written in (outermost round first; empty outside any round).
        /// A rest/with-rest expansion contributes a round under its call node; a loop the checker
        /// cannot count contributes one record with `kAnyRound` in that round's place.
        std::map<std::string, std::map<TypeOfRoundPath, Type *>> typeofRoundTypes;
        /// Why a written `typeof` has no operand type, by the placeholder's name: a call or
        /// operator the checker found no overload for and reported, or a static access whose key
        /// the checker reported as not constant. A reported refusal is not a fallback to infer:
        /// the builder aborts silently.
        enum class TypeOfFallback : uint8_t { None, ReportedNoMatching };
        std::map<std::string, TypeOfFallback> typeofFallbacks;
        /// The key a static access names its member by, computed once by the checker with the
        /// shared evaluator. A refused key is one the checker has already reported
        /// `StaticAccessNotConstant` for; the graph builder stops silently on it.
        std::optional<std::string> staticAccessKey;
        bool staticAccessKeyRefused = false;
        /// A key written as a call whose fold refused: the checker ran the one evaluation and
        /// recorded what the builder reports, so the call is named by its own `FoldCall*`
        /// diagnostic at the access rather than as an anonymous non-constant expression.
        enum class StaticKeyFoldRefusal : uint8_t {
            None,
            ArgumentNotConstant,
            HasEffects,
            TooDeep,
            ResultNotConstantKind,
            NotEvaluable,
        };
        StaticKeyFoldRefusal staticAccessFoldRefusal = StaticKeyFoldRefusal::None;
        std::string staticAccessFoldCall;
        std::string staticAccessFoldReason;
        /// The same key when the access stands in a static expansion round and the key differs
        /// from round to round (`for n in fields T do t.[n]`), by the round path the checker
        /// walked. An empty value is a key the checker reported as not constant in that round.
        std::map<TypeOfRoundPath, std::optional<std::string>> staticAccessRoundKeys;
        /// The case a value-level `match type` selects, by the static round the selection was made
        /// in: the arm whose pattern selected the subject and whose guard, when it has one, held.
        /// The graph builder builds that arm and decides nothing about the guard itself. A round
        /// with no entry was left open by this stage (an open subject, a guard it cannot read),
        /// and the builder makes the selection there as it does for a case no round records.
        std::map<TypeOfRoundPath, Node *> typeMatchRoundCases;
        /// The completion of a lambda's signature from the function type of its position; see
        /// `LambdaCompletion`. Absent where the lambda needed none, or where the position is
        /// not settled yet (a template body's type variable; a call argument whose call has not
        /// been selected).
        std::optional<LambdaCompletion> lambda;
        /// The packs an instance's signature expanded into named parameters (`...P`, `...Node<P>`):
        /// the completed signature holds one parameter per member from `first` on, named
        /// `<name>_0`, `<name>_1`, ..., and the body reads the name as the tuple of them. Filled by
        /// the checker where the instance is made; empty when the instance expands no pack.
        std::vector<LambdaPack> packs;
        /// The declaration identity text of a compile-time callable `with` argument: a generic
        /// template's or an overload group's identity text (`module::name`), a local function or
        /// function group's own text (`module::name#<chain>.<ordinal>`, the chain of the named
        /// functions the declaration is written in, each with which same-named function of its
        /// enclosing declaration it is, and which same-named local group of the innermost body it
        /// is), or the text a hidden `$template:` binding carried down. Written by the type checker
        /// where it resolves the name; the graph builder reads this text and computes no identity
        /// of its own. Empty for an ordinary value.
        std::string callableIdentity;
    };

    const TypedNode *find(NodeId id) const;
    TypedNode *find(NodeId id);
    /// The record of `id`, made empty when there is none.
    TypedNode &entry(NodeId id);

    void setType(NodeId id, Type *type);
    void setExpected(NodeId id, Type *expected);

    Type *typeOf(NodeId id) const { return fieldOf(id, &TypedNode::type); }
    Type *expectedOf(NodeId id) const { return fieldOf(id, &TypedNode::expected); }

    /// The number of nodes that have a record.
    size_t size() const { return records_.size(); }

    /// Gives `to` the record of `from`. For the one case a record may be shared -- the same
    /// expression in the same checking context, copied by a syntax clone. A node with no record
    /// of its own is left without one.
    void adopt(NodeId from, NodeId to);

  private:
    Type *fieldOf(NodeId id, Type *TypedNode::*field) const;

    std::unordered_map<NodeId, TypedNode> records_;
};

/// The type-checking side's source of checked copies for a node the graph builder builds in a
/// context of its own. A generic function's instance body is one such node: its source tree has
/// no records for the body, and the instance needs a copy whose records are that instance's. A
/// rest/with-rest call expansion is another: one expansion is one instance -- one copy of the
/// declaration's body under one set of concrete argument types, one record -- and the builder
/// builds that copy in the caller's graph. The checker owns the copy and its records; the builder
/// reads the copy.
class TypedBodySource {
  public:
    virtual ~TypedBodySource() = default;
    /// The copy of `function` checked for `instanceType` under `bindings`, made once per `key`.
    /// `constas` are the values the instance's compile-time parameters take (the same values the
    /// instance key states), null when the caller has none. `enclosingConstas` are, for a template
    /// written inside a body, the compile-time values that body holds: a body checked on demand
    /// reads them as the names of its declaration (empty for a template at a module's top level,
    /// null when the caller names none). Null when this source cannot supply one.
    virtual node_ptr_t instanceFunction(
        const Node *function, Type *instanceType,
        const camel::core::type::type_bindings_t &bindings, const std::string &key,
        const std::map<std::string, camel::core::data::data_ptr_t> *constas          = nullptr,
        const std::map<std::string, camel::core::data::data_ptr_t> *enclosingConstas = nullptr) = 0;
    /// The copy of a rest/with-rest declaration's body checked for one call expansion, made once
    /// per `key`. `instanceType` is the expanded concrete signature (the fixed parameters at
    /// their call-site types, each pack a tuple of its arguments' types), `bindings` the call's
    /// type arguments (the pack variable bound to its pack included), `constas` the values the
    /// compile-time parameters take. `call` is the call node the expansion stands for: the body's
    /// records are keyed by its round, the same round the builder stands in when it builds the
    /// copy. Null when this source cannot supply one.
    virtual node_ptr_t restFunction(
        const Node *function, Type *instanceType,
        const camel::core::type::type_bindings_t &bindings, const std::string &key,
        const std::map<std::string, camel::core::data::data_ptr_t> *constas, const Node *call) = 0;
};

} // namespace camel::compile::gct