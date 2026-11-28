# task-342 — the map of the 26 reds this lane still owns

Measured on `lane/onnx-run` at `62c00db0c4`, against the integration tip `368689229c`,
same frame (`feat/modules -Tier all`, jobs 4):

```
integration 368689229c : total 2156 / pass 2104 / fail 41
lane/onnx-run 62c00db0c4: total 2146 / pass 2071 / fail 64
甲 (here, not there) = 26  丙 (both) = 38  fixed by this lane = 3
```

The three this lane turns green: `export_impure_op`, `export_unsupported_op`,
`pass_export_refusal_located.request_in_arm_json`. The twenty-six below are the debt.

**Each row names the old shape it still asserts and the new shape it should assert.** The
new shape is not invented here: it is what the tree's own declarations say after
`dc70e6367f`. Anchors are the stable keys to grep for — the *test name* in
`test/plans/feat/modules/onnx.plan.toml`, the *declaration* in `src/stdlib/onnx.cml`, or the
*stage parameter* in `src/stdlib/onnx/passes/export.cpp`. Line numbers are deliberately not
quoted: the migration moves them, and a stale line number is how the next person re-pins a
"pending" as "done".

The one sentence that governs the whole map: **the request is now a command-line stage**
(`onnx::export_model out=…`, and `onnx::export_model` alone), **the program is the function
the model is made of** (`main` itself, translated by the pass), and the value a program gets
back from a model is `run`'s, not an export's.

## Family A — a request that used to be written in the program (11)

| Test | Asserts now (old shape) | Should assert (new shape) |
|---|---|---|
| `pass_export_refuses_without_simplify` | that a program asking in-program for an export is refused when `std::opt`/rules are not in the pipeline — the old request node is the thing that reports | that the stage form **exports** with only `onnx::export_model` in the pipeline, or that the pass alone refuses *the graph* it is handed; there is no in-program request left to refuse. Anchor: the `name = "pass_export_refuses_without_simplify"` entry; `src/stdlib/onnx/passes/export.cpp` |
| `pass_export_refusal_located.arity` | a call `export_model(f, (1, 2))` with two parameters and one example is refused *at the call*, `line 10 col 25` | the stage form has no call: the example is the pass's own parameter/`main`'s argument list, so the same mistake is a **stage parameter** refusal. Anchor: `pass_export.cpp` parameter declarations; test name `…refusal_located.arity` |
| `pass_export_grad_mean` | the training loss is exported through the in-program call and the gradient of `mean` comes out of that export | the same model is asked for on the command line; the gradient follows from the pass, not from a request node. Anchor: `onnx::export_model out=…`; test name `pass_export_grad_mean` |
| `pass_export_grad_matmul_vector` | same as above through the in-program call, for `matmul` against a vector | same, stage form. Anchor: `onnx::export_model out=…`; test name `pass_export_grad_matmul_vector` |
| `pass_export_train_step_vjp` | the training step's VJP is exported through the in-program call | the same exported model comes from the stage form mounted on the command line. Anchor: `onnx::export_model out=…`; test name `pass_export_train_step_vjp` |
| `pass_export_refusal_located.growth_budget` | the request sits in `main` and the inliner's budget (`std::opt growth_budget=0`) leaves the call — refused at the call, `line 15 col 1` | with no in-program call, the equivalent fact is "the graph handed to the pass still calls `main`", which the pass reports naming the pass. Anchor: `growth_budget` parameter in `src/stdlib/opt.cml`; `pass_export.cpp` |
| `pass_export_refusal_located.growth_budget_json` | the same refusal in `--diag-format json`, asserted through the old call's stage string | the same stage-form refusal in JSON: one diagnostic, `TranslationRefused`, `stage: pass:onnx::export_model`, no call site to point at. Anchor: test name `…growth_budget_json` |
| `pass_export_refusal_located.growth_budget_default_exports` | without writing `growth_budget`, `main` is inlined and the in-program request exports — `exit 0` and a written file | the same program under the default budget exports **because the pass translates `main`**, with no request node involved. Anchor: test name `…growth_budget_default_exports` |
| `pass_export_refusal_located.main_reaches_loop` | the request is in a `main` that also runs a run-time-depth loop; the inliner leaves the call — refused at the call, `line 22 col 1` | the pass is handed a graph that still calls `main` **for the same reason** and says so naming itself. Anchor: test name `…main_reaches_loop` |
| `pass_export_refusal_located.compute_nodes_two_shapes.spliced_after` | the size a refusal reports is the function's own compute nodes, checked through the in-program call | the same size, reported by the pass on the graph it translates. Anchor: test name `…two_shapes.spliced_after` |
| `pass_export_refusal_located.compute_nodes_two_shapes.spliced_first` | the same function and program under a pipeline that has spliced `combine` into `main` | the same, the pipeline now being the command line's own list of passes. Anchor: test name `…two_shapes.spliced_first` |

## Family B — the `export_model` function form (1)

| Test | Asserts now (old shape) | Should assert (new shape) |
|---|---|---|
| `pass_export_refusal_located.compute_nodes_over_limit` | the in-program call is present and the refusal is located at it; the program is `test/cases/opt/inline/compute_node_size_over_limit.cml` | the pass refuses the graph it is handed, naming itself; the case needs no in-program call at all. Anchor: `src/stdlib/onnx.cml` (the retired function form) and `pass_export.cpp` |

## Family C — `ort::*` options reached through the program (4)

| Test | Asserts now (old shape) | Should assert (new shape) |
|---|---|---|
| `ort_var_parameter` | a variadic `ort` parameter spelled inside the program's call | the same option as a **stage parameter** of the pass that consumes it. Anchor: the `ort::*` declarations in `src/stdlib/onnx.cml`; test name `ort_var_parameter` |
| `ort_const_under_as` | a constant under `as` handed to the runtime through the in-program call | the same through the stage form. Anchor: `src/stdlib/onnx.cml` |
| `ort_duplicate_outputs` | duplicate outputs of an in-program call are refused there | the pass's own output-name check, on the command line. Anchor: `pass_export.cpp`; test name `ort_duplicate_outputs` |
| `ort_struct_casts` | struct casts inside the program's call | the same through the stage form. Anchor: `src/stdlib/onnx.cml` |

## Family D — refusals that used to be written `as` a program value (4)

| Test | Asserts now (old shape) | Should assert (new shape) |
|---|---|---|
| `as_refusal.unproven.pass` | a program-level `as` that carries a refusal, held by the program and turned into a pass | the refusal as the **pass's** diagnostic, with the program free of the request. Anchor: `src/stdlib/onnx.cml`; test name `as_refusal.unproven.pass` |
| `as_refusal.always_fails.pass` | an `as` whose arm always fails, next to a request | same, stage form. Anchor: test name `as_refusal.always_fails.pass` |
| `example_refusal.tuple.pass` | the example given to the in-program call is a tuple that holds the tensor | the example is now `main`'s own argument list, so the same fact is a **type** statement, not an example argument. Anchor: `main`'s declared parameter; test name `example_refusal.tuple.pass` |
| `example_refusal.shape.pass` | the example's shape contradicts the declared type of the parameter it is given for | the same contradiction, now between `main`'s declared parameter and the example the pass uses. Anchor: test name `example_refusal.shape.pass` |

## Family E — the shell: constants, branches, loops (2)

| Test | Asserts now (old shape) | Should assert (new shape) |
|---|---|---|
| `typed_constant_ends_unrolling.pass` | a constant typed by a declared struct type that says neither element nor shape, used inside a recursive call, is refused **through the request** | the same refusal at the pass that translates `main`; the typed constant is a declaration matter, not a request matter. Anchor: `src/stdlib/onnx.cml`; test name `typed_constant_ends_unrolling.pass` |
| `function_branch.pass` | a branch on a model-dependent condition whose arms yield functions is refused **at the branch, inside the request** | the same refusal from the pass on the graph it is handed. Anchor: `pass_export.cpp`; test name `function_branch.pass` |

## Family F — `registry.*` assertions (4)

| Test | Asserts now (old shape) | Should assert (new shape) |
|---|---|---|
| `registry.signatures_match` | the declarations of the retired function form still match what the registry records (rest parameter drift) | the registry records the **surviving** declarations only: the stage parameters of `onnx::export_model` and the shell functions. Anchor: `src/kernel/diagnostics/registry.tsv`; declaration source `src/stdlib/onnx.cml` |
| `registry.result_types_match` | result types of the old function form | result types of the surviving declarations. Same anchors |
| `registry.parameter_types_match` | parameter types of the old function form | parameter types of the surviving declarations. Same anchors |
| `registry.migrations_stay_migrated` | the migration ledger expects entries that this batch retired | the ledger's rows are updated to what the tree now declares — **not** by pinning the old rows. Anchor: the ledger plus `src/stdlib/onnx.cml` |

## Work load, by family

| Family | Rows | Mostly touches | Effort |
|---|---|---|---|
| A — request → stage (11) | 11 | `test/plans/feat/modules/onnx.plan.toml` (args + positions), a few `test/cases/modules/onnx/refusals/*.cml` | **largest**, but mechanical: the plan entry's `args` gain the stage and its `expect_diagnostic_*` lose the call site |
| B — function form (1) | 1 | `onnx.plan.toml` + `test/cases/opt/inline/compute_node_size_over_limit.cml` | small; the case may need no change at all |
| C — `ort::*` options (4) | 4 | `src/stdlib/onnx.cml` declarations + their plan entries | medium: a declaration change ripples into the reference pages |
| D — refusals written `as` (4) | 4 | `as_refusal.*` / `example_refusal.*` plan entries + the cases they name | medium: each needs a real reading before its assertion is written |
| E — shell (2) | 2 | `typed_constant_ends_unrolling` / `function_branch` plan entries | small |
| F — registry (4) | 4 | `src/kernel/diagnostics/registry.tsv` and the ledger, then regenerate the reference pages | medium, and it is the family that **must** come after C |

**Suggested order: E → B → A → D → C → F.** The first two are small and prove the pattern
(pass reports on the graph it is handed); A is the bulk and is mechanical; D needs one
reading each; C changes declarations and therefore the generated docs; F must be last
because it records what C ends up declaring.

**What this map is not.** It is not a re-pin list. Every row says what the *tree* now
declares, so a row that is still red after the migration is a real defect, not a number to
be adjusted. Nothing here is a licence to change an assertion without a reading.
## The real size (measured `2026-11-28`, `git grep` over the tree at `8de950929f`)

The twenty-six above are **only the reds that are already red**. They are not the migration.

| Measure | Count |
|---|---|
| Cases with a **real in-program call** (`git grep -l 'export_model<'`) | **86** — **71** old form (the plan sets `envs`, includes the C heap) + **16** case-only |
| Plan entries still written the old way (`envs = ["ONNX_OUT=…"]`) | **45** |
| Plan entries already on the stage form (`onnx::export_model` as a stage parameter) | **149** |
| **Plan has moved, the case has not** — the dominant shape | **≈100 `.cml`** |
| Both still old | ≤45 |
| Both migrated | a few (`with_forms/*`, `export_unsupported`) |

**Why ≈100 cases are green while still asking in-program.** `export_model` the *function form*
still exists, so a program that calls it still exports. Those cases are therefore not red — they
will go red the moment the function form is deleted.

**Two kinds of red, and they need different work:**
- **kind 1 — the plan entry has moved to the stage, the case has not.** The assertion and the case
  disagree. Fix the *case*; the plan entry stays. (Both E rows are kind 1 — cheaper than this map
  first estimated.)
- **kind 2 — plan and case are both old.** Edit the plan entry's `args`/`envs` **and** the case.
  (The ≤45 rows behind `ONNX_OUT=`.)

**The forty-five `ONNX_OUT=` entries and the C heap are very likely the same set.** The heap
(`internal/collab/task-368-c-heap.md`, 45 entries / 38 cases) counts cases that "keep their problem
only with `model(fn, ex)`". Count them **once**, from this table, so two lanes do not pay for the
same work twice.

## A red line that outranks the sequence

**The `export_model` function form cannot be deleted until all ≈100 in-program cases have moved.**
Deleting it early turns ~100 green cases red at once — a bigger blast than the 26 this page is
about. The card's "delete the function form last" is therefore not a formality; it is gated on
this number reaching zero.

**How the work is batched:** by directory, one commit per group (`export_*.cml`, `ort_*.cml`,
`loop_collect/`, `refusals/`, …), each with that plan file's reading. Not one commit per case —
a hundred commits would clog the queue; not one commit for all — then a failure cannot be bisected.

## The AST record on this branch: known debt, not C7's account (measured `2026-11-28`)

`frontend.ast_record` is red on `lane/onnx-run`. It is **not** this lane's doing and it is **not
fixed here**. The evidence, in three readings:

1. **The binary and the tree are of one source.** `out/latest/build-info.json` reports
   `revision fe40890f07de` = the branch tip, `dirty: false`. So a re-record would not be a
   "different sources" artefact.
2. **The golden is stale as a whole, and the tool says so on its own, read-only.**
   `test/tools/parsecheck/check.py snapshot` without `--update` reports **3830 difference(s)** and
   `recorded file no longer exists: constas/constas_native.cml`. A record that disagrees with the
   tree in 3830 places is an expired record, not a defect introduced by a commit.
3. **The gate's refusal names a file that exists on a tree this branch is not.** The stale line
   points at `test/cases/compile/constas/constas_native.cml`: deleted at `ad1351b4`, its new shape
   landed on `lane/main-effects @ ee550f53dc` (integration `1c650a1945`), the old version archived
   at `archive/carrier-stdlib-20261128`. The path is absent from the tree the record is taken in,
   and the gate's `(in origin/develop)` is true only of the host's older `origin/develop`.

**What was decided, and what was refused.** Nothing in `ast_hashes.txt` is changed. Deleting the
single stale line by hand would clear `recorded file no longer exists` and leave the other 3829
differences, which is a change that looks like a fix and is not one. Re-recording on this old
branch would write a record of a tree that is about to be merged away.

**What happens instead.** The record is re-recorded **once, on the merged tree**, by whoever owns
it (1号位 / the merge position) when C7 lands in integration. Until then this row stays red here
and its redness is booked as known debt: *the golden is expired as a whole (3830 differences), and
that has nothing to do with the ONNX migration*.

**Correction, and the three greps that replace guesswork.** The loose figure of 109 came from `git grep -l 'export_model'`, which matches a comment or a `.py` helper as readily as a call. The three commands that decide the shape:

```
git grep -l 'export_model<'          -- test/cases   →  86   real in-program calls
git grep -l "get_env('ONNX_OUT')"    -- test/cases   →  71   the plan sets `envs`; both files must change
git grep -l "export_model<out: '"    -- test/cases   →  16   literal `out`; the plan is on the stage already
```

So **86 = 71 + 16**, and `out:` tells the two kinds apart without consulting the plan: a `get_env('ONNX_OUT') ?? ''`
expression means the case is fed by an `envs` entry, a string literal means the case names its own file. The
seventy-one are the same family as the 45 `envs` entries and include the C heap.

One shape the rewriting tool must not "simplify": a multi-argument tuple example with `get_env(...) ?? ''` as
its `out`. Changing the case's shape to make a regex easier is hand work, not script work.
## Known debt on this branch, and two accounts that must not be miscounted (`2026-11-28`)

**The AST record is not this branch's.** After the rebase onto integration the record was restored to
the integration bytes (`git diff origin/integration -- test/plans/feat/parse/golden/ast_hashes.txt`
is empty), and no re-record is made here. The gate refuses on this tree with:

```
snapshot: refusing to write: … would go keeping 4722 line(s) of the 4720, and 4 dropped line(s)
          still name a .cml file the repository has:
snapshot:   6c0a9a40ac080209 ok test/cases/modules/onnx/refusals/no_request.cml   (in origin/develop)
```

It is an environment account: the record is a whole-tree generated file and the gate judges it against
**the host tree's `origin/develop`**, which is older than this branch. `frontend.ast_record` therefore
stays red here as known debt, and the record is re-recorded **once, at the merge position, on the tree
it will describe** (`--base ''` there, or by whoever owns the merge). Do not generate it here and carry
it over.

**Account one: the forty-five C-heap cases are green today because the in-program call still works.**
The whole-file run of `feat/modules/onnx` reports 29 reds and **not one of them is a heap case**; that
green is "not migrated yet", not "done". Consequences: (a) the heap must migrate **before** the
`export_model` function form is deleted, and (b) no family may silently take that path away while the
heap still depends on it. (`export_loop_for` is a `loops/` case and is not on the heap list.)

**Account two: `resnetbn_train_step_export` is a budget overrun, not an assertion.**
`248.05 s cpu of 199.00 s budget, 247.88 s wall`. It belongs in a class of its own — "over budget" —
and neither the merge position nor promotion should read it as a regression.

**`pass_export_equals_export_model` is the yardstick, not a casualty.** It is the acceptance that the
function form and `model -> save` must write the **same bytes** (`D-1127-102` (c)). It is red **before**
any migration, so the difference it reports pre-dates this work; once the E family lands, this case is
the first thing to look at to tell whether the exporter itself was moved.

## The precondition on deleting the function form (`2026-11-28`)

Delete the `export_model` function form **only after all 86 in-program calls have moved**. The three
numbers that say so, measured on this branch: `git grep -l 'export_model<'` → **86** real in-program
calls; `git grep -l "get_env('ONNX_OUT')"` → **71** files (the plan sets `envs`, so both the case and
the plan change together; the C heap is among them); `git grep -l "export_model<out: '"` → **16**
(literal `out`; plan already on the stage, only the case changes). **86 = 71 + 16.**

And the forty-five C-heap cases are green today *because* that in-program call still works, so
deleting the function first turns them red in one stroke, with nothing on the stage side to catch
them. Order: move the 86, then delete the form.
