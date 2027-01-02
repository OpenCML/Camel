// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * An ordinary operator: one position per operand, each cotangent the rule library's own
 * answer for that position, expanded where the operator stood.
 *
 * The arm of `buildTransposeMember`'s switch for this family, moved here whole: the same lines, the
 * same comments, the same order, indented one level less (the project formatter joins the few
 * continuations that then fit). Nothing was deleted and nothing was merged with a neighbour -- the
 * duplication this file makes visible beside its siblings is the next step's subject.
 */

#include "camel/core/derivative.h"
#include "camel/core/loop_kind.h"
#include "camel/core/operator_table.h"
#include "camel/core/type/tree.h"
#include "camel/graph/oper_shape.h"
#include "operand_direction.h"
#include "transpose/walk_member.h"

#include <array>
#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace camel::transforms {

using camel::runtime::gateWaitsOf;
using camel::runtime::valueBehindGates;

namespace mm = camel::core::mm;
namespace rt = camel::runtime;
using camel::core::type::ArrayType;
using camel::core::type::FunctionType;
using camel::core::type::Type;
using camel::runtime::gc_node_ref_t;
using camel::runtime::GraphId;

bool MemberWalk::nodeOper(gc_node_ref_t ref, const camel::runtime::GCNode *node) {
    auto &draft = transaction.edit();
    // An operator whose answer is an aggregate the body read member by member (the
    // record `pick_at` reads out of an array): its cotangent is the aggregate the
    // members' cotangents join into, as it is for a call's answer, and the law is
    // handed that. A value also used whole keeps that cotangent in the same sum.
    if (const auto memberSlots = memberCotangents.find(ref);
        memberSlots != memberCotangents.end()) {
        if (!joinMemberRead(ref, memberSlots->second)) {
            return false;
        }
    }
    // Where this rule's cotangent could go. A value whose type has no tangent space
    // cannot receive one, and an output with none has no cotangent to hand out. A step
    // like that is not passed over here with the zero of its own type: the family is
    // asked for a rule first (below), and a step that answers with a value holding no
    // cotangent *and* has no rule is refused by name. Handing back the zero instead
    // answers a derivative the program asked for and did not get -- a device value
    // holds the same numbers as the host value it was made from, so the cotangent at
    // such a step is one that exists somewhere, and a zero is a wrong number rather
    // than a missing one (design principles 12.1).
    const auto *body           = function->nodeBodyAs<camel::runtime::GCOperBody>(ref);
    const std::string_view uri = body->uri();
    // An operator that registers `noGradient`
    // (`src/kernel/include/camel/core/derivative.h#noGradient`) answers no cotangent at any
    // operand: its result is the zero its own type states, and the cotangent arriving on it is
    // discarded rather than handed on -- a step like `:tangent/zeros_arr`, whose only operand is
    // read for its shape and element types and never for its values
    // (`src/kernel/builtin/operators/struct.cpp#__tangent_zeros_arr__`). That is a fact the
    // derivative registry already states for the operator, per URI, so the walk reads it there
    // instead of asking the rule library for a law no law should have to write.
    const auto operatorId     = camel::core::OperatorTable::instance().lookup(uri);
    const bool answersNothing = operatorId.has_value() &&
                                camel::core::DerivativeRegistry::instance().findRule(*operatorId) ==
                                    &camel::core::noGradient;
    {
        // The shared shape asks whether any operand carries a direction; what a direction is here
        // is a value with a cotangent space that is not a constant, and that answer stays at this
        // site. `answersNothing` is a fact about the operator -- its rule is `noGradient` -- and
        // not about its operands, so it is asked beside the operand question rather than inside it.
        const bool anyReceiver =
            anyOperandWithADirection(function->normInputsOf(ref), [&](gc_node_ref_t operand) {
                return !isConstant(operand) && hasTangentSpace(operand);
            });
        if (!anyReceiver || answersNothing) {
            for (const gc_node_ref_t operand : function->normInputsOf(ref)) {
                if (!isConstant(operand)) {
                    noteZero(operand, ref);
                }
            }
            return true;
        }
    }
    // The step's own operands, read here because the law's key depends on how many
    // there are: an operator can file one key at one count and another at another
    // (`:op/idx_arr` is `index_into(x, i)` at two operands and `index_into_axis(x, i,
    // at)` at three), and the count asked is the node's, not the law's ports -- a law
    // may be handed more ports than the node has operands (the extents this walk
    // appends below), and those are not operands.
    const auto normOperands   = function->normInputsOf(ref);
    const size_t operandCount = normOperands.size();
    // A read of one element out of a rank-one array whose type states no length: the shared reading
    // (`transposeLengthlessElementRead`, `transpose/walk.h`) transposes it as `pick_at`'s law at
    // the forward array's length, forwarding the array where the walk has its value and asking for
    // the parameter's where it does not (design principles 5.4, 9.9). What the `transpose`
    // operator's own call site does with a port its promise does not write is that site's reading
    // (`entry.cpp`: `ParameterShape`, the declaration to state). A declaration that leaves the
    // **rank** open (`T[..]`) or states a rank above one still stops at the declaration's name
    // below.
    switch (transposeLengthlessElementRead(
        walkCtx,
        ref,
        cotangent[ref],
        forward,
        [&](gc_node_ref_t target, gc_node_ref_t node) { addCotangent(target, node); },
        askForParameterValue,
        portParameter,
        true)) {
    case LengthlessReadAnswer::NotThisRead:
        break;
    case LengthlessReadAnswer::Answered:
        return true;
    case LengthlessReadAnswer::Asked:
    case LengthlessReadAnswer::Refused:
        return false;
    }
    // A law that takes the extents of an operand's type as its last port (`idx_arr_t`:
    // the read of one element, `xs[i]`, scatters into zeros of the extents the type of
    // `xs` states) has no instance for an array whose type states none, and the
    // declaration is the repair, so the refusal says so instead of counting type
    // parameters.
    if (const auto unstated =
            unstatedParameterForExtentsLaw(walkCtx, uri, normOperands, portParameter);
        unstated.has_value()) {
        refuse(TransposeRefusalCause::ParameterShape, *unstated);
        noteUnstatedParameter(*unstated);
        os << " uri=" << uri << " node=" << ref << " param=" << *unstated << " param-type="
           << (state.refusal.paramType.empty() ? std::string("?") : state.refusal.paramType)
           << '\n';
        return false;
    }
    // A read of the last element is one position of a sequence: its transpose is the same
    // scatter `pick_at_t` writes for `pick_at(xs, position, length)`, with the position the
    // last one and the length a value of the forward side. The length is the loop's own
    // round count when the sequence is a loop's collected array, taken from the sequence
    // the loop iterates (`to_array`'s length, or the two bounds of its interval) -- the
    // same count the loop's own transpose reads, so the read uses the positional law and
    // no law of its own.
    if (camel::runtime::shapeOfOperator(body->oper) == camel::ops::OperShape::LastElement &&
        operandCount == 1) {
        const gc_node_ref_t sequence         = normOperands.front();
        const std::optional<MemberRead> read = memberReadOf(*function, sequence);
        const camel::runtime::GCNode *const holderNode =
            read.has_value() ? function->node(read->value) : nullptr;
        // The length a positional law needs is the forward array's own length. The forward value
        // is in hand for a parameter and for a value the body computed; only a loop's collection,
        // whose region the forward copy cannot enter, falls back to the round count of the loop
        // that produced it.
        gc_node_ref_t roundCount            = rt::kInvalidNodeRef;
        const gc_node_ref_t forwardSequence = forward(sequence);
        if (forwardSequence != rt::kInvalidNodeRef) {
            const std::array<gc_node_ref_t, 1> only{forwardSequence};
            roundCount = draft.addOperNode(Type::Int64(), nullptr, camel::core::uri::StructLenArr);
            draft.setNormInputs(
                roundCount,
                std::span<const gc_node_ref_t>(only.data(), only.size()));
        } else if (askForParameterValue(sequence)) {
            return false;
        }
        if (roundCount == rt::kInvalidNodeRef && read.has_value() &&
            read->kind == rt::MemberKind::TupleIndex && holderNode != nullptr &&
            holderNode->kind == rt::GCNodeKind::Loop) {
            const gc_node_ref_t loop   = read->value;
            const uint32_t collections = rt::loopBodyOf(*function, loop).collectionCount;
            const Type *const loopType = holderNode->dataType();
            const std::optional<size_t> arity =
                loopType != nullptr ? camel::core::type::tree::arity(loopType) : std::nullopt;
            if (arity.has_value() && collections > 0 && *arity >= collections) {
                const size_t states = *arity - collections;
                if (read->place >= states && read->place < *arity &&
                    camel::core::loopHasIterable(function->loopKindOf(loop))) {
                    const auto loopNorm = function->normInputsOf(loop);
                    const gc_node_ref_t sequenceValue =
                        loopNorm.empty() ? rt::kInvalidNodeRef : forward(loopNorm.front());
                    if (sequenceValue != rt::kInvalidNodeRef) {
                        if (function->loopIterableFormOf(loop) ==
                            camel::core::LoopIterableForm::Interval) {
                            const std::array<gc_node_ref_t, 1> pair{sequenceValue};
                            const gc_node_ref_t lower = draft.addMemberReadNode(Type::Int64(), 0);
                            draft.setNormInputs(
                                lower,
                                std::span<const gc_node_ref_t>(pair.data(), pair.size()));
                            const gc_node_ref_t upper = draft.addMemberReadNode(Type::Int64(), 1);
                            draft.setNormInputs(
                                upper,
                                std::span<const gc_node_ref_t>(pair.data(), pair.size()));
                            const std::array<gc_node_ref_t, 2> span{upper, lower};
                            roundCount = draft.addOperNode(
                                Type::Int64(),
                                nullptr,
                                camel::core::uri::SubInt64);
                            draft.setNormInputs(
                                roundCount,
                                std::span<const gc_node_ref_t>(span.data(), span.size()));
                        } else {
                            const std::array<gc_node_ref_t, 1> only{sequenceValue};
                            roundCount = draft.addOperNode(
                                Type::Int64(),
                                nullptr,
                                camel::core::uri::StructLenArr);
                            draft.setNormInputs(
                                roundCount,
                                std::span<const gc_node_ref_t>(only.data(), only.size()));
                        }
                    }
                }
            }
        }
        if (roundCount != rt::kInvalidNodeRef) {
            const std::array<gc_node_ref_t, 2> lastRound{roundCount, intConstantNode(walkCtx, 1)};
            const gc_node_ref_t lastPosition =
                draft.addOperNode(Type::Int64(), nullptr, camel::core::uri::SubInt64);
            draft.setNormInputs(
                lastPosition,
                std::span<const gc_node_ref_t>(lastRound.data(), lastRound.size()));
            Type *const stepType = cotangentTypeOf(ref);
            if (stepType != nullptr) {
                const std::vector<gc_node_ref_t> positional{sequence, lastPosition, roundCount};
                const Type *const sequenceType = function->node(sequence) != nullptr
                                                     ? function->node(sequence)->dataType()
                                                     : nullptr;
                const std::vector<Type *> offered{
                    const_cast<Type *>(sequenceType),
                    Type::Int64(),
                    Type::Int64()};
                const std::vector<bool> answered{true, false, false};
                bool lawFits            = false;
                const RuleChoice chosen = chooseTransposedRule(
                    *state.context,
                    state.program,
                    state.family,
                    "tensor:pick_at",
                    positional,
                    3,
                    [&](gc_node_ref_t node) -> const Type * {
                        const camel::runtime::GCNode *at = function->node(node);
                        return at != nullptr ? at->dataType() : nullptr;
                    },
                    stepType,
                    &answered,
                    &offered,
                    &lawFits);
                if (lawFits && !chosen.rule.name.empty()) {
                    // The shared read law is logged as applied by the expansion
                    // (`LAW_APPLIED`); the member's `rhs` list names the rules of the
                    // loop's own steps, which this read delivers the cotangent to.
                    // The law's `T` is the cotangent of one entry of the sequence: the
                    // read's result type is the entry, so its cotangent is the whole of
                    // `stepType`, an array entry included.
                    const std::vector<Type *> lawTypes{
                        stepType,
                        const_cast<Type *>(sequenceType),
                        Type::Int64(),
                        Type::Int64()};
                    const auto valueOf = [&](size_t slot) -> gc_node_ref_t {
                        return slot < positional.size() ? positional[slot] : rt::kInvalidNodeRef;
                    };
                    std::string why;
                    bool noInstance            = false;
                    bool refusedAtTheLaw       = false;
                    size_t unbound             = std::numeric_limits<size_t>::max();
                    const gc_node_ref_t answer = expandRuleByName(
                        *state.context,
                        *state.ruleGroup,
                        *walkCtx.transaction,
                        chosen.rule.name,
                        valueOf,
                        {cotangent[ref]},
                        0,
                        lawTypes,
                        why,
                        &noInstance,
                        &unbound,
                        &state.helperVariants);
                    if (answer == rt::kInvalidNodeRef) {
                        std::optional<size_t> unboundSlot;
                        if (unbound != std::numeric_limits<size_t>::max()) {
                            unboundSlot = unbound;
                        }
                        const std::vector<gc_node_ref_t> lawInputs{sequence};
                        refuseOperandCotangent(
                            walkCtx,
                            ref,
                            uri,
                            lawInputs,
                            0,
                            chosen.rule.name,
                            why,
                            noInstance,
                            unboundSlot,
                            refusedAtTheLaw,
                            false,
                            true,
                            askForParameterValue,
                            portParameter);
                        return false;
                    }
                    addCotangent(sequence, answer);
                    return true;
                }
            }
        }
    }
    const auto candidates = state.family.rulesOf(std::string(uri), operandCount);
    if (candidates.empty()) {
        // A step whose own value holds no cotangent is refused here rather than passed
        // over: the family was asked first, so a rule this walk could use has already
        // been taken, and what is left is a value no law answers and no space can hold.
        // Answering its zero would hand the program a number where it asked for a
        // derivative (design principles 12.1), which is the reading this site exists to
        // make impossible -- so the word says which of the two facts stopped it, and
        // the sentence names the operator and the place.
        const bool holdsCotangent = hasTangentSpace(ref);
        const auto rule           = state.family.ruleOf(std::string(uri), operandCount);
        // A read of the last element answers with the word that says *which* fact is missing, and
        // the fact is not the index's: the transposition of `last(xs)` is `ct` at the last position
        // of an array of zeros whose length is `len(xs)`, and that length is a value of the forward
        // side -- a transposition is handed the cotangent and no forward value (design principles
        // 6.3), while `T[]` carries no length in its type (5.4). So no law can be written for it,
        // and `no-length-in-hand` is the word `refusal_text.cpp` says in a sentence. Every other
        // operator keeps the index's own word: `unbound` says the key had nothing, which is true of
        // this one too and is not the edit a reader makes.
        //
        // Which operator the read is comes from its record and not from the letters of its URI: the
        // shape `LastElement` is stated once, where the operator is registered beside the
        // implementation it names (`src/kernel/builtin/executors/builtin.cpp#declareShape`), and an
        // operator's identity is the table's and the declarations' that fill it
        // (architecture section 7). A URI spelled here would be a second place that knows an
        // operator by name -- the reading `check-operator-uri-literals` keeps out of a business
        // file -- and it would stop matching the day the operator's record stopped saying what kind
        // of read it is.
        const bool lengthIsTheMissingFact =
            camel::runtime::shapeOfOperator(body->oper) == camel::ops::OperShape::LastElement;
        const char *reason =
            !holdsCotangent     ? "no-tangent-space"
            : !rule.has_value() ? (lengthIsTheMissingFact ? "no-length-in-hand" : "unbound")
            : rule->status == camel::core::RuleLookup::NoSuchFamily ? "no-such-family"
                                                                    : "no-rule";
        refuse(TransposeRefusalCause::Rule);
        // The where of this refusal, recorded for the sentence as well as the log: the
        // step is this node, its operator is this uri, and the lookup answered this
        // word. The site has all three -- the log has printed them since the walk
        // existed -- and the sentence a reader is handed
        // says which step had no rule.
        state.refusal.node   = ref;
        state.refusal.uri    = std::string(uri);
        state.refusal.lookup = reason;
        os << " uri=" << uri << " reason=" << reason << '\n';
        return false;
    }
    // An operator is walked at whatever operands it has, and the *law* says which of
    // them are positions a cotangent is answered for: `mean_axis(xs, axis, keepdims)`
    // has three ports, the law names all three, and the last two answer nothing because
    // `int` and `bool` have no tangent space (`tangentSpace.h`). A count check such as
    // `normOperands.size() != 2 && != 1` would refuse every three-operand step before
    // the law is looked up, and refuse a shape the law already describes.
    //
    // What it was protecting against is a law whose right side reads a **forward value
    // the call site cannot hand it** -- an intermediate node's, or a parameter's whose
    // type states no shape. That is now answered where it happens and refused by name
    // there
    // (`parameter-shape`, and the port-count guard in `buildTransposeGraph`), so the
    // count is gone rather than merely loosened: a count is not the fact, and a reader
    // told "arity" learns nothing about what to change. The list the rule's parameters
    // line up with is the node's *port* list: the normal operands, then the `<>` ones
    // (`OpDef::params` written `withAfterNorm`). A rule for an operator that takes its
    // axis or its target shape in `<>` position declares that argument beside the value
    // it differentiates, so the cotangent is asked for over the same list -- and the
    // context positions answer no cotangent (they are constants with no tangent space),
    // which the loop below already says of them.
    std::vector<gc_node_ref_t> inputs(normOperands.begin(), normOperands.end());
    for (gc_node_ref_t input : function->withInputsOf(ref)) {
        inputs.push_back(input);
    }
    // The rule the operands chose was written for a shape, and the index does not read
    // shapes: the operand types say whether this node is that shape before the right
    // side is expanded at a type tuple it was not written for. The list of positions
    // the walk will answer -- a constant, a value with no tangent space -- goes with
    // the question (`chooseRuleAmong`'s `answered`), because a position the law is
    // never handed cannot make the law wrong.
    const gc_node_ref_t ct = cotangent[ref];
    // The step's cotangent space, asked once and asked of the node's own type: the law
    // is chosen at it and the right side is expanded at it. A node that holds a
    // cotangent has a tangent space (`addCotangent` asked), so a null here is the
    // walk's own defect and not the program's -- refused rather than answered with a
    // `float` the law would then be instantiated at.
    Type *const stepCotangentType = cotangentTypeOf(ref);
    if (stepCotangentType == nullptr) {
        os << "TRANSPOSE function=" << function->name() << " node=" << ref
           << " no-cotangent-space\n";
        refuse(TransposeRefusalCause::Signature);
        return false;
    }
    std::vector<Type *> operandTypes;
    std::vector<bool> answered;
    operandTypes.reserve(inputs.size());
    answered.reserve(inputs.size());
    for (const gc_node_ref_t input : inputs) {
        const camel::runtime::GCNode *inputNode = function->node(input);
        operandTypes.push_back(
            inputNode != nullptr ? const_cast<Type *>(inputNode->dataType()) : nullptr);
        answered.push_back(!isConstant(input) && wantsCotangent(input) && hasTangentSpace(input));
    }
    bool fits = false;
    // The `<>` value the node carries at each of its ports, so a law whose left side
    // spells its own configuration -- `log_softmax_t`'s `log_softmax<0>`, `conv2d_t`'s
    // `conv2d<1, 0>` -- is asked about the node's configuration and no other's.
    const std::function<std::optional<slot_t>(gc_node_ref_t)> valueOf =
        [&](gc_node_ref_t node) -> std::optional<slot_t> {
        const slot_t *value = ::camel::transforms::payload_detail::constantOf(*function, node);
        return value != nullptr ? std::optional<slot_t>(*value) : std::nullopt;
    };
    RuleChoice choice = chooseTransposedRule(
        *state.context,
        state.program,
        state.family,
        uri,
        inputs,
        normOperands.size(),
        [&](gc_node_ref_t node) -> const Type * {
            const camel::runtime::GCNode *at = function->node(node);
            return at != nullptr ? at->dataType() : nullptr;
        },
        stepCotangentType,
        &answered,
        nullptr,
        &fits,
        &valueOf);
    // A law that has no extents in hand names one port more than its operator has and
    // is handed them: the extents of the first operand whose type writes them down,
    // read by `extent_of`'s rule and no value of the program. It is *offered* second,
    // so every law that answers a node without them answers exactly as it did -- the
    // widening can only reach a step the laws left unanswered before it.
    Type *extentsOf           = nullptr;
    bool offeredExtents       = false;
    gc_node_ref_t extentsNode = rt::kInvalidNodeRef;
    if (!fits) {
        for (const gc_node_ref_t input : inputs) {
            const camel::runtime::GCNode *inputNode = function->node(input);
            Type *const type =
                inputNode != nullptr ? const_cast<Type *>(inputNode->dataType()) : nullptr;
            if (camel::core::type::statedExtentsOf(type).has_value()) {
                extentsOf = type;
                break;
            }
        }
        if (extentsOf != nullptr) {
            std::vector<Type *> widened = operandTypes;
            widened.push_back(intArrayTypeOf());
            bool widenedFits       = false;
            RuleChoice withExtents = chooseTransposedRule(
                *state.context,
                state.program,
                state.family,
                uri,
                inputs,
                normOperands.size(),
                [&](gc_node_ref_t node) -> const Type * {
                    const camel::runtime::GCNode *at = function->node(node);
                    return at != nullptr ? at->dataType() : nullptr;
                },
                stepCotangentType,
                &answered,
                &widened,
                &widenedFits,
                &valueOf);
            if (widenedFits) {
                choice         = withExtents;
                operandTypes   = widened;
                offeredExtents = true;
                fits           = true;
                extentsNode    = statedExtentsNodeOf(transaction, extentsOf);
            }
        }
    }
    if (!fits) {
        // A law of the reduction family wants an operand's extents, and no operand of
        // this step states one: the operand is a value that came from a parameter whose
        // type does not write its shape down (`float[..]`), and the extents the law
        // needs are exactly the part of that type that is missing. The repair is a
        // declaration, so the refusal names it (`parameter-shape`) instead of the step
        // that noticed.
        //
        // Only a step with no law that fits is recorded this way, and only when an
        // operand's own type is an array that states no shape: a step whose law
        // answered is not asked for anything here.
        if (extentsOf == nullptr) {
            const auto unstatedArrayBehind = [&]() -> std::optional<size_t> {
                // One walk-back, shared with the rule-expansion path below: the same
                // question ("which declaration leaves this operand's shape open?") has
                // one answer, or the two entrances name different parameters. The
                // walk-back is `unstatedParameterOfAnyInput` in `transpose/walk.h`.
                return unstatedParameterOfAnyInput(walkCtx, inputs, portParameter);
            };
            if (const auto unstated = unstatedArrayBehind(); unstated.has_value()) {
                refuse(TransposeRefusalCause::ParameterShape, *unstated);
                // The sentence a reader is handed names the declaration to edit, so the
                // name and the type travel with the refusal rather than only the
                // number; one writer fills both, and the rule-expansion entrance below
                // asks it.
                noteUnstatedParameter(*unstated);
                os << " uri=" << uri << " node=" << ref << " param=" << *unstated << " param-type="
                   << (state.refusal.paramType.empty() ? std::string("?") : state.refusal.paramType)
                   << '\n';
                return false;
            }
        }
    }
    if (choice.rule.name.empty()) {
        // The key has a law and the law was written for another shape: not `Rule`. That
        // sentence ("the rule table has no rule for a step of this body") describes a
        // lookup that found nothing, and this lookup found a law that says this step is
        // not what it takes. The class comes from the choice (`RuleRefusal::Shape`),
        // not from reading the sentence back: a family that had no word for the
        // difference wrote one class for both, and the case that pins it
        // (`showcase_s2`, `matmul_t.vector_operand_is_refused_by_shape`) exists because
        // the difference tells a reader which layer owes the fix. The three facts a
        // reader needs -- which node, which operator, and what the two type lists are
        // -- go into the record the sentence is rendered from, and the log says them
        // here so the reading above can be grepped to the same node.
        if (!choice.rule.name.empty()) {
            // The name is the one `chooseTransposedRule` synthesized for a law no
            // instance of which could be made: the expansion reports `rule-ranks` from
            // the real instance count, so the walk leaves this step to it.
        } else if (choice.refusal == RuleRefusal::Shape) {
            // The sentence this family has always written for the class: "the rule"
            // (the index entry a reader can go and look up), the law's own parameter
            // list, and the operands it was offered. Built here and not inherited from
            // `choice.why`, whose wording is the shared one ("the law takes ...") and
            // whose tail counts the data operands -- a count that belongs to the choice
            // and not to this refusal.
            const std::string shape = "the rule takes " + typeTextOf(choice.lawPorts) +
                                      ", and the operator has " + typeTextOf(choice.operandTypes);
            refuse(TransposeRefusalCause::RuleShape);
            state.refusal.node  = ref;
            state.refusal.uri   = uri;
            state.refusal.shape = shape;
            os << " uri=" << uri << " node=" << ref << " operands=" << normOperands.size()
               << " reason=" << shape << '\n';
            return false;
        } else {
            refuse(TransposeRefusalCause::Rule);
            os << " uri=" << uri << " reason=" << choice.why << '\n';
            return false;
        }
    }
    noteRule(choice.rule.name, uri);
    const std::string &chosenRule = choice.rule.name;
    // The choice refused nothing; this asks the same question at the types the
    // expansion will really build the right side from -- the choice decides *which*
    // law answers, at the instance it is chosen at, and this says whether the law it
    // picked is the shape the node is at the types the node has. Same predicate,
    // second instantiation: one criterion, not two classifications.
    {
        std::string whyNot;
        // The second ask is skipped when the extents were offered: the choice already
        // asked this same predicate at the widened tuple (`chooseRuleAmong`, one
        // criterion), and this one is made at the operands' own tuple, which the law
        // that names the extents does not fit by construction -- asking it again would
        // refuse the law for naming the port it was written for.
        if (!offeredExtents && state.context != nullptr &&
            !ruleTakesOperands(
                *state.context,
                state.program,
                chosenRule,
                operandTypes,
                answered,
                whyNot)) {
            refuse(TransposeRefusalCause::RuleShape);
            state.refusal.node  = ref;
            state.refusal.uri   = uri;
            state.refusal.shape = whyNot;
            os << " uri=" << uri << " node=" << ref << " operands=" << normOperands.size()
               << " reason=" << whyNot << '\n';
            return false;
        }
    }
    // The extents this step's law is handed, for the answer below and for nothing else.
    extentsValue = extentsNode;
    for (size_t i = 0; i < inputs.size(); ++i) {
        if (isConstant(inputs[i]) || !wantsCotangent(inputs[i])) {
            // A value parameter of a partial transposition takes no cotangent, and
            // computing one would need the value of a participating parameter -- the
            // one thing this graph does not have.
            continue;
        }
        if (!reachesAParticipant(inputs[i])) {
            // No cotangent this answer holds lands there (see `reachesAParticipant`):
            // the value is a number the graph reads, so asking the law for its answer
            // would ask for a participating operand's value beside the cotangent.
            continue;
        }
        if (!hasTangentSpace(inputs[i])) {
            // An operand whose type has no tangent space is not a position a cotangent
            // goes to: there is nothing for one to be. The rule's right side is written
            // for the positions that answer one -- `xs[i]`'s right side answers `xs`'s
            // cotangent alone, because the `i` is an `int` -- so asking it for this
            // position is not a gap in the rule but a question with no answer, and it
            // is recorded the way a cotangent landing on such a value always is rather
            // than refused. Same query as `transposeSignature`: the type answers.
            noteZero(inputs[i], ref);
            continue;
        }
        std::string why;
        bool noInstance      = false;
        bool refusedAtTheLaw = false;
        std::optional<size_t> unboundSlot;
        const gc_node_ref_t answer = ruleCotangent(
            chosenRule,
            inputs,
            i,
            ct,
            stepCotangentType,
            why,
            noInstance,
            refusedAtTheLaw,
            unboundSlot);
        if (answer == rt::kInvalidNodeRef) {
            refuseOperandCotangent(
                walkCtx,
                ref,
                uri,
                inputs,
                i,
                chosenRule,
                why,
                noInstance,
                unboundSlot,
                refusedAtTheLaw,
                false,
                true,
                askForParameterValue,
                portParameter);
            return false;
        }
        // A law answers in its own element type and rank (`T[...]`, `sum_to`'s
        // rank-zero array for a scalar operand): the cotangent of a number is a number
        // of the number's own width, so the answer enters the operand's place converted
        // where it enters, the way a loop state takes its answer (`enterStateType`).
        // Filed as it stood, a rank-zero array of another width sat in an `f32`
        // parameter's slot and was read at that width.
        gc_node_ref_t entering = answer;
        {
            const rt::GCNode *const target                        = function->node(inputs[i]);
            const auto *const answered                            = draft.header(answer);
            if (target != nullptr && target->dataType() != nullptr && answered != nullptr &&
                answered->dataType != nullptr &&
                camel::core::type::isFloatingScalar(target->dataType()->code()) &&
                answered->dataType->code() == camel::core::type::TypeCode::Array) {
                Type *const scalar = const_cast<Type *>(target->dataType());
                entering =
                    draft.addOperNode(scalar, nullptr, camel::core::constructedOperators().cast);
                draft.setNormInputs(entering, std::span<const gc_node_ref_t>(&answer, 1));
            }
        }
        addCotangent(inputs[i], entering);
    }
    // The extents belong to this step: the next one asks its own law.
    extentsValue = rt::kInvalidNodeRef;
    return true;
}

} // namespace camel::transforms
