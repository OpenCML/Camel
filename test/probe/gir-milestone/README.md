# Front-end milestone crashes: minimal probes

These five programs are minimal probes of two front-end crashes that the front-end snapshot recorded
as unparsed: the compiler died in the graph builder with a crash report on standard error and no
diagnostics array; standard output was empty. Two original benchmark cases repeated the same two
crashes; the controls are the same shapes with the precondition in place and snapshot as graphs.
C-716 fixed the merge crash (227): `merge_branch_carry.cml` snapshots as a graph, and the
`merge_sort_blocks_jit` original stops crashing and ends with two diagnostics of its own (below).
C-717 fixed the Monte Carlo crash (228): the Monte Carlo original and its two repros snapshot as
graphs. No program of the table below crashes now; six of the seven snapshot as graphs and
`merge_sort_blocks_jit` ends with its two diagnostics.

The probes are read by the snapshot, not by a plan. A plan entry for a program that crashes would
either be red or would have to write the crash as an expectation, and a crash signal is not an
expectation; the snapshot already separates an unparsed case from a graph. Both original cases are
reached through `test/plans/perf/para.plan.toml`.

## Known-crash matrix

| program | role | reading | snapshot entry |
| --- | --- | --- | --- |
| `benchmarks/parallel/cases/merge_sort_blocks_jit.cml` | original case | exit 1, two GIR-builder diagnostics (its crash is fixed: C-716) | diagnostics, no graph |
| `merge_branch_carry.cml` | minimal repro of it | exit 0 (C-716) | graph |
| `merge_branch_carry_ordered.cml` | control: the callee is defined before the caller | exit 0 | graph |
| `benchmarks/parallel/cases/monte_carlo_timed.cml` | original case | exit 0 (C-717) | graph |
| `monte_capture_erased.cml` | minimal repro: the captured name is used in a call | exit 0 (C-717) | graph |
| `monte_capture_bare.cml` | minimal repro: the captured name is used without a call | exit 0 (C-717) | graph |
| `monte_capture_precreated.cml` | control: the capture port exists before the comprehension | exit 0 | graph |

No case in this table is a crash now. A snapshot that names these seven programs records six graphs
(all but `merge_sort_blocks_jit`) and `merge_sort_blocks_jit`, parsed with two diagnostics and no
graph. An unparsed case is a new failure.

An unparsed case is the compiler's own death, not a snapshot that failed to run it: the snapshot's
`take` reports a case as unparsed when standard error carries no diagnostics array, and a crash ended
the run with standard output empty, the crash report on standard error (a `Camel Invariant Violation`
for the merge crash and a `[crash backtrace] signal=...` for both) and no diagnostics array; the
manifest records `exit: null` with `signal: "SIGABRT"` or `"SIGSEGV"`. No case here has that shape
now. `merge_sort_blocks_jit` is the other shape: a diagnostics array, no graph, exit 1.

## What the two crashes are

`merge_branch_carry`: the callee is defined after the caller and its body is not built yet when the
caller's return-if arm calls it. Building a top-level function enters its own unit context at the
module top level, so the callee's `var` write was recorded in the caller's open arm; the declaration
is outside that arm's scope, `branchCarry` found no live entry and its guard aborted. C-716 fixed
it: `SsaEnv::rebind` records a write in the arm only when the arm's scope lies in the declaration's
region, so a body another unit builds while an arm is open keeps its `var` to itself.
`merge_branch_carry` and `merge_branch_carry_ordered` are both exit 0 graphs now.

`merge_sort_blocks_jit` after C-716: the arm's record no longer takes the callee's `var`, so the
builder reaches the rest of the file and refuses two statements instead:
`TypeNotIndexable: Type '(int, int, int[]).. pure' does not support index access.` on
`let (i, j, out) = loop ...`, and `NoMatchingFunction: <> (int[], int.. pure, int).` on
`let j = loop ...`. The loop's value has been a stream since 12-12/16, and the case still reads it
as the final tuple without `->last`. The `perf` entry `merge_sort_blocks_jit.sorted_output` could
not pass before C-716 either -- the compiler aborted on the file -- and it cannot pass now: it is the
same red, now with these two diagnostics; the same `TypeNotIndexable` is in the baseline red
`runtime.block_scheduler.the_block_answers_through_a_scheduler` (`loop_state_left`). Whether the
benchmark's source should be updated is not part of C-716.

`monte_capture_erased`: the comprehension's round is built twice. The first build makes capture ports;
the collected loop erases the nodes the round made, while the capture cache still holds the port, so
the second build names a node that is gone. `nodeKindOf` checks only for a null node (unlike
`nodeTypeOf`, which checks the header) and reads the stale handle. `monte_capture_bare` reaches the
same handle through `isEffectNode` without a call in the comprehension body. With the capture port
created before the comprehension is built (`monte_capture_precreated`), both builds name a node that
outlives the round. C-717 fixed it: the round's erase leaves the graph's capture ports standing
(`isCapturePortOf`): a capture port is the graph's, not the round's -- named by its closure or `with`
port and its capture name, held in `capturedValues_` -- so both builds name the one node and the
cache hands out a node that outlives the round. `monte_capture_erased`, `monte_capture_bare` and
`monte_carlo_timed` are exit 0 graphs now.

## How the readings are taken

The two original cases are already reached by the snapshot's walk of every plan; the five probes join
a reading by name:

```powershell
node scripts/fe-snapshot.mjs take --out <directory> --plan test/plans `
  --case test/probe/gir-milestone/merge_branch_carry.cml `
  --case test/probe/gir-milestone/merge_branch_carry_ordered.cml `
  --case test/probe/gir-milestone/monte_capture_erased.cml `
  --case test/probe/gir-milestone/monte_capture_precreated.cml `
  --case test/probe/gir-milestone/monte_capture_bare.cml
```

The snapshot is a reading and is written outside the source tree. On this tree a take naming the
seven programs ends `fe-snapshot: recorded 7 case(s): 6 graph(s), 1 without a graph, 6 with no
diagnostic`: six graphs and `merge_sort_blocks_jit` parsed with its two diagnostics, and no failure.
A take naming only the two original cases ends `fe-snapshot: recorded 2 case(s): 1 graph(s), 1 without
a graph, 1 with no diagnostic`.

A comparison of the two-original take with the seven-case take reports the five probes as `only
after` and the two originals as `same`: same graphs, same diagnostics. The graphs are the fixed side:
a later take must record the same graph for `merge_branch_carry_ordered` and
`monte_capture_precreated`, and for the four programs whose crash is fixed.

Acceptance is read from the same take: a case of the known crashes stops being a crash when it
reports a parsed snapshot -- a graph for the two repros and the original `monte_carlo_timed`, two
diagnostics for `merge_sort_blocks_jit` -- and the two controls still report exit 0 with their graphs.
Since C-716 and C-717 the take reports six graphs and `merge_sort_blocks_jit` as its two diagnostics,
with no unparsed case.
