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
| `--w8 <path>` | the saturating-versus-greedy reading (`benchmarks/cc/perf-w/w8-field-equality.mjs`) |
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