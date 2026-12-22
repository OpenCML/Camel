# RQ1 matrix programs

Twelve programs that every back end runs, each with a reference answer computed outside the
compiler. The cells report their times as described under "Time columns".

| id | program | where | parameters | what is printed |
|---|---|---|---|---|
| A1 | recursive fib | `a1_fib.cml` | `n` | `fib(n)` |
| A2 | binary-trees (CLBG) | `../binary-trees/model.cml` | `max_depth` | the CLBG output, checks per depth |
| A3 | Queens (AWFY search, all solutions counted) | `a3_queens.cml` | `n` | number of solutions |
| A4 | Permute (AWFY) | `a4_permute.cml` | `n` | number of calls (8660 for n = 6) |
| B1 | Mandelbrot (AWFY) | `b1_mandelbrot.cml` | `size` | xor of the packed bytes (191 for 500) |
| B2 | NBody (CLBG) | `../nbody/model.cml` | `steps` | energy before and after |
| B3 | spectral-norm (CLBG) | `../spectral-norm/model.cml` | `n` | the norm, nine decimals |
| B4 | Sieve (AWFY) | `b4_sieve.cml` | `size`, `rounds` | primes up to `size`, summed over rounds |
| C0 | Markov chain (neutral) | `../../parallel/cases/markov_chain.cml` | `states`, `steps` | weighted checksum |
| C1 | Monte Carlo, split keys | `c1_monte_carlo.cml` | `streams`, `m` | points inside the quarter circle |
| C2 | row-parallel Mandelbrot | `c2_mandelbrot_rows.cml` | `size` | the same number as B1 |
| C4 | parallel fib with a grain | `c4_pfib.cml` | `n`, `cutoff` | `fib(n)` |

Existing programs of `benchmarks/rq1/` and `benchmarks/parallel/cases/` are reused as they are
(A2, B2, B3, C0); the other eight are added here. Differences from the published programs:

* B3 and B2 are the CLBG programs, B1 / A3 / A4 / B4 follow the AWFY ones. A3 counts every
  solution instead of stopping at the first, so that the answer depends on `n`; B4 adds `rounds`
  so that size and repetition are separate.
* C4 is A1 with a grain size: above `cutoff` the recursion forks, at or below it a plain
  recursion computes the sum.
* C1 draws its numbers from `random::fold_in` of one root key: stream `s` has the key `fold_in(root, s)`
  and draw `i` uses the keys `fold_in(k, 2i)` and `fold_in(k, 2i + 1)`; the same key gives the same
  number on every back end.
* No program uses `each`, `find` or `race`; independent work is a comprehension or two independent
  calls.

## References

`reference.py <id> name=value ...` prints the expected output. It is plain Python written from the
problem definition, and it reproduces the published values (CLBG: nbody 1000 steps
-0.169075164 / -0.169087605, spectral-norm n = 100 1.274219991, binary-trees depth 10; AWFY:
mandelbrot 500 -> 191, 750 -> 50, 1 -> 128, permute 6 -> 8660, queens 8 -> 92, sieve 5000 -> 669).
C1 re-implements Philox4x32-10 from the published constants and the key layout of
`random.cml`. The expected outputs of the two sizes are in `expected/<id>-<check|bench>.txt`.

## Running

One program on one back end, with the result compared to the reference and a status printed:

```
CAMEL_HOME=<build>/out/latest benchmarks/rq1/matrix/run_cell.sh a1 fvm 1 bench
```

`run_cell.sh <id> <nvm|fvm|jit|prl|cpp> <0|1> <check|bench>`; the third argument is `std::opt`
before the back end. The command that is timed is the line it runs:

```
camel benchmarks/rq1/matrix/a1_fib.cml std::opt std::fvm --arg n=42      # bench size of A1
camel-cpp benchmarks/rq1/matrix/a1_fib.cml -o a1 std::opt && ./a1 --arg n=42   # std::cpp: the C++ compile is its own column
```

Parameters are in `programs.tsv` (`check_args` for the quick size, `bench_args` for the timing
size). The whole matrix: `matrix.sh check|bench > matrix-<size>.csv`.

### What one cell needs

Taken from a cell actually run on the build host with the installation at `out/latest` (the tree
at `221add1707`, 2026-12-01), from a copy of this directory:

```
CAMEL_HOME=<build>/out/latest bash benchmarks/rq1/matrix/run_cell.sh a1 nvm 0 check
```

- `CAMEL_HOME` is the only variable the cell needs: the binary is `$CAMEL_HOME/bin/camel`, and an
  installation whose entry point sets its own library path needs nothing else (running with
  `LD_LIBRARY_PATH` unset is fine). `CAMEL=<binary>` stands in for it; with neither set the cell
  stops at `CAMEL_HOME: unbound variable`.
- `awk`, `node` (`phases.mjs` on every cell, `main-body.mjs` on the `cpp` ones), `mktemp` and
  `timeout` are used. `python3` is used only when `expected/<id>-<size>.txt` is missing, and then
  `reference.py` writes that file into `expected/` -- inside the tree. Everything is in `expected/`,
  so a cell for an existing id writes nothing; run from a copy when you are adding a size.
- A `cpp` cell also needs a C++20 compiler (`clang++`, or `CXX`) and the include directory
  (`CPP_INCLUDES`, default `$CAMEL_HOME/include`); it links the archives the generated source's
  `CAMEL_LINK` manifest names from `$CAMEL_HOME/libs` (the kernel, and for a bridged program `std`,
  `fmt` and its module archives). `CPP_LIBS` (library directories plus an explicit `-lstdc++`) is
  for a host whose own libstdc++ is older than the one the static archives want.
- `CELL_TIMEOUT` (600 s) bounds every cell, `OPT_CHECK_TIMEOUT` (60 s) the `opt=1 size=check`
  cells.
- The four time columns are read from the `--time-phases=<file>` timeline the cell passes on every
  run. A build that did not accept the flag still prints the status, with `exec_ms`,
  `frontend_ms`, `passes_ms` and `startup_ms` as `NA`; on the build above the flag is accepted even
  though `--help` does not list it.

The six columns of `matrix-check.csv` are a cell's first four fields plus `status` and `detail`;
`matrix.sh bench` prints the full thirteen-column line at the bench size, which is where that
table's times would come from. `matrix-bench.csv` is named below and is not in the tree: the bench
size has no recorded matrix, only this driver that makes one.

The measuring machine has no bash, so a timing run uses the PowerShell `run_cell.ps1` beside this
file (one line per repetition, not one per cell), while the build host uses `run_cell.sh`.
`matrix-bench.csv` comes from that Windows driver inside a workstation window: the `bench` columns
of a run on the build host are not readings.

## Time columns

A cell's line is `program,backend,opt,size,status,exec_ms,frontend_ms,passes_ms,startup_ms,wall_ms,translate_ms,compile_ms,detail`
(milliseconds, one decimal; `NA` where a number does not exist). RQ1 reports `exec_ms`: execution
time measured inside the process, with start-up and compilation in columns of their own.

| column | meaning |
|---|---|
| `exec_ms` | the program's own execution. `nvm`/`fvm`/`jit`/`prl`: the `pass` row of the scheduling stage in the `camel --time-phases` timeline (the program runs in that stage, so no timer is added to a program). `cpp`: the `camel-time exec_ns=<n>` line the built program writes at exit when `CAMEL_TIME` is set, the wall time of its own `main` |
| `frontend_ms` | parse, GCT, declare, GIR and encode of the entry module and the modules it loads (the depth-0 `parse`, `compile` and `encode` rows) |
| `passes_ms` | the passes before the scheduling stage, e.g. `std::opt` (0.0 without it) |
| `startup_ms` | **the whole process's wall clock minus the interval the program spends inside its own `main` body** — the loader, the runtime's start-up, everything the pipeline does before `main` runs (parse, the front end, `std::opt` included) and the exit path. That is the paper's start-up, and the two sides are measured differently: the wall comes from the script, the body interval from the program. `nvm`/`fvm`/`jit`/`prl`: the body is the scheduling stage, so the cell subtracts `exec_ms` from `wall_ms`. `cpp`: the built program is a copy of the generated source instrumented by `main-body.mjs` (two `steady_clock` reads framing `main`'s body); it prints `CAMEL_MAIN_BODY_NS=<n>` at exit and the cell subtracts that. Same insertion as `cpp-three-part.mjs`, so the paper's cpp row and this cell agree by construction |
| `wall_ms` | wall clock of the process the cell runs: `camel` for the Camel back ends, the built program for `cpp` |
| `translate_ms` | `cpp` only: the `std::cpp` pass |
| `compile_ms` | `cpp` only: the C++ compiler run |

**The `startup_ms` definition changed; do not mix the two.** An earlier revision computed
`wall_ms - exec_ms - frontend_ms - passes_ms` (for `cpp`, `wall_ms - exec_ms`) — the process's loader,
standard-library start-up, memory-manager setup and teardown remainder, with the front end and the
passes excluded. On `b1`/`fvm`/`opt`/`bench` that is **17 ms**; the definition above is **127 ms**,
because the pipeline runs before `main` and belongs to start-up. Pages and CSVs written before the
change keep their numbers under their old definition and have to be re-read, not compared.

For `cpp`, `frontend_ms` and `passes_ms` belong to the translation (`camel f.cml [std::opt] std::cpp`),
which is not part of `wall_ms`. `exec_ms` and `startup_ms` are `NA` unless the status is `same`.
`phases.mjs` reads the timeline (node); `main-body.mjs` writes the instrumented cpp copy (node). The
repeat count and the median over repeats are the timing run's, not the cell's: one call is one run.

## Sizes

`check_args` are the quick sizes the matrix runs (seconds on every back end). `bench_args` are the
timing sizes, chosen so that the fastest back end that runs the program (`std::cpp` where it
builds, else `std::jit`) takes roughly 1-5 s; in the shared build container (magnitudes only,
never results) that gave the values below. They are adjusted on the measuring machine; the
expected outputs in `expected/<id>-bench.txt` come from `reference.py` for the sizes in
`programs.tsv` and must be regenerated (never from a camel run) when a size changes.

| id | bench size | note |
|---|---|---|
| A1 | `n=42` | fib(42) = 267914296; each step of n multiplies the work by 1.6 |
| A2 | `max_depth=16` | output is the CLBG text for depth 16 |
| A3 | `n=13` | 73712 solutions; one step of n is about 5x the work |
| A4 | `n=9` | 6235301 calls; one step of n is about 10x |
| B1 | `size=1000` | the work grows with size squared |
| B2 | `steps=300000` | linear in steps |
| B3 | `n=2000` | work grows with n squared |
| B4 | `size=5000 rounds=60` | linear in rounds |
| C0 | `states=256 steps=2000` | work is states squared times steps |
| C1 | `streams=8 m=800000` | 6.4 million draws |
| C2 | `size=1000` | the same number as B1 |
| C4 | `n=43 cutoff=25` | fib(43); the grain is the same recursion as A1 below the cutoff |

The reference is plain Python and computes every bench size in under 20 s, except B3 (about 50 s)
and C1 (about 4 min, Philox in Python); it is run once and the output kept.

Some cells are slow by nature, and a back end may exceed any budget there: B4 takes about 36 ms per
round of 5000 elements on `std::cpp` and `std::jit`; A4 at n=10 and B2 at 1000000 steps did not finish on
`std::jit` within 120 s. The timing run sets its own limit (`CELL_TIMEOUT`, 600 s by default).

## Matrix

`matrix-check.csv` and `matrix-bench.csv`: one line per program, back end and `std::opt`
(`plain` / `opt`), status `same` (output equals the reference), `different`, `refused` (the
diagnostic is in `detail`) or `timeout`.

### Results of the check size

120 cells (12 programs x 5 back ends x plain/opt), run in the shared build container with
`CELL_TIMEOUT=300` and, for `std::opt` cells, the 60 s of `OPT_CHECK_TIMEOUT`: 100 `same`, 16
`refused`, 4 `timeout`, 0 `different`. Every plain cell (60 of 60) is `same`. The non-same cells are all
`std::opt` cells and all are defects of the compiler, recorded as they are (no program was changed
to avoid them):

* A3 with `std::opt`, all five back ends (5 cells), refused: `error[RuntimeDiag::PassEffectOrder]:
  'std::opt' committed a graph whose conflicting effects are not ordered: node 41 of graph
  'place$spec3' (:var/get); in one region of graph 'place$spec3'; has no order against node 49 of
  graph 'place$spec3' (:op/assn); and at least one of the two writes (read variable ...`.
* `std::opt` then `std::cpp`, every program except A2 and A3 (10 cells: A1, A4, B1, B2, B3, B4, C0,
  C1, C2, C4), refused: `error[RuntimeDiag::TranslationRefused]: Translation pass 'std::cpp'
  refused the graph: the program has no call of 'main' std::cpp can find.`
* A2 with `std::opt` then `std::cpp` (1 cell) emits C++ that does not compile:
  `prog.cpp:168:21: error: expected '= constant-expression' or end of enumerator definition`.
* A4 with `std::opt` on `std::nvm`, `std::fvm`, `std::jit` and `std::prl` (4 cells): `timeout`, no
  result within 60 s. With `std::opt` and a `--arg` binding, the optimization time of a recursive
  program grows exponentially with the depth (permute n = 3 / 4 / 5: 0.65 / 6 / 95 s), so the
  cell measures the optimizer, not the program.

### Include directories of the C++ cells

`run_cell.sh` builds the `std::cpp` output with `CPP_INCLUDES`, which here points at the source
headers (`src/stdlib/std/cpp/include`, `src/kernel/include`), because the build's
`out/latest/include` is empty. This goes when that is fixed: the default is then the installation's
`include/` and `CPP_INCLUDES` is not set.

### The bench sizes

The bench column carries the sizes the batch of 3 December used: they are the ones chosen so that a
row costs more than a few milliseconds on the back ends that execute it, and every
`expected/*-bench.txt` is computed at them (`reference.py <id> <args>` for A1-A4, B1-B4, C0-C2 and C4;
C3's value comes from `kfold.cml`'s own arithmetic, because that row has no independent reference and
its back ends agree with `std::fvm`).

C3 is the largest row by far: **`n=2000 epochs=100`, about 5.6 s per round on `std::nvm`, so ten rounds
are about 56 s per cell** -- roughly a hundred times the older table's cell. A run that walks the whole
matrix at the bench size needs that much time for C3 alone.

That 5.6 s is the batch's figure, taken on a quieter machine. A single bench run of this row on the build
host in the small hours of 4 December, with the host at about one and a half times that load, took
**8.67 s on `std::nvm` plain** (and 4.0 s with `std::opt`, 1.3 s on `std::fvm`, 0.8 s on `std::jit`,
0.5 s on `std::prl`); a reading that repeats the cell ten times therefore needs **about 87 s** for that
one cell. A schedule should leave 90 s per cell rather than 56.

No note goes inside `programs.tsv`: `matrix.sh` derives its default id list from every non-header line
(`tail -n +2 | cut -f1`) and `run_cell.ps1` matches ids by the first field, so a comment line in the
table would be executed as a program.
