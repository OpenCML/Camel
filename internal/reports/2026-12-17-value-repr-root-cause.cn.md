# Value-representation root cause: a read result is not its operand

Status: final after Release #4 at L75 `cd479426af66cd7a8e4782cd1b1f352d53d341e9`
(run `20261217_065957_63656_4khy`: six named plans, 367 entries, 357 pass,
5 red, 5 skip, 0 crashes; `-Check ast-hashes` passes and `check-doc-links` passes).
The branch is based on L75; integration `6d1197267926` (promotion 264 records)
differs from L75 only under `internal/`. This page replaces the pre-run preview.

## D1 (pinned): `keptByProgram` names the container for a field/element read

* `forwardsItsValue` (`src/stdlib/std/exec/exec_plan.cpp#forwardsItsValue`) returns true for the four
  `handsOnOperandValue` reads -- `std:enum/field`, `std:op/idx_arr`, `std:op/access`,
  `std:op/access_key` -- as if they forwarded the container operand. They answer a field or element.
* `planValueUses` then marks the graph result kept from `carried[tailValueRef]`
  (`#planValueUses`), so for a tail read it keeps the **container** (tuple/struct/array) and not the
  read node's counted result.
* `takesTheReferenceForItsValue` still gives the read itself a row; not kept and with no readers, the
  read gets a give-back with `releasesSlot` at its own position, clearing the result slot before the
  caller reads the graph result. The old V2 `packed`/`packersOf` lifetime covered reads of counted
  Ref handles; V3 counts every GCTraced value, so the read result must be the kept value.
* Proof: `comprehension_over_interval` GIR `g2` has `n12` LOOP (`[i*i for i in 0..n]`, tuple) and
  `n14` exit `OPER std:op/access` (array); the pre-fix run printed `null` then SIGSEGV in `len(xs)`.
  `to_array` (`src/stdlib/prelude.cml`) is the same shape, so every conversion through it yielded
  null; both cases are now green.
* Fix (approved, narrow): only `src/stdlib/std/exec/exec_plan.cpp`. Add a helper for a hands-on read;
  in the `keptByProgram` block, when the resolved tail is such a read, mark `keptByProgram[tailValueRef]`
  only if its own type is counted, and do not copy `carried[tailValueRef]` (the container). Otherwise
  keep the existing loop. Keep `forwardsItsValue`, `takesTheReferenceForItsValue`, all rows and storage
  reuse unchanged; no `planStorageReuse`/`ByArrayCount` change and no test-expectation change.
* The D1 commit changes only `src/stdlib/std/exec/exec_plan.cpp`; the earlier commits of the branch
  generalize counted plan rows to every traced value and make nvm/macro frames hold counts, which the
  15 names below require.
* Scope of the narrow fix: direct tails, including a read reached through a Gate. Reads returned
  through a branch Pick are a structural follow-up (making the four reads non-forwarders), not this
  build.
* Cleared (15 names): `compile.stream` `stream.range_count_find`,
  `stream.comprehension_over_interval_yields_array`; `compile.ref` `ref.boxes_are_counted` x4
  (`nvm`, `fvm`, `jit`, `prl`) and `ref.content_survives_collection` x4 (the same four); `para.core`
  `bootstrap_medians.nvm`, `unordered_reduce_sum.nvm`, `concurrent_alloc.nvm`,
  `unordered_foreach_smoke.nvm`, `file_chunk_hash.nvm`. At L75 the fold-family commit
  `fe7ac26367` renamed `unordered_foreach_smoke.nvm` -> `each_smoke.nvm` and
  `unordered_reduce_sum.nvm` -> `pairwise_fold_sum.nvm`; both new names pass in the reading.

## D2 (open, preserved): `ref.fold_takes_its_initial.count.nvm` -- C-1216-90

The fold rename took `ref.reduce_takes_its_initial.count.nvm` to
`ref.fold_takes_its_initial.count.nvm`; neither name is in the 262 fast table. It is the same true
count-mode finding, now under the new name: `released=0 live=1 disposed=1`, where the assertion is
`released=1 live=0`. This is not masked and not expected to be cleared by D1. The Count entry's
assertion and expected counts are unchanged; `test::plan_refs` now prints the plan rows in the same
run, so the surviving hold is read from the red output:

```
PLAN_REFS prelude::fold<Ref<int>, int[], (acc: U, item: match type T { case E[...Dims] => E; case E[...] => E; case Range => int; }) => U pure> produced 5 copies 6 give-backs 9 kept 2 tail 6 tail-kind PICK balanced yes
PLAN_REFS prelude::fold<Ref<int>, int[], (acc: U, item: match type T { case E[...Dims] => E; case E[...] => E; case Range => int; }) => U pure> at 8 value 5 kind OPER copies 1 kept 1 uses 1
PLAN_REFS prelude::fold<Ref<int>, int[], (acc: U, item: match type T { case E[...Dims] => E; case E[...] => E; case Range => int; }) => U pure> at 16 value 16 kind OPER copies 1 kept 1 uses 1
PLAN_REFS prelude::fold<Ref<int>, int[], (acc: U, item: match type T { case E[...Dims] => E; case E[...] => E; case Range => int; }) => U pure> at 17 give 5 x1
PLAN_REFS prelude::fold<Ref<int>, int[], (acc: U, item: match type T { case E[...Dims] => E; case E[...] => E; case Range => int; }) => U pure> at 17 give 16 x1
PLAN_REF_ENTRIES prelude::fold<Ref<int>, int[], (acc: U, item: match type T { case E[...Dims] => E; case E[...] => E; case Range => int; }) => U pure> at 17 give value 5 x1
PLAN_REF_ENTRIES prelude::fold<Ref<int>, int[], (acc: U, item: match type T { case E[...Dims] => E; case E[...] => E; case Range => int; }) => U pure> at 17 give value 16 x1
FOREIGN_RESOURCES created=1 counted=1 released=0 live=1 disposed=1 finalized=0 creations=1 checks=1 found=1 missing=0 rows=0 rows_seen=0
```

The fold tail is `PICK`, `kept 2` (value 5 and value 16), and at 17 it gives both value 5 and value
16; main has one box (`created=1`), gives it to the closure at 4 and gives the fold result at 6. Both
kept arm values are that one box (initial vs loop result); the likely extra reference is the second
kept arm of the tail Pick, with only the selected arm handed on. `released=0` is not visible in the
plan rows, so a targeted branch/Pick graph-plan read is needed before a patch. New Count entry, 1
red -> **C-1216-90 (D2, V3-2 scope)**; the entry is retained, not deleted. Reproduction:
`camel --gc kind=count --gc-check foreign test/cases/compile/ref/ref_fold_takes_its_initial.cml test::plan_refs std::nvm`.

## Not attributed; remain (4 names)

`stream.interval_loop_not_materialised` (compile type error, daily-all slow carry),
`stream.loop_state_consumes` and `stream.map_three_owners` (262 fast baseline),
`para.core.file_chunk_hash.prl` (262 fast baseline).

## Final reading (Release #4)

* Base L75 `cd479426af66cd7a8e4782cd1b1f352d53d341e9`; branch tip `6a33e9e702`; run
  `20261217_065957_63656_4khy` (corrected rerun after the two doc-comment AST records were recorded).
* 367 entries: 357 pass, 5 red, 5 skip, 0 crashes; six named plans (`compile.ref`, `compile.stream`,
  `para.core`, `mm.blocks`, `tools.plan_refs`, `modules.stream_library`), all four back ends read.
* 5 red = the 3 262-fast names above + the daily-all slow carry + the one new D2 Count entry; **0
  other new reds, 0 new crashes**. `-Check ast-hashes` passes over 5726 records; `check-doc-links`
  passes.
* Budget: #1 1127.3 s; #2 304.4 s; job 44760 cancelled and uncharged; #3 499.7 s; #4 first run
  `20261217_063636_12312_jbdc` build 885.5 s, plan 148.2 s, total 1136 s (its `-Check ast-hashes`
  was red on the two doc-comment records of `ref_fold_takes_its_initial.cml` and
  `ref_foreach_gives_back.cml`); the two AST records were corrected in the Count commit and the
  rerun had build 464.4 s, plan 100.5 s, total 621 s (wrapper 06:59:56-07:11:31, including the slot
  wait).