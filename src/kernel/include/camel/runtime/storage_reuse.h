// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include <cstdint>
#include <optional>
#include <ostream>

#include "camel/core/tags.h"

namespace camel::source {
class SourceContext;
}

namespace camel::runtime {

class ExecPlan;
class GCGraph;
class Program;

/*
 * `camel inspect --copies`: what the execution plan decided about every update node of the program,
 * printed as a reading. An update node is an operator that "returns a new value" and could reuse
 * the storage of the value it is given -- `v = v->append(x)`, a path assignment (`xs[i] = x`), a
 * rebinding such as `xs = xs->sort` (camel/runtime/exec_plan.h, StorageReuse). The decision is made
 * once, in the plan, and every back end follows it; this function prints it, and decides nothing.
 *
 * It is the criterion for whether a value, at its last use, hands its storage to an update:
 * `camel inspect --copies` reports in-place for the `v = v->append(x)` loop. The tool reports what
 * the tree does; it does not make an update in-place, and both answers are readings.
 *
 * "In place" is two answers, not one: `in-place` (the plan decided at compile time that the storage
 * is reused) and `by-count` (the update asks the array's own count at run time, and reuses the
 * storage when it is the only holder -- design principles 10.5; it is in place, only decided
 * later). The criterion is "not `copied`": `in-place` and `by-count` both pass it. Read as "only
 * `in-place`", the criterion would fail every site, including the ones that already work in
 * place, and it would fail them over a wording.
 *
 * A fourth word, `declared`, is neither of the two: an operator that declares it reuses an operand
 * (see below) has been given the criterion's answer by its own claim, before anything asked a
 * count. It is printed so the claim is visible and is not read as the measurement: a row that says
 * `declared` does not satisfy a criterion written as "`in-place` or `by-count`", and the tool has
 * no way to make it -- what a run allocates is decided in the kernels and in the memory plan, not
 * here.
 *
 * One line per update node, in the plan's own order:
 *
 *   COPIES <file>:<line>:<column> <update> <verdict>
 *
 * `<update>` is the name the program writes, read off the operator table and not derived from the
 * URI's spelling: the call shape the operator's declaration
 * states (`OperatorTable::callFormOf` -- `append` for `:struct/append_arr` from
 * `stdlib/prelude.cml`'s `from`, `sort_i` for `array:sort_i`), so the copying form of an operator
 * and the plain operator print the same name, and a form a program cannot write prints the name of
 * the operator it stands for (`OperatorTable::plainForm`: the in-place form
 * `:op/set_index_in_place` prints `set_index`). The loop-state append states its own shape for the
 * same reason: a program wrote `xs->append<v>`, so the table answers `append` for
 * `:struct/append_arr_owned` itself
 * (`declareCallForm` beside the other two forms) and this reading derives nothing. The three forms
 * are
 * the three ways `v = v->append(x)` reaches the graph, and all three are reported: a call that
 * copies is an update too, and the reading that says it allocates is the one it exists for. A
 * fourth shape is an operator that declares it reuses an operand
 * (`OperatorTable::declareReusesOperand`): `nn:sgd`'s `sgd(params, g, lr)` answers a parameter
 * tree whose storage is the one it was handed, and no in-place form can say that, because the value
 * is a tree the operator walks leaf by leaf rather than one array. It is reported the same way, by
 * the name the program writes (`sgd`), and its answer is `declared`, a fourth word: the plan
 * decided nothing (there is no cell holding one value it could prove something about), so what the
 * row states is the operator's claim that it reuses, and not a count anyone took. Which is why a
 * program whose only update is a training step's `sgd` reads one row and not `updates 0`.
 * `<verdict>` is the answer:
 *
 *   in-place  the plan proved the old value has no other holder and hands its storage to the
 *             update (StorageReuse::Input);
 *   by-count  the plan could not prove it -- the cell escapes, or the graph's own edges do not
 *             order the other users of the cell after this update -- so the update asks the array
 *             itself at run time: written in place when it is the only holder of its block,
 *             copied otherwise (StorageReuse::ByArrayCount). An in-place form the plan decided
 *             nothing about is read the same way, because that is what the back end runs
 *             (ExecPlan::operatorUriFor names the in-place form, which asks the array); so is the
 *             loop-state append (`:struct/append_arr_owned`), which has no cell to read a decision
 *             from and asks Array::writableInPlace by construction;
 *   declared  the operator declares it reuses an operand and has no in-place form
 *             (`OperatorTable::declareReusesOperand`: `nn:sgd`, `nn:adam`, whose value is a tree
 *             walked leaf by leaf). Nothing here proves the write is in place: the row records the
 *             claim, and whether the run really allocated is not answered by this tool. Kept apart
 *             from `by-count` on purpose -- one word for both would make a claim and a measurement
 *             indistinguishable in the column the criterion is read with. This is the one word
 *             of the four that no decision of the plan can be: `storageReuseAt` never holds it, so
 *             it is this tool's word and is written here (src/kernel/runtime/storage_reuse.cpp,
 *             `UpdateVerdict`), not a member of `StorageReuse` (camel/runtime/exec_plan.h);
 *   copied    the plan proved the old value has a holder the update must leave alone
 *             (StorageReuse::Copy), or it handed the copying form the value it was given, so the
 *             in-place form runs. This is the performance cliff the tool is named for;
 *   undecided the plan holds the node and decided nothing about it (StorageReuse::None): the node
 *             is the copying form of an operator that has an in-place form, and it allocates the
 *             result by construction -- not because any rule proved it must. Kept apart from
 *             `copied` on purpose: a slot nobody decided is not a slot that was decided to copy,
 *             and one word for both would make "the rule answered" and "the rule was never asked"
 *             one reading (`None` is a safe answer, not a decision).
 *
 * A source position the node does not have ({file, line, column} absent, which a synthetic node
 * has) falls back to `<graph>@<node>`, so a row is never nameless: an update is `copied`,
 * `undecided` or one of the three forms' words, and never silent.
 *
 * Then one line per graph, which is the count, and what makes a zero visible instead of silence:
 *
 *   COPIES <graph> updates <n> in-place <n> by-count <n> declared <n> copied <n> undecided <n>
 *
 * `copied` counts the updates the plan proved it must allocate for, and `undecided` the updates
 * whose slot the plan decided nothing about -- the copying form allocates by construction, and no
 * decision of the plan made that happen. The two are separate columns on purpose: one number for
 * both would make "the rule was asked and answered copy" and "the rule was never asked" one
 * reading, which is what this tool is read for. The two are also the two halves of the slots the
 * reading asks the plan about: `copied` + `undecided` = the updates whose answer is the copying
 * question (design principles 10.5).
 *
 * A graph with no update node prints that line with `updates 0`: "this program has no update to
 * reuse storage for" is a reading, and a missing line would not be. A graph there is nothing to
 * read at all for -- no body, or several writings per value, so no execution plan -- prints
 * `COPIES <graph> no-plan` rather than being passed over.
 */
void dumpStorageReuse(
    const Program &program, std::ostream &os,
    const camel::source::SourceContext *sources = nullptr);

/// The five words the reading prints, and the one place they are written.
///
/// Three of them are the plan's own answers (`StorageReuse`, camel/runtime/exec_plan.h), and two --
/// `Declared` and `Undecided` -- are not: the plan never writes either into `storageReuseAt`,
/// because a node whose only claim is its operator's declaration has no decision to record, and a
/// node the plan decided nothing about has no decision to read. So they are the reading's words,
/// written here, beside the two answers that are the form's rather than the plan's (an in-place
/// form the plan decided nothing about reads `by-count`, which is what the back end runs; the
/// loop-state append asks the array by construction). `Undecided` is the word for the slot the plan
/// holds and decided nothing about (`StorageReuse::None`): it is counted apart from `copied` so
/// that an empty decision is not read as a decision to copy -- the one confusion this column must
/// not have.
///
/// It is public because the readers of a decision have to agree on the words: the reading prints
/// them, and a back end that has to name the same answer in its own output (std::cpp writes the
/// word into the generated code) takes it from here. A second copy of the classification in a back
/// end is a second table, and the two would drift.
enum class UpdateVerdict : uint8_t {
    InPlace,  // the plan proved it and hands the storage over (StorageReuse::Input)
    ByCount,  // asks the array's own count at run time (StorageReuse::ByArrayCount, or no decision)
    Declared, // the operator claims it reuses an operand; no count was taken and none is claimed
    Copied,   // the plan proved the copy (StorageReuse::Copy), or the copying form the plan handed
              // the value it was given, so the in-place form runs
    Undecided, // the plan holds the node and decided nothing about it (StorageReuse::None): the
               // copying form allocates by construction, and no decision made that happen
};

/// The word a verdict prints: `in-place`, `by-count`, `declared`, `copied`, `undecided`.
const char *updateVerdictWord(UpdateVerdict verdict);

/// The plan's answer for one node of its graph, or nullopt when the node is not an update -- its
/// operator returns a new value and never had the option of reusing an input's storage, so the plan
/// has nothing to say about it and the reading prints no row.
///
/// The other half of the same question is `ExecPlan::operatorUriFor`: that one answers which
/// operator the node runs (the form a back end calls), this one answers which of the four words the
/// reading prints for it. Both read the same `storageReuseAt`, so a back end and the reading cannot
/// disagree about one node.
std::optional<UpdateVerdict> updateVerdictOf(const ExecPlan &plan, gc_node_ref_t ref);

/*
 * `camel inspect --loop-state`, the third reading of the same subject: for every value of a loop's
 * state, the answer the plan's rule gives about writing it in place and the form the plan's
 * decision names for the updates of the round, and whether the two agree
 * (docs/design/arrays-memory/README.cn.md 4.3.1, the "one place" rule this reading checks).
 *
 * The rule's answer is this file's own computation over the frozen graph -- the answer
 * `planLoopStateReuse` writes into `ExecPlan::storageReuseAt`. The form column is the same
 * decision read back the way a back end reads it: `ExecPlan::operatorUriFor` turns the decision
 * into the operator the node runs, so that column answers "which operator does the run call for
 * this chain" -- the in-place form where the storage is handed over, the plain form where the
 * round copies. What the reading compares is the rule against the operators the back ends will
 * call: a chain node with no decision, or a decision the operator table cannot name as a form, is
 * `unknown` and disagrees, which is what this reading is for (`--copies` answers the same column a
 * node at a time).
 *
 * The rule walks the chain from the state's port to the round's next value and asks of it: every
 * update has an in-place form, every value on the chain has one holder, the port feeds nothing but
 * that chain, and no reader of the loop's value reads the rounds as a sequence. The first value's
 * copy is a second, independent fact and is compared on its own.
 *
 * Each answer is one of four words, and every word is an answer: the rule's two (`in-place` and
 * `copying`) and two the reading gives a state the rule decides nothing about, so that a reader
 * does not take them for copies:
 *
 *   in-place   the round reuses the storage of the array it is handed;
 *   copying    it does not: the round's value is not the array it was handed (the chain has an
 *              update with no in-place form, a hop nothing writes in place, or the round reads the
 *              state beside its update);
 *   unchanged  the round hands the state back as its own value: the chain has no update at all,
 *              so nothing is written and nothing is copied (the round's result holds the state's
 *              own reference, `loopStatesReturningOwnValue`), and `--copies` has no update row to
 *              print (`copied` stays 0);
 *   no-array   the state's value is not an array: there is no storage of the state to reuse and
 *              the round makes its own value (a struct or a tuple is rebuilt, an array field of it
 *              is handed along as the state's own value, not copied -- an update inside it is a
 *              node of its own and `--copies` answers it there).
 *
 * "Not in place" is not a refusal to answer. A state whose value is not an array, whose round
 * hands it back unchanged, whose chain has an update with no in-place form, or whose round reads
 * the state beside its update is one the rule answers "not in place" for and whose decision names
 * the plain form, and that is an agreement. So is a hop on the chain that is not an update at all
 * -- a call, an element read: the reading walks past it, because nothing there writes the state in
 * place, and both answers are `copying`. The two words `unchanged` and `no-array` are the reading's
 * own, as `declared` is the `--copies` reading's: the rule's answer and the decision the plan
 * writes stay "not in place" (`StateAnswer::Copy`, `StorageReuse::Copy`), and only the printed name
 * says which of the two that answer is about.
 *
 * `not-compared` is reserved for the one thing the reading cannot do: read the hop that hands the
 * state its value. A round whose result is a call that makes the tuple has such a hop and the
 * reading takes it: the tuple and the state's value are made inside the callee's graph, so nothing
 * in this graph writes the state in place, and the walk stops at the call with both answers
 * `copying`. When the hop cannot be read -- the round's result is neither a construction of the
 * state's values nor a call, the state is left to its template and the round hands on a constant,
 * or the chain does not come back to the state's port -- the value is `not-compared` with the
 * reason and is not counted as one of the two answers. It is not the word for "the reading did
 * not follow a node kind it knows", because that would report a limit of this reader as a fact
 * about the graph.
 *
 *   LOOPSTATE <file>:<line>:<column> state <j> plan=<in-place|copying|unchanged|no-array>
 *             form=<in-place|copying|unchanged|no-array> initial=<copied|reused> agree=<yes|no>
 *   LOOPSTATE <place> state <j> not-compared: <reason>
 *   LOOPSTATE observed plans <n> states <n> agree <n> disagree <n> not-compared <n>
 *
 * `states` is the number of state values the reading enumerated, and every one of them is in
 * exactly one of the three counts: `agree + disagree + not-compared == states`. The rule's answer
 * and the form its decision names are compared for every enumerated value (both columns print the
 * same word: `in-place`, `copying`, `unchanged` or `no-array`), the first value's copy is compared
 * where the rule answers in place, and `not-compared` is reserved for a value the reading cannot
 * read off the graph.
 */
/// `withWhy` names, on a row whose plan answer is "not in place", the condition of the rule that
/// decided it: `why=chain|form|held|beside|rounds`. It is off by default, so the row the reading
/// prints is the row it printed without the flag; a state whose value is not an array carries no
/// condition (there is no storage to write and nothing decided), and it stays bare. A row that
/// prints `unchanged` names `chain`: the chain has no update to write in place, which is what the
/// round handing the state back unchanged is.
void dumpLoopStateReuse(
    const Program &program, std::ostream &os, const camel::source::SourceContext *sources = nullptr,
    bool withWhy = false);

/// Writes the plan's decision for every loop state's updates (`dumpLoopStateReuse` states the rule,
/// this applies it), into `ExecPlan::storageReuseAt`: the operators a round writes a state through
/// are what every back end follows, so their column is where the decision belongs.
void planLoopStateReuse(const GCGraph &graph, ExecPlan &plan);

/// Which states of a loop take their first value over instead of making a second name of it: bit j
/// is set when the plan answers state j in place and the value it starts from is the one this
/// graph's own update made, with no other reader (`initial=<reused>` in the reading). The loop's
/// first round then writes the array it was handed, and no copy is made at the entry for a name
/// nobody reads. A state past the bits a word has stays shared.
uint32_t loopStatesHandingOverTheirFirstValue(const GCGraph &graph, gc_node_ref_t loopRef);

/// Which states of a loop the entry copies: bit j is set when the plan's read of state j answers
/// `InPlace` (`--loop-state` `plan=in-place`), the loop does not take its first value over
/// (`initial=<reused>`), and the graph does not already copy that value in front of the loop
/// (`initial=copied`). The rounds write the state's storage, so the loop needs an array of its own
/// from the entry; a state the plan answers `Copy` or leaves to the array's own count, or one
/// already copied there, is held as a name and makes no entry copy.
uint32_t loopStatesNeedingEntryCopy(const GCGraph &graph, gc_node_ref_t loopRef);

/// Which states of a loop a round may hand back as the state's own object: bit j is set when state
/// j's value is an array and the plan answers it `InPlace` (the update chain returns the state's
/// own array) or the round hands the state's value back unchanged as the state's own port (the
/// state's next value is the port and nothing on the chain writes it). A state the reading cannot
/// answer is included, so the round keeps the reference it kept before. Only such a state's round
/// is a "was == next" round whose result holds the state's own reference: a state whose value the
/// round copies, or a state that is not an array, gets the result's reference from the round itself
/// and the state keeps no second one (`takeLoopRound`).
uint32_t loopStatesReturningOwnValue(const GCGraph &graph, gc_node_ref_t loopRef);

} // namespace camel::runtime
