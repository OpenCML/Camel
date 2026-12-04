# RQ2-5 / RQ2-6: the chain against whole-program `std::opt` (v2)

**`supersedes rq2-5-6-v1`.** v1 could not show a local gain: its chain was applied to a closure whose
callee was a parameter, so folding, cse and inlining had nothing to substitute and the local span came
out 0.1 ms *above* the indirect one. v1's files are kept, unchanged, beside this page.

**Label: `prelim`.** Five rounds per engine, taken on the build host, which decides correctness only —
this is not a comparable timing and nothing here should be quoted as a distribution. The part that
stands is the paired difference: both spans of a round come from one process.

## What changed

| | v1 | v2 |
|---|---|---|
| the local target | `hot` took the callee as a parameter `f`; the chain had no callee to inline | `hot_named` calls `next(i)` by name, so the chain inlines it and the loop's call disappears |
| the indirect column | the same per-parameter `hot`, called with `next` | unchanged in kind: `hot_value(f, steps)` takes the callee as a value (a direct unoptimized call is **not** this row's unoptimized route) |

The check that the inlining happened is in the numbers: the local span now equals the whole-program
span (51.045 against 51.024 ms on fvm), which is what "the local chain did what the pass does" means.

## Numbers (median of 5 rounds; range is min–max over the same rounds, ms)

| variant | `std::fvm` | `std::nvm` |
|---|---|---|
| `t_indirect` | 141.475 (140.920–150.353) | 667.632 (664.208–689.583) |
| **`t_local`** | **51.045 (51.016–53.825)** | **434.055 (429.801–462.714)** |
| `t_whole` | 51.024 (48.894–53.893) | 433.628 (428.019–453.238) |
| **paired `indirect − local`** | **90.359 (89.904–97.406)** | **232.723 (213.240–241.710)** |
| `chain` (2nd call) | 0.795 (0.773–1.011) | 1.227 (1.213–1.323) |
| `chain` (1st call) | 1.781 (1.470–2.551) | 3.679 (3.593–4.199) |
| `whole_opt` (pass row) | 338.151 (331.328–361.233) | 332.278 (329.619–337.076) |

`t_local` is below `t_indirect` in **every** round on both engines (the paired difference is positive
throughout: 89.9–97.4 ms on fvm, 213.2–241.7 ms on nvm).

The loop's sum is `499999500009` in all fourteen rows: the three ways of optimizing did not change the
answer.

## What these say

- On `std::fvm` the chain takes the hot loop from 141.5 ms to 51.0 ms — the same 51.0 ms the
  whole-program pass reaches, 0.8 ms of chain against 338 ms of pass.
- On `std::nvm` the same pair is 667.6 ms to 434.1 ms.
- The chain is cheap and effective when its target is a body it can see into; the 0.1 ms "gain" v1
  reported was an artifact of a fixture whose callee was a parameter.

## Files

- `rq2-5-6-v2.csv` — one row per engine and variant, with median, min and max, the source of each
  number, and the loop sum it printed.
- `rq2-5-6-v2.meta.json` — binary sha, revision, machine, commands, and the paragraph on why v1's
  fixture could not inline.
- v1's `rq2-5-6.csv`, `rq2-5-6.meta.json` and this page's previous text stay as they were.

## Reproduce

```bash
python benchmarks/cc/paper-data/rq2-5-6-chain-opt.py \
  --camel <camel> --program benchmarks/rq2/opt_local.cml \
  --steps 1000000 --rounds 5 --engines fvm,nvm --out rq2-5-6-v2.csv
```