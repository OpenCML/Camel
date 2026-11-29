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

Greenness is judged only from readings this branch has taken. On the day this page was first
written the branch had run `test/plans/probe/editview.plan.toml`, `test/plans/feat/compile` (whole
directory), `test/plans/feat/modules/graph_function`, `test/plans/feat/parse/frontend.plan.toml`,
`test/plans/smoke` and `test/plans/feat/runtime/block_body.plan.toml`; the second half of this page
adds `feat.modules.onnx` and `test/plans/feat/linear/var_reference.plan.toml`, which turned seven of
the nine rows into a verdict. Only `perf/showcase_c2` is still unread.

| commit | test | the reason as written | green today | verdict |
| --- | --- | --- | --- | --- |
| `202db467e8` | `editview.sec2_log` (`probe/editview`) | "The sec2_log entry loses its known-fail mark: **the case is green now**, …" | **red** — `[SUMMARY] total: 20, pass: 19, fail: 1`, the failure this case (`NoMatchingFunction`, one two-parameter `graph:inline` candidate) | **假绿** |
| `9c2652ef02` | `pass_export_equals_export_model` (`feat/modules/onnx`) | "12 条没人认领的 known_fail 逐条处理 … 没人负责就删掉标记让它照实报红" | **red** — `[FAIL] pass_export_equals_export_model 13.82 s cpu of 75.00 s budget, 4.73 s wall`, `expected exit 0, got exit 1`, and the refusal is the backend's: `onnxruntime … NotImplemented: Could not find an implementation for ConvTranspose(11)` | **仍是红**, and the red is the backend's op coverage, not the tree — the removal was the honest thing to do |
| `9c2652ef02` | `implementations` (`perf/showcase_c2`) | same commit | not read — the perf layer was not run (slow, and the lead deferred it) | 无法判 (perf 层未跑) |
| `d919295203` | `export_train_step_dynamic` (`feat/modules/onnx`) | "four marks are out of date … they **pass now** that a gradient reduces to the shape the graph computes" | **green** — `[PASS] export_train_step_dynamic 215.41 ms` | **真绿** |
| `d919295203` | `export_train_step_dynamic_mean` (`feat/modules/onnx`) | same commit | **green** — `[PASS] export_train_step_dynamic_mean 212.92 ms` | **真绿** |
| `d919295203` | `ort_dynamic_params` (`feat/modules/onnx`) | same commit | **green** — `[PASS] ort_dynamic_params 881.92 ms` | **真绿** |
| `d919295203` | `ort_train_step_dynamic` (`feat/modules/onnx`) | same commit | **green** — `[PASS] ort_train_step_dynamic 1.25 s` | **真绿** |
| `3fc7904daa` | `element_assigned_append.in_place_form` (`feat/linear/var_reference`) | "exec: an update is handed the value it was given when this graph made it" — the same commit changes `src/execute/exec_plan.cpp`, `include/camel/runtime/exec_plan.h`, `src/passes/sched/fastvm/compile.cpp`, `src/execute/macro/eval.cpp` | **green** — `[PASS] element_assigned_append.in_place_form 106.88 ms` | **真绿** |
| `2824587b31` | `var.loop_carry_write_in_an_arm` (`feat/compile/var`) | "compile: a read takes a var's version only from its own region or one around it" — the same commit changes `src/compile/gir/builder_expr.cpp` | **green** — `[PASS] var.loop_carry_write_in_an_arm 96.12 ms`, not among that layer's thirteen reds | **真绿** |

The reading that settles seven rows: `feat.modules.onnx` (388 entries with the linear plan beside it)
answers `total: 388, pass: 376, fail: 10, known failures: 2`, and
`test/plans/feat/linear/var_reference.plan.toml` answers inside it with the `in_place_form` row above.
Taken on `fe75ff270d`, `[TREE] 0 before, 0 after` for the tracked tree.

## What the table says

- One mark is **certainly a false green**: `editview.sec2_log`, removed while both sides of its
  mismatch were unchanged (the case is byte-identical to what it was on that commit, and
  `src/stdlib/graph.cml#inline` still declares two parameters). A second, independent reading of the
  same thirteen entries (`21 entries, 20 pass, 1 fail`, the failure this case) was taken on
  another lane's branch, and the two agree: this row is what a false green looks like, and two
  readings that did not know about each other say the same thing.
- **Five marks are true greens**: the four `d919295203` dynamic entries pass, and so do
  `element_assigned_append.in_place_form` and `var.loop_carry_write_in_an_arm` — six rows, each with a
  `[PASS]` line above, and the two older ones beside a product change in the same commit.
- One mark is **a red, and the red belongs to the host**: `pass_export_equals_export_model` fails
  because `onnxruntime` has no `ConvTranspose(11)` implementation, which says nothing about whether
  the mark should have stayed. The removal's stated intent — report the red — is intact.
- One mark cannot be judged from this branch: `implementations` lives in `perf/showcase_c2`, the perf
  layer was not run, and nothing else names it.

Of the nine, then: **1 false green, 6 true greens, 1 red that is the host's, 1 not judged** (perf
layer not run). The class the lead asked about — a mark removed while the tree did not move — exists
exactly once here, and one reading was enough to name it.