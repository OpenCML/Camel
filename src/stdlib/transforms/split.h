// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The split of a lifted function: `split(f)`, the step between `jvp` and `transpose`
 * (`vjp(f) = transpose(split(reinterp<jvp>(f)))`, design 4.4).
 *
 * A lifted function carries a value and a tangent for every parameter, and answers with the pair
 * (result, tangent). `split` cuts that function in two along the pair, not along a position:
 *
 *   - the **forward half** takes the value of every parameter, keeps the part of the body that
 *     computes on values, and answers with the result and the **residuals** -- the forward values
 *     the backward half's rules multiply by, handed on beside the result;
 *   - the **backward half** takes the residuals and the tangent of every parameter, keeps the part of
 *     the body that reads a tangent, and answers with the tangent of the result. A forward value it
 *     reads is projected out of the residual tuple (ACCS, TupleIndex), so the cut is a value crossing
 *     between two graphs and not a recomputation.
 *
 * The residuals are a property of the *body*, not of the type: `f(x) = x` has none and
 * `f(x) = x*x` has one, and the two have the same lifted type. So the tuple is read off the graph
 * (`residualsOf`) before either half is built, and the halves are typed with it -- the identity
 * graph's forward half answers `(result, ())`, `f(x, y) = x*x*y`'s answers a three-member tuple.
 * The residual position in `Split<F>` is therefore a hole the compiler fills where the graph is in
 * hand; the operator resolver, which sees types only, gets a stand-in -- one
 * member per value parameter -- and that stand-in is the type a call site is checked against, never
 * what the graphs carry. It is not a reading: nothing prints it and it is never compared with the
 * graph. The count a reading states is the graph's (`residuals=`), and the halves' types are the
 * graphs' (`type=`). Nothing on the far side of the cut is recomputed.
 *
 * `g(x) = x*x` at 3 reads `forward y= 9.0`, `residual r0= (3.0)` and `tangent dx1= 6.0`, and 12.0 and
 * 0.0 for dx = 2 and dx = 0. On a lifted graph that computes nothing (two parameter ports and one tuple
 * fill -- what `reinterp<jvp>` produces for `f(x) = x`) no value crosses at all: `fwd(3.0)` is 3.0,
 * `lin(r0, 1.0)` is 1.0, and the residual tuple is empty.
 *
 * What is built is the straight-line tier: the body is copied node by node -- a port, a constant, an
 * operator, a fill, and a call (a rule's right side reaches the transform as a call whose callee is a
 * graph of the program, so the call is copied with its inputs placed on that half's side) -- and
 * everything else is refused *by name* at the node it was written at: a function value built by the
 * body, a branch, a loop, and an effect edge. A value the backward half reads crosses the cut as a
 * residual whether or not it is a parameter, so nothing is recomputed on that side: what it reads is
 * in the tuple, at the place `residualsOf` gave it.
 */

#pragma once

#include "walk_stop.h"

#include "camel/core/context/context_fwd.h"
#include "camel/core/source/ids.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/runtime/draft_fwd.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/graph_txn.h"
#include "camel/runtime/program_hold.h"

#include <iosfwd>
#include <span>
#include <string>
#include <vector>

class Function;

namespace camel::transforms {

/// The two halves of a lifted function, as types. `split(f)` answers the **forward** half: calling it
/// gives the value and the linear function `lin` closed over the residuals. So `forward` is
/// `(values...) => (result, lin)`, `backward` is `lin`'s own type `(tangents...) => tangent` -- with no
/// residual position in it -- and `closure` is the layout of `lin`'s closure tuple, one member per
/// residual, which the build reads off the backward graph. `pair` is the type the call `split(f)`
/// answers with, i.e. the forward half. `why` says why there are none when the function is outside
/// what the step takes.
///
/// The **forward** half is the one that carries the source's `with` list; `backward` carries none. A `with` value the backward half reads is a
/// residual, so it arrives in `lin`'s closure, and `lin` stays an ordinary function of the tangents -- which is what makes
/// `transpose(lin)` the declared `Pullback<F>` `(ct) => (..Tangent<ParamsOf<F>>)`.
struct SplitHalves {
    camel::core::type::FunctionType *forward    = nullptr;
    camel::core::type::FunctionType *backward   = nullptr;
    const camel::core::type::TupleType *closure = nullptr;
    const camel::core::type::Type *pair         = nullptr;
    std::string why;
};

/// The halves of a lifted function: every ordinary parameter is the pair `(value, tangent)` and the
/// exit is the pair `(result, tangent)`, so the counts are even in and two out. nullptr halves when
/// the function is not of that shape.
SplitHalves splitHalvesOf(camel::core::type::FunctionType *function);

/// The halves when the residuals are known -- which they are as soon as the *graph* is in hand,
/// because which values cross the cut is a property of the body (`residualsOf`). `split` builds its
/// halves with this one, so `lin` captures the values the graph names: none for the identity graph,
/// five for `f(x, y) = x*x*y`. `splitHalvesOf(function)` is the same call with no graph, i.e. an
/// empty closure -- the shape the operator resolver checks the call site against, since a signature
/// has nothing to name.
///
/// `captureDirections` are the directions of a moved closure's captures the cut has to hand the
/// backward half wherever it goes. There are two cuts, and they place them differently:
///
/// * **external** (`directionsInClosure`, the cut `split`/`split_transpose` makes of the bound
/// lifted
///   value it was handed): `lin` is a value the call site already holds, so its captures -- the
///   residuals **and** the directions -- are "now" and close `lin`; they come after the residuals
///   in its closure, and the forward half carries the directions as capture ports beside the
///   values.
/// * **internal** (the cut of a code that is itself being cut, i.e. a callee whose caller is being
/// cut
///   too): the directions are later inputs of *the caller's* differentiation. `lin` does not cross
///   the cut as a value carrying them: its closure stays the residuals, and the backward half takes
///   the directions as extra **parameters** after the tangents -- the caller's backward half
///   supplies them (its own tangent of the captured value), and transposing the call hands the
///   direction's cotangent back to that value. The forward half closes over the captures' values
///   alone.
///
/// The public type of `split`/`vjp` names neither: `lin`'s closure is not in a function type, and
/// the internal backward's extra parameters are the caller's wiring, not a signature a caller
/// writes.
SplitHalves splitHalvesWith(
    camel::core::type::FunctionType *function, camel::core::type::Type *residuals,
    const std::vector<camel::core::type::Type *> &captureDirections = {},
    bool directionsInClosure                                        = true);

/// The directions a cut of `function` carries, as the two layers place them.
struct CutDirections {
    /// The types appended to the backward half: its closure for an external cut, its parameters
    /// (after the tangents) for an internal one.
    std::vector<camel::core::type::Type *> types;
    /// The source closure nodes the types are the directions of, aligned with `types`.
    std::vector<camel::runtime::gc_node_ref_t> nodes;
    /// The forward half's capture ports for the directions: the same nodes for an external cut
    /// (`addCapturePorts` declares them), empty for an internal one (the forward half never reads
    /// one: they are later inputs).
    std::vector<camel::runtime::gc_node_ref_t> forwardNodes;
    /// True for the external cut (`types` close `lin`), false for an internal one (`types` are the
    /// backward half's extra parameters after the tangents).
    bool inClosure = false;
};
/// The directions of `function`'s moved closure as `externalCut` places them (see
/// `splitHalvesWith`). A cut whose closure is not a `(values, directions)` pair carries none: the
/// directions are then no later input this cut knows.
CutDirections cutDirectionsOf(const camel::runtime::GCGraph &function, bool externalCut);

/// Whether the cut being built is the **external** one. `buildSplitGraph` pushes its layer when it
/// starts and pops it when it answers, so the helpers of a build (`addCapturePorts`, a branch or a
/// loop cut built inside it) read the layer of the cut they belong to; a callee cut made inside a
/// build pushes its own layer (internal), and the outer layer is live again once it pops.
std::vector<bool> &splitCutExternalStack();
inline bool splitCutIsExternal() {
    return !splitCutExternalStack().empty() && splitCutExternalStack().back();
}

/// What an input of a cut function is when the source has it only **after** the cut: the tangent
/// half of an ordinary parameter, or the direction half of a moved closure's captures. This is the
/// one rule every half asks (`addCapturePorts`, `makeCopy`, `copyPairCall`): the forward half takes
/// the values the source has now, and everything named here belongs to the later half -- the
/// tangents `lin` takes as its parameters and the directions, which an external cut's `lin` closes
/// over beside the residuals and an internal cut's backward half takes as parameters after the
/// tangents. A forward half that reads one of these is refused by name at the read; no
/// port is added for it.
enum class LaterInput {
    None,
    ParameterTangent,
    CaptureDirection,
};
/// `at` receives the parameter index or the capture index of the answer, when the caller asks for
/// the name of the later input in a refusal.
LaterInput laterInputOf(
    const camel::runtime::GCGraph &function, camel::runtime::gc_node_ref_t ref,
    size_t *at = nullptr);
/// The closure nodes the forward half of an **internal** cut of `function` closes over: the
/// captures that are not later inputs, in the source's order (`addCapturePorts` declares one port
/// per entry). A closure laid out as `(values, directions)` by a lift is halved here, and a closure
/// of any other layout stays whole; a regrouped closure code (`closureCodeAsParams`), whose closure
/// is the directions alone, closes the forward half over nothing. An external cut closes over every
/// capture (`addCapturePorts`): the directions are bound there already.
std::vector<size_t> forwardClosureIndexesOf(const camel::runtime::GCGraph &function);

/// One residual: a value the forward half computes and the backward half reads, so that the cut
/// between the two graphs carries it instead of recomputing it. A `with` port the backward half reads
/// is one of these even though nothing computes it: the forward half holds the port that receives the
/// value, and that port is what crosses.
struct Residual {
    /// The node of the lifted graph that computes the value -- a parameter port, a `with` port, or a
    /// node the forward half keeps.
    camel::runtime::gc_node_ref_t node = camel::runtime::kInvalidNodeRef;
    camel::core::type::Type *type      = nullptr;
    /// The parameter it is the value of, when it is a parameter; `kNotAParameter` when it is a value
    /// the forward half computes.
    size_t parameter = 0;
/// When this residual is the **linear half** of a call whose callee answers a pair: `node` is the
    /// call, and `type` is that half's type -- the callee's own backward half, `(tangents) => tangent`,
    /// with the values it reads in its closure. Nothing the callee computes crosses as a value: the
    /// call site never sees the residuals of `g`'s body, it sees `lin_g`.
    /// The two halves reach it differently: the forward half gets it as the second component of the
    /// call it placed (`ACCS 1`), and the backward half **calls** it on the tangents the source call
    /// passed, which is one indirect call where the source had one direct one.
    bool linearHalf = false;
    /// True when the value is computed **from the loop the cut is about to build**, so it does not
    /// exist until that loop has run. The forward half takes such a residual *after* the loop it
    /// made and after seeding the cell's projections; an unflagged residual is computed before the loop. Only the
    /// loop's cut uses the flag, and it says where the copy goes -- not what the closure holds: a
    /// member is one value either way, and the closure's order is invariants, then these, then the tape.
    bool afterLoop = false;
    /// True when this residual is the **sum** a branch's cut carries: `node` is the branch's Join and
    /// `type` is the enum the cut made for it (one variant per arm, the variant carrying the values
    /// that arm's tangent side reads), which the forward half builds in the arm that ran and the
    /// backward half matches to pick that arm and read the values.
    bool branch = false;
    static constexpr size_t kNotAParameter = static_cast<size_t>(-1);
};

/// What crosses the cut, read from the graph: the answer is asked for
/// where the graph is in hand, since it cannot be asked of the type. A residual is a value the
/// forward half computes and the backward half reads, so the answer is a property of the body and
/// not of the signature: `f(x) = x` has none and `f(x) = x*x` has one, and the two functions have
/// the same lifted type.
///
/// The rule, in the graph: start at the exit's two components (the result and the tangent); a node
/// the result reaches is computed before the cut, and a node the tangent reaches is computed after
/// it. Where a walk from the tangent side arrives at a node that is already on the result side, that
/// node's value crosses the cut -- it is a residual, and the walk stops there rather than descending
/// into the forward half. A `with` port the tangent side reads crosses the same way, whether or not
/// the result side reads it too: everything the later half reads is a residual, `with` values included.
///
/// Program order: parameters by their index, then computed values by their node. The answer is empty
/// when the graph is not a lifted graph (the exit is not the pair), which is when there is nothing
/// to cut.
///
/// `why`, when given, is set only by a walk that **cannot answer**: a call the backward half
/// computes after the cut whose callee's type does not state which of its arguments are values. The
/// answer is then empty *because the walk stopped*, not because there is nothing to cut, so a caller
/// that can say so refuses by name rather than reading the empty list as "no residuals".
std::vector<Residual> residualsOf(
    const camel::runtime::GCGraph &lifted, const camel::runtime::Program *program = nullptr,
    std::string *why = nullptr);

/// Whether the cut has to carry the value of a parameter of this type, so that a zero of the
/// parameter's shape can be built on the other side: an array with an extent its declaration does
/// not evaluate, or with none at all. A scalar's zero, and an array whose extents are all written
/// down, are the type's to answer. Both cuts (a straight line and a loop) put such a parameter's
/// value in the closure's prefix, in parameter order, and the transposition finds it there.
bool typeNeedsAShapeWitness(const camel::core::type::Type *type);

/// Whether this graph answers the pair (value, tangent) that `split` cuts -- **by its content**,
/// not by any record of where it came from. Two questions, both of them, because either one alone
/// names a different class of functions:
///
///  - the **signature** says the parameters come in two halves of equal length and the exit is a
///    two-member tuple (`splitHalvesWith`: an even, non-zero parameter count and a `Tuple` of two);
///  - the **graph** says the exit is that pair -- a two-member `Fill` of the tuple kind, a loop
///  whose
///    value is the pair, or the `Join` a branch answers with (`exitShapeOf`).
///
/// A lifted callee whose exit is a **call's result** is the one exception to the graph question: by
/// its signature its exit is the pair, and the member read and the tangent read of a lifted answer
/// take the pair from the call's result, but the call's own cut cannot take its halves from that
/// exit and its forward half does not answer it -- the walk of callee cuts must not demand that
/// cut, and the call is copied as the call it is, not as the callee's forward half.
/// `acceptLiftedCallExit` says which question is asked: true (the default) where it is whether the
/// call's answer is a pair its readers read a member of, false where it is whether this call is a
/// pair call of the cut -- whether the callee's cut is one to demand
/// (`pairCalleesOnValueChainFrom`), whether the call is copied as the callee's forward half, and
/// which arguments are the value ones. A caller that made the second question lenient would demand
/// a cut that cannot be built or read the value half's answer as a half it is not.
///
/// A hand-written graph of that content is the same function as a lifted one and is answered the
/// same way: the rule a caller applies to a callee must be a function of the callee's content, or
/// two graphs that compute the same thing are transformed differently because of where one of them
/// was written down. `why` says which of the two questions failed.
///
/// What this function does **not** answer is whether the cut can be built: a graph may answer the
/// pair and still hold a construct the cut refuses. That is `buildSplitGraph`'s answer, and a
/// caller that reads this one must hand the refusal on by name rather than fall back to another
/// rule.
bool answersAPair(
    const camel::runtime::GCGraph *callee, std::string *why = nullptr,
    bool acceptLiftedCallExit = true);

/// `lin`: `backwardId`'s graph as a function value closed over `residuals` -- a BIND of that graph
/// whose context inputs are the values in the closure's order. The one writer of that shape: the
/// cut uses it to hand the linear half out of the forward half, and a call site that transposes a
/// pair-answering callee uses it to close the same graph over the values it stands on, so the two
/// are the same value and neither states a count.
camel::runtime::gc_node_ref_t buildLinearClosure(
    camel::runtime::GraphDraft &draft, const camel::runtime::Program *program,
    camel::runtime::GraphId backwardId, const camel::core::type::TupleType *closure,
    camel::core::type::FunctionType *linType,
    std::span<const camel::runtime::gc_node_ref_t> residuals);

/// The same closure written through the transaction that edits the graph: a BIND has no action of
/// its own, so the node is written through the transaction's editing view.
camel::runtime::gc_node_ref_t buildLinearClosure(
    camel::runtime::GraphTransaction &transaction, const camel::runtime::Program *program,
    camel::runtime::GraphId backwardId, const camel::core::type::TupleType *closure,
    camel::core::type::FunctionType *linType,
    std::span<const camel::runtime::gc_node_ref_t> residuals);

/// The two graphs of `split(f)` and the program of them.
///
/// Both programs here are held through `ProgramHold`, and the value is move-only because the roots
/// it carries are. `program` is the group's: the group is gone by the time the caller reads this,
/// and a program a `reserve` made while a program runs is one the manager does not root (a run
/// roots what a function value names, program.cpp), so this member is the only root between the
/// group's end and the function value made from `forward`/`backward`.
struct SplitGraph {
    camel::runtime::ProgramHold program;
    camel::runtime::GCGraph *forward  = nullptr;
    camel::runtime::GCGraph *backward = nullptr;
    /// The programs of the cuts this one's value half calls: **one per direct callee cut**, in the
    /// order the callee table took them and without repeats. A cut whose value half calls a
    /// pair-answering callee answers the call with that callee's forward half, which is a graph the
    /// nested build's own program holds, so this build has to adopt that program or the call names
    /// a graph its program does not hold. Nothing deeper is listed here and nothing deeper needs to
    /// be: the session's adoption carries `added ∪ taken` (`Program::bindTaken`), so the nested
    /// program already hands on the graphs of *its* callees, however far down the chain goes. Empty
    /// for a cut none of whose callees had to be cut.
    ///
    /// Held, not named: the adopt that reads these (`buildSplitGraph`, "Adopted, not rebuilt") runs
    /// after the nested build returned, and the nested build's own root died with it -- a bare
    /// pointer here is a program the outer build dereferences with nothing keeping it alive.
    std::vector<camel::runtime::ProgramHold> nestedPrograms;
    /// Where the build stopped, when the graphs are null: the construct it could not copy, as the
    /// origin of that node in `function`. `WalkStop` is the walk's record (`walk_stop.h`), the same
    /// type every transform's refusal is read from: the construct and the reason are what is said,
    /// and `sentence` is the whole sentence when the refusal has one of its own (a recursion the
    /// cut does not enter names the shape and says what to write instead).
    WalkStop stop;
    /// How many values cross the cut (`residualsOf`, read from the graph): zero on the identity graph,
    /// one for `x*x`, and three for `f(x, y) = x*x*y` -- `x`, `y`, and `x*x`, because the backward
    /// half's rule for the second `mul` reads that product.
    size_t residuals = 0;
};

/// The forward signature with its linear closure transposed. Residuals remain captures.
camel::core::type::FunctionType *
reverseCutType(camel::core::type::FunctionType *forward, camel::core::type::FunctionType *backward);

/// The program the reverse cut committed and the forward half the caller hands out in it: the
/// version the program holds, not the graph the split build started from.
struct StagedSplit {
    camel::runtime::ProgramHold program;
    camel::runtime::GCGraph *forward = nullptr;
};

/// Stage the reverse graph and bind it at each invocation of the forward graph.
StagedSplit stageSplitPullback(camel::core::context::Context &context, const SplitGraph &built);

/// Builds the two graphs of `split(f)` and prints what it built. `f`'s graph is read, never
/// changed. `origin` is the function value whose closure holds the graphs the build reads and names
/// them through; a caller that holds only a program and a graph hands null and the builder reads
/// the closure of the value the graph would be.
/// The cut of `function`'s graph. `externalCut` says which cut this is: `true` for the
/// cut `split`/`split_transpose` makes of the bound lifted value it was handed (the forward half
/// may carry the directions of a moved closure's captures, and `lin` closes over them), `false` for
/// a cut of a code that is itself being cut (a callee cut of a caller's cut, or a cut the transpose
/// walk makes of a callee): there the directions are later inputs of the outer cut, the forward
/// half carries the captures' values alone, and the backward half takes the directions as
/// parameters after the tangents.
SplitGraph buildSplitGraph(
    const camel::core::context::context_ptr_t &context, const ::Function *origin,
    const camel::runtime::Program *program, camel::runtime::GCGraph *function, std::ostream &os,
    bool externalCut = false);
/// Builds the two graphs of `split(f)` for the function value `function`: its graph is split and
/// its Program and table are the base the result is made over.
SplitGraph buildSplitGraph(
    const camel::core::context::context_ptr_t &context, const ::Function *function,
    std::ostream &os);

} // namespace camel::transforms