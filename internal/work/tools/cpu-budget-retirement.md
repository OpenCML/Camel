# Retiring `cpu_budget_ms` — the agreed spec (12-06)

This page is the executable spec for one batch: delete `cpu_budget_ms` from the tree. It was written
from the survey a lane took at tip `43b732e8c5` (46 files / 160 hits before the deletion starts).
Read it in full before touching anything; the numbers below are the survey, not a target to re-derive.

## Why

The field lets a plan declare a CPU ceiling for one case. Its own ceiling then marks the case red,
so no ratio is produced and the perf table cannot see the case at all (three of seven plan entries
came out that way in the first ratio table). The decision is to retire the field, not to re-tune it.
**Do not replace it with a smaller field or a new name.**

## The batch, in two commits

One branch, two commits. The branch tip must satisfy every criterion below; the first commit does not
have to, but it must compile and leave no dangling name in what it touches.

### Commit 1 — plans, fixtures, generated table

1. **Field lines in plans**: 27 files / 86 lines, delete lines matching `^\s*cpu_budget_ms\s*=`.
   Heaviest: `test/plans/perf/mm/gc_collections` 36, `perf/para` 11, `perf/gc` 6,
   `perf/collections_fuzz` 4, `perf/modules/autodiff` 5, `perf/fib` 2, `perf/modules/onnx` 2, and
   19 files with one each (`docs_links`/`gemm_threads`/`linear/backend_differential`/`opt/progen`/
   `opt/splice_place`/`reduce_layout*`/`showcase_c1|c2|c6|d4|d5`/`startup`/`step_budget`/`compile/stream`).
2. **Comments that mention the field**: 7 places, rewrite so they no longer name it —
   `test/plans/feat/step_counts:52`, `perf/linear/backend_differential:42`, `perf/modules/autodiff:44`,
   `perf/modules/onnx:26`, `perf/opt/splice_place:21`, `perf/para_speedup:83`,
   `stress/mm/gc_collections:22`.
3. **Delete whole groups**: `test/tools/selftest/cpu-budget/` (6 files: 4 plans, `burn.mjs`,
   `no-report.cjs`) and `test/tools/selftest/strict/cpu_budget_no_timeout.plan.toml`.
4. **Rewrite** `test/tools/selftest/load-class/run.mjs`: drop the third heading of its top comment,
   the four `cpu-budget/{over,room,liveness,no-report}` blocks with their four `expect`s, and the two
   paired runs (`tight+over`, `room+room`) — run them separately instead. **Keep** the bad/good guard
   of `check-load-class.mjs` and the `margin/{tight,room}` assertions: that is the "a quarter of the
   timeout spent in our own CPU" rule, a different rule from this field.
5. `test/tools/selftest/run.mjs:368`: delete the `cpu_budget_without_timeout … needs timeout_ms`
   golden string. `verify_payload.mjs:42/56`: drop the field name and its assertion.
6. Regenerate the coverage table for the fast tier so the `selftest/cpu-budget` row disappears.

### Commit 2 — the runner's rule, the JS constants, the docs

7. **`test/tools/run-tests.mjs`, 28 places** — this is one rule plus its wiring, not 28 edits:
   field allow-list (132), type check (715), the `needs timeout_ms` rule (729-733), wrapper choice
   (44, 3935-3945), the CPU-red branch (4097-4140), basis naming (1145), the `summary`/`record`
   payload (3266, 4263, 5802, 5983), the `NO_CPU_TIME_SKIP` notice (7449-7453), and 12 comments
   (942/1043/1132/1825/4143/4153/4270/5794…). Delete the rule, reword the comments to say what is
   read now (the margin).
8. **JS constants and comments**: `plan-kinds.mjs:82` (drop the field rule) and `:97`;
   `promote.mjs:1028-1029` (drop the `cls:'budget'` criterion) and `promote.test.mjs:636/646`
   (same golden line); `diff-compare.mjs:559`; `child-cpu.mjs:5/33`; `have-child-cpu.mjs:10/45`
   — comments reworded so they do not point at the field.
9. **Docs**: `docs/test-plans.md` 9 places (32/1233/1260/1268/1828-1832/2248/2453);
   `docs/design/testing/README.cn.md:25,49`; `docs/design/testing/stable-performance-metrics.cn.md:48,99`
   (the sentence at 99 says the field itself does not change — it is wrong now);
   `docsgen/backend-speed-readings/README.cn.md:21,98` (delete the field's description, change nothing
   else in that page's meaning; the table there is regenerated at landing).
10. `internal/collab/references/pitfalls.md`: the one live mention.
    **Do not touch** `internal/backlog.md` (the coordinator keeps it) or any `history.md`/`audits.cn.md`
    (history saying "the field existed then" stays true).

## Criteria (all at the branch tip, in one hand-back)

- `git grep -n cpu_budget_ms` → **0 hits**, comments included.
- `check-plan-fields` → 0 findings.
- `perf-gate --list` → rc 0, 25 plans.
- `plan-launch` → 21 checks, 0 failed.
- `git diff --stat` ≈ 47 files (46 + `load-class/run.mjs`); anything beyond, name it and say why.
- Evidence that the margin rule still runs: `tight` fixture red and `room` fixture green, with their
  `expect` messages and exit codes quoted.
- `test/plans/feat/tools/load_class.plan.toml` still green.

## After it lands

One `perf-run --update` on the host refills the ratio table: the three entries that were red on their
own ceiling now produce ratios. Write the header from that run's real load; do not re-generate until a
nicer number appears. Four entries is a valid table.