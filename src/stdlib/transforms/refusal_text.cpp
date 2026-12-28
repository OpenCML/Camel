// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The words a refused transform says: one place for every refusal's sentence.
 *
 * A transform that cannot build its graph answers with a record of where it stopped (`WalkStop`,
 * `walk_stop.h`), and the operator turns that record into the fault a reader sees. The turning is
 * the same for every transform -- one question, one shape of sentence, one fault with one site
 * hint -- and only the transform's name and its two verbs are its own: those are the words table
 * below and nothing else. A copy per operator file was three sentences waiting to drift apart, and
 * the reader's question -- what stopped it, and where -- does not depend on which transform was
 * asked.
 *
 * The transpose is the one refusal whose record is a cause rather than a stop (`TransposeRefusal`):
 * its causes are the language's and each has a sentence of its own. Those live here too, so a
 * reader looking for what a refusal will say has one place to look; the words the walk records for
 * a lookup (`unbound`, `no-rule`, ...) are read through one mapping (`lookupWordOf`) instead of
 * being compared as strings in the middle of a sentence.
 */

#include "refusal_text.h"
#include "transforms/refusal_readings.h"

#include "transpose.h"
#include "transpose_operator.h"
#include "walk_stop.h"

#include "camel/core/error/runtime.h"

#include <format>
#include <string>
#include <string_view>

using camel::core::error::RuntimeDiag;

namespace camel::transforms {

using camel::core::error::ExecutionSiteHint;
using camel::core::error::RuntimeFault;

namespace {

/// The words one transform says a stop in: its name, the sentence it has for a stop with no place
/// and for a reason with no place, and the two halves of "it cannot build this construct".
/// Everything else about a stop -- where, which node, which operator, why -- belongs to the record
/// and is read the same way for every transform.
struct TransformWords {
    std::string_view name;
    /// `transforms: <name> <noPlace>`.
    std::string_view noPlace;
    /// `transforms: <name> <noPlaceWithReason> (<why>)`: the sentence a transform has for a reason
    /// it recorded without a place; empty when it has none and says `noPlace` instead.
    std::string_view noPlaceWithReason;
    /// `transforms: <name> <cannot><construct><yet> (<why>)`.
    std::string_view cannot;
    std::string_view yet;
    /// Whether `(<construct>: <why>)` is added after `noPlace`: true for the transform whose stops
    /// without a place still have a construct to name (a loop the forward lift could not rebuild).
    bool constructWithNoPlace;
};

constexpr TransformWords wordsOf(TransformName which) {
    switch (which) {
    case TransformName::Jvp:
        return {
            "jvp",
            "has no forward transform for this function",
            {},
            "cannot differentiate through ",
            "",
            true};
    case TransformName::Split:
        return {
            "split",
            "has no rule for this function",
            "does not build this function",
            "does not copy ",
            " yet",
            false};
    case TransformName::Vmap:
        // A stop with no place still has a reason and a construct to name: a batched graph is
        // built from graphs a transform made at run time, which have no source of their own, and
        // the reader is told what the walk stopped at and why (`a closure: ...`).
        return {
            "vmap",
            "has no batching for this function",
            "does not batch this function",
            "does not batch ",
            " yet",
            true};
    }
    return {"a transform", "has no rule for this function", {}, "cannot build ", "", false};
}

/// The ways a `Rule` refusal's lookup answered nothing, as a value. The walk records the log's word
/// for it (`TransposeRefusal::lookup`); which ways there are is the walk's question, and how each
/// is said to a reader is this file's -- so the spelling is read once, here.
enum class LookupWord { None, NoSuchFamily, NoRule, NoTangentSpace, Unbound, NoLengthInHand };

LookupWord lookupWordOf(std::string_view word) {
    if (word == "no-such-family") {
        return LookupWord::NoSuchFamily;
    }
    if (word == "no-rule") {
        return LookupWord::NoRule;
    }
    if (word == "no-tangent-space") {
        return LookupWord::NoTangentSpace;
    }
    if (word == "unbound") {
        return LookupWord::Unbound;
    }
    if (word == "no-length-in-hand") {
        return LookupWord::NoLengthInHand;
    }
    return LookupWord::None;
}
} // namespace

/// The sentence a reader is handed, rendered from the refusal the build recorded.
///
/// The cause is a value here, not a word read back out of the log: `buildTransposeMember` recorded
/// it where the walk stopped, the log spells that same value for a reader who greps, and this
/// spells it for one who is told what went wrong. A cause with no sentence of its own falls to the
/// sentence that names the shape -- the catch-all prints the log's own word for it, so a cause
/// added without a sentence says which cause it was instead of saying nothing.
///
/// Only the cause is decided here: the prefix `transpose has no transpose for this function` is
/// added by `throwTransposeRefusal` below, which is the one raise site, because it is what a reader
/// greps for and what the plans pin. The *where* the walk recorded (`TransposeRefusal`'s graph,
/// node, uri and lookup) is rendered with the cause it belongs to, and not here as a second
/// decision: a site records it once, and the log and the sentence read that one record.
std::string refusalSentence(const TransposeRefusal &refusal) {
    const std::string position = refusal.param.has_value() ? "the parameter at position " +
                                                                 std::to_string(*refusal.param + 1)
                                                           : std::string{};
    const auto namedShape      = [&refusal]() {
        const char *word = transposeRefusalWord(refusal.cause);
        return std::string(
                   "the shape this program used has no transpose (the transform named it `") +
               (word != nullptr ? word : "-") + "`)";
    };
    switch (refusal.cause) {
    case TransposeRefusalCause::None:
        // A build that refused before any site ran records no cause. Saying so is better than a
        // sentence about a shape nothing named.
        return "the transform gave no reason";
    case TransposeRefusalCause::LawReadsAValue:
        // The value class, and the sentence says which value: the rule needs one beside the
        // cotangent, and what it needs is not a shape a declaration could add -- the tangent's own
        // value (a transposition answers the tangent, it is not handed one) or a number whose shape
        // is already complete. The repair is a port, which is the neighbouring question page's
        // subject; saying "write the extents" here would name an edit that changes nothing.
        return position.empty()
                   ? std::string(
                         "the rule's right side reads a value the transposed function is not "
                         "handed, and no declaration of a shape supplies it")
                   : "the rule's right side reads a value " + position +
                         " is not handed, and no declaration of a shape supplies it";
    case TransposeRefusalCause::CotangentOnAPair:
        // A cotangent, not a value: this step read the call's answer as the (value, tangent) pair,
        // so no cotangent ever arrived on the tangent component and reading one slot's cotangent as
        // another's is the mistake the refusal exists to prevent.
        return "this step read the call's answer as a (value, tangent) pair, so no cotangent "
               "arrived "
               "on the tangent component and the call cannot be turned around";
    case TransposeRefusalCause::UnreadParameter:
        return position.empty()
                   ? "a parameter is never read by the body, so it answers no cotangent"
                   : position + " is never read by the body, so it answers no cotangent";
    case TransposeRefusalCause::ParameterValueNotPromised:
        // The member is the function the body makes it: it takes the parameter's value as a port.
        // What is missing is the promise -- `transpose(f)` is typed from `f`'s type, and a type
        // states no body, so the call site was told `(cotangent) => (cotangents)` and has no
        // argument for the port. Saying "the law reads a value" here would name the law, which is
        // fine; the edit is the call's shape, through a cut that writes the callee's type with the
        // values in hand.
        return (position.empty() ? std::string("the body reads a parameter's value")
                                 : "the body reads the value of " + position) +
               ", so its transpose takes that value as a port -- and the operator's type, written "
               "from the function's type and no body, has no parameter for it: take the cotangent "
               "through `vjp`, whose cut carries the value in its backward half's closure";
    case TransposeRefusalCause::NeedsAValueOutsideTheClosure:
        return "the member reads a value that the transposed function does not carry in its "
               "closure, "
               "so there is nothing to capture for it";
    case TransposeRefusalCause::NoCotangentArithmetic:
        // Named as what it is: the value is read more than once and its *type* has no sum, so there
        // is no cotangent to answer -- not a width the transform failed to support, and not a
        // program shape a reader can write differently without changing what it differentiates.
        return "a value the body reads twice has a cotangent type with no addition of its own, so "
               "its "
               "cotangents cannot be summed";
    case TransposeRefusalCause::ParameterShape:
        // The words are the registry's and not this file's: the kernel below raises this same cause
        // as `RuntimeDiag::TransposeNeedsParameterShape`, so a reader is handed the diagnostic the
        // language declares for the rule, and this case reads that message instead of writing a
        // second one that could drift from it. The parameter is named where the signature has names
        // and placed where it does not.
        return camel::core::error::runtimeDiagMessage(
            RuntimeDiag::TransposeNeedsParameterShape,
            {refusal.graph,
             refusal.paramName.empty() ? position : "the parameter '" + refusal.paramName + "'",
             refusal.paramType});
    case TransposeRefusalCause::State:
        return "a loop carries its state out of itself, and that shape has no transpose";
    case TransposeRefusalCause::CotangentPortMismatch:
        // **No program reaches this, so it is not a language rule**: an internal inconsistency that
        // no program reaches must say so, and must not be written as "the language does not allow
        // this". The two spellings are handed over verbatim because the repair is an edit to one of
        // them -- the law's port and the value the step really has -- but the sentence names the
        // fault as the compiler's: a law filed under its operator's head and operand count cannot
        // be tied to the shape a step has, and a program cannot make the two disagree (its
        // cotangent is `Tangent<ResultOf<F>>`, the type the declaration states). The check stays
        // because it guards a real internal inconsistency; it is a guard, not a judgement about
        // programs.
        return "internal error: the rule for '" + refusal.uri + "' takes its cotangent as `" +
               refusal.portType + "` and this step has a `" + refusal.handedType +
               "`; a law's port disagreeing with the value the walk hands it is a compiler defect "
               "and "
               "not the program's fault";
    case TransposeRefusalCause::LawAnswerShape:
        // The law, and the two spellings a reader compares: the type the law's right side answered
        // with and the type of the operand whose cotangent it claims to be. The
        // law's name comes first because the law is the edit; the operand's type second because it
        // is what the program wrote and the law did not. Neither is "an internal error": a law
        // written for a wider shape than its operator is called with is a mistake in the library,
        // and the transposition is where it becomes visible.
        return "the law " +
               (refusal.rule.empty() ? std::string("the index filed") : "`" + refusal.rule + "`") +
               " answers a `" + refusal.answerType + "` for an operand of type `" +
               refusal.answeredOperandType +
               "`, and a cotangent of a value has that value's own type";
    case TransposeRefusalCause::EachKeyed:
        // One of the `each` shapes: a cotangent is delivered to the round whose position it holds,
        // and a keyed `each` groups rounds by a key. The sentence names the construct first, then
        // the fact about positions, because that fact is what the reader has to change.
        return "an `each` whose rounds are keyed has no transpose: a round's cotangent is "
               "delivered at the round's position, and a key's group does not keep its rounds' "
               "positions, so the round a cotangent belongs to cannot be named";
    case TransposeRefusalCause::EachFiltered:
        return "an `each` whose rounds are filtered (`if`, `keep`) has no transpose: a round the "
               "condition drops leaves no position in the value, so a cotangent cannot be paired "
               "with the round that produced it";
    case TransposeRefusalCause::EachArrived:
        return "an `each arrived` has no transpose: its results arrive in the order the rounds "
               "finish, not in the rounds' positions, so a cotangent by position cannot name the "
               "round it belongs to";
    case TransposeRefusalCause::EachSpace:
        return "an `each` over a space that is neither one array nor one counted interval (a "
               "stream, or a tuple that pulls from one) has no transpose: the transposition hands "
               "each round's cotangent to the element at the round's position, and only a space "
               "whose rounds are numbered by the round's own number can take it";
    case TransposeRefusalCause::EachResults:
        return "an `each` whose value is not the array of one round result per element has no "
               "transpose: its rounds hand out a run or several results (a spread body), and the "
               "transposition answers one cotangent per round, at the round's position";
    case TransposeRefusalCause::EachShape:
        return "the `each`'s rounds are not one body region taking the round's element and handing "
               "out the round's result, or a value a round read from outside has no zero the "
               "transposed tree can write for its empty case";
    case TransposeRefusalCause::ClosureCaptures:
        return "a call here hands a closure with captured values (a function the body built over "
               "values it captured, at least one of them a value a cotangent is answered for) to "
               "another function, and the transposed callee does not take those captures as extra "
               "arguments yet: their cotangents would be dropped, so the call is refused instead "
               "of answering a number that is missing a term";
    case TransposeRefusalCause::CalleeBuiltFromAParameter:
        // **The language's rule, and the parameter it is about.** `transpose`
        // answers the map a linear function is; a call whose callee the body *built* out of a
        // parameter applies a function that parameter produced, so the function being transposed is
        // not linear in that parameter. The sentence names the parameter because that is the edit a
        // reader makes, and it says "not linear" and not "the answer has no source": the second
        // describes this walk, the first describes the language.
        return "this function is not linear in " +
               (refusal.paramName.empty() ? position
                                          : "the parameter '" + refusal.paramName + "'") +
               ": it builds the function this call applies out of that parameter";
    case TransposeRefusalCause::CallNoTranspose:
        // One of the two causes a call site can meet. It is true only here: the callee has no
        // transpose to call. A callee whose transpose *was* built, and whose member reads a value
        // the call site cannot hand over, must not be refused with this same sentence, since the
        // reading above the refusal would contradict it -- `TRANSPOSE
        // function=rulesets.jvp::index_into<float> graph=307 type=(int, float[], float) =>
        // (float[],) ... rhs=idx_arr_t` says the member exists. That shape is the word below, whose
        // position is the callee's own parameter index.
        return "this call's callee has no transpose of its own, so the call cannot be turned "
               "around";
    case TransposeRefusalCause::CallValueMissing:
        if (position.empty()) {
            // Naming only what the reading says: the member exists, and what it wanted has no
            // source at the call. Nothing here answers the value with one it does not have.
            return "the callee's transpose was built, but it reads a value this call does not "
                   "carry";
        }
        return "the callee's transpose was built, but " + position +
               " reads a value this call does not carry";
    case TransposeRefusalCause::CallValueComputedByTheBody:
        // The other shape: the value is not missing
        // from the call -- it is a value the function's own body computes, and it comes out of a
        // loop or a branch. Handing it over is not passing one more argument; it is turning the
        // region that computes it around, which is a transposition of a whole body.
        return position.empty()
                   ? std::string(
                         "the callee's transpose was built, but it reads a value the "
                         "function's own body computes out of a loop or a branch, so "
                         "carrying it means transposing that body")
                   : "the callee's transpose was built, but " + position +
                         " reads a value the function's own body computes out of a loop or a "
                         "branch, so carrying it means transposing that body";
    case TransposeRefusalCause::Rule:
        // The one cause whose sentence is built from the *where* as well as from the cause: which
        // function, which node, which operator, and which of the three ways the index had no rule.
        // The walk recorded all four at the site, and the log has printed all four since it existed
        // -- the sentence said "a step of this body" and left a reader with no step to look at.
        // A part the walk recorded as nothing is said to be missing rather than dropped: a gap
        // reads as "there is no such thing", which is the reading this sentence exists to prevent.
        {
            // Each of the three slots below can say "the walk recorded nothing here", and none of
            // those three sentences is reachable today: every graph the walk can enter has a name
            // -- a written-out lambda gets a synthesised one (`__g_48__`) -- and the one site that
            // records a `Rule` refusal always knows the node and its operator. They are written out
            // rather than left as a gap because a gap reads as "there is no such thing"; and if one
            // of them ever fires, the reading is that naming or the site's record is where the
            // defect is, not the program -- so the shape that reaches one is a compiler defect to
            // fix, never a sentence to widen.
            std::string about = "a step";
            about += refusal.graph.empty() ? " of a graph the walk did not name"
                                           : " of `" + refusal.graph + "`";
            std::string at;
            at += refusal.node.has_value() ? "node " + std::to_string(*refusal.node)
                                           : "a node the walk did not number";
            at += refusal.uri.empty() ? ", an operator the walk did not name"
                                      : ", operator `" + refusal.uri + "`";
            // The three ways the lookup answers nothing are three different facts about the tree,
            // and a reader fixes a different thing for each: a module that was not built, a family
            // that cannot spell the operator's name, or a family that is here and holds no rule.
            // The walk's word is read as a value (`lookupWordOf`) rather than compared here: the
            // record's spelling and the sentence a reader is told are one fact, and the mapping
            // between them is the only place both appear.
            std::string found;
            switch (lookupWordOf(refusal.lookup)) {
            case LookupWord::NoSuchFamily:
                found = "no module named `rulesets.transpose` was built into this program, so the "
                        "family holds no rule for any operator";
                break;
            case LookupWord::NoRule:
                found = "the family is built, and its index holds no rule under that operator's "
                        "name at the operand count it has";
                break;
            case LookupWord::NoTangentSpace:
                // The family was asked first and holds no rule, and the step's own value cannot
                // hold a cotangent -- a discrete value, or a handle such as a device value. The
                // walk no longer answers the zero of such a value: the derivative there is one the
                // program asked for, so the step is refused and both facts are named.
                found = "the value it answers has no cotangent space, and the family holds no rule "
                        "for the step";
                break;
            case LookupWord::Unbound:
                // The key itself was missing, and the site's word does not say which way: a family
                // that was never built spells no head at all, and an operator whose name the index
                // does not spell has none either. So the sentence names the key's origin and both
                // ways it can be absent, instead of claiming the family is here (the
                // missing-module shape reaches this branch when the step is a module operator,
                // whose key comes from the family's index -- the shape `no-such-family` covers only
                // an operator the family could spell without the module, like `:op/mul_d`).
                // The three facts the walk can prove, and nothing more. "The family holds no rule
                // for this operator" is the index's own reading (`candidates.empty()`); "transpose
                // is for linear functions" is the language rule; and `vjp` is the way to take a
                // gradient. What is *not* said is that the operator is not linear in its k-th
                // parameter: that would need the forward family's index, and a program that only
                // imports `rulesets.transpose` does not carry it -- so the claim is out of reach
                // here, and a wrong explanation is worse than none, because a reader acts on it.
                found =
                    refusal.uri.empty()
                        ? "the family holds no rule for that operator; `transpose` is for linear "
                          "functions, so take the gradient with `vjp`"
                        : "the family holds no rule for `" + refusal.uri +
                              "`; `transpose` is for linear functions, so take the gradient "
                              "with `vjp`";
                break;
            case LookupWord::NoLengthInHand:
                // The one key that is missing for a reason a program can act on, and the reason is
                // not "nobody wrote the law": the transposition of `last(xs)` is `ct` at the last
                // position of an array of zeros whose length is `len(xs)`, and that length is a
                // value of the forward side -- a transposition is handed the cotangent and no
                // forward value (design principles 4.3), while `T[]` carries no length in its type
                // (5.4). So no law can be written for it, and the sentence says what is missing
                // rather than sending a reader to write one. `vjp` is where the length is in hand:
                // the forward half of the read states it (`jvp_last_arr` passes `len(xs)`).
                found =
                    refusal.uri.empty()
                        ? std::string(
                              "the family holds no rule for that operator, and the one such a "
                              "rule would need is the array's length, which the reverse side is "
                              "not handed: take the gradient with `vjp`, which states it")
                        : "the family holds no rule for `" + refusal.uri +
                              "`, and the one such a rule would need is the array's length, "
                              "which the reverse side is not handed: take the gradient with "
                              "`vjp`, which states it";
                break;
            case LookupWord::None:
                found = "the walk recorded no reason for the lookup";
                break;
            }
            return about + " (" + at +
                   ") is one the transpose family `rulesets.transpose` cannot "
                   "turn around: " +
                   found;
        }
    case TransposeRefusalCause::RuleShape: {
        // The other half of the same lookup.
        // The index files a rule under the head of its left side and that head's operand count and
        // reads no operand types, so a key can hold a law written for another shape: this step has
        // a law, and the law's own parameter list says this step is not it. "No rule" would be a
        // sentence about a state this transform is not in. Everything a reader can act on is the
        // operator, the two type lists and the node, so all three are in the sentence; the operator
        // is the record's `uri`, the same field `Rule`'s sentence names, because it is the same
        // fact -- the key the law is filed under.
        std::string answer = "the rule the index filed for ";
        answer += refusal.uri.empty() ? std::string("this step") : "`" + refusal.uri + "`";
        answer += " was written for another shape";
        if (!refusal.shape.empty()) {
            answer += ": " + refusal.shape;
        }
        if (refusal.node.has_value()) {
            answer += " (node " + std::to_string(*refusal.node) + ")";
        }
        return answer;
    }
    case TransposeRefusalCause::RuleRanks: {
        // The neighbour of the sentence above: the builder's own words ("No matching function
        // found for argument types") name a helper rather than the law and never say the rank. Here
        // the law's pattern *took* the operands: the law was chosen, and its body -- the cotangent
        // helpers a law that serves several shapes writes, one overload per shape -- has nothing
        // for the ranks this step has. So the sentence names the law, the operator it is filed
        // under, and the ranks, because those three are what a reader edits or writes a case for.
        // The expansion's own words follow when the call wrote any: they name the helper the body
        // calls and the types it was handed, which is the difference between "this law serves other
        // ranks" and an edit.
        std::string answer = "the law ";
        answer += refusal.rule.empty() ? std::string("the index filed") : "`" + refusal.rule + "`";
        answer += " has no cotangent for ";
        answer += refusal.uri.empty() ? std::string("this step") : "`" + refusal.uri + "`";
        if (!refusal.ranks.empty()) {
            answer += " at operands of rank " + refusal.ranks;
        } else {
            answer += " at the operands this step has";
        }
        if (!refusal.expansion.empty()) {
            answer += ", and no instance of its body applies: " + refusal.expansion;
        } else {
            answer += ", and it serves the ranks its cotangents are written for";
        }
        if (refusal.node.has_value()) {
            answer += " (node " + std::to_string(*refusal.node) + ")";
        }
        return answer;
    }
    case TransposeRefusalCause::Condition:
        return "a bool condition has no cotangent space, so it carries no derivative";
    case TransposeRefusalCause::Signature:
    case TransposeRefusalCause::Exit:
        return "the graph's shape disagrees with the signature the call was written against";
    // No program in this tree reaches the shapes below yet, so each keeps the sentence that names
    // the shape instead of a sentence written for a cause nobody has read; when one becomes
    // reachable, give it the sentence it stands for.
    case TransposeRefusalCause::Arm:
    case TransposeRefusalCause::ArmTangents:
    case TransposeRefusalCause::Component:
    case TransposeRefusalCause::Join:
    case TransposeRefusalCause::Kind:
    case TransposeRefusalCause::Output:
    case TransposeRefusalCause::Range:
        return namedShape();
    }
    return namedShape();
}

std::string refusalText(TransformName which, const WalkStop &stop) {
    const TransformWords words = wordsOf(which);
    std::string text           = "transforms: ";
    text += words.name;
    if (stop.origin == camel::source::kInvalidOriginId) {
        if (!words.noPlaceWithReason.empty() && !stop.why.empty()) {
            text += ' ';
            text += words.noPlaceWithReason;
            // The construct the walk stopped at, when the transform names one without a place:
            // `does not build this function (a closure: ...)`. A transform whose no-place sentence
            // has no room for the construct keeps the reason alone.
            if (words.constructWithNoPlace && !stop.construct.empty()) {
                return text + " (" + stop.construct + ": " + stop.why + ")";
            }
            return text + " (" + stop.why + ")";
        }
        text += ' ';
        text += words.noPlace;
        // What stopped it, when the build wrote it down and this transform's sentence has room for
        // it: a loop the forward lift could not rebuild carries a sentence of its own, and without
        // it a reader was told that something had no transform, never which construct.
        if (words.constructWithNoPlace && !stop.construct.empty()) {
            text += std::format(" ({}: {})", stop.construct, stop.why);
        }
        return text;
    }
    if (stop.construct.empty()) {
        return std::format("{} has no rule for `{}` ({})", text, stop.uri, stop.why);
    }
    return std::format("{} {}{}{} ({})", text, words.cannot, stop.construct, words.yet, stop.why);
}

void raiseRefusal(TransformName which, const WalkStop &stop) {
    // A refusal with a sentence of its own says that sentence, at the node that stopped the build:
    // the sentence is the language's, and the place is what tells two calls of the same transform
    // apart.
    if (!stop.sentence.empty()) {
        throw RuntimeFault(
            RuntimeDiag::RuntimeError,
            {stop.sentence},
            "",
            nullptr,
            ExecutionSiteHint{.cachedOrigin = stop.origin, .keepRaiseSite = true});
    }
    const std::string text = refusalText(which, stop);
    if (stop.origin == camel::source::kInvalidOriginId) {
        // No place is known, so the fault stays where it was raised and the sentence is the whole
        // answer.
        throwRuntimeFault(RuntimeDiag::RuntimeError, text);
    }
    // The fault stands where the construct was written, not where the transform was called: the
    // hint names the node's origin and keeps the raising site as a related position, so the error
    // reads the body's `file:line` and still tells two calls of the same transform apart
    // (`ExecutionSiteHint::keepRaiseSite`). A refusal that only printed a reading would leave the
    // reader at the call site, guessing which operator in the body it was.
    throw RuntimeFault(
        RuntimeDiag::RuntimeError,
        {text},
        "",
        nullptr,
        ExecutionSiteHint{.cachedOrigin = stop.origin, .keepRaiseSite = true});
}

void throwTransposeRefusal(const TransposeRefusal &refusal) {
    // The refusal as a record, beside the sentence: a plan asks what was refused and where
    // (expect_refusal, and the reading log reader), and these fields are the answer. The sentence
    // below is this transform's own wording and stays out of the record, so a change of words is
    // not a change of the refusal. The cause keeps the word its own vocabulary gives it:
    // `transposeRefusalWord` is the one table both the printed sentence and this record read, so
    // every cause reaches the record as itself and a reader never gets `none` for a refusal that
    // knows what it is. No function name is recorded: the graph a refusal names is the walk's own
    // name for it, which a plan cannot pin.
    {
        RefusalReading record("transpose", {}, RefusalCause::None);
        if (const char *word = transposeRefusalWord(refusal.cause); word != nullptr) {
            record.atCauseWord(word);
        }
        if (!refusal.uri.empty()) {
            record.atUri(refusal.uri);
        }
        if (!refusal.rule.empty()) {
            record.atRule(refusal.rule);
        }
        noteRefusal(record);
    }
    // A cause the language has a rule for is raised as the diagnostic the registry declares for it,
    // not as the catch-all: `ParameterShape` is the shape rule -- the adjoint of a linear map needs
    // the shape of its domain, and the program's type does not state it -- so a reader is told to
    // write the shape in the type. Everything else keeps the sentence `refusalSentence`
    // renders from the cause.
    if (refusal.cause == TransposeRefusalCause::ParameterShape) {
        const std::string named =
            refusal.paramName.empty()
                ? (refusal.param.has_value()
                       ? "the parameter at position " + std::to_string(*refusal.param + 1)
                       : std::string("a parameter"))
                : "the parameter '" + refusal.paramName + "'";
        throwRuntimeFault(
            RuntimeDiag::TransposeNeedsParameterShape,
            refusal.graph,
            named,
            refusal.paramType);
    }
    throwRuntimeFault(
        RuntimeDiag::RuntimeError,
        "transforms: transpose has no transpose for this function: " + refusalSentence(refusal));
}

} // namespace camel::transforms
