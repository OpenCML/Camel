# Every `known_fail` mark removed in the last two weeks, and whether the case behind it is green

Read-only audit on `lane/edit-view-readings` at `bc03f7caf8`. No plan was edited and no layer was run
for this page.

## What was scanned

`git log --since='14 days ago' -S'known_fail' -- test/plans/` answers **37 commits**. Nine of them
delete a mark; the other twenty-eight add one, reword one, or change what ends it. Each commit's
plan file was parsed twice — at the commit and at its parent — and every `[[tests]]` entry whose
`known_fail` went from true to absent was taken as one deletion. That gives **nine deletions over
five commits**, one row each below, no sampling.

## The table

Greenness is judged only where this branch has a reading from today; the branch has run
`test/plans/probe/editview.plan.toml`, `test/plans/feat/compile` (whole directory),
`test/plans/feat/modules/graph_function`, `test/plans/feat/parse/frontend.plan.toml`,
`test/plans/smoke` and `test/plans/feat/runtime/block_body.plan.toml`. Everything else is
`无法判`, with what is missing.

| commit | test | the reason as written | green today | verdict |
| --- | --- | --- | --- | --- |
| `202db467e8` | `editview.sec2_log` (`probe/editview`) | "The sec2_log entry loses its known-fail mark: **the case is green now**, and a mark whose end condition is its own disappearance is a second truth left in the tree." | **red** — the plan answers `19 pass, 1 fail`, the failure is this case (`NoMatchingFunction`, one two-parameter `graph:inline` candidate) | **假绿** |
| `9c2652ef02` | `pass_export_equals_export_model` (`feat/modules/onnx`) | "12 条没人认领的 known_fail 逐条处理：6 条换角色主人，6 条删掉照实报红 … 没人负责就删掉标记让它照实报红" | not read — missing a reading of `feat/modules/onnx` today | 无法判 (the stated intent is to report the red, not to claim green) |
| `9c2652ef02` | `implementations` (`perf/showcase_c2`) | same commit | not read — missing a reading of `perf/showcase_c2` today | 无法判 (same intent) |
| `d919295203` | `export_train_step_dynamic` (`feat/modules/onnx`) | "plans: four marks are out of date and two now pin a different refusal … they **pass now** that a gradient reduces to the shape the graph computes" | not read — missing a reading of `feat/modules/onnx` today | 无法判 |
| `d919295203` | `export_train_step_dynamic_mean` (`feat/modules/onnx`) | same commit | not read — same | 无法判 |
| `d919295203` | `ort_dynamic_params` (`feat/modules/onnx`) | same commit | not read — same | 无法判 |
| `d919295203` | `ort_train_step_dynamic` (`feat/modules/onnx`) | same commit | not read — same | 无法判 |
| `3fc7904daa` | `element_assigned_append.in_place_form` (`feat/linear/var_reference`) | "exec: an update is handed the value it was given when this graph made it" — the same commit changes `src/execute/exec_plan.cpp`, `include/camel/runtime/exec_plan.h`, `src/passes/sched/fastvm/compile.cpp` and `src/execute/macro/eval.cpp` | not read — missing a reading of `feat/linear/var_reference` today | 无法判 (the product moved in the same commit, which is the shape a true green has) |
| `2824587b31` | `var.loop_carry_write_in_an_arm` (`feat/compile/var`) | "compile: a read takes a var's version only from its own region or one around it" — the same commit changes `src/compile/gir/builder_expr.cpp` | **green** — `[PASS] var.loop_carry_write_in_an_arm 96.12 ms` in today's `feat/compile` reading, and it is not among that layer's thirteen reds | **真绿** |

## What the table says

- One mark is **certainly a false green**: `editview.sec2_log`, removed while both sides of its
  mismatch were unchanged (the case is byte-identical to what it was on that commit, and
  `src/stdlib/graph.cml#inline` still declares two parameters).
- One mark is **certainly a true green**: `var.loop_carry_write_in_an_arm`, removed in a commit that
  changed the product and re-read the case in the same breath, and green in a reading taken today.
- Two marks were removed on a stated intent that is **not** a green claim: `9c2652ef02` removed them
  so that the reds are reported rather than silently exempted. Whether those cases are red today is
  still unknown, and being red would be the intent, not a defect.
- Five marks cannot be judged from this branch, all for the same reason: the plan they live in has no
  reading taken today. A reading of `feat/modules/onnx` (five of the nine) and of
  `feat/linear/var_reference` (one) would settle all six; `perf/showcase_c2` is the seventh.

Of the nine, then: **1 false green, 1 true green, 7 not judged (2 of them not green claims at all)**.
The class the lead asked about — a mark removed while the tree did not move — exists, and the way to
find the rest is a reading of `feat/modules/onnx`, not another pass over commit messages.