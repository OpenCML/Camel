# `file:line` in plan assertions: 324 citations, none statically wrong, nine stale when run

> 本页是 [`line-numbers-as-citations-debt.md`](line-numbers-as-citations-debt.md) 的另一半：那页管散文里的
> `path:line`（7,363 条，只误导读者），本页管 **plan 断言里的 `X.cml:行[:列]`（324 条，会被跑验证）**；两页不合并。
>
> The other half of the same debt: that page counts `path:line` in prose (7,363 hits — they mislead a
> reader, nothing runs them); this page counts `X.cml:line[:column]` inside plan assertions (324 —
> a run decides every one of them). The two pages are kept apart on purpose.

Read-only audit of every `<file>.cml:<line>[:<column>]` citation written inside `test/plans/**`,
taken on `lane/edit-view-readings` at tip `a52e4b99c9`, plus one verification run after the nine
repairs (`d9abc92c09`, since rebased: `db5065815f`). No `src/`, no case program and no assertion
outside the position token was changed. §7 carries the readings taken again after the branch was
rebased onto `2d82c98bf0`.

The finding in one line: **this family is not a record-red family, it is citation drift, and no
static check can see it — not because the check is weak, but because the line is still inside the
file.** A citation that says `X.cml:3:` when the construct sits on `X.cml:5` is a well-formed
citation of an existing line; the file grew, so nothing is out of range.

## 1. What was counted

484 plan files were scanned; 62 of them carry a citation; 324 citations in all, naming 254
distinct `.cml` files.

| where the citation stands | count | checked by |
| --- | --- | --- |
| assertion (`expect_output_contains` 247, `expect_stdout_contains` 6, `expect_stderr_contains` 3) | 256 | the run: a green entry proves every fragment it asserts |
| `verify_script` (the same shape inside a JS expectation, 3 of them written with an escaped dot) | 55 | the script |
| prose (`desc` 7, `#` comment 6) | 13 | nothing |

Resolving each citation against the directory of the entry's own `case` — not against the first
file whose name matches, which is how a first pass wrongly reported ten missing files —
the three entry tiers are:

| tier | count |
| --- | --- |
| the file does not exist | **0** |
| the line is past the end of the file | **0** |
| the line exists | **324 / 324** |

That is the whole of what a static pass can say, and it says nothing about whether the citation is
right. The eight citations this lane had already repaired in `2086231575` were red while sitting
comfortably inside their files, and so were nine more found here. That first commit did not survive
the rebase — `7d41f50370` had meanwhile refreshed the same entries upstream — but the reading that
produced it does, and it is the reason the audit below exists.

## 2. Twenty sampled, across eleven plans

The measured rows come from the plan runs whose logs are on disk (`D:\Temp\cite-run-*.log`, 55
plans, tip `a52e4b99c9`, `[TREE] clean 0/0`), not from a new run.

| plan (line) | citation | verdict | the position today |
| --- | --- | --- | --- |
| `consistency/attempt` (355) | `bad_call_argument.cml:9:27` | stale | **11:27** — and the numeric `expect_diagnostic_line = 9` was stale with it |
| `consistency/generic_values` (84) | `err_no_context.cml:3:` | stale | **5:13** |
| `consistency/generic_values` (95) | `err_each_waits.cml:4:` | stale | **8:18** |
| `consistency/partial_application` (95) | `err_argument_type.cml:4:` | stale | **6:13** |
| `consistency/partial_application` (106) | `err_configured_twice.cml:5:` | stale | **7:13** |
| `consistency/partial_application` (238) | `err_context_argument_name.cml:12:` | stale | **14:13** |
| `linear/loops` (34) | `native_callback_fault.cml:3:61` | stale | **6:41** — line and column both moved |
| `linear/loops` (45) | the same citation, the `.scheduler` twin | stale | **6:41** |
| `linear/loops` (311) | `open_rank_round_iterate_round.cml:12:` | stale | **10:43** |
| `consistency/new_values` | `dropped_foreach_lambda.cml:12:33` | **not a citation problem** | the program prints no diagnostic at all and exits 0 |
| `compile/transforms` (261) | `rulesets_probe_missing.cml:14:12` | correct | line 14 is `return sin(x)`; column 12 is `sin` |
| `consistency/new_values` (394) | `sort_rebinding.cml:36:14` | correct | line 36 is `xs = xs->sort`; column 14 is `sort` |
| `consistency/operator_overloads` (249) | `conflict_import.cml:4:1` | correct | line 4 is `import plus_c` |
| `linear/var_reference` (1353) | `element_assigned_append.cml:11:18` | undecided | the line holds `v = v->append<4>`; column 18 is the `<`, the call starts at 12 — only a `--copies` reading can say which the row names |
| `modules/tensor/dtype` (251) | `bf16_modulo.cml:34:33` | stale, and historical | line 34 is `*/` |
| `modules/tensor/dtype` (253) | `bf16_modulo.cml:40:37` | stale, and historical | line 40 is `let bfRightValue: bf16[] = …` |
| `modules/tensor/dtype` (254) | `bf16_modulo.cml:46:49` | stale, and historical | line 46 is `let halfRightValue: f16[] = …` |
| `modules/tensor/dtype` (255) | `bf16_modulo.cml:50:48` | stale, and historical | line 50 is blank |
| `transforms/nested` (147) | `stdlib/rulesets/transpose.cml:613` | imprecise | line 613 is an empty comment line; the evidence block is 609–615 |
| `perf/showcase_c3` (56) | `vjp.cml:73` | imprecise | line 73 is doc comment about the pullback; the `(...xs)` spread is 82–83 |

Every stale row has the same shape: **the pin is older than the edit that moved it**, and the edit
is locatable. `attempt`'s pin was written `cd41c81c3d` (10-27); `generic_values`' two in
`a44689a702f` (10-12); `partial_application`'s in `117e4123cbc` (10-12) and `f9c4e1116ed` (10-21);
`loops`' in `af203b60399` (10-18) and `569f2ea9d04` (10-26). The cases moved under them: header
lines added, and the notation migration `eb20efab7b` (11-23) rewrote `native_callback_fault.cml` and
`open_rank_round_iterate_round.cml` (the latter got shorter, which is why its citation had to go
from 12 to 10).

## 3. How many are stale today

The denominators matter more than the point estimate, so all four are named:

| number | meaning |
| --- | --- |
| **256** | citations inside assertions — the population that a run can decide |
| **210** | of those, in plans that ran fully green: machine-proven correct that day |
| **46** | of those, in the ten plans that had a red at all |
| **37** | of those 46, in an entry whose failing assertion is something else — **unjudged** |

Measured: **9** of the 46 are stale (all nine listed above). 9/46 = **19.6%**; applied to the 37
unjudged, **≈ 7**. So the interval for this tree is **9–16 stale citations (centre ≈ 11)**, i.e. 3.5%–
5% of 324. The prose citations add **4 stale + 3 imprecise** out of 13, which no run will ever
correct. Whole-tree order of magnitude: **10–20**.

The measurement is a lower bound on the work and an upper bound on the worry: the nine were found
because their plans happened to be red for another reason too. A stale citation in a green plan
would stay invisible for as long as the construct keeps the same neighbouring text.

## 4. The family that grep cannot see

`expect_diagnostic_line` is the same fact written as a number: **824 pins in 99 plans, and only 4 of
them sit in an entry that also names the file** (`expect_diagnostic_file`). The other 820 say "line
N of whatever file the diagnostic names", so a `file:line` grep never returns them and a re-record of
the string citation leaves them behind — which is exactly what one entry shows: `loops`' two
`native_callback_fault` entries had `expect_diagnostic_line = 6` (already right) beside a citation
that still said `:3:61`, one entry disagreeing with itself.

`attempt.bad_call.argument` is the pair failing together: string `9:27` and numeric line 9, both
`11` now.

## 5. What was repaired, and what was recorded instead

Repaired in `d9abc92c09` (rebased: `db5065815f`; eight of the nine turned out to be already upstream
when the rebase replayed it — see §7) — the nine above, and nothing but the position
token in each. The run that follows proves it: `feat/consistency/attempt` 148/132 (16 reds, all of
them the `not_isolated`, `refuse`, `resources` families; `bad_call.argument` is green),
`feat/consistency/generic_values` 26/26, `feat/consistency/partial_application` 27/27,
`feat/linear/loops` 160/159 (only `grad_loop_collect`), every one of them with the message text the
entry already pinned.

Recorded and **not** repaired:

- `consistency/new_values` `dropped_foreach_lambda`: the program exits 0 with no diagnostic where the
  entry expects one. That is a behaviour difference, not a citation, and it is with the lead.
- The four `bf16_modulo` citations in `modules/tensor/dtype`: **they are history, and they are not
  being repaired** — the comment block introduces them with "Before the kernel existed the same
  lines were refused at the call", so they record what the compiler said before `%` existed for the
  reduced element types. Repairing them would rewrite a record of a day; the block needs to keep
  saying it is history, and this page is the note that says so.
- `transforms/nested`'s `transpose.cml:613` and `perf/showcase_c3`'s `vjp.cml:73 / 87` are prose
  pointing into a comment block within a few lines of the claim; readable, not asserted, left alone.

## 6. What this suggests (proposal, not a change)

1. A repair mode for the runner that re-aligns `file:line` **only when the entry's message fragments
   still match the output** — the same shape as `--update-golden`, and refusing exactly the case
   `dropped_foreach_lambda` is: a position cannot be re-aligned when there is no diagnostic to align
   it to.
2. Assertions that name `file + a unique fragment of the message` instead of a line, leaving position
   to `expect_diagnostic_line` / `expect_diagnostic_column`, which is the field that is meant to
   carry it.
3. Whatever (1) or (2) becomes, the numeric family (820 unbound line pins) has to be in it, or the
   next migration repeats tonight at 2.5 times the size.

## 7. Read again after the rebase onto `2d82c98bf0`

The branch was rebased onto the integration tip `2d82c98bf0` (121 batches) before hand-over, so the
readings in §5 were taken again on the rebased tip `949fccaf37` with a binary built from that tree
(`2026-11-29T12:17:10`), `[TREE] clean 0/0` on every run:

| plan | before the nine repairs | on the rebased tip |
| --- | --- | --- |
| `feat/consistency/attempt` | 148 / 132 / 17 | **148 / 132 / 16** |
| `feat/consistency/generic_values` | 26 / 24 / 2 | **26 / 26 / 0** |
| `feat/consistency/partial_application` | 27 / 24 / 3 | **27 / 27 / 0** |
| `feat/linear/loops` | 160 / 156 / 4 | **160 / 160 / 0** |

`loops` lost its last red to the tip rather than to this lane: `grad_loop_collect` passes under
`fcd7834c06`'s `markLoopStateInPlaceOne(portBase=2)`, which landed in the batches being merged in.
The outline snapshot this lane re-recorded (`new_id=82`) and the three-case probe were read again on
the same tip (2/2 and 3/3) because a rebase moves the node allocator, and both still hold.

The eight `modules` citations this lane repaired earlier came back **as already upstream** when the
rebase replayed them: `7d41f50370` had refreshed the same twelve entries, so the rebase dropped this
lane's copy of that commit.

Eight of the nine `consistency`/`linear` citations were already upstream too, and the rebase says so
by leaving only one hunk of that commit standing: `f4afd6a2ff` ("the optimized fault plan's positions
are taken from the run, not from October") had refreshed `generic_values` and `partial_application`,
and `7d41f50370` had refreshed the three `loops` entries. What the branch still carries is
`attempt.bad_call.argument` — the string `9:27 -> 11:27` and, with it, the numeric
`expect_diagnostic_line = 9 -> 11`. That is the one the audit called the numeric family, and it is the
one nobody else had repaired.

So the branch's own remaining debt is stated plainly: of the nine citations this page reports as
repaired, **eight arrived on the tip independently of this lane**; the measurement that found them is
this page's, and the one repair that is still this lane's contribution is the pair where a string
citation and a numeric pin had drifted away from each other.