# C6 — variational autoencoder

A minimal VAE: a 2-D point goes through a 16-wide hidden layer, two heads produce the mean and
the log-variance, a reparameterized sample goes through the decoder, and the loss is
reconstruction plus the closed-form KL.  It is here to show two things:

1. **Reparameterization**: `z = mu + exp(0.5 * logvar) * eps`; sampling is ordinary tensor
   arithmetic on `eps`, so the gradient flows through it;
2. **Two heads sharing an encoder**: `mu` and `logvar` are two linear outputs of the same hidden
   layer, so the parameter tree has four tensors and the gradient tree has the same shape.

The model has 198 parameters and the data is synthetic 2-D points, so the whole
encode-sample-decode-KL path runs in seconds and can be lined up against PyTorch.

## Layout

```
showcase/c6-vae/
├── train.cml                 the Camel program
├── baseline/train_torch.py   the PyTorch counterpart
├── baseline/keyed_normal.py  the keyed draws the PyTorch side trains on
├── make_data.py              four Gaussian clusters and the initial weights
├── compare.py                runs both, compares, measures, writes RESULTS.md
├── RESULTS.md                measured results of the standard profile (generated)
├── README.cn.md
└── README.md
```

## Data and randomness

`make_data.py` uses a fixed seed to draw four 2-D Gaussian clusters (centres `(-2,-1)`,
`(1.5,2)`, `(-1.5,2)`, `(2,-2)`), 1024 training and 256 validation rows, and the initial weights.

**Where the epsilons come from**: both sides draw them from the run's seed with the keyed
generator of `random`.  `train.cml#main` draws the whole run before the loop as
`normal::<f32><shape: [steps * batch, 2]>(fold_in(key(seed), 1))`, and a step reads its rows as
the range slice `eps_all[step * batch..step * batch + batch]`.  Element `i` of the block is the
scalar `normal` of `fold_in(fold_in(key(seed), 1), i)`: Philox4x32-10 with Box–Muller, a pure
function of the seed and the position, so every back end draws the same numbers and no
partition changes them.  `--arg seed` (default 7) is the noise seed, and `compare.py` passes the
same profile seed to both sides.  The PyTorch counterpart reproduces those draws bit for bit with
the same integer generator in `baseline/keyed_normal.py` (`normal_array`), so after `make_data.py`
the two runs train on the same epsilons without a pre-generated file.

## Running

```powershell
python showcase/c6-vae/make_data.py --out showcase/c6-vae/artifacts/small
$env:CAMEL_HOME = "out\latest"
$env:PATH = "$env:CAMEL_HOME\bin;$env:PATH"
camel showcase/c6-vae/train.cml --arg data=showcase/c6-vae/artifacts/small `
    --arg steps=200 --arg batch=32 --arg lr=0.005 --arg log_every=20 --arg threads=1 `
    --arg seed=7 std::macro std::nvm
python showcase/c6-vae/compare.py --profile small
python showcase/c6-vae/compare.py --profile standard   # writes RESULTS.md
```

## Results (standard, 1000 steps, one thread)

| metric | Camel | PyTorch | difference |
|---|---|---|---|
| initial validation loss | 9.999570847 | 9.999571085 | 2.4e-08 |
| first logged training loss (step 0) | 11.179568052 | 11.179568291 | 2.1e-08 |
| worst logged loss (step 700) | 2.830340147 | 2.830340862 | 2.5e-07 |
| final validation loss | 1.919612288 | 1.919611752 | 2.8e-07 |
| final reconstruction MSE | 0.195143819 | 0.195143759 | 3.1e-07 |
| final KL | 1.724468470 | 1.724467993 | 2.8e-07 |

Training time 0.433 s vs 1.827 s, peak memory 95.8 MiB vs 656.3 MiB, compile 1.147 s.  The full
tables are in `RESULTS.md`.

**On performance**: the model has 198 parameters, so PyTorch's per-step time is dominated by
Python, autograd and optimizer overhead while Camel's loop runs in C++.  The 0.237 ratio says
"framework overhead dominates on a tiny model"; it is **not** "the Camel kernels are 4x
faster".  The C2 MLP (784→128→10) is the compute-dominated comparison, and there Camel is
17–21% slower.  The memory ratio has the same caveat: the 656.3 MiB is mostly the PyTorch
runtime.

## Tolerances

- Initial loss: `1e-05` relative (only the order of the matrix products and bias adds differs).
- The first training step's loss: `1e-05` relative.  Both sides start from the same weights and
  draw the same epsilons, so that step differs only in the same ordering way; a different noise
  draw on either side moves this row by orders of magnitude more, which is what makes the
  agreement of the keyed draws part of the comparison rather than an assumption.
- Every logged loss, the final loss and the reconstruction MSE: `1e-02` relative.  The measured
  differences are below 1e-6 because the model is small and both sides do the same Adam bias
  correction.
- Not bit-identical: design principles 8 promises bit-for-bit equality only for the same
  algorithm on the same back end.

`compare.py` exits non-zero when a bound is exceeded.

## Side by side

| thing | Camel | PyTorch |
|---|---|---|
| encoder | `relu(x @ ew1 + eb1)` then two heads | two `nn.Linear`s and a hidden layer |
| sampling | `mu + exp(0.5 * logvar) * eps` | the same expression |
| epsilons | `normal::<f32><shape: [steps * batch, 2]>(fold_in(key(seed), 1))` | the same draws by `baseline/keyed_normal.py` |
| KL | `-0.5 * mean(sum(1 + logvar - mu² - exp(logvar), 1))` | the same expression |
| update | `adam(m, gradient, opt, lr)`, optimizer state in the loop | `optimizer.step()` |
| loop | `loop m, opt, step ... do sync { ... }` | `for step in range(...)` |

### Differentiation spelling

Design principles 12.1: `with <m: Vae>` is the final
spelling, and `with_grad(loss)<m>(x, eps)` differentiates the first `with` parameter, returning
a gradient of the same type as `m`; the other parameters are data.  The example binds
`with_grad(loss)` outside the loop.

## Problems found

- **Keyed random numbers**: closed.  `random` has `key(seed)`, `fold_in` and the pure `normal`
  draws, so both sides derive the epsilons from the seed and the pre-generated epsilon file is
  gone from `make_data.py`.  The PyTorch counterpart carries the same integer generator
  (`baseline/keyed_normal.py`); the first-step loss row checks that the two draws agree.
- **Checkpoint**: closed as a gap.  `save_tree` atomically replaces a directory now (C2 uses it);
  C6 does not need a checkpoint, so it writes none.
- Sampling uses `exp(0.5 * logvar)` rather than a separate standard-deviation head, one tensor
  fewer; a spelling choice with no semantic effect.

## Tests

`test/plans/feat/showcase_c6.plan.toml` (`tier = "fast"`) runs
`compare.py --profile tiny --camel-only --backend <pass>` on the four back ends: 64 synthetic
rows, 32 validation rows, two Adam steps, batch 16, one thread.  It pins the config, the initial
validation loss, both step losses, the fall of the loss, the trained reading and the parameter
count, so each back end shows the keyed draw and the training step in well under a second.

`test/plans/perf/showcase_c6.plan.toml` (`tier = "milestone"`) runs `--profile small`: 1024 rows,
200 steps, batch 32, against the PyTorch counterpart; it fails when a bound is exceeded.  Its
`standard` entry runs the 1000-step profile and is the one `RESULTS.md` records; it also fails
when a bound is exceeded.

## Not committed

`artifacts/`, `*.npy` and `__pycache__/` are ignored; `RESULTS.md` is committed.
