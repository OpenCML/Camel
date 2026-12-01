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
| `map_light` | parallel `each` (collect, then keep by a condition) and `reduce`, elements of a few operators | per-element overhead |
| `map_medium` | parallel `each`, elements a tail-recursive loop of tens of calls | mixed: parallel repetition, serial elements |
| `map_heavy` | parallel `each`, 64 elements each a recursion of milliseconds | mixed: parallel repetition, serial elements |
| `collatz_reduce` | parallel `map` whose elements are ordered `reduce`s calling a scalar loop | mixed, nested operators |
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
rather than silently measured at the default. `prl_bench.py --arg` is the same channel one level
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

`run.sh` interleaves the configurations round by round and records the load average with
every run; `prl_bench.py --help` has the options (CPU pinning, JSON output, resuming).
`stack_sample.sh` takes stack samples of a running case. On a machine with other load only the
comparison within one table means anything: read the minima and the per-round ratios.
