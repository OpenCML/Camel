# RQ2-5 / RQ2-6: the chain against whole-program `std::opt`

**Label: `prelim`.** Two rounds per cell, one process each, taken while the machine was not quiet.
These are order-of-magnitude numbers; the frozen reading replaces them.

## What was measured

`benchmarks/rq2/opt_local.cml` times one hot loop (`steps` calls of `next`, 1,000,000 calls) three
ways, and the driver reads the pass timeline of the same runs:

| variant | what it is | where the number comes from |
|---|---|---|
| `t_indirect` | the loop called through a function value, nothing optimized | `time::timed` in the program |
| `t_local` | the loop after the in-program chain `fold -> cse -> inline -> dce` returned | `time::timed` in the program, run without `std::opt` |
| `t_whole` | the loop in a run whose command line carries `std::opt` | `time::timed` in the program, `std::opt` run |
| `chain` | the chain's own time, second call and later | `time::timed` around the chain |
| `whole_opt` | the whole-program pipeline's own time | the `pass std::opt` row of `--time-phases` |

The loop's sum is printed by every variant and is `499999500009` in all of them: the three ways of
optimizing did not change the answer.

## Numbers (median of 2 rounds, ms)

| variant | `std::fvm` | `std::nvm` |
|---|---|---|
| `t_indirect` | 141.004 | 705.680 |
| `t_local` | 141.098 | 694.101 |
| `t_whole` | **51.072** | **438.078** |
| `chain` (2nd call) | 0.774 | 1.179 |
| `chain` (1st call) | 1.561 | 4.075 |
| `whole_opt` (pass row) | 354.385 | 341.297 |

Reading: on `std::fvm` the whole-program pipeline takes the loop from 141 ms to 51 ms (×2.76 faster),
while the in-program chain takes 0.77 ms and leaves the loop where it was. The pass itself costs
354 ms, so the chain pays 1/460 of the pass's time and gets none of its effect **in this fixture**.

## Defects found while taking this (the fixture, not the engine)

1. The local variant does not beat the indirect one. The chain is applied to a closure whose callee is
   a parameter (`f`), so inlining has nothing to inline and the loop keeps its indirect call — the
   reading compares two routes to the same call, and only `t_whole` rewrites the timed code. The
   fixture needs the callee to be a name the chain can see before this column means what RQ2-5 asks.
2. `t_local`'s span should be the loop *after* the chain returned; with defect 1 the chain has nothing
   to do, so the span is honest but the variant is not yet the one the spec wants.

Until 1 is fixed, only `t_whole` (fvm 51.1 ms, nvm 438.1 ms), `chain` (0.77 / 1.18 ms) and
`whole_opt` (354 / 341 ms) should be quoted; `t_local` is a name for a measurement that the
programme does not yet make.

## Reproduce

```bash
python benchmarks/cc/paper-data/rq2-5-6-chain-opt.py \
  --camel <camel> --program benchmarks/rq2/opt_local.cml \
  --steps 1000000 --rounds 2 --out rq2-5-6.csv
```

The CSV has one row per engine and variant with the source of its number; `rq2-5-6.meta.json` carries
the binary sha, the revision, the machine and the exact commands.