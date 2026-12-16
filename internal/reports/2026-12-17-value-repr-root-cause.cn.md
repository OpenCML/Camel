# Value-representation root cause: a read result is not its operand

Status: zero-build source and reading analysis; no new build. Rebased on batch 72 tip
`2fa346ae0a`; the reading cited is Release #2 at `b5bb61ae91` on the pre-batch-72 base
`6790c14d70` (run `20261217_022632_56428_bpau`: 371 entries, 30 reds, 6 signals). That old reading
is not the handback reading. A base `ce50612388` run with `-NoBuild` was refused (exit 4, no matching
install); it is not a reading.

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
  `n14` exit `OPER std:op/access` (array). The run prints `null` then SIGSEGV in `len(xs)`. `to_array`
  (`src/stdlib/prelude.cml`) is the same shape, so every conversion through it yields null.
* Expected cleared (15 names): `stream.range_count_find`, `stream.comprehension_over_interval_yields_array`;
  `ref.boxes_are_counted` x4 and `ref.content_survives_collection` x4; para.core
  `bootstrap_medians`, `unordered_reduce_sum`, `concurrent_alloc`, `unordered_foreach_smoke`,
  `file_chunk_hash` (.nvm) x5. The ref fvm/jit/prl entries differ only because nvm crashed.
* Fix (approved, narrow): only `src/stdlib/std/exec/exec_plan.cpp`. Add a helper for a hands-on read;
  in the `keptByProgram` block, when the resolved tail is such a read, mark `keptByProgram[tailValueRef]`
  only if its own type is counted, and do not copy `carried[tailValueRef]` (the container). Otherwise
  keep the existing loop. Keep `forwardsItsValue`, `takesTheReferenceForItsValue`, all rows and storage
  reuse unchanged; no `planStorageReuse`/`ByArrayCount` change and no test-expectation change.
* Scope of the narrow fix: direct tails, including a read reached through a Gate. Reads returned
  through a branch Pick are a structural follow-up (making the four reads non-forwarders), not this
  build.
## D2 (open, preserved): `ref.reduce_takes_its_initial.count.nvm`

`released=0 live=1 disposed=1`, where the assertion is `released=1 live=0`. This is a true finding;
it is not masked and not expected to be cleared by D1. The #2 reading printed `prelude::fold`'s plan:
tail 6 is `PICK`, `kept 2` (value 5 and value 16), and at 17 it gives both value 5 and value 16; main
has one box (`created=1`), gives it to the closure at 4 and gives the fold result at 6. Both kept arm
values are that one box (initial vs loop result); the likely extra reference is the second kept arm
of the tail Pick, with only the selected arm handed on. `released=0` is not visible in the plan rows,
so a targeted branch/Pick graph-plan read is needed before a patch. If D1 leaves it the only named
count-mode finding, hand it back as "to be judged" with those rows as evidence, or report to the lead
rather than guess a fix here. Reproduction:
`camel --gc kind=count --gc-check foreign test/cases/compile/ref/ref_reduce_takes_its_initial.cml std::nvm`.

## Not attributed; expected to remain

`stream.interval_loop_not_materialised` (compile type error, daily-all slow carry),
`stream.loop_state_consumes`, `stream.map_three_owners` (262 fast baseline),
`para.core.file_chunk_hash.prl` (262 fast baseline).

## Expected reading after D1

15 names cleared; remaining 5 = those 4 carry names + the D2 finding, with 0 new crash names and 0 new
reds beyond D2. If `file_chunk_hash.nvm` is not the return-read shape it stays attributed in the
handback rather than assumed green. Budget: #1 accidental AST 1127.3 s; #2 304.4 s; job 44760
cancelled and uncharged; #3 still to run on the new base.
