# Front-end milestone crashes: minimal probes

These five programs are minimal probes of two front-end crashes that the front-end snapshot records
as unparsed: the compiler dies in the graph builder with a crash report on standard error and no
diagnostics array; standard output is empty. Two original benchmark cases repeat the same two
crashes; the controls are the same shapes with the precondition in place and snapshot as graphs.

The probes are read by the snapshot, not by a plan. A plan entry for a program that crashes would
either be red or would have to write the crash as an expectation, and a crash signal is not an
expectation; the snapshot already separates an unparsed case from a graph. Both original cases are
reached through `test/plans/perf/para.plan.toml`.

## Known-crash matrix

| program | role | reading | snapshot entry |
| --- | --- | --- | --- |
| `benchmarks/parallel/cases/merge_sort_blocks_jit.cml` | original case | SIGABRT (shell exit 134), `SsaEnv::branchCarry` guard | unparsed |
| `merge_branch_carry.cml` | minimal repro of it | SIGABRT (shell exit 134), same guard | unparsed |
| `merge_branch_carry_ordered.cml` | control: the callee is defined before the caller | exit 0 | graph |
| `benchmarks/parallel/cases/monte_carlo_timed.cml` | original case | SIGSEGV (shell exit 139), `nodeKindOf` through `visitLinkNode` | unparsed |
| `monte_capture_erased.cml` | minimal repro: the captured name is used in a call | SIGSEGV (shell exit 139), same stack | unparsed |
| `monte_capture_bare.cml` | minimal repro: the captured name is used without a call | SIGSEGV (shell exit 139), `nodeKindOf` through `isEffectNode` | unparsed |
| `monte_capture_precreated.cml` | control: the capture port exists before the comprehension | exit 0 | graph |

The known crashes are the two original cases and the three minimal repros. A snapshot that names
these seven programs records two graphs (the controls) and five unparsed cases (the two originals and
the three repros); `merge_branch_carry_ordered` and `monte_capture_precreated` remain exit 0. An
unparsed case outside this set is a new failure.

The known crashes are not reading failures. The snapshot's `take` reports a case as unparsed when
standard error carries no diagnostics array, and each of these five ends by the compiler dying in the
graph builder: standard output is empty, standard error carries the crash report (a `Camel Invariant
Violation` for the merge crash and a `[crash backtrace] signal=...` for both) and no diagnostics
array, and the manifest records `exit: null` with `signal: "SIGABRT"` or `"SIGSEGV"`. That is the
shape of the compiler's own death, not of a snapshot that failed to run it.

## What the two crashes are

`merge_branch_carry`: the callee is defined after the caller and its body is not built yet when the
caller's return-if arm calls it. Building a top-level function enters its own unit context at the
module top level, so the callee's `var` write is recorded in the caller's open arm; the declaration
is outside that arm's scope, `branchCarry` finds no live entry and its guard aborts. With the callee
defined before the caller's arm opens (`merge_branch_carry_ordered`), no arm is open while the callee
is built.

`monte_capture_erased`: the comprehension's round is built twice. The first build makes capture ports;
the collected loop erases the nodes the round made, while the capture cache still holds the port, so
the second build names a node that is gone. `nodeKindOf` checks only for a null node (unlike
`nodeTypeOf`, which checks the header) and reads the stale handle. `monte_capture_bare` reaches the
same handle through `isEffectNode` without a call in the comprehension body. With the capture port
created before the comprehension is built (`monte_capture_precreated`), both builds name a node that
outlives the round.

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
seven programs ends `fe-snapshot: recorded 7 case(s): 2 graph(s), 5 without a graph, 2 with no
diagnostic` and `fe-snapshot: 5 case(s) did not produce a snapshot`: two graphs (the controls) and
five unparsed cases (the two originals and the three repros). A take naming only the two original
cases ends `fe-snapshot: recorded 2 case(s): 0 graph(s), 2 without a graph, 0 with no diagnostic` and
`fe-snapshot: 2 case(s) did not produce a snapshot`.

A comparison of the two-original take with the seven-case take reports the five probes as `only
after` and the two originals as `diagnostics changed (unparsed stderr changed)`. The crash report's
backtrace carries process addresses, which differ between two runs; with the hex addresses
normalised, the two reports are identical. The comparison's `same` count is therefore not the control
of this reading; the controls are `merge_branch_carry_ordered` and `monte_capture_precreated`, whose
graphs are recorded and equal across two takes.

Acceptance is read from the same take: the five crash entries report exit 0 with a parsed snapshot (a
graph or a diagnostics array), and the two controls still report exit 0 with their graphs. While the
crashes are present the same take reports those five as unparsed and the two controls as graphs, so
the manifest's `parsed` and `signal` fields and the five names are the whole reading. The controls'
graph bytes are the fixed side: a later take must record the same graph for
`merge_branch_carry_ordered` and `monte_capture_precreated`.