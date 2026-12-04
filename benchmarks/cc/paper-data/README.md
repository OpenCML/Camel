# The paper's data contract: twelve CSVs and the runtime-cost table

The paper's tables and figures read their numbers from CSV files in the archive repository
(`CC2027/paper/data/mock/*.csv`), by file name and by column. The contract that binds this directory
to that data is `internal/plans/2026-12-01-paper-data-contract.cn.md`: every file here is written
with the **same name and the same columns** as its mock file, so a night's readings can replace the
mock data and the paper re-renders without being edited.

`columns.json` is this directory's copy of that contract — the twelve names and their columns, in
order, taken from the contract's own table. It is data, not a reading.

## What is here

| file | what it is |
|---|---|
| `columns.json` | the twelve file names and their columns, in order |
| `paper-data.mjs` | the generator: one subcommand per file, plus `all` |
| `check-headers.mjs` | the header check: every file's header against `columns.json`, every row against its header, the meta file's four pieces, and the implementation behind every pass |
| `kit-smoke.plan.toml` | the smoke run of the instruments below: each one runs and prints its fields; not a measurement |
| `e8-commit-gen.mjs` | the E8 commit programme: one fixed `target` graph, the rest of the program's statements in filler functions, and the whole edit inside two spans -- `E8-A` ending in `commit`, `E8-B` in `abort` |
| `e8-commit-cost.mjs` | the commit's cost: `E8-A` minus `E8-B`, on one binary under both `--commit-check` values, per size |
| `e8-commit-diff.mjs` | the check that the subtraction is worth its subtraction: the same commit read two ways on the same binary -- `benchmarks/e8-commit/gen_e8_commit.mjs` times `commit` alone, and the differential form reads `A - B`; the two must agree per size, and the target's node count must be equal |
| `train-timed.cml` | the timed training chain (`loss -> with_grad` with `opt::cse` in front), one step, and the whole `main` body, as three spans, plus the two ratios the runtime-cost table reads (chain over a step, chain over `main`) |
| `size-sweep.mjs` | the whole-run reading of one matrix programme over a size sweep and four back ends |
| `rewrite-eqsat.mjs` | the rewrite reading: `time_greedy` and `time_eqsat` from in-program spans, `time_saturation` from the profile build's phase timing |
| `rewrite-timed.cml` | the programme the rewrite reading times, once under the greedy pipeline and once under the saturating one |
| `rewrite-eqsat.cn.md` | the page that says what each of those three columns is, and what it is not |

The instruments are in the tree because the numbers they write are numbers the paper quotes: the
size sweep's first run was taken by a copy on one machine, and that copy is gone.

The runtime-cost paragraph of the paper has no mock file — the contract names the file
`runtime-cost.csv` and no mock defines its header. Its shape is the long table the coordinator chose
when the contract left no column list: `item,program,backend,metric,value,unit,reps,take,meta`, one
row per number the paragraph quotes, each row carrying its own provenance in `meta`.

## The scripts that produced the paper's numbers

The contract's fifth rule: **every script that produces a number the paper quotes lives in this
directory.** A number whose instrument is not in the table below is not citable — not because the
number is wrong, but because nobody else can run it.

| script | the numbers it produces | what it needs | how to run it |
|---|---|---|---|
| `mlp-cpu-wall-runner.ps1` | the MLP row at one width: the in-program `train_ns` segment on both sides, the process's wall clock, its CPU time, and `cpu/wall` | a built `camel` (`out\latest\bin\camel.exe`), a Python that can import torch, `mlp-e-size.pytorch.py` beside this file, a quiet window | `pwsh -NoProfile -File mlp-cpu-wall-runner.ps1 -DryRun` to see the commands, then `-Run -N 1024 -Reps 3` |
| `merge-sort-window-run.ps1` | the per-layer table (`MergeSorted <n> elements in <t> seconds` for every node of the recursion), the 8e6 `-t 8` against `-t 1` leg with `task_graphs` / `fork: calls` / offered-taken, `T_S/T_1`, the shape that cannot fork | a built tree (`-Tree`), an installed older root plus the older case for the old-installation legs (`-OldRoot`, `-OldCase`; that installation needs `<root>\libs` on `PATH`), a quiet window | `pwsh -NoProfile -File merge-sort-window-run.ps1 -Blocks L,A,B,C` (it refuses to start when the binary's sha is not the one it expects) |
| `merge-sort-analyze-layers.ps1` | the per-layer medians the layered table is read from, aggregated from the raw stdout of the window above | nothing but the raw directory the window wrote (`-RawDir`) | `pwsh -NoProfile -File merge-sort-analyze-layers.ps1 -RawDir <the window's raw dir> -OutDir <where the csv goes>` |
| `merge-sort-run-legs.ps1` | one merge-sort leg per invocation: the program's own sort span, wall and CPU time, and the scheduler counters (`task_graphs`, mentioned-taken, `fork: calls`, budget, ceiling) | a built tree at the path in its body, ProcessorAffinity 0-15, High priority; it refuses to start while a camel process runs | `pwsh -NoProfile -File merge-sort-run-legs.ps1 -Tag <tag> -Reps 3` |
| `prl-poison-300.ps1` | the poisoned-handoff gate: 300 runs, the count that printed the wrong number, the count that exited non-zero | a built tree and `--gc-check` support in that binary | `pwsh -NoProfile -File prl-poison-300.ps1` |
| `e3-recount.py` | the per-stage line counts of one tip, by the same counter the archive's eval script used (the fold stage's two columns) | three source files as arguments; it never runs the compiler | `python e3-recount.py <cml> <generic.cpp> <opt.cpp>` |
| `opt-phases.mjs` | the optimizer phase table, one row per run per side: load and compile, the passes with each one's own milliseconds, teardown, and the total, with the run count and the pass count that say what the row covers | a built `camel`, given as `--install <root>` or `--camel <exe>`; `p1_fib.cml`, `p2_expr.cml`, `p3_call.cml` (default: the optimizer reading's directory) | `node opt-phases.mjs --install <root> --out <dir> --repeats 11`; `--help` lists the rest, `--summary` prints the per-programme medians |

The instruments that already had a home here keep it: `paper-data.mjs`, `check-headers.mjs`,
`e8-commit-cost.mjs`, `e8-commit-diff.mjs`, `e8-commit-gen.mjs`, `size-sweep.mjs` and its `ps1`
wrapper, `rewrite-eqsat.mjs`, `startup-reading.mjs`, and the `.cml` programmes they time.

`msort-layer-timed.cml` -- the per-layer timing variant of the merge-sort case, which is what the
L5 and L6 legs run -- is in this directory, so the two legs' numbers are citable against it. A new
`.cml` under this directory is covered by the parser's hash golden
(`test/plans/feat/parse/golden/ast_hashes.txt` records one line per `.cml` file of the repository,
and already records six lines under `benchmarks/cc/paper-data/`): its own line is recorded there the
way the other six are, so a file added here is one golden line, not a regenerated golden.

The three readers of the W section -- `w8-field-equality.mjs`, `w9-module-operators.mjs` and
`w10-gt10k.mjs` -- live in this directory beside the CSV each of them wrote, so a cited W number has
its instrument next to it; the RQ1 matrix cell runner lives under `benchmarks/rq1/matrix/`.

## Instrument missing

One instrument that produced numbers the readings quote can no longer be run from anything this tree
can reach. It is listed so that a quoted number can be searched for and found marked.

| instrument | the numbers it produced | where the original is | why the numbers are not citable |
|---|---|---|---|
| `s2-first-step-torch.py` | the PyTorch side of the first-step wall table: one training step timed inside the program, torch 2.5.1+cu121, Python 3.11.7, float64, CPU | a hand-made temp directory; no copy in this tree and none in the archive repository | the file is not on disk any more, so the reading cannot be repeated and its provenance ends at the sentence that quoted it |

`e3_loc.py` is no longer in this section: the archive's script is `e3_loc.py` in this directory,
copied with its source named in its header, so the per-stage line counts can be repeated here.
`e3-recount.py` beside it reimplements the same counter independently and repeats its rules in its
own header; the two exist so that a count can be read as the archive's and as this tree's, and the
difference is the point.

## Three rules that decide every cell

**It never times anything itself.** A time cell is copied from a reading the program took *inside*
itself (`time::timed`, `--time-phases`, `std::profile`). A clock started around a child process
measures that process's wall time, which is a different quantity and not the one the contract names;
the reading page `internal/plans/2026-11-30-runtime-cost-probes.cn.md` says which instrument each
number comes from. Where a column needs such a reading and none exists, the cell is empty.

**It never invents a cell.** A column with no reading is empty, and `unreadable` in the meta file
says which column that is and why. An empty cell is a fact about the reading; a filled-in guess
would take the place of a reading in the paper. This is why several files here are header-only: they
are shapes waiting for a reading, and the meta file says so by name.

**It says which set answers each pass.** A time cell printed by "the optimizer" comes from one of two
programs: the C++ fast path (`std::opt`, `std::cxx::fold`, the schedulers) or the Camel library
(`opt::fold`, `vmap`, `vjp`). Every meta file therefore carries `implementation`, one entry per pass
a reading of that file goes through, each sentence naming the set and the file it lives in. A pass
whose answer this tree does not write down is `null`, with the reason in `implementation_note`
beside it -- never a guess. `check-headers.mjs` refuses a meta file with no `implementation`, with a
pass whose sentence is empty, or with a `null` that has no note; it does not check whether a
sentence is true.

The generator also writes nothing but data: one CSV and one meta file per family. It runs no pass,
edits no page and draws no conclusion.

### Timing inside a program: `time::timed`, not two `now()` readings

`time::now()` exists and gives seconds as a float (`src/stdlib/time.cml`), but subtracting two of them
around a computation is not a reading of that computation: the design principles refuse it
(`docs/design-principles.cn.md`, 3.4) because a pure computation may be folded, merged or run
asynchronously, so the interval measures something other than the work. The operator that frames one
call is `time::timed(f, x)`: it runs `f(x)` once, keeps the call from being computed ahead, moved or
merged, waits for a device to finish, and gives back the result with the elapsed time in whole
nanoseconds (`src/stdlib/time.cml`); repeated measurement with statistics is `bench::timeit`, built on
it (`src/stdlib/perf.cml`).

Every in-program interval behind this directory's readings is therefore a `time::timed` span
(`benchmarks/e8-commit/gen_e8_commit.mjs` times the commit exactly that way), and a measurement plan
that says "framed by `time::now()`" names the wrong operator. The process's own wall clock is still
recorded beside the spans as context, and never as the number.

## Running it

```bash
node benchmarks/cc/paper-data/paper-data.mjs all --out <dir>
node benchmarks/cc/paper-data/check-headers.mjs --dir <dir>
```

One family at a time is the same command with the file's name as the subcommand. The readings the
generator consumes are named with options, and each has a default that points at the reading this
tree already holds:

| option | reading it points at |
|---|---|
| `--matrix-bench <path>` | the RQ1 matrix's bench-sized cells, one line per repetition (`benchmarks/rq1/matrix/run_cell.sh` writes them) |
| `--ablation <path>` | the RQ2 ablation's per-configuration table (`benchmarks/rq2/ablation.py`) |
| `--w8 <path>` | the saturating-versus-greedy reading (`benchmarks/cc/paper-data/w8-field-equality.mjs`) |
| `--rewrite-quality <path>` | the Lang-versus-C++ per-case table (`test/plans/feat/opt`) |
| `--libraries <path>` | the library size reading |
| `--stage-faults <path>` | the injected-fault reading |
| `--runtime-cost <path>` | a long table of the runtime-cost items, when one was measured |

`--camel <path>` puts the binary's sha256 into every meta file, `--window <text>` records the
measuring window, and both are empty when not given: a meta file then says no build and no window is
claimed rather than borrowing one.

## What every meta file carries

The contract asks for four things to travel with each file, and each is a key here:

- `tree` — the tree's sha and how many files were dirty when the file was written;
- `binary` — the measuring binary's path and sha256, or `read: false` with the reason;
- `columns_from` — for each filled column, the reading it was copied from (and the command, where the
  reading's own page names one);
- `backend_and_tier`, `machine_and_window`, `timing` — the back ends and the layer, the host, its
  logical CPU count, the one-minute load and the window, and the timing discipline (program-internal
  only), which is a property of this generator and is the same for every file it writes.

## What the check can and cannot see

`check-headers.mjs` compares a generated file against `columns.json`, compares every row's width with
the header, refuses a cell that spells "no reading" (`NA`, `?`) where an empty cell is wanted, and
requires the meta pieces above. It names every failure and exits non-zero, and it exits 2 rather than
0 when nothing was checked.

It **cannot** see what the mock files say about units or about a column's meaning: those files live in
the archive repository, and until a copy of their headers is in this tree, two columns whose names
match can still be read differently by the paper. A generated file that passes this check is
therefore *shaped* like the contract's file, not *proven* to be the number the figure wants.