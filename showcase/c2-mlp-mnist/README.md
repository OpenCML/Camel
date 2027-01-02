# C2: training an MLP on MNIST

The first example of the showcase batch. The same task is written twice: once in Camel
(`train.cml`) and once in the idiomatic PyTorch a practitioner would write
(`baseline/train_torch.py`). Both read the same data and the same starting weights, train the
same 784 → 128 → 10 MLP (ReLU, Adam, softmax cross-entropy), evaluate on the same validation
set, and are compared against one set of tolerances. Every number is produced by
`compare.py`; see [RESULTS.md](RESULTS.md). The Chinese README is
[README.cn.md](README.cn.md).

## Layout

```
showcase/c2-mlp-mnist/
  train.cml                the Camel implementation (parameter tree, with_grad, subscript sampler, loop-collected curve, save_tree)
  baseline/train_torch.py  the PyTorch counterpart (nn.Linear, F.cross_entropy, torch.optim.Adam, state_dict)
  make_data.py             writes the data and the starting weights (MNIST or a deterministic stand-in)
  compare.py               runs both sides, compares, measures, writes RESULTS.md; exits non-zero on failure
  phases.py                one training step's time split into forward, backward and optimizer, from `std::profile`'s operator rows
  compare_implementations.py  the same program under two gradient pipelines, with the two runs' last loss compared
  RESULTS.md               the latest `--profile standard` run (generated, do not edit)
  README.cn.md             Chinese README
  README.md                this file
  artifacts/               generated data and checkpoints (gitignored, not committed)
```

## Data

`make_data.py` writes the data and the starting weights both sides share. By default they
land in `showcase/c2-mlp-mnist/artifacts/<profile>/` (gitignored; `--data <dir>` puts them
elsewhere), and `compare.py` regenerates them before each run when they are missing or too
small. To write them without running the comparison,
`python showcase/c2-mlp-mnist/make_data.py --out <dir>`.

- `train_images.npy` / `val_images.npy`: float32 `(N, 784)`, pixels in `[0, 1]`;
- `train_labels.npy` / `val_labels.npy`: int64 class indices, the form both
  `F.cross_entropy` and `nn.softmax_cross_entropy` take;
- `train_order.npy`: one epoch permutation after another, flat. The batch sampler of both
  implementations walks this order, so a step sees the same rows on both sides;
- `init/w1.npy`, `init/b1.npy`, `init/w2.npy`, `init/b2.npy`: He-normal weights and zero
  biases;
- `dataset.id`: the identity of the data (the first 16 hex digits of the SHA-256 of the
  training images and labels plus the sizes); the Camel program writes it into the
  checkpoint, and `save_tree`/`load_tree` check it, so a checkpoint cannot be loaded against
  a different data set. The batch order is not part of it, which keeps a checkpoint valid
  when the number of epochs changes;
- `manifest.json`: source, sizes, seed and the SHA-256 of every file.

`train_order.npy` must hold at least `ceil(steps / (train // batch))` epochs; `compare.py`
passes that number to `make_data.py`, whose default is 10. Running `train.cml` by hand with
more steps than the order covers fails at the subscript that reads the batch.

**MNIST is never downloaded.** When the repository cache holds `mnist.npz`, the real data is
used (`--mnist <path>`, or `--source auto` to look at `.cache/mnist/mnist.npz` under the
repository root); when it does not, the script generates a **deterministic synthetic
stand-in** and records `synthetic` as the source in `manifest.json`. Each class is a fixed
set of bright rectangles on a 28×28 grid (a crude stroke), every sample is shifted by a few
pixels and gets Gaussian noise, and the result is shuffled with a fixed seed. It exists so
that the machinery the example demonstrates (data, training, evaluation, checkpoint,
comparison) works without the dataset; C2 is about the language and the example, not about
MNIST. The small CI configuration always uses the stand-in, so its numbers are identical on
every machine.

## Running it

The comparison (recommended: it prepares the data, runs both sides and writes the tables).
It needs `numpy`, `torch` and `psutil` in the `python` on `PATH`, and the Camel binary on
`PATH` as well.

```powershell
# small: synthetic data, 200 steps, about 5 seconds including the PyTorch import
python showcase\c2-mlp-mnist\compare.py --profile small

# the reported configuration: MNIST when the cache has it, the stand-in otherwise
python showcase\c2-mlp-mnist\compare.py --profile standard `
    --mnist .cache\mnist\mnist.npz
```

`--profile`: `tiny` (64/32, 2 steps, batch 16, the fast plan's data), `small` (1000/200, 200
steps, batch 50), `standard` (10000/2000, 1000 steps, batch 100), `full` (60000/10000, 3000
steps, batch 128). `--steps`, `--batch`, `--lr`, `--log-every`, `--threads`, `--seed` and
`--source` override the profile. `--camel-only --backend std::nvm` prints only the Camel
program's output on the chosen back end and imports no torch; that is what the fast plan runs
on the four back ends.

The Camel program alone (first set `$env:CAMEL_HOME = "out\latest"` and put
`out\latest\bin` on `PATH`):

```powershell
camel showcase\c2-mlp-mnist\train.cml `
    --arg data=showcase/c2-mlp-mnist/artifacts/small --arg steps=200 --arg batch=50 `
    --arg lr=0.001 --arg log_every=20 --arg threads=1 `
    std::macro std::nvm
```

**No cleanup is needed before a second run**: `save_tree` replaces the checkpoint directory
as a whole (see "Problems" below).

The PyTorch baseline alone:

```powershell
python showcase\c2-mlp-mnist\baseline\train_torch.py `
    --data showcase/c2-mlp-mnist/artifacts/small --steps 200 --batch 50 --lr 0.001 --log-every 20 --threads 1
```

Both programs print the same machine-readable lines (`c2 config`, `c2 init`,
`c2 step=<i> loss=<v>`, `c2 trained`, `c2 checkpoint`); `compare.py` parses only those.

## Results and tolerances

`RESULTS.md` contains three tables generated by the script:

1. **Agreement**: initial validation loss, the training loss at every logged step (the worst
   scaled difference), final validation loss, final validation accuracy, and each side's
   own checkpoint round-trip drift; every row shows the difference, the tolerance and
   PASS/FAIL, and `compare.py` exits non-zero when one bound is exceeded. The small test
   plan asserts the same things, so the example cannot rot silently.
2. **Performance**: training time (the training loop only; data loading, evaluation and
   checkpointing are excluded), throughput (`steps × batch / time`), the peak working set of
   the whole process including children (psutil), the Camel compile time (the median of three
   `std::macro std::stats std::nop` runs), and the whole-process wall time including
   startup.
3. **Code size**: SLOC per `// == section ==` / `# == section ==` section the two files share
   (blank lines, full-line comments, Python docstrings and C block comments are not counted;
   a code line with a trailing comment counts once).

**Why these tolerances (design principles section 8)**: bit-for-bit equality is promised only
for the canonical algorithm on one back end. These two programs compute the same f32
formulas, but the matrix kernels accumulate in a different order and Adam's bias correction
is written differently, and the difference compounds over the optimization steps, so this is
a **bounded-error** comparison: `1e-5` relative for the initial loss (the same weights and
data, one forward pass), `1e-2` for every logged training loss, `1e-2` relative for the final
validation loss, and `1e-2` absolute (one percentage point) for the final validation
accuracy. A logged training loss can be close to zero, where a purely relative bound measures
rounding noise rather than a divergence, so the training-loss row uses the difference
`|a - b| / max(1, |a|, |b|)` (relative with a one-unit floor) and reports that scaled value.
Under the standard configuration the worst step is step 900, with a scaled difference of
`1.46e-3` against the `1e-2` bound; see `RESULTS.md`. The `small` configuration (synthetic
stand-in) differs at the `2.4e-4` level.

## Side by side

- **The parameters are a type.** Camel's `type Mlp = { w1, b1, w2, b2 }` is at once the type
  of the starting weights, of the gradient and of the optimizer state;
  `with_grad(loss)<m>(x, y)` returns a gradient tree of the same shape and
  `adam(m, g, state, lr)` consumes it, so no line in the program names a leaf. PyTorch needs
  three things — an `nn.Module`, an optimizer object and a `state_dict` — to express the same
  facts.
- **Training is an expression.** The whole run is one `loop` whose state (model, optimizer
  state, step and the loss curve) is written out explicitly; no step function, logging
  statement and state update have to be split across functions. The body is pure — the curve
  is collected into a `float[]`, not printed from inside the loop — so the timed region is
  exactly the training work and the loop needs no `sync` block. PyTorch uses the idiomatic
  `for` loop with `zero_grad`/`backward`/`step` and prints inside it.
- **Effects are explicit.** The collected curve is printed afterwards by `report`, a
  `sync` function whose `loop for` prints the logged steps in step order. In PyTorch `print`
  is sequential for free; in Camel the one place that writes is marked.
- **The data pipeline.** Both sides read the same `.npy` files and walk the same
  `train_order.npy`, one permutation per epoch. Camel reads the batch's row list as the range
  `order[offset..offset + batch]` and gathers the rows with `train_x[chosen]` and
  `train_labels[chosen]`; PyTorch indexes with the same order. A subscript with an arbitrary
  row list is a copy, not a view, so the Camel side pays for the gather, while PyTorch's
  advanced indexing does too. Neither side shuffles during training: the order is part of the
  data, so a step sees the same rows on both sides.
- **Labels are the native form.** The data carries one `int64` class label per row, the form
  `F.cross_entropy` takes, and Camel's `softmax_cross_entropy` takes the same form. The
  labels are read with `load_npy::<i64>`, so the tensor is already `int64` and the
  integer-label overload is selected with no cast (see "Problems").
- **Where Camel is shorter**: the checkpoint (`save_tree` on a tree vs `torch.save` on a
  `state_dict`), evaluation (one `argmax`/`sum` vs `no_grad` + `.item()`), and initialization
  (four `load_npy` calls vs a layer-by-layer `copy_`). PyTorch is shorter in `model` and
  `loss`, because `nn.Linear` hides the bias and the shapes; the overall counts are in
  `RESULTS.md`.
- **The cost**: in the recorded standard run Camel's throughput is 0.83× PyTorch's and its
  peak memory 0.24× (74.7 vs 315.8 MiB, one thread; see `RESULTS.md`). Three same-day runs
  measured 0.83×, 1.30× and 0.81× — the middle one had PyTorch slowed by other load — so treat
  the wall-clock ratio as load-dependent and the agreement numbers as the stable ones. Camel's
  compile time is about 0.03 s; PyTorch is eager and has no such step. Performance is not what
  this example sets out to prove, but the numbers are reported as measured.

## Problems

The genuinely awkward parts of writing this example; the questions the first review raised stay
where they are still open.

1. **Subscript indexing and range slices work; the example writes them.** Design principles 7.4
   and the language reference (`docs/reference/expressions.cn.md`) describe them, and the
   example selects rows with `order[offset..offset + batch]` and `train_x[chosen]` /
   `train_labels[chosen]` instead of the earlier `take(train_x, slice(order, 0, offset, offset +
   batch))` workaround. A range sits tight in the brackets (`xs[a..b]`). No question left.
2. **`load_npy` carries the element type when asked.** `nn.softmax_cross_entropy` is overloaded
   on the target's type: a floating tensor means one-hot rows, an integer tensor means class
   indices. `load_npy::<i64>` gives the labels their `int64` element type, so the integer
   overload is selected directly and no `int(labels)` cast is needed. No question left.
3. **The batch order cannot be shared through keyed random.** `random::permutation(key(seed),
   n)` exists and is pure, but a PyTorch counterpart cannot reproduce the keyed permutation,
   so if each side shuffled independently the two runs would train on different batches and a
   per-step comparison would be meaningless. The example therefore puts one permutation per
   epoch into `train_order.npy`, and both sides walk it; Camel reads the order, not
   `permutation`. This keeps the comparison exact, but the sampler, not the training program,
   owns the shuffle.
   **Question**: for showcases with a non-Camel counterpart, is a data-side sampler the
   intended shape, or should such examples compare only aggregate metrics so each side can
   shuffle with its own generator?
4. **Collecting the loss curve and printing it afterwards.** `loop ... losses = [] as float[]`
   with `losses->append<value>` is the decided form (design principles 4.3) and it keeps the
   timed training loop free of effects; `report` then prints the logged steps with
   `loop for i in 0 .. steps do sync { if i % log_every == 0 then ... }`, in step order. No
   blocking question; the curve is the one value the loop carries besides the model, its
   optimizer state and the step number.
5. **Row selection copies rows.** The shuffled-order sampler needs a gather; a contiguous batch
   could be a view, but `train_x[chosen]` with an arbitrary row list is not. The copy is a
   per-step cost, not the source of the peak: **correction (corrected)** this example used to
   say the standard run's memory was higher than with contiguous slices; the review found that
   the 262 MiB peak came from collection pacing (the order in which the block-bytes base was
   taken after deferred releases) and not from the row gather (`take` and the subscript gather
   rows the same way), and that the gather and a contiguous slice peak the same (the review's
   section 3). The standard
   run now peaks at 74.7 MiB (`RESULTS.md`). A gather of arbitrary rows copying them is the
   documented semantics of a subscript with an index tensor (5.4), not a defect; it is reported
   with the other numbers.

## Tests

The first review's questions were answered in a later review and the example now uses the
answers: `save_tree` replaces a directory as a whole (no Python-side cleanup), range
subscripts select rows (`order[offset..offset + batch]`, `train_x[chosen]`),
`load_npy::<i64>` types the labels and `softmax_cross_entropy` takes integer labels, and
`one_hot` is no longer needed. Item 3 of the subscript and slice work was withdrawn:
`with <m: Mlp>` and `with_grad(loss)<m>(x, y)` are the final spelling. The example binds
`with_grad(loss)` outside the loop and uses `let (value, gradient) = loss_with_grad<m>(x, y)`
inside.

`test/plans/feat/showcase_c2.plan.toml` (`tier = "fast"`) runs `compare.py --profile tiny
--camel-only` on the four back ends: 64 synthetic training rows, 32 validation rows, two steps
of Adam, batch 16, one thread, the Camel program only.  It pins the config, the initial
reading, both step losses, the trained reading and the checkpoint round trip.
`test/plan-selection.json` maps the example directory to the fast plan.

The slow layer, `test/plans/perf/showcase_c2.plan.toml` (`tier = "milestone"`), has four
entries: `small` runs 200 steps on the synthetic stand-in, runs both sides, checks the
tolerances above, and takes a few seconds (3.3 s in the recorded run); `bounds` holds the
Camel training time within 1.5x of the baseline's; `phases` and `implementations` read the
profile record and declare `build = ["profile"]`, so a Release run skips them with that
reason. The fast/slow split has landed: the default `npm run test` skips the slow tier and
`npm run test:all` (or `--tier all`) runs it.

## Not committed

`artifacts/` (data and checkpoints), `*.npy` and `*.pt` are in
`showcase/c2-mlp-mnist/.gitignore`; the repository root already ignores `tmp/`. `RESULTS.md`
is a few dozen lines of text and is committed so the numbers can be reviewed.
