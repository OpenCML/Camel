# `perf-e-size`: the MLP, its shapes, and which columns can be read

The program for the size sweep of the paper's `perf-e-size` table. The table's columns, in the
order `columns.json` gives them, are `n`, `nvm`, `fvm`, `jit`, `cpp`, `pytorch`; the rows are the
six widths the paper asks for.

| what | value |
|---|---|
| program | `benchmarks/cc/paper-data/mlp-e-size.cml` (this directory) |
| PyTorch counterpart | `benchmarks/cc/paper-data/mlp-e-size.pytorch.py` (this directory) |
| `n` | `32`, `64`, `128`, `256`, `512`, `1024`; `2048` is not run |
| batch | 32 rows, 64 input features, 10 output classes |
| hidden layers | 2 (three matrix products per step); the hidden-to-hidden weight is `n × n` |
| steps | 8000, the same for every `n` |
| dtype | f32 |
| loss / update | `mean(y * y)`; plain SGD, learning rate 5e-4 |
| the argument | `--arg n=<width>`; every other shape is a constant of the file |

The two rows the paper's matrix table uses directly are `D3` (`n = 64`) and `D1` (`n = 1024`).

## What the row times

One `time::timed` call around all 8000 steps: forward, backward and the parameter update of
every step. The batch, the parameter tensors and their starting values are built before the call
and the `BENCH` line is printed after it, so neither is inside the span.

The starting values are chosen so that the first loss is 1.0 for every `n` (`w2` and `w3` scale
by `1/n`, `w1` by `1/64`): the six rows train the same function, and the only thing the row
changes is the cost of the `n × n` product. The loss falls monotonically from 1.0, so
`loss_first` and `loss_last` on the `BENCH` line are the run's own check.

Commands, one per column:

```
camel mlp-e-size.cml std::nvm --arg n=64
camel mlp-e-size.cml std::fvm --arg n=64
camel mlp-e-size.cml std::jit --arg n=64
python mlp-e-size.pytorch.py --n 64
```

All three Camel columns run the same program and the same timed span; only the back end differs.
There is no per-backend variant of the program.

## The `cpp` column has no reading at this tree

`std::cpp` refuses this graph for every width. The refusal names the first operator it cannot
translate, the weight scaling in `main`:

```
error[RuntimeDiag::TranslationRefused]: Translation pass 'std::cpp' refused the graph: function
'main' uses the operator 'tensor:multiply' on a value of type 'f32[64, ?]', which has no
translation in std::cpp yet.
```

The refusal is not about this program's shapes: a tensor graph with fully static extents is
refused the same way, and `docs/technical/43_rows_labels_and_keys.md` records that `std::cpp`
refuses tensors entirely, since tensors are a later phase of `design/cpp-standalone`. That phase
is not reached yet, which is a stage of the back end and not a defect of this program.

**The `cpp` column waits until the C++ back end carries tensors; this table is read as three
columns plus `pytorch`.** The cell stays empty: it is not filled from another back end, and the
`fvm`/`jit` spans are not written into it. When tensors arrive, the cell is the generated
program's own training span — measured inside the generated program, never the sum of phases.
The "three phases add up" rule belongs to the `cpp` rows of `perf-startup`, whose subject is a
program that does no training; it is not the rule for this table.

## The `pytorch` column

`mlp-e-size.pytorch.py` builds the same tensors with the same starting values in f32, and times
the same span: all 8000 steps with forward, backward and the update inside, everything else
outside. It prints the same `BENCH` line plus its version, device, dtype and thread count.

CPU only, and that is why it sits beside the other three columns: the Lang side is a CPU run, so
this column is a CPU run as well (eager, `torch.device("cpu")`, f32). A GPU run would not be the
same measurement and cannot be compared with the Camel columns. The thread count is printed
because it decides what the number means; it is set with `OMP_NUM_THREADS` to match the Lang side
of the window.

## Shakedown: six rows, one run each (build host, not a paper reading)

Machine: `tangshan88`, 32 cores; the load average was 19 at the start and 53 at the end of the
window (the host was shared with other lanes), which is why these are "it runs and the span is
framed" readings and not timings. Column values are the program's own `train_ns`, in seconds:

| n | nvm | fvm | jit | cpp |
|---|---|---|---|---|
| 32 | 23.74 | 24.98 | 25.42 | refused |
| 64 | 25.02 | 24.44 | 24.34 | refused |
| 128 | 25.74 | 25.75 | 25.53 | refused |
| 256 | 30.55 | 29.71 | 32.78 | refused |
| 512 | 38.64 | 40.04 | 42.14 | refused |
| 1024 | 54.37 | 56.34 | 60.41 | refused |

What this window proves: six widths × three back ends, every run rc = 0, one program, one timed
span, the widest row at 54 s on `nvm` (inside the two-minute ceiling the row is built for); the
three back ends print the same `loss_first` and `loss_last` for a given `n`, so the three columns
of a row are the same computation; and `cpp` is refused identically for all six widths.

What this window does not prove, and must not be read as: that the rows grow with `n` at the
precision the table needs. With a fixed step count the small rows are dominated by the per-step
overhead rather than by the `n × n` product, and on this host `fvm` at `n = 64` reads 24.44
against 24.98 at `n = 32` — a 2 percent fall, in the wrong direction, on a host whose load went
from 19 to 53. The monotonic growth of a column with `n` is a property to be checked on the
window's readings; a fall there means the reading is not yet clean, not that the program changes.

The calibration that chose 8000 steps: at 8000 steps the widest row (`n = 1024`, `nvm`) reads
54.37 s here, so the same row stays under about two minutes on a host under this load.

The PyTorch script runs in the same window: at 8000 steps it prints `n = 64` 2.66 s and
`n = 1024` 28.69 s with one thread, and the same `loss_first`/`loss_last` the Camel columns print
(to f32 rounding: 2.83e-14 against 2.81e-14 at `n = 64`), so the two sides time the same
computation. The thread count matters more than it looks: the same script with PyTorch's default
32 threads on this host did not finish a single row in ten minutes while the host carried a load
average above 50, and finished in seconds with one thread. The PyTorch column is therefore read
with `OMP_NUM_THREADS` set to the same count the Camel side runs with, and the count is printed on
every run.