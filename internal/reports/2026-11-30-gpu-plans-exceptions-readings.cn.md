# gpu 计划例外表的出处：每条记录写下时的读数

`internal/tools/gpu-plans.exceptions.txt` 的头注释原先带着日期、分支、提交与运行号；注释现在只写"为什么列这些名字、什么时候删"，写下当天的读数挪到这一页。下面是原头注释的全文，作为读数记录保留，不再随例外表更新。

```
# The gpu cases that are red today, so that the gate can tell a known red from a new one.
#
# Read by internal/tools/camel-remote.ps1, the `gpu-plans` observation: one case name per line, in the
# shape `node scripts/test.js test/plans/gpu --jobs 8 --tier all` prints it (`[FAIL] <name> ...`), and
# `#` starts a line that is provenance rather than an entry. The header of that script states the
# rule this file is the other half of.
#
# A name here is a KNOWN red: the gate prints it on every run, and it decides nothing. A red the file
# does not name is news, and news makes the run exit 5. That asymmetry is the point: a report-only
# list that is allowed to grow is a list nobody reads, and the cases below stayed red for weeks
# because nothing had to notice them.
#
# WHOEVER CHANGES A GPU PLAN UPDATES THIS RECORD IN THE SAME COMMIT. An entry that outlives the
# reading it came from is dearer than the red it records: the gate reads it as a fact about today and
# a lane reads it as permission. The reading stands under each block below; when a plan, a case or a
# tier changes, this file changes in that commit, or the entry is stale the day it is written.
#
# WHAT STANDS AS OF 2026-11-30, ON TWO READINGS THAT RAN THE LAYER RATHER THAN SKIPPING IT:
#   * `2026-11-30-daily-all-887ea7f867` (`internal/reports/2026-11-30-daily-all-887ea7f867-reds.tsv`,
#     46 reds over 29 plans, tier all): the gpu layer read `check=gpu-plans total=125 pass=22 fail=0
#     skip=103`, and the gate then said `0 red, 0 recorded, 0 new, 0 recorded for another reason, 9
#     recorded name(s) no longer red`. 22 of 125 executed, so those nine EXECUTED AND PASSED -- this
#     is not the `skip=124` reading the block above warns about.
#   * the gate run at `a4a190a48` (fast layer, run `20261130_055915_910490`) read the same nine gone
#     and kept four: "recorded but skipped in this run, so not shown to pass and kept".
#
# So the nine `.jit`/`.nvm`/`.prl` entries of the three outlined/resident families are deleted, in the
# commit that writes this. What is left is four names -- the three `.fvm` entries and
# `resident_graph_transfers` -- and they stay because they were SKIPPED on that host and a skip is
# not a pass (the block above). A reading that runs them may trim them; a reading that skips them
# says nothing about them.
#
# ONE NAME A READING CALLS RED IS DELIBERATELY NOT ADDED (2026-11-30):
# `grad_expand.scope_sees_the_derived_graph` was red on `lane/d1130-main-reverse @ a4a190a48` and the
# gate reported it as NOT RECORDED. It is not recorded, because the red is the code's, in four readings:
# the case runs `--devices cpu` with `envs = ["CUDA_VISIBLE_DEVICES=-1"]`
# (`test/plans/gpu/tiles.plan.toml:1544-1545`), so a host without a card cannot be its reason; the same
# host and the same layer had it PASS at `887ea7f867` (`[PASS] grad_expand.scope_sees_the_derived_graph
# 88.36 ms`, the `2026-11-30-daily-all-887ea7f867` reading); at `a4a190a48` the failure is Camel's own
# `GpuScopeUnsupported ... operators 'tensor:cast...'` (evidence `0x04000051`); and that tip is 15
# commits ahead of integration, the decisive one being `774357c195 autodiff: record a tensor's gradient
# at the value's width`. It belongs to that lane's fix -- the rule further down says why: a case that is
# red because Camel is wrong belongs in a fix, not in this file.
#
# The paragraphs below are the history of why these names were recorded and what their reasons mean.
# Their counts ("thirteen", "the other twelve") are the counts of the days they were written.
#
# WHAT THESE ARE, by measurement rather than by hope. The first reading of the whole layer
# (`check=gpu-plans total=145 pass=129 fail=16 skip=0`) suggested they might be environmental. The
# first gate run that actually executed the layer says otherwise: of fifteen reds, THIRTEEN ARE ONE
# DEFECT, and its four-back-end agreement is what proves it --
#
#   outlined_execution.*            (nvm, fvm, jit, prl)  stdout starts `TILES_OUTLINED 5` where the
#   outlined_resident_execution.*   (nvm, fvm, jit, prl)  recorded output starts `TILES_OUTLINED 10`
#   preferred_resident_execution.*  (nvm, fvm, jit, prl)  -- the same wrong count on all four back
#   resident_graph_transfers                              ends, so it is not a driver reading or a
#                                                         co-tenant on the card: outlining counts
#                                                         five where ten regions were outlined.
#
# The other two -- `static_loop_device` and `multi_state_loop_device` -- were SPLIT on 2026-11-19,
# not relabelled: the device-written bits differ from the input only by quieting a signalling NaN
# (`0x400000` set in the mantissa), and the same tree under `--devices cpu` preserves every bit, so
# the card moves them and Camel does not. The author then ruled (`6b542fe21`) that a device run may
# quiet a signalling NaN, so those four clauses compare NaN as NaN, the way the rest of those two
# files already compares a host run against a device run; both cases are green and their entries
# here are gone. The page that asked:
# `internal/reviews/2026-11-19-the-card-quiets-signalling-nans.cn.md`.
#
# So THIRTEEN OF THESE NAMES ARE A FIX OWED, NOT A PERMISSION -- they are recorded here so that the
# gate can run the layer without blocking merges, which is a different thing from saying the readings
# are acceptable. The counts are deliberately unchanged: deleting them would hide the defect, and
# nothing about being listed makes a case's failure go away. `grad_expand.untagged_graph_keeps_the_
# runtime_operator` was the one name already fixed (`d4f9d87cf`, which compares it against a twin run
# without the pass); it stayed here until a run reported it trimable, and that run has happened, so it
# is deleted (2026-11-17, reading below).
#
# A SKIP IS NOT A PASS, and that is the sentence this file exists to keep honest. At 1m load 34.6 the
# layer reads `total=146 pass=22 fail=0 skip=124` -- 124 of 146 skipped -- and the gate's own summary
# then says "16 recorded name(s) no longer red ... can be trimmed". It is wrong: the same tree with the
# layer executing (`skip=0`, `pass=131`, `fail=15`, 84 s instead of 5 s) reads all fifteen red. The
# fifteen below were therefore NOT deleted on the strength of that run; only a reading with the cases
# actually run may trim them.
#
# Two rules for editing it:
#   * add a name only when the case is red for a reason that is demonstrably not the code's -- the
#     driver, a co-tenant on the card, the device state -- and write the demonstration next to it. A
#     case that is red because Camel is wrong belongs in a fix, not in this file;
#   * delete a name as soon as the case is fixed. A stale entry is accepted as it is and the run says
#     the file can be trimmed, so deleting one can never be what turns the gate red.
#
# AN ENTRY NOW CARRIES THE REASON IT IS RED, and the gate checks it (2026-11-18):
#
#   outlined_execution.nvm :: 0x040001B0
#
# The reason is the diagnostic's own code as the failure printed it (`code=0x040001B0`), which is the
# language's name for the diagnostic and does not drift with its wording; a failure that prints no
# code is recorded by its own assertion's first words. A case that is red for a reason other than the
# one written here is NEWS, not a known red, and makes the run exit 5 -- because a name recorded for
# failure A, red for failure B, is not a red anybody has decided anything about.
#
# WHY THIS COLUMN EXISTS. On 2026-11-18 the thirteen below were recorded for one defect (the outlined
# count, `TILES_OUTLINED 5` where the recorded output says 10) and were all red for a different one:
# `tiles::compile` publishing a body before the type that covers it, refused by the commit checks
# (`PassEffectBeyondType 0x040001B0`, see
# `internal/questions/2026-11-18-the-tiles-pass-publishes-a-body-before-its-type.cn.md`). For
# weeks the file said "known red" about a failure that had gone away and been replaced, and nothing
# in the gate could notice. The reasons below were re-read on 2026-11-18 and every one of them is the
# failure that is actually there today.
#
# THESE REASONS ARE NOT APPROVALS. All thirteen are red inside one open question -- what the outlined
# count should be -- and recording the real reason down does not turn any of them into "solved"; none
# of these names may be deleted until the case is green for the reason named here. Whether the count
# or the expectation written in the case has to move is the author's decision; the block below states
# both readings rather than assuming one of them.

# ONE NAME NOW CARRIES A DIFFERENT REASON THAN THE OTHER TWELVE (2026-11-20).
#
# `0x040001B0` (`RuntimeDiag::PassEffectBeyondType`) is no longer the failure of any of the thirteen.
# It was the failure on 2026-11-18, when this column was re-read, and three commits have removed it
# since: `7a70b5fad` brings the type over a device body up to what the body does, `a004545c4` declares
# the type a tiles body needs at the commit rather than after it, and `d27b55d94` gives the device
# outline the flag that says the code it cuts is code it means to execute. That last one moved the
# device pass from 5 regions to 12; the resident passes still report 5. Tonight's gate reading
# confirms the removal: not one of the thirteen prints a diagnostic code, so the evidence line carries
# the thirteenth's own assertion and, for the twelve, the two sides of an exact-output comparison (the
# shape described below). What they are red for now is the outlined count -- the failure these names
# were first recorded for.
#
# `resident_graph_transfers` therefore carries the reason its failure actually prints: its case
# asserts `prefix == "TILES_OUTLINED 10"` and the pass it drives prints 5.
#
# THE OTHER TWELVE CARRY A SECOND SHAPE, `exact-output-diff:<expected>-><actual>` (2026-11-20). Their
# failure is a plan-level exact-output comparison, which prints neither a diagnostic code nor an
# assertion, so `0x040001B0` was never something a reading could check them against and the gate said
# so on every run ("the recorded reason could not be checked"). The pair is read from the failing
# test's own `meta.json`, which holds the assertion's own sentence, `expected "...", got "..."`, and
# the first line of each side is kept, normalized and cut to 24 characters -- the outlined count is
# what moves there. The value is written with an ASCII arrow and not an arrow character: it travels
# back to PowerShell and is compared byte for byte, and a byte an encoding rewrites would make every
# one of these read as news for good.
#
# WHAT THIS SHAPE DOES NOT SEE, said here rather than found later: it compares the FIRST LINE of each
# side. A case whose count is finally right and whose remaining difference is further down reads
# `...-10->...-10` -- a shape that says "the first line agrees" and is visibly not a claim of
# identity -- and a second change further down still reads `...-10->...-10`. So this watches the count
# and not every byte. That is not a defect: it is a wide check made narrow enough to see what it can
# actually see, and a narrow check has to say how far it looks, or the next reader takes it for a
# check on the whole output. It is worth having because it is the count that is in question; it is not
# a substitute for the plan-level comparison, which is what fails the case either way.
#
# **A RECORD THAT CANNOT CHANGE IS NOT A RECORD.** This shape earns its place because it moves: let
# the device pass report 5 again and `outlined_execution.*` reads
# `exact-output-diff:TILES-OUTLINED-10->TILES-OUTLINED-5`, which is not what is written here, and the
# ratchet says "another reason". A bare `-`, standing for "the reason cannot be read", would never
# move, so those twelve would leave the ratchet's view for good without one line of the file changing.
# The names are still red and still owe the same answer: what this changes is that their reason is now
# compared, not that anything about them was repaired.
#
# WHAT `TILES_OUTLINED 10` IS, AND WHY IT IS NOT TOUCHED HERE. Ten is not the count of either
# configuration as the tree stands: the device pass reports 12 and the resident passes report 5, the
# second of those on a device and with the device hidden alike, and `feat/modules/tiles` records 5 for
# this same case under the neighbouring preferred-resident pass (device hidden) and is green. So the
# expectation of 10 is stale in the cases themselves -- and correcting it is the author's decision
# rather than a line in this file, because it is the decision that would make these names stop being
# red. The two readings are side by side in
# internal/questions/2026-11-19-the-thirteen-expect-ten-and-the-mechanism-says-twelve-or-five.cn.md
# and the question is open there. A reason recorded below does not answer it; this file says so rather
# than let a green gate read as an answer.
```
