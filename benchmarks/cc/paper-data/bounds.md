<!-- Copyright (c) the OpenCML Organization -->
<!-- SPDX-License-Identifier: MIT -->

# perf-bounds: how the upper bound is read

`bound = T1 / T_serial`, and both numbers are spans a program takes inside itself
(`time::timed`, design principles 3.4) -- never the wall clock around a process.

- **T1** is the whole work of the program, as one `time::timed` span, in a run of `std::prl -t 1`.
- **T_serial** is the sum of the program's serial segments, each its own `time::timed` span in the
  same run. A serial segment is a piece that cannot run beside another piece of the same program:
  that is a property of the program, not of the machine. A program whose items are independent
  lists one item's chain, and where items differ in cost the most expensive one is used, because
  an upper bound is the longest chain.

The serial span is measured **inside** the total span, in the same run: `T_serial <= T1` holds by
construction, and a program whose whole work is serial has both spans over the same region, so its
ratio is 1 plus the outer span's own overhead. A ratio below 1 would claim a program can be sped up
past its own serial part, which is arithmetic and not a reading: the instrument refuses a row whose
serial spans add up to more than its total.

The instrument is `benchmarks/cc/paper-data/bounds.mjs`; the machine-readable declarations it
reads are in `bounds.json` (this page is the same table for a reader). The variants under
`bounds/` are copies of the cases with the bodies wrapped in the spans; **the cases themselves are
not touched**.

The variants print the spans in seconds (`time::timed`); `bounds.mjs` records them in nanoseconds
(seconds * 1e9, rounded) in `perf-bounds-spans.csv` and the readings, so the field names below are
the ones the variants print while the recorded columns keep their `_ns` names.

| program | case | T1 field | serial segment(s) | why it is serial | bound |
|---|---|---|---|---|---|
| `markov_chain` | `benchmarks/parallel/cases/markov_chain.cml` | `total_s` | the rounds: build the transition, advance `steps` rounds, fold the checksum (`serial_s`) | every round reads the distribution the previous round wrote; the parallel degree is 1 by construction, so the serial part is the whole chain | 1 by construction |
| `monte_carlo` | `benchmarks/parallel/cases/monte_carlo.cml` | `total_s` | one stream's draw loop, `stream_hits(0, m)` (`serial_s`) | inside a stream each draw reads the previous draw's state, so a stream is a chain; the streams are independent and are the parallel part. Every stream has the same `m` draws, so one stands for all | ceiling = `seeds` (8) |
| `mandelbrot_rows` | `benchmarks/parallel/cases/mandelbrot_rows.cml` | `total_s` | one row's pixel loop, the longest row of all `n` (`serial_s`; `row_mean_s` and `row_min_s` printed beside it) | the pixels inside a row are sequential, the rows are independent. Rows differ in cost (the edge rows escape early), so the longest row is the chain | below `n` (200): `n` x mean row / longest row |
| `kfold` | `benchmarks/parallel/cases/kfold.cml` | `total_s` | one fold's training passes and scoring, `train_fold(0, n, epochs)` (`serial_s`) | round g + 1 reads the weights round g wrote, so a fold is sequential; the eight folds share nothing. Every fold does the same number of rounds by construction | ceiling = 8 |
| `fib` | `benchmarks/parallel/cases/fib.cml` | `total_s` | the whole recursion, `fib(30)` (`serial_s`) | two recursive calls with no path between them are still one scalar call chain; the program has no parallel part | 1 by construction |

Run it (the binary must be a build of the tree; `CAMEL_HOME` or `--bin`):

```
node benchmarks/cc/paper-data/bounds.mjs --bin out/latest/bin/camel --out <dir>
```

It writes `perf-bounds.csv` (`program,bound`), `perf-bounds-spans.csv` (the two spans the ratio
was read from, plus the check value the program printed) and `perf-bounds.meta.json` (binary
sha256, arguments, and the declarations used) into `--out`.

**Which machine.** The build host decides right and wrong: there the run proves the five fields
come out and the programs print their own values. The numbers that go into the paper are taken by
the same command in the workstation's measuring window, `-t 1`, cores pinned -- the span is inside
the program, so the ratio is the same quantity on any machine, but the two spans are only
comparable when both are taken in one window on one machine.