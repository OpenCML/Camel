# RQ1 matrix programs

Twelve programs that every back end runs, each with a reference answer computed outside the
compiler. The programs are inputs of a later timing run; nothing here reports a time.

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
* C1 draws its numbers from `random::fold` of one root key: stream `s` has the key `fold(root, s)`
  and draw `i` uses the keys `fold(k, 2i)` and `fold(k, 2i + 1)`; the same key gives the same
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
camel-cpp benchmarks/rq1/matrix/a1_fib.cml -o a1 std::opt && ./a1 --arg n=42   # std::cpp: compile counts as start-up
```

Parameters are in `programs.tsv` (`check_args` for the quick size, `bench_args` for the timing
size). The whole matrix: `matrix.sh check|bench > matrix-<size>.csv`.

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
