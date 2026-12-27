# Parallel scheduler benchmarks

Programs and scripts for measuring `std::prl` (`std::prl`) against the linear back ends. The
results and what they mean are in `docs/technical/06_runtime_and_execution.md`, 4.3.2 (cost
model) and 4.3.3 (serial graphs run as bytecode).

## Cases (`cases/`)

| Case | Shape | What it measures |
|---|---|---|
| `fib` | serial: scalar recursion, built-in operators | the per-call cost |
| `small_calls` | serial: a tail-recursive loop calling two small helpers | the per-call cost of short calls |
| `serial_math` | serial: a loop calling a module operator (`math::sqrt`) through a helper | serial code the granularity rule calls heavy |
| `map_light` | parallel `map` / `filter` / `fold`, elements of a few operators | per-element overhead |
| `map_medium` | parallel `each`, elements a tail-recursive loop of tens of calls | mixed: parallel repetition, serial elements |
| `map_heavy` | parallel `each`, 64 elements each a recursion of milliseconds | mixed: parallel repetition, serial elements |
| `collatz_reduce` | parallel `map` whose elements are ordered `fold`s calling a scalar loop | mixed, nested operators |
| `driver_inner` | serial driver loop calling a parallel inner function at every step | mixed: the other way round |
| `mc_pi`, `asian_mc` | parallel `each`, each element one module operator of 0.1 to 0.3 s | parallel only |
| `merge_sort` | recursive split, leaves sorted by a module operator | parallel only (task graphs) |
| `merge_sort_pure` | the same split with both halves written in the language: insertion-sorted blocks of 16, the merge one `loop` | the whole sort in Camel, with no module operator doing the leaves or the merge |
| `tensor_train` | SGD steps of a small MLP, after `std::macro` | tensor kernels |
| `monte_carlo` | a comprehension of independent streams, a loop of draws inside each | parallel only; the draw is serial |
| `mandelbrot_rows` | rows of a grid as a comprehension, pixels of a row as a loop | parallel only; a row is serial |
| `kfold` | eight folds as a comprehension, the training rounds of a fold as a loop | parallel only; a fold is serial |
| `markov_chain` | the steps of a chain as a loop over an array of states | parallel only; mixed |

The first line of a case may name passes that must run before the scheduler
(`// passes: std::macro`).

### Cases whose `main` takes parameters

`kfold` (`n`, `epochs`), `mandelbrot_rows` (`n`), `markov_chain` (`states`, `steps`) and
`monte_carlo` (`seeds`, `m`) declare their sizes on `main` and have no defaults of their own: run
as they are, camel refuses every run and the table is a column of dashes. `run.sh` therefore
carries one default size per case, in `sized_args`, and passes it with `camel --arg name=value`:

| Case | Default | What the number means |
|---|---|---|
| `kfold` | `n=2000 epochs=5` | 2000 samples, 5 passes over the training part |
| `mandelbrot_rows` | `n=200` | a 200 x 200 grid, the side `benchmarks/classic/mandelbrot` uses |
| `markov_chain` | `states=64 steps=200` | a 64-state chain advanced 200 steps |
| `monte_carlo` | `seeds=8 m=20000` | 8 streams of 20000 draws (160000 draws in all) |

The defaults are the small end, chosen so that a default run of the four finishes in about a
minute and every configuration has a number; they are not a measurement size. `--arg` on `run.sh`
replaces a default by name and reaches only the cases that take that name, so one run can size
several cases at once (`--arg m=200000 --arg n=800`); a name no case of the run takes is refused
rather than silently measured at the default. `prl_timing.py --arg` is the same channel one level
down, for a single program.

## Running

Inside the build container, from the repository root, with `CAMEL_HOME` set to a build:

```sh
# every case on std::fvm, std::nvm, std::prl with 1 and 4 threads and the default (all) threads
benchmarks/parallel/run.sh

# some cases, more rounds
REPS=7 benchmarks/parallel/run.sh fib small_calls serial_math map_heavy driver_inner

# two builds side by side (ratio of the first to the second per configuration)
BUILDS="new=$CAMEL_HOME old=/path/to/other/out/latest" benchmarks/parallel/run.sh fib

# the bytecode hand-off on and off in one table: the off column is a parameter of the pass
# (std::prl bytecode=false evaluates every graph itself, as before 4.3.3)
CONFIGS="std::fvm std::prl std::prl+bytecode=false" benchmarks/parallel/run.sh fib small_calls

# the sized cases at their defaults, and one of them resized: --arg replaces the default by name
benchmarks/parallel/run.sh monte_carlo mandelbrot_rows
benchmarks/parallel/run.sh kfold --arg n=800 --arg epochs=3
```

`run.sh` is a thin wrapper around `prl_timing.py`, the one reading instrument (below).
`stack_sample.sh` takes stack samples of a running case. On a machine with other load only the
comparison within one table means anything: read the minima and the per-round ratios.

## The reading instrument

`prl_timing.py` is the single tool for the three numbers the design page asks for -- T_S
(`std::fvm` one thread), T_1 (`std::prl` one worker) and T_P (`std::prl` P workers) -- and
the three ratios that follow (T_1/T_S overhead, T_S/T_P absolute speed-up, T_1/T_P self scaling).
It merged what `prl_bench.py`, `run.sh`, `internal/tools/prl-timing.ps1` and
`internal/tools/prl-window.ps1` each carried, and it is what the construction spec's P0 asks for
(`internal/work/release-0-3-0/prl-single-path-spec.cn.md`, section 5).

One run: it prints the gate first (the cores it is pinned to and the read-back, the priority
class, the power plan, the load before and after every run, and `verdict=可比的窗口` or
`verdict=不可比` with the reason); it checks that `std::nvm` and `std::prl -t P` print the
same lines before anything is timed; it warms every configuration once and then times it
`--runs` times per cluster, interleaved round by round and with the order rotated, and
`--clusters 2` repeats the whole set back to back as two independent readings; and it prints
per program every configuration with its runs, minimum, median, CPU time, exit and load, then
T_S, T_1, T_P and the three ratios per cluster and over both.

`--stats` adds `stats=true` to the `std::prl` configurations and keeps the scheduler's own
count next to the time: the `[prl]` lines, and with `gc_stats=1` the work pool's
`WORK_POOL_STATS ...` line -- tokens pushed, popped and taken, the taken-to-started wait, the
joins' wait and the sums of the own, help and stopped time columns -- so a profile build's
evidence and its timing come from one run.
`--camel-flag WORDS` hands camel options to every run, an option and its value together
(`--camel-flag "--spaces block_mb=8192"`), and `--pass-param PASS:NAME=VALUE` hands a parameter to
the pass it names, written after that pass word wherever a configuration or the equivalence check's
`std::nvm` reference names the pass (`--pass-param std::prl:gc_stats=1`; a leg without that pass is
left as it was). `--self-test` checks the command line those options build and exits.
`--json` keeps every sample, `--out` writes the table, `--resume` adds further clusters to
an existing `--json`, and `--p0` selects the spec's five programs and the 1/2/4/8/16 ladder.

```sh
# the spec's baseline: five programs, fvm and the ladder, nine runs each, two clusters
python3 benchmarks/parallel/prl_timing.py --p0 --runs 9 --clusters 2 --cpus 0-15 \
    --json out/p0-baseline.json --out out/p0-baseline.md

# one program, one comparison
python3 benchmarks/parallel/prl_timing.py --configs std::fvm std::prl:1,4 \
    benchmarks/parallel/cases/mc_pi.cml

# a larger block space and the scheduler's own count, from one run
python3 benchmarks/parallel/prl_timing.py --configs std::fvm std::prl:16 --stats \
    --camel-flag "--spaces block_mb=8192" --pass-param std::prl:gc_stats=1 \
    test/cases/para/core/merge_sort.cml
```
