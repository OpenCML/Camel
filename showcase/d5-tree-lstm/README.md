# D5 — Tree-LSTM sentiment classification

A four-leaf syntactic tree: leaves are words, internal nodes combine their two children with a
Tree-LSTM cell, and the root hidden state goes through a linear layer to "positive/negative".
The example is here for **recursion over an `enum` tree**: `forward` calls itself, the tree is an
`enum` value, and `with_grad` still returns the gradient of the whole parameter tree.

The label is not a plain sum of the four word polarities: it is the **XOR of the left and the
right subtree polarity**.  The same four words give different labels depending on how they are
grouped, so a bag-of-words model cannot get it right; the model must actually compose the tree.

## Layout

```
showcase/d5-tree-lstm/
├── train.cml                 the Camel program (recursive Tree-LSTM)
├── baseline/train_torch.py   the PyTorch counterpart (the same recursion)
├── make_data.py              synthetic trees (word ids), embedding initialization, one-hot labels
├── compare.py                runs both, compares, measures, writes RESULTS.md
├── RESULTS.md                measured results of the standard profile (generated)
├── README.cn.md
└── README.md
```

## Data

- Every sentence has exactly four leaves and the vocabulary is 8; word ids below 4 are negative,
  ids 4 and above are positive.
- The label is `(left subtree polarity > 0) XOR (right subtree polarity > 0)`.
- 256 training and 64 validation sentences, fixed seed.
- Each leaf carries its word id; Camel's `forward` selects the embedding row with
  `take(p.emb, [id])` and the PyTorch side selects the same row with `self.emb[ids]`.

The model has 762 parameters and an 8-wide hidden state.

## Running

```powershell
python showcase/d5-tree-lstm/make_data.py --out showcase/d5-tree-lstm/artifacts/small
$env:CAMEL_HOME = "out\latest"
$env:PATH = "$env:CAMEL_HOME\bin;$env:PATH"
camel showcase/d5-tree-lstm/train.cml --arg data=showcase/d5-tree-lstm/artifacts/small `
    --arg steps=200 --arg lr=0.01 --arg log_every=20 --arg threads=1 std::macro std::nvm
python showcase/d5-tree-lstm/compare.py --profile small
python showcase/d5-tree-lstm/compare.py --profile standard   # writes RESULTS.md
```

## Results (standard, 1000 steps, one sentence per step)

| metric | Camel | PyTorch | difference |
|---|---|---|---|
| initial validation accuracy | 0.609375 | 0.609375 | 0 |
| worst logged loss (step 800) | 0.000076483 | 0.000076529 | 6.0e-04 relative |
| final validation accuracy | 1.000000 | 1.000000 | 0 |

Training time 6.454 s vs 7.333 s; peak memory 197.1 MiB vs 658.5 MiB; compile 0.233 s.  The
full tables are in `RESULTS.md`; the run's host read a one-minute load of 80.85 on 32 cores.

**On performance**: each step is one four-leaf tree with 762 parameters, evaluated one sentence
at a time, so a step is many tiny operations on both sides: Python recursion and per-step
autograd in PyTorch, the per-step work of the recursive graph in Camel.  This run read 6.454 s
of Camel training against 7.333 s of PyTorch (ratio 0.880); the ratio is about overhead on a
small recursive model, not kernel speed.  The C2 MLP is the compute-dominated comparison.

## Tolerances

- The initial accuracy is a discrete count and must agree exactly in practice (measured: 0
  difference); it is still bounded at `1e-02` absolute.
- Logged losses: `1e-02` relative (measured worst: 6e-4).
- Final accuracy: `1e-02` absolute (both 1.0).
- Not bit-identical: design principles 8.

## Side by side

| thing | Camel | PyTorch |
|---|---|---|
| tree | `type Tree = enum { Leaf(int), Node(Tree, Tree) }` | nested tuples, leaves are id tensors |
| recursion | `forward<p>(left)` / `forward<p>(right)` | `self.forward(left)` / `right` |
| word lookup | `take(p.emb, [id])` | `self.emb[ids]` |
| composition | the five gates written out | the same formulas |
| loss | `softmax_cross_entropy(logits, onehot)` | `F.cross_entropy(logits, ids)` |
| loop | `loop p, opt, step ... do sync { ... }`, read with `->last` | `for step in range(...)` |

### Why one sentence per step

Trees have variable shape.  Batching would either pad to a fixed shape or assemble several
trees into one array.  This example processes one tree per step to make "recursion + autodiff"
clear; throughput is not the goal.  Word lookup now reads the embedding row by word id with
`take`; batching variable trees is still an open gap with no reading, as "Problems found" says.

### Differentiation spelling

Design principles 12.1: `with <p: Params>` is the final
spelling, and `with_grad(loss)<p>(tree, target)` differentiates the whole parameter tree,
returning a gradient tree of the same type; the tree input is data.  The example binds
`with_grad(loss)` outside the loop.

## Problems found

- **Recursion works**: a recursive call on an `enum` tree inside a `with`-parameter function,
  differentiated with respect to the parameters, works.  That is the point of D5, and nothing
  blocked it.
- **Word-id leaves**: closed.  `take` selects rows by an integer array, so a leaf carries its
  word id and `forward` reads `take(p.emb, [id])`, while the PyTorch side reads
  `self.emb[ids]`; the data stores ids, not one-hot rows.  See the data section.
- **No batching for variable trees** (still open, no reading): see above.  The run is one
  sentence per step, and the throughput is reported as measured.
- The internal node's input is the sum of the children's hidden states (child-sum), with no
  extra parameter for internal nodes; a standard Tree-LSTM simplification that does not affect
  the "recursion + gates" demonstration.

## Tests

`test/plans/feat/showcase_d5.plan.toml` (`tier = "fast"`) runs
`compare.py --profile tiny --camel-only --backend <pass>` on the four back ends: 64 synthetic
trees, 32 validation trees, two Adam steps, one sentence per step, one thread.  It pins the
config, the parameter count, both step losses, the fall of the loss and the trained accuracy,
so each back end shows the word-id lookup and one recursion step in under a second.

`test/plans/perf/showcase_d5.plan.toml` (`tier = "milestone"`) runs `--profile small`: 256
sentences, 200 steps, against the PyTorch counterpart; it fails when a bound is exceeded.  Its
`standard` entry runs the 1000-step profile and is the one `RESULTS.md` records; it also fails
when a bound is exceeded.

## Not committed

`artifacts/`, `*.npy` and `__pycache__/` are ignored; `RESULTS.md` is committed.
